import csv
import json
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import unittest
import wave

import numpy as np

from server import target_ms


HERE = Path(__file__).resolve().parent


class RecordingTest(unittest.TestCase):
    def test_detects_direct_arrivals_and_reconnection_with_recorder_drift(self):
        rng = np.random.default_rng(251)
        schedule = {"event": "schedule", "version": 1, "serverTime": 0,
                    "devices": 2, "epoch": 0, "slotMs": 1000, "ditherMs": 40,
                    "ditherLevels": 8, "seed": "1c477359a53e9532"}
        marks = [(14, 1, "start"), (15, 2, "start"), (121, 2, "pause"),
                 (132, 2, "resume"), (205, 2, "reconnect"), (320, 1, "stop"),
                 (321, 2, "stop")]
        entries = [schedule]
        for second, device, event in marks:
            stamp = second * 1000
            details = {"at": stamp}
            if event in {"start", "resume"}:
                details["from"] = stamp + 450
            entries.append({"event": event, "serverTime": stamp, "device": device,
                            "details": details})

        wav_rate = 24000
        scale = 1.00005
        # The recorder starts part-way into the run and its clock runs fast.
        origin = 39.713
        length = 301
        recording = rng.normal(0, 0.013, wav_rate * length).astype(np.float32)
        dropped = {113, 177, 250, 281}

        def inject(at, amplitude):
            fractional_index = ((at - origin) * scale) * wav_rate
            first = int(np.ceil(fractional_index))
            last = int(np.ceil(fractional_index + 0.060 * scale * wav_rate))
            if first < 0 or last >= len(recording):
                return
            t = (np.arange(first, last) - fractional_index) / (wav_rate * scale)
            phase = 2 * np.pi * (1200 * t + 6400 * t**2 / 0.120)
            recording[first:last] += amplitude * np.sin(phase) * np.sin(np.pi * t / 0.060)**2

        for slot in range(14, 321):
            at = target_ms(schedule, slot) / 1000
            device = slot % 2 + 1
            if slot in dropped or (device == 2 and (at < 15.450 or 121 <= at < 132.450)):
                continue
            latency = 0.14737 if device == 1 else 0.29311
            if device == 2 and at >= 205:
                latency += 0.01453
            at += latency + rng.normal(0, 0.000008)
            inject(at, 0.22)
            inject(at + 0.0354, 0.54)
            inject(at + 0.0917, 0.15)

        with tempfile.TemporaryDirectory() as directory:
            directory = Path(directory)
            wav = directory / "synthetic.wav"
            log = directory / "run.jsonl"
            output = directory / "result.csv"
            with wave.open(str(wav), "wb") as writer:
                writer.setparams((1, 2, wav_rate, 0, "NONE", "not compressed"))
                writer.writeframes(np.rint(recording * 32767).astype("<i2").tobytes())
            log.write_text("".join(json.dumps(entry) + "\n" for entry in entries), encoding="utf-8")
            completed = subprocess.run([sys.executable, str(HERE / "analyze.py"), str(wav), str(log),
                                        "--csv", str(output)], check=True, text=True, capture_output=True)
            with output.open(newline="", encoding="utf-8") as result:
                rows = list(csv.DictReader(result))

        differences = [(float(row["server_a_s"]), float(row["b_minus_a_ms"]))
                       for row in rows if row["b_minus_a_ms"]]
        self.assertGreater(len(differences), 125)
        self.assertEqual(sum(not row["b_minus_a_ms"] for row in rows), len(dropped))
        before = np.array([delta for at, delta in differences if at < 205])
        after = np.array([delta for at, delta in differences if at > 205])
        self.assertLess(float(max(abs(before - 145.74))), 0.1)
        self.assertLess(float(max(abs(after - 160.27))), 0.1)
        self.assertIn("+50.0 ppm", completed.stdout)
        changed = re.search(r"median changed ([+-][\d.]+) ms", completed.stdout)
        self.assertAlmostEqual(float(changed[1]), 14.53, delta=0.1)
        self.assertIn("latency changed; recalibrate", completed.stdout)
        self.assertIn("over 10 ms", completed.stdout)


if __name__ == "__main__":
    unittest.main()
