# Architecture

```
host audio thread                      analysis thread (10 times a second)
input --+--> Analyser --- Frames ----> AlbumMap -> findTracks -> makePlan -> addAdvice
        |                 (queue)                                   |
        +--> Chain -> output <------- Plan (triple buffer) ---------+--> AlbumView -> editor
                 |                                                         |
                 +--> Analyser (Apply mode: measures the result)       ai::Client (own thread, on request)
```

## Measuring

`Analyser` turns audio into a `Frame` every 100 ms: K-weighted power, true peak, stereo sums and
31 third octaves. Frames are aligned to the host timeline and stored by position, so any order of
playing works and playing again replaces. Every loudness figure is made from frames: 4 give the
400 ms block of BS.1770, 30 give the 3 s block of EBU Tech 3342. A frame that was not heard whole
is dropped. Only finished frames cross threads, so a fast export does not flood the queue (4096
frames, about 7 minutes).

## Tracks

A gap is `Shortest gap` seconds under `Silence below`. The cut goes in the middle of its longest
quietest stretch, clear of fades and tails. Regions under 3 s join their neighbour. Joins and
trims are stored as times, so they survive measuring again.

## Plan

`makePlan` is a pure function of tracks, settings and trims.

- Gain = target - loudness + what filters and compressor take + trim, limited to ceiling - true
  peak, and to Raise at most (+12 dB).
- The loss is found by running the compressor on the measured spectrum, second by second.
- Bands: the three crossovers go to the emptiest third octave near the usual places, after taking
  out the tilt of the album's average spectrum.
- Compressor: each band is compared with the median of the album at equal loudness. More than
  1 dB over: ratio 2, threshold set so the average reduction is half the excess. Otherwise ratio
  1.5 on the loudest 5 percent. Attack 30 ms, release 250 ms, never more than Max compression.
- Glue, optional: ratio 2 over the whole sound, threshold at the median level of the song's seconds, the
  level taken above 100 Hz with one time constant of 300 ms. It gets what the deepest band leaves of
  Max compression, so the two together keep the promise. Its loss is part of the loss above.

The numbers above are defaults. `Source/Advanced.h` is the one table behind their parameters, the
Advanced panel and `readSettings`; the values themselves are in `Settings`. Fast attack and release make
the expected loudness less exact, because the plan works with seconds.

## Chain

Low and high cut, Linkwitz-Riley split with phase compensation, compressor, glue, track gain (50 ms ramp
at the cut, no ramp when the play head jumps), true peak limiter with 5 ms look-ahead. Latency is
constant in both modes and in bypass: 5 ms plus 6 samples. The modes are called Listen (measure) and
Correct the sound (apply) on screen. They crossfade in 20 ms.

## Split into songs

`Core/Splitter` measures the file with the same `Analyser`, then finds where it starts on the timeline
by correlating its loudness with that of the album (first per second, then per 100 ms). A score over 0.8
means the table's cuts are used, so joined songs stay whole and numbers match. Otherwise the file is cut
at its own silences. Each song keeps its fade down to -80 LUFS, at most 3 s, and 0.1 s of silence. It runs
on the panel's own thread; closing the plugin window stops it and removes the unfinished folder.

## Advice and AI

Advice that compares with the album waits until the album has been heard: `makePlan` gets the place
being measured, skips the track there, and compares nothing until playing stops. "Listening" means
that measurements came in during the last second, because some hosts just stop calling after an export.

`Core/Advice.cpp` holds the rules. `Ai/Engineer` sends the same facts to an OpenAI compatible
`/chat/completions`, with `prompts/mastering_engineer.md` as the system prompt. It lists the
models with the key, asks for JSON, and drops what is malformed. The user sees only the
HTTP status of an error. No redirects are followed. https only, except this computer.

The account is in `AlienMind/Loudnalyzer/ai.json` under `%APPDATA%` on Windows, with the key encrypted
by DPAPI, and under `~/Library/Application Support` on macOS, mode 600 and not encrypted.

## State

Parameters, joins, trims, the AI's answer, and the frames zipped (spectrum once a second, all in
1/100 dB). 9 KB for the 70 s test album.
