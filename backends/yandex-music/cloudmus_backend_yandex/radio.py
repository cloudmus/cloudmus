"""Rotor/wave logic, extracted from ym_player/player.py's start_wave() /
_fetch_wave_batch() / the wave-feedback calls inside _advance().

In the old monolith the Player owned the queue and decided for itself when
to fetch more tracks (once the local queue ran low). In this protocol the
front owns the queue instead (docs/protocol.md §7.1) — the backend only
gets a chance to react on catalog.startRadio and on each feedback.* call, so
it reacts to feedback via radio/tracksAdded: a skip means "not this" and
replaces the front's unplayed tail with the session's recomputed sequence
(replaceUpcoming, docs/protocol.md §7.1); a track played to the end leaves
what's queued alone and only tops the queue up once it runs low.

This backend talks to Yandex's *session* rotor API (/rotor/session/*), not
the legacy station one (/rotor/station/{station}/feedback): the legacy
feedback endpoint is dead (every call returns 400 "condition is not met"),
so the server never learned about plays/skips and kept re-serving the same
chain head. The session flow accepts feedback (radioStarted/trackStarted/
trackFinished/skip, each 200) and advances the chain via session/tracks.
"""
from __future__ import annotations

import asyncio
import logging
import time
from datetime import datetime
from typing import Any, Awaitable, Callable

from yandex_music import Client, Track

from rpc_common.generated.methods import emit_radio_tracks_added
from rpc_common.generated.models import TracksAddedParams
from rpc_common.connection import ConnectionMonitor
from rpc_common.songs import song_key

from . import catalog

logger = logging.getLogger(__name__)

# After a track plays to the end, the queue is only topped up (appended to)
# once fewer than this many served tracks are still waiting to play.
UPCOMING_LOW_WATER = 3

# How many new tracks a top-up goes for: enough for the queue not to be
# running low again at once.
TOP_UP_TRACKS = UPCOMING_LOW_WATER

# How many batches in a row a top-up asks for while they bring too little that
# is new.
TOP_UP_ATTEMPTS = 5

# With nothing but lately played tracks to serve, this many of them are —
# the ones played longest ago.
REPEATS_AT_A_TIME = 3

# For this long after tracks were sent, a track's start doesn't ask for more.
STALE_COUNT_SEC = 3.0

NotifyFn = Callable[[str, dict[str, Any]], Awaitable[None]]


def _resolve_station(seed: str | None) -> str:
    # seed (protocol/methods.yaml's catalog.startRadio) is source-defined —
    # the front never formats it, only ever either omits it or echoes an id
    # it already has verbatim (docs/protocol.md §7.1). Two shapes reach
    # here in practice: an already-complete rotor station address (e.g.
    # WAVE_STATION_ID = "user:onyourwave", from the My Wave sidebar entry's
    # own Playlist.id), or a bare trackId (from the track list's "Start
    # Radio from This Track" context-menu action). Yandex's rotor API
    # addresses every station as "<type>:<id>" (confirmed in the
    # yandex_music library's own docs — "user:onyourwave", "track:1234",
    # "genre:pop", ...), so a seed with no colon at all can only be the
    # bare-trackId case and needs the "track:" type prefixed on here,
    # where this Yandex-specific formatting knowledge belongs (it used to
    # live in the front, which broke once a second radio.RadioSession-style
    # backend — YouTube — started receiving the same seed unprefixed).
    #
    # A colon alone doesn't mean "station address", though: this backend's
    # own Track.id is yandex_music's track_id, "<trackId>:<albumId>" (see
    # catalog.to_track) — passing that through verbatim sent Yandex a
    # nonexistent station and it silently fell back to the generic wave,
    # so "radio from this track" never followed the track at all. A station
    # type is always a word ("user", "track", "genre", ...); a track id is
    # numeric.
    if not seed:
        return catalog.WAVE_STATION_ID
    kind, sep, _ = seed.partition(":")
    if sep and not kind.isdigit():
        return seed
    return f"track:{catalog._bare_id(seed)}"


def _timestamp(played_at: str | None) -> int:
    # When it happened: now, or what a deferred event says (ISO-8601 UTC).
    if played_at:
        try:
            return int(datetime.fromisoformat(played_at.replace("Z", "+00:00")).timestamp())
        except ValueError:
            logger.debug("bad playedAt %r, sending the time now", played_at)
    return int(time.time())


