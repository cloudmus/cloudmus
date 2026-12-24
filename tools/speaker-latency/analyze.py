#!/usr/bin/env python3
"""Measure relative speaker latency from a mono 16-bit PCM WAV and server log."""

import argparse
from bisect import bisect_right
from collections import defaultdict
import csv
from dataclasses import dataclass
import json
from pathlib import Path
import wave

import numpy as np

from server import target_ms


EVENTS = {"start", "stop", "pause", "resume", "reconnect"}
MIN_MATCHES = 5
MATCH_RADIUS = 0.105


def template(rate):
    duration = 0.060
    t = np.arange(round(rate * duration)) / rate
    phase = 2 * np.pi * (1200 * t + (7600 - 1200) * t**2 / (2 * duration))
    return np.sin(phase) * np.sin(np.pi * t / duration)**2


def strongest_nearby(peaks, radius):
    """Collapse nearby correlation lobes before comparing room arrivals."""
    group = []
    for peak in peaks:
        if group and peak[0] - group[-1][0] > radius:
            yield max(group, key=lambda item: item[1])
            group = []
        group.append(peak)
    if group:
        yield max(group, key=lambda item: item[1])


def first_arrivals(peaks, radius):
    group = []
    for peak in peaks:
        if group and peak[0] - group[0][0] > radius:
            yield next(item[0] for item in group if item[1] >= 0.18 * max(p[1] for p in group))
            group = []
        group.append(peak)
    if group:
        threshold = 0.18 * max(p[1] for p in group)
        yield next(item[0] for item in group if item[1] >= threshold)


def matched_peaks(recording, rate):
    chirp = template(rate)
    block = 2**18
    fft_size = 1 << (block + len(chirp) - 1).bit_length()
    response = np.fft.rfft(chirp, n=fft_size).conj()
    data = recording.readframes(block + len(chirp) + 1)
    offset = 0
    while len(data) // 2 > len(chirp) + 1:
        samples = np.frombuffer(data, dtype="<i2")
        count = min(block, len(samples) - len(chirp) - 1)
        score = np.fft.irfft(np.fft.rfft(samples, n=fft_size) * response,
                            n=fft_size)[:count + 2]
        middle = score[1:-1]
        floor = max(300, 10 * np.median(abs(score)))
        indices = np.flatnonzero((middle > floor) & (middle > score[:-2]) &
                                 (middle >= score[2:])) + 1
        for index in indices:
            left, top, right = score[index-1:index+2]
            fraction = 0.5 * (left - right) / (left - 2 * top + right)
            yield (offset + index + fraction) / rate, top
        offset += count
        data = data[count * 2:] + recording.readframes(count)


def read_arrivals(path):
    with wave.open(str(path), "rb") as recording:
        if recording.getnchannels() != 1 or recording.getsampwidth() != 2:
            raise ValueError("Convert the recording to a mono 16-bit PCM WAV first (see README).")
        rate = recording.getframerate()
        if rate < 16000:
            raise ValueError("Use a recording sample rate of at least 16 kHz.")
        duration = recording.getnframes() / rate
        lobes = strongest_nearby(matched_peaks(recording, rate), 0.0015)
        return np.array(list(first_arrivals(lobes, 0.140))), duration


@dataclass(frozen=True)
class Slot:
    number: int
    device: int
    time: float
    segment: int


