"""What YouTube Music tells of an artist or an album: a text, mostly
Wikipedia's, whose `descriptionRuns` carry the links in it.

An album's ends with where it's from: "From Wikipedia (<address>) under
Creative Commons Attribution CC-BY-SA 3.0 (<address>)". The addresses are cut
short in the text ("https://en.wikipedia.org/wiki/The_Dar...") and whole only
in the runs, so they leave the text for the links."""
from __future__ import annotations

import re
from dataclasses import dataclass, field
from urllib.parse import urlparse

from rpc_common.generated.models import ArtistLink

from .i18n import tr


def _is_wikipedia(url: str) -> bool:
    host = urlparse(url).hostname or ""
    return host == "wikipedia.org" or host.endswith(".wikipedia.org")


def _is_license(url: str) -> bool:
    # What Wikipedia's text is under, linked from every text taken from it.
    host = urlparse(url).hostname or ""
    return host == "creativecommons.org" or host.endswith(".creativecommons.org")


def _balanced(url: str) -> str:
    # In some languages YouTube takes the bracket closing "(<address>)" into
    # the address: ".../Mutter_(album))".
    while url.endswith(")") and url.count(")") > url.count("("):
        url = url[:-1]
    return url


def run_links(runs: list[dict] | None, wikipedia_title: str = "Wikipedia") -> list[ArtistLink]:
    """The text's hyperlinks, each with the anchor text it was linked on."""
    links: list[ArtistLink] = []
    seen: set[str] = set()
    for run in runs or []:
        url = _balanced(run.get("url") or "")
        if not url or urlparse(url).scheme not in ("http", "https") or url in seen or _is_license(url):
            continue
        seen.add(url)
        if _is_wikipedia(url):
            links.append(ArtistLink(title=wikipedia_title, url=url, kind="wikipedia"))
        else:
            # A bare url is no title to read.
            text = run.get("text") or ""
            title = text if text and "://" not in text else urlparse(url).hostname or url
            links.append(ArtistLink(title=title, url=url, kind="other"))
    return links


def _readable(runs: list[dict]) -> str:
    # The runs' text without the addresses in brackets; one that isn't in
    # brackets is part of a sentence, and is written whole.
    text = ""
    after_address = False
    for run in runs:
        part = run.get("text") or ""
        if after_address:
            part = part.removeprefix(")")
            after_address = False
        if run.get("url") and re.match(r"https?://", part):
            if text.rstrip().endswith("("):
                text = text.rstrip()[:-1].rstrip()
                after_address = True
                continue
            part = _balanced(run["url"])
        text += part
    return text.strip()


@dataclass
class About:
    description: str | None = None
    links: list[ArtistLink] = field(default_factory=list)


def album_about(album: dict) -> About:
    """A get_album() answer's description and links. The items of a list of
    albums have neither."""
    runs = album.get("descriptionRuns") or []
    text = _readable(runs) or album.get("description")
    return About(text or None, run_links(runs, tr("Wikipedia")))
