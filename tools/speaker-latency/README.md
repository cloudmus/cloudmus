# Speaker latency

Measures how steady the latency of Bluetooth speakers is: stage 0 of
[`docs/plans/surround-sound.md`](../../docs/plans/surround-sound.md). Phones chirp
in turn, each through its own speaker, at moments set on a common clock; one
microphone records them all, and a script reads the differences from the recording.

You need two phones, a Bluetooth speaker for each, a computer on the same Wi-Fi
with Python 3 and numpy, and something to record with (a third phone or the
computer). It takes about 35 minutes.

## Measuring

1. On the computer, from the root of the repository:

   ```bash
   python3 tools/speaker-latency/server.py --log run.jsonl
   ```

   With more phones: `--devices 3`. Each run needs a new log file.
2. Connect each phone to its speaker. Turn off the phones' screen timeout.
3. Put the speakers a metre or two apart and the microphone about halfway
   between them. From here on nothing is moved: 34 cm is a millisecond.
4. On each phone open `http://<the computer's address>:8000` and wait for "Ready".
5. **Start recording**, then tap **Start** on both phones. Both speakers should
   chirp in turn at a moderate volume, neither drowning the other. Starting
   and resuming give the audio clock about 1.5 seconds to settle.
6. After about 10 minutes, tap **Pause** on one phone, wait half a minute, tap
   **Resume**.
7. After about 10 more, turn one speaker off and on. Once it chirps again, tap
   **Speaker reconnected** on its phone.
8. After the last 10, tap **Stop** on both, stop recording, and stop the server
   with Ctrl+C.

A quiet recorder app is best with its noise suppression and automatic gain off.
Recording on a Linux computer: `arecord -f S16_LE -r 48000 -c 1 recording.wav`.

## The result

Convert the recording if it isn't a mono 16-bit WAV, and analyze it:

```bash
ffmpeg -i recording.m4a -ac 1 -ar 48000 -c:a pcm_s16le recording.wav
python3 tools/speaker-latency/analyze.py recording.wav run.jsonl --csv result.csv
```

The table has a row for each stretch between two events. `Median` is how much
later the second speaker is heard than the first. It may be large: calibration
takes it away. What matters is that it **stays the same**: `Spread`, `ms/min` and
`Jump` within a row, and `Median` from one row to the next. The verdict compares
all that with the plan's thresholds, and a line for each reconnection says whether
the old latency came back.

## How it tells the speakers apart

Each phone has its own one-second slots. The chirps are all alike, but every slot
starts up to 280 ms late by a pattern drawn from the run's seed. The pattern says
which slot, and so which phone, a chirp belongs to, wherever in the run the
recording began.

The recorder's clock isn't known, so only differences between phones count. The
first arrival is taken, not the loudest: the later ones are echoes.

## Tests

```bash
node --test tools/speaker-latency/clock.test.mjs
(cd tools/speaker-latency && python3 -m unittest)
```