def read_schedule(path):
    with path.open(encoding="utf-8") as log:
        entries = [json.loads(line) for line in log if line.strip()]
    if not entries or entries[0].get("event") != "schedule" or entries[0].get("version") != 1:
        raise ValueError("Expected a version 1 speaker latency log.")
    schedule = entries[0]
    marks = []
    for entry in entries[1:]:
        if entry["event"] in EVENTS:
            details = entry["details"]
            mark = details.get("until", details.get("at"))
            if mark is None:
                mark = entry["serverTime"]
            if entry["event"] in {"start", "resume"}:
                mark = details["from"]
            marks.append((mark, entry["device"], entry["event"]))
    marks.sort()
    active = {}
    intervals = []
    for time, device, event in marks:
        if event in {"start", "resume"}:
            if device in active:
                intervals.append((device, active[device], time))
            active[device] = time
        elif event in {"stop", "pause"} and device in active:
            intervals.append((device, active.pop(device), time))
    end = max(entry["serverTime"] for entry in entries)
    intervals.extend((device, since, end) for device, since in active.items())
    boundaries = [mark[0] for mark in marks]
    width = schedule["slotMs"]
    count = schedule["devices"]
    slots = []
    for device, since, until in intervals:
        first = max(0, int((since - schedule["epoch"]) // width))
        first += (device - 1 - first) % count
        last = int((until - schedule["epoch"]) // width)
        for number in range(first, last + 1, count):
            target = target_ms(schedule, number)
            if since <= target < until:
                slots.append(Slot(number, device, target / 1000, bisect_right(boundaries, target)))
    late = sum(entry["event"] == "late" for entry in entries)
    return sorted(slots, key=lambda slot: slot.number), marks, count, late


def find_anchor(expected, arrivals):
    """Vote for WAV minus server time. The per-slot dither breaks aliases."""
    differences = (arrivals[:, None] - expected).ravel()
    bucket = 0.010
    index = np.rint(differences / bucket).astype(np.int64)
    start = int(index.min())
    votes = np.bincount(index - start)
    smoothed = np.convolve(votes, np.ones(3, dtype=int), mode="full")
    peak = int(smoothed.argmax())
    strongest = smoothed[peak]
    smoothed[max(0, peak - 4):peak + 5] = 0
    if strongest < 7 or strongest < 1.27 * smoothed.max():
        return None
    center = (start + peak - 1) * bucket
    members = differences[abs(differences - center) <= 0.0155]
    offset = float(np.median(members))
    return float(np.median(arrivals)), offset


def align(slots, arrivals, duration, count):
    if len(arrivals) < 7:
        raise ValueError("Too few chirps to align the recording.")
    by_device = defaultdict(list)
    for slot in slots:
        by_device[slot.device].append(slot)

    anchors = {}
    for device, track in by_device.items():
        expected = np.array([slot.time for slot in track])
        locks = []
        window = max(65, count * 22)
        for start in np.arange(arrivals[0] - window / 2, arrivals[-1], window / 2):
            left, right = np.searchsorted(arrivals, [start, start + window])
            if right - left >= 7:
                anchor = find_anchor(expected, arrivals[left:right])
                if anchor is not None:
                    locks.append(anchor)
        anchors[device] = locks

    offsets = [offset for locks in anchors.values() for _, offset in locks]
    if not offsets:
        raise ValueError("The dither pattern could not be aligned. Record more uninterrupted rounds.")
    # All tracks share the same recorder origin. This check discards an
    # accidental lock to an unrelated part of the pseudorandom pattern.
    middle = np.median(offsets)
    anchors = {device: [(at, offset) for at, offset in locks if abs(offset - middle) <= 0.70]
               for device, locks in anchors.items()}
    unaligned = sorted(set(range(1, count + 1)) - {d for d, locks in anchors.items() if locks})
    candidates = []
    covered = []
    for device, locks in anchors.items():
        if not locks:
            continue
        centers, offsets = np.array(locks).T
        for slot in by_device[device]:
            nearest = np.argmin(abs(centers - (slot.time + middle)))
            prediction = slot.time + offsets[nearest]
            if not 0 <= prediction < duration:
                continue
            covered.append(slot)
            left, right = np.searchsorted(arrivals, [prediction - MATCH_RADIUS, prediction + MATCH_RADIUS])
            for index in range(left, right):
                candidates.append((abs(arrivals[index] - prediction), slot.number, index))
    matched = {}
    used = set()
    for _, slot, index in sorted(candidates):
        if slot not in matched and index not in used:
            matched[slot] = float(arrivals[index])
            used.add(index)
    return sorted(covered, key=lambda slot: slot.number), matched, unaligned


def recorder_rate(slots, matched):
    # Estimate the WAV clock from same-device intervals within uninterrupted
    # segments. A fixed Bluetooth delay cancels and isolated glitches have
    # little effect on the median. Common-mode speaker drift is inseparable
    # from recorder drift using one microphone.
    tracks = defaultdict(list)
    for slot in slots:
        if slot.number in matched:
            tracks[slot.segment, slot.device].append(slot)
    rates = []
    for track in tracks.values():
        times = [slot.time for slot in track]
        for first in track:
            index = bisect_right(times, first.time + 18)
            if index == len(track) or times[index] > first.time + 40:
                continue
            last = track[index]
            rates.append((matched[last.number] - matched[first.number]) / (last.time - first.time))
    if not rates:
        return 1.0, False
    return float(np.median(rates)), True


def pairs(slots, matched, count, rate):
    by_number = {slot.number: slot for slot in slots}
    grouped = defaultdict(list)
    for first in slots:
        if count == 2 and first.device == 2:
            continue
        last = by_number.get(first.number + 1)
        if last is None or first.segment != last.segment:
            continue
        arrival_a = matched.get(first.number)
        arrival_b = matched.get(last.number)
        delta = None if arrival_a is None or arrival_b is None else (
            (arrival_b - arrival_a) / rate - (last.time - first.time)) * 1000
        grouped[first.segment, first.device, last.device].append(
            (first.number, first.time, last.time, arrival_a, arrival_b, delta))
    return grouped


def summarize(rows, count):
    measured = [(slot, time, delta) for slot, time, _, _, _, delta in rows if delta is not None]
    if not measured:
        return None
    numbers, times, values = np.array(measured).T
    median = float(np.median(values))
    spread = float(np.percentile(values, 95) - np.percentile(values, 5))
    p95 = float(np.percentile(abs(values - median), 95))
    centered = times - times.mean()
    drift = float(60 * np.dot(centered, values - median) / np.dot(centered, centered)) if len(values) > 1 else 0
    neighbour = np.diff(numbers) == count
    jumps = abs(np.diff(values))
    biggest = float(jumps[neighbour].max(initial=0))
    persistent = max((min(jumps[i-1], abs(np.median(values[i-3:i]) -
                                             np.median(values[i:i+3])))
                      for i in range(3, len(values) - 2)
                      if np.all(neighbour[i-3:i+2])), default=0)
    return len(values), median, spread, p95, drift, biggest, persistent


def analyze(recording, log, output):
    slots, marks, count, late = read_schedule(log)
    if not slots:
        raise ValueError("The log contains no active speaker slots.")
    arrivals, duration = read_arrivals(recording)
    covered, matched, unaligned = align(slots, arrivals, duration, count)
    rate, fitted = recorder_rate(covered, matched)
    grouped = pairs(covered, matched, count, rate)
    with output.open("w", newline="", encoding="utf-8") as report:
        writer = csv.writer(report)
        writer.writerow(["segment", "device_a", "device_b", "slot_a", "server_a_s", "server_b_s",
                         "wav_a_s", "wav_b_s", "b_minus_a_ms"])
        for (segment, a, b), rows in sorted(grouped.items()):
            writer.writerows((segment, a, b, *row) for row in rows)

    rate_description = "estimated" if fitted else "nominal; no long uninterrupted interval"
    print(f"WAV rate {rate:.8f} × server rate ({(rate - 1) * 1e6:+.1f} ppm, {rate_description})")
    print(f"{len(arrivals)} detected arrivals, {len(matched)} assigned, {late} browser late slots.")
    for device in range(1, count + 1):
        track = [slot for slot in covered if slot.device == device]
        hits = sum(slot.number in matched for slot in track)
        if device in unaligned:
            print(f"Device {device}: insufficient pattern matches to align.")
        else:
            print(f"Device {device}: {len(track) - hits}/{len(track)} expected chirps missed in WAV coverage.")
    print()
    print("Segment  Boundary (server s)           Pair  Hits/Miss   Median   Spread     P95    ms/min    Jump")
    print("                                                            ms       ms       ms                ms")
    stats = {}
    baselines = {}
    variability = persistent = 0
    for (segment, a, b), rows in sorted(grouped.items()):
        result = summarize(rows, count)
        if segment:
            stamp, device, event = marks[segment - 1]
            label = f"{stamp/1000:7.2f} {event} #{device}"
        else:
            label = "recording start"
        prefix = f"{segment:7}  {label:<28}  {a}→{b}"
        if result is None:
            print(f"{prefix}   0/{len(rows)}")
            continue
        hits, median, spread, p95, drift, jump, step = result
        stats[segment, a, b] = result
        print(f"{prefix}  {hits:4}/{len(rows)-hits:<4} {median:8.2f} {spread:8.2f} "
              f"{p95:8.2f} {drift:9.2f} {jump:7.2f}")
        if hits >= MIN_MATCHES:
            baseline = baselines.setdefault((a, b), median)
            residuals = [abs(row[-1] - baseline) for row in rows if row[-1] is not None]
            variability = max(variability, float(np.percentile(residuals, 95)))
            persistent = max(persistent, step)

    enough_pairs = len(baselines) >= (1 if count == 2 else count)
    if unaligned or not enough_pairs:
        print("Verdict: insufficient neighbouring measurements.")
    elif variability > 10 or persistent > 3:
        print("Verdict: reconsider fixed calibration (over 10 ms or abrupt sustained jumps).")
    elif variability > 2:
        print("Verdict: rear speakers only with fixed calibration (over 2 ms, up to 10 ms).")
    else:
        print("Verdict: separate left/right is a candidate with fixed calibration (within 2 ms).")
    if enough_pairs:
        print(f"Worst segment p95 against initial calibration: {variability:.2f} ms.")

    for index, (_, device, event) in enumerate(marks):
        if event != "reconnect":
            continue
        shifts = []
        missing = False
        for a, b in baselines:
            if device not in (a, b):
                continue
            before = stats.get((index, a, b))
            after = stats.get((index + 1, a, b))
            if before and after and min(before[0], after[0]) >= MIN_MATCHES:
                shift = after[1] - before[1]
                shifts.append(shift)
                print(f"Reconnect #{device}, {a}→{b}: median changed {shift:+.2f} ms.")
            else:
                missing = True
        if any(abs(shift) > 2 for shift in shifts):
            print(f"Reconnect #{device}: latency changed; recalibrate.")
        elif shifts and not missing:
            print(f"Reconnect #{device}: returned within 2 ms; remembered calibration held.")
        else:
            print(f"Reconnect #{device}: insufficient chirps before or after marker.")
    print(f"CSV: {output}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("recording", type=Path)
    parser.add_argument("log", type=Path)
    parser.add_argument("--csv", type=Path, required=True)
    args = parser.parse_args()
    try:
        analyze(args.recording, args.log, args.csv)
    except (ValueError, OSError, wave.Error) as error:
        parser.exit(1, f"{error}\n")


if __name__ == "__main__":
    main()