class RadioSession:
    def __init__(self, client: Client, notify: NotifyFn, connection: ConnectionMonitor | None = None):
        self.client = client
        self._notify = notify
        # Told when feedback fails for lack of a network: nobody waits for
        # its answer, so nothing else would notice.
        self._connection = connection
        self.station = catalog.WAVE_STATION_ID
        self.radio_session_id: str | None = None
        self.batch_id: str | None = None
        # Tracks that actually started playing this session — never
        # re-served as "upcoming". Tracks merely served (but replaced before
        # being reached) may legitimately come back in a later sequence.
        # Both sets hold bare track ids: the front reports a track by its
        # protocol Track.id ("<trackId>:<albumId>", see catalog.to_track),
        # while a served sequence's Track.id is the bare one — compared
        # as-is they never matched, so _upcoming never drained and a track
        # played to the end never topped the wave up.
        self._played: set[str] = set()
        # Tracks served to the front that haven't started yet, in queue
        # order — the station's own part of the front's upcoming queue.
        self._upcoming: list[str] = []
        # Played lately, before this session: bare track id -> how far back
        # (0: the latest) — what the front passed to start(). Not served
        # while there is anything else (docs/protocol.md §7.1).
        self._recent: dict[str, int] = {}
        # The same by song (rpc_common.songs.song_key), so another version
        # of a recent track — the original and its sped up upload are
        # different tracks — is held back too; and the songs this session
        # has played, so it serves no other version of them either.
        self._recent_songs: dict[str, int] = {}
        self._played_songs: set[str] = set()
        # The song of each track served this session, by bare track id:
        # the front reports a played track by its id alone.
        self._songs: dict[str, str] = {}
        # How many times a skip has replaced the queue — see _top_up().
        self._replacements = 0
        # When tracks were last sent (time.monotonic()) — see track_started().
        self._topped_up_at = float("-inf")

    def _post(self, path: str, payload: dict) -> dict:
        result = self.client._request.post(f"{self.client.base_url}{path}", json=payload)
        return result if isinstance(result, dict) else {}

    def _tracks_from(self, result: dict) -> list[Track]:
        tracks = []
        for entry in result.get("sequence") or []:
            if entry.get("type") != "track":
                continue
            track = entry.get("track")
            if track:
                t = Track.de_json(track, self.client)
                if t is not None:
                    tracks.append(t)
        return tracks

    def _session_seeds(self, station: str) -> list[str]:
        # A track-seeded session on its own is the user's personal wave,
        # only nudged by the track — measured on a folk track it served
        # house/dance (the account's overall taste) almost exclusively, so
        # "radio from this track" didn't follow the track's style. Adding
        # the track's (album) genre as a second seed keeps it in that style
        # (same probe: folk 10 of 15) while likes/skips still steer it.
        # Best effort: without a genre it's just the track seed.
        kind, _, track_id = station.partition(":")
        if kind != "track":
            return [station]
        try:
            tracks = self.client.tracks([track_id])
            albums = tracks[0].albums if tracks else None
            genre = albums[0].genre if albums else None
        except Exception as e:
            logger.debug("looking up the seed track's genre failed: %s", e)
            genre = None
        return [station, f"genre:{genre}"] if genre else [station]

    async def _send_feedback(self, event_type: str, *, played_at: str | None = None, **event: Any) -> None:
        if not self.radio_session_id or not self.batch_id:
            return
        path = f"/rotor/session/{self.radio_session_id}/feedback"
        payload = {
            "batch_id": self.batch_id,
            "event": {"type": event_type, "timestamp": _timestamp(played_at), **event},
        }

        def send() -> Exception | None:
            try:
                self._post(path, payload)
            except Exception as e:
                logger.debug("session feedback %s failed: %s", event_type, e)
                return e
            return None

        failure = await asyncio.to_thread(send)
        if failure is not None and self._connection is not None:
            await self._connection.report_failure(failure)

    def _split(self, tracks: list[Track]) -> tuple[list[Track], list[Track]]:
        # What may be served — never a song this session has played — as
        # the ones to serve now and the ones played lately, held back.
        fresh, held = [], []
        for t in tracks:
            tid = catalog._bare_id(t.id)
            song = song_key(t.title or "", [a.name or "" for a in t.artists or []])
            self._songs[tid] = song
            if tid in self._played or song in self._played_songs:
                continue
            (held if tid in self._recent or song in self._recent_songs else fresh).append(t)
        return fresh, held

    def _played_ago(self, tid: str) -> int:
        # How far back this track, or another version of it, played: the
        # latest of the two.
        ranks = [r for r in (self._recent.get(tid), self._recent_songs.get(self._songs.get(tid, ""))) if r is not None]
        return min(ranks, default=0)

    def _least_recent(self, held: list[Track]) -> list[Track]:
        # Nothing else to serve: a few of the held back ones, the ones
        # played longest ago first.
        by_id = {catalog._bare_id(t.id): t for t in reversed(held)}
        oldest = sorted(by_id, key=self._played_ago, reverse=True)
        return [by_id[tid] for tid in oldest[:REPEATS_AT_A_TIME]]

    async def start(
        self,
        seed: str | None,
        recent_track_ids: list[str] | None = None,
        recent_tracks: list[dict] | None = None,
    ) -> dict:
        self.station = _resolve_station(seed)
        self._recent = {}
        for rank, track_id in enumerate(recent_track_ids or []):
            self._recent.setdefault(catalog._bare_id(track_id), rank)
        self._recent_songs = {}
        seed_songs = set()
        kind, _, seed_id = self.station.partition(":")
        for rank, recent in enumerate(recent_tracks or []):
            song = song_key(recent.get("title") or "", recent.get("artists") or [])
            self._recent_songs.setdefault(song, rank)
            if kind == "track" and catalog._bare_id(recent.get("id")) == seed_id:
                seed_songs.add(song)
        # The track a station is started from was asked for, however
        # lately it played.
        if kind == "track":
            self._recent.pop(seed_id, None)
            for song in seed_songs:
                self._recent_songs.pop(song, None)
        # So the station's tracks carry liked/disliked too (see catalog.LikeCache).
        await asyncio.to_thread(catalog.likes.ensure_loaded, self.client)

        seeds = await asyncio.to_thread(self._session_seeds, self.station)
        result = await asyncio.to_thread(
            self._post,
            "/rotor/session/new",
            {
                "seeds": seeds,
                "includeTracksInResponse": True,
                "includeWaveModel": True,
                "interactive": True,
            },
        )
        self.radio_session_id = result.get("radioSessionId")
        self.batch_id = result.get("batchId")
        self._played = set()
        self._played_songs = set()
        self._songs = {}
        fresh, held = self._split(self._tracks_from(result))
        # However few are left: the front says how many it has queued, and
        # the first track's start brings more.
        tracks = fresh or self._least_recent(held)
        self._upcoming = [catalog._bare_id(t.id) for t in tracks]
        await self._send_feedback("radioStarted", **{"from": "cloudmus"})

        initial = [catalog.to_track(t).to_dict() for t in tracks]
        # The seed track keeps the id it was asked for by: the rotor's may
        # lack the album part, and the front would take it for another track.
        if kind == "track" and catalog._bare_id(seed) == seed_id:
            for track in initial:
                if catalog._bare_id(track["id"]) == seed_id:
                    track["id"] = seed
        return {"stationId": self.station, "initialTracks": initial}

    async def _top_up(self, played_track_id: str, *, replace: bool) -> None:
        # queue=[played_track_id] tells the session API to advance the chain
        # past the track that was just finished/skipped. Unlike the legacy
        # station flow this is a session-scoped call, so it also updates our
        # batch_id — feedback events for the *next* batch must reference it.
        if not self.radio_session_id:
            return
        replacements = self._replacements
        queue_id = played_track_id
        new: list[Track] = []
        held: list[Track] = []
        for attempt in range(TOP_UP_ATTEMPTS):
            result = await asyncio.to_thread(
                self._post,
                f"/rotor/session/{self.radio_session_id}/tracks",
                {"queue": [queue_id]},
            )
            if not result:
                return
            if replace:
                if attempt == 0:
                    self._replacements += 1
            elif replacements != self._replacements:
                # A skip replaced the queue while this was on its way: what it
                # brought belongs after a queue that is no more.
                return
            self.batch_id = result.get("batchId", self.batch_id)
            tracks = self._tracks_from(result)
            # The sequence can still start with the track just played (the
            # chain head advancing past it) — only unplayed ones are upcoming,
            # and the ones played lately only when there is nothing else.
            upcoming, lately = self._split(tracks)
            held += lately
            if replace and attempt == 0:
                # The new sequence supersedes everything still queued.
                self._upcoming = []
            # After what's already queued, or found a moment ago — minus
            # anything in it.
            for t in upcoming:
                tid = catalog._bare_id(t.id)
                if tid not in self._upcoming:
                    self._upcoming.append(tid)
                    new.append(t)
            if len(new) >= TOP_UP_TRACKS or not tracks:
                break
            # Too little of it is new — the rest has been started already,
            # played lately or is queued: the session goes on serving
            # tracks it hasn't been told were played to the end or skipped,
            # and a batch is only a few. Asked again from the end of this
            # one, it moves on — until there is enough for the queue not to
            # be running low at once.
            queue_id = str(tracks[-1].track_id)

        if not new:
            new = self._least_recent([t for t in held if replace or catalog._bare_id(t.id) not in self._upcoming])
            self._upcoming += [catalog._bare_id(t.id) for t in new]

        if new:
            self._topped_up_at = time.monotonic()
            await emit_radio_tracks_added(
                self._notify,
                TracksAddedParams(
                    stationId=self.station,
                    tracks=[catalog.to_track(t) for t in new],
                    replaceUpcoming=replace or None,
                ),
            )

    def _follow_front(self, queued_after: int | None) -> None:
        # The front's queue is not what was served: it keeps tracks it has
        # downloaded when the rest is replaced, drops the ones it already
        # has, and may play tracks of an earlier session. Where it says how
        # many it has left (queuedAfter, docs/protocol.md §7.1), no more
        # than that many of the served ones can still be waiting — so the
        # ones it never took don't keep a top-up's tracks out as "queued".
        # Not by a count from before the last tracks were sent (see
        # track_started()), which would drop those.
        if time.monotonic() - self._topped_up_at <= STALE_COUNT_SEC:
            return
        if queued_after is not None and len(self._upcoming) > queued_after:
            self._upcoming = self._upcoming[len(self._upcoming) - queued_after :]

    async def track_started(self, track_id: str, queued_after: int | None = None) -> None:
        tid = catalog._bare_id(track_id)
        self._played.add(tid)
        if tid in self._songs:
            self._played_songs.add(self._songs[tid])
        # Everything queued up to it has been played or jumped past.
        position = self._upcoming.index(tid) if tid in self._upcoming else -1
        if position >= 0:
            del self._upcoming[: position + 1]
        self._follow_front(queued_after)
        await self._send_feedback("trackStarted", trackId=track_id)
        # The front jumped ahead in the queue (the user picked a track
        # further down — not a skip, nothing to replace) and little is left
        # after it: more is appended now rather than when it ends. A track
        # reached in order is topped up after as ever, once it has played.
        if queued_after is None:
            low = position > 0 and len(self._upcoming) < UPCOMING_LOW_WATER
        else:
            # By the front's own count, whichever way the track was reached
            # — going by the served tracks alone, a queue that had come
            # apart from them ran out with no more sent, and so did one
            # whose tracks were picked one after another, none played to
            # its end. Unless more was sent a moment ago: the count is then
            # from before that came (a track ending and the next starting
            # are reported together).
            low = queued_after < UPCOMING_LOW_WATER and time.monotonic() - self._topped_up_at > STALE_COUNT_SEC
        if low:
            await self._top_up(track_id, replace=False)

    async def track_finished(
        self,
        track_id: str,
        played_ms: int,
        queued_after: int | None = None,
        *,
        played_at: str | None = None,
        deferred: bool = False,
    ) -> None:
        if deferred:
            # Kept while there was no network (docs/protocol.md §7.4): it
            # steers what the station serves later, and changes nothing
            # queued now.
            await self._send_feedback(
                "trackFinished", played_at=played_at, trackId=track_id, totalPlayedSeconds=played_ms / 1000
            )
            return
        self._follow_front(queued_after)
        await self._send_feedback(
            "trackFinished", trackId=track_id, totalPlayedSeconds=played_ms / 1000
        )
        # Played to the end: nothing to correct, keep what's queued. The
        # feedback above still steers the batches fetched later.
        left = len(self._upcoming) if queued_after is None else queued_after
        if left < UPCOMING_LOW_WATER:
            await self._top_up(track_id, replace=False)

    async def skip(
        self, track_id: str, played_ms: int, *, played_at: str | None = None, deferred: bool = False
    ) -> None:
        await self._send_feedback(
            "skip", played_at=played_at, trackId=track_id, totalPlayedSeconds=played_ms / 1000
        )
        if deferred:
            return  # see track_finished()
        # "Not this": let the recomputed sequence replace what's queued.
        await self._top_up(track_id, replace=True)