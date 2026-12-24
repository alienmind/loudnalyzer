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
  peak, and to +12 dB.
- The loss is found by running the compressor on the measured spectrum, second by second.
- Bands: the three crossovers go to the emptiest third octave near the usual places, after taking
  out the tilt of the album's average spectrum.
- Compressor: each band is compared with the median of the album at equal loudness. More than
  1 dB over: ratio 2, threshold set so the average reduction is half the excess. Otherwise ratio
  1.5 on the loudest 5 percent. Attack 30 ms, release 250 ms, never more than Max compression.

## Chain

Low and high cut, Linkwitz-Riley split with phase compensation, compressor, track gain (50 ms ramp
at the cut, no ramp when the play head jumps), true peak limiter with 5 ms look-ahead. Latency is
constant in both modes and in bypass: 5 ms plus 6 samples. The modes are called Listen (measure) and
Correct the sound (apply) on screen. They crossfade in 20 ms.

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
