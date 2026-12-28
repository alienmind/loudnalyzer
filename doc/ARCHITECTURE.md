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
31 third octaves, each also as left times right, for the correlation per band. Frames are aligned to the host timeline and stored by position, so any order of
playing works and playing again replaces. Every loudness figure is made from frames: 4 give the
400 ms block of BS.1770, 30 give the 3 s block of EBU Tech 3342. A frame that was not heard whole
is dropped. Only finished frames cross threads, so a fast export does not flood the queue (4096
frames, about 7 minutes). `LoudnalyzerTests --speed` pushes an hour through: 165 times real time in Listen
and 67 in Correct, no frame lost (Core Ultra 7 258V, built without LTO).

## Tracks

A gap is `Shortest gap` seconds under `Silence below`. The cut goes in the middle of its longest
quietest stretch, clear of fades and tails. Regions under 3 s join their neighbour. Joins and
trims are stored as times, so they survive measuring again.

The host tells where each block starts, but not every one does it well: some give the same position to several blocks, or are off
by some samples. `SongClock` counts the samples while playing goes on and follows the host only when it is off by more than 50 ms.

## Files instead of a DAW

`Source/Standalone.cpp` is the app: a window, a sound card to listen with, and the processor in file mode (`useFiles`). It has no input,
so the audio thread never measures there. `readFileAlbum` reads the headers and lays the songs out on a timeline of its own: each starts on
a whole second, at least 2 s after the one before, so the compressors settle in between as they do in a gap. The file thread then
puts the sound into an `Analyser` of its own and into the recording of the `Player` (`store`, which waits when the queue is full).
From there on everything is the same as after recording in a DAW: exact levels, playing, export.

Songs from files are cut by `tracksAt`, not `findTracks`: `TrackStats::exact` says so, and the export then writes exactly that length. One file
without markers or a cue sheet goes through `findTracks`.

## Plan

`makePlan` is a pure function of tracks, settings and what the user chose per song (`SongChoices`: trims, songs that get only the gain,
and the levels measured from the recording).

- Gain = target - loudness + what filters and compressor take + trim, limited to ceiling - true
  peak, and to Raise at most (+12 dB).
- Peak control, optional, only for tracks that stay short of the target: the gain goes over that limit by what is
  missing, 3 dB at most and never over Raise at most, and the limiter takes those peaks off. The loudness this costs is
  worked out from the power of the 100 ms frames sorted by peak, each frame turned down as far as its peak is over. The
  cap is on the plan: filters can move a peak a little, and then the ceiling wins. A long limiter release costs more
  than expected. Upward compression comes after it and gives what is still missing; where the limiter works, it adds nothing.
- The loss is found by running the compressor on the measured spectrum, second by second. That is an estimate, and it knows nothing about
  what filters do to a peak. With a recording it is replaced, see Levels from the recording.
- Bands: the three crossovers go to the emptiest third octave near the usual places, after taking
  out the tilt of the album's average spectrum.
- Compressor: each band is compared with the median of the album at equal loudness. More than
  1 dB over: ratio 2, threshold set so the average reduction is half the excess. Otherwise ratio
  1.5 on the loudest 5 percent. Attack 30 ms, release 250 ms, never more than Max compression.
- Glue, optional: ratio 2 over the whole sound, threshold at the median level of the song's seconds, the
  level taken above 100 Hz with one time constant of 300 ms. It gets what the deepest band leaves of
  Max compression, so the two together keep the promise. Its loss is part of the loss above.

- Upward compression, optional, only for tracks that stay short of the target: adds (ceiling - peak) * (1 - 1 / ratio),
  3 dB at most, to each sample by its true peak after the gain. So it can never reach the ceiling. It shares the
  limiter's 5 ms look-ahead. What it wins is worked out from the power of the 100 ms frames sorted by peak, and it is
  set to win no more than what is missing. A release far under 100 ms wins more than planned: 1.2 dB with 10 : 1 and 20 ms.

- Tone match, optional, from 3 songs on: a low shelf, two bells and a high shelf at the crossovers, fixed for the song. Only for a band
  that is 2 to 8 dB off the median: it goes to that edge of 2 dB, 2 dB at most. Bands more than 45 dB under the song are left
  alone. The compressor plan works on what is left, so nothing is corrected twice.
- Mono repair, optional, for bands where the advice finds that left and right cancel. The side of that band goes into the middle, turned by
  90 degrees against it, so it adds in power and cannot cancel. How much: what gives a mono speaker 3 dB under stereo, as two unrelated sides
  do, and half the power of the side at most. Under 1 dB of gain it does nothing. The band is turned down by what this adds. It is one
  setting for the whole song. Narrowing or "bass to mono" would not help: a mono speaker plays only the middle, and that would not change.

The numbers above are defaults. `Source/Advanced.h` is the one table behind their parameters, the
Advanced panel and `readSettings`; the values themselves are in `Settings`. Fast attack and release make
the expected loudness less exact, because the plan works with seconds.

## Levels from the recording

All thresholds are set before the gain of the song. So one run over the recording, up to the point where the gain comes, is right for
every target and ceiling: `measureShaped` returns loudness, true peak, the power by peak and the peak of each second (`Shaped`). `makePlan` uses
them instead of its estimate when their key matches, a list of everything that shapes the sound of that song. `ShapeMeter`, a thread
of its own, measures what is missing one song after the other, only while the host is stopped and half a second after the last
change. So a gain never changes during an export. The results are saved with the project; the recording is not.

## Chain

Low and high cut, tone match, Linkwitz-Riley split with phase compensation, compressor, mono repair, glue, track gain (50 ms ramp
at the cut, no ramp when the play head jumps), upward compression, true peak limiter with 5 ms look-ahead. The limiter
is a safety net, except for what Peak control plans. Latency is
constant in both modes and in bypass: 5 ms plus 6 samples. The modes are called Listen (measure) and
Correct the sound (apply) on screen. They crossfade in 20 ms.
A song that gets only its gain takes the sound from before all filters. For Mono repair the whole sound runs through a pair of all-pass chains that are
90 degrees apart, so its phase changes, not its level.

## Player

`Core/Player` works while Record is on, as it is in a new plugin. In Listen the audio thread queues the input (8192 blocks of 256
samples). The player's own thread writes it to a temporary file, one chunk per second of the timeline, 24 bit
with 12 dB of headroom, silent seconds left out. When the disk falls behind, blocks are
dropped: the thread is told which frames, and such a second does not count as recorded until they were played again. For playback the same thread reads the file, resamples when
the rate changed, and runs it through two Chains, one passing and one correcting, from 1.5 s before the start
so the compressors have settled. Both streams go to the audio thread side by side, so A/B is a crossfade.
`process` calls `render` only in Correct, with the host stopped, not bypassed and not offline; otherwise `cut`.
A third Chain gives the difference: the same way through the filters, with nothing to do, so that the two cancel where nothing works. The low and
high cut are in both, or their turned phase would be heard as a difference.
Closing deletes the file; what a crash leaves is deleted after two days.

While it plays, a second `Analyser` measures what it plays, only for the live meters: its frames never reach the album.
The player's blocks carry what the correcting Chain did (bands, glue, lift, limiter), so the meters show it when it is heard.

## Export as split tracks

`exportRecorded` reads the recording through `Player::readSecond` and runs each song through a new Chain from
1.5 s before its start, so the file is what an export would give. Only songs recorded from start to end. When
the recording changes meanwhile (`getChanges`) it stops and removes its folder.

`Core/SongFiles` names the files, and after each WAV writes the other formats from it: FLAC and AIFF with JUCE, MP3 with
LAME, which CMake fetches and builds into the plugin (`third_party/lame/config.h` is our build setting for it). Tags and
artwork: ID3 2.3 in MP3, and as a chunk at the end of WAV and AIFF; Vorbis comments and a picture block in FLAC, put in
after JUCE has written it. The panel shows loudness and true peak of every file.
`readSongTags` reads all of these back for the app, because JUCE does not. The artwork path is then the song that has the cover.
Texts and artwork path are in the project state, pattern and formats in `options.json`.

A file dropped on the window takes another way:

`Core/Splitter` measures the file with the same `Analyser`, then finds where it starts on the timeline
by correlating its loudness with that of the album (first per second, then per 100 ms). A score over 0.8
means the table's cuts are used, so joined songs stay whole and numbers match. Otherwise the file is cut
at its own silences. Each song keeps its fade down to -80 LUFS, at most 3 s, and 0.1 s of silence. It runs
on the panel's own thread; closing the plugin window stops it and removes the unfinished folder.

## Advice and AI

Advice that compares with the album waits until the album has been heard: `makePlan` gets the place
being measured, skips the track there, and compares nothing until playing stops. "Listening" means
that measurements came in during the last second, because some hosts just stop calling after an export.

`Core/Advice.cpp` holds the rules:

- **Peaks**: every second over what the target allows. Seconds closer than 3 s are one passage, named from first to last,
  because all its peaks hold the track back. More than 6 places or 12 seconds: control the hits, or accept less.
- **Tone**: 2 dB off the album's median gives a cut or a raise of 4 dB at most. From 8 dB on it is taken for style: one
  question for the whole album (`AlbumPlan::advice`), not one at each song. A band more than 45 dB under the loudness of its song gets no EQ advice: nobody hears that.
- **Resonance**: one third octave 10 dB over its neighbours. Next to a cut of Tone it is a part of that advice. At 50 and 60 Hz it says that it can be hum. A third octave cannot tell
  hum from a bass note.
- **Mono**: correlation under -0.3 all through is a phase fault. Only for some seconds, it is a place to listen to in mono.
- **Noise**: the quiet parts get 8 dB louder or more, upward compression included.
- **Finished** (`AlbumPlan::finished`): every track within 0.5 dB of the target, or under it with its peak within 0.2 dB of the ceiling, and at
  least half of them at the target. Then nothing is said about what a second correction would do. It only changes words, never a gain.

**A single** (`AlbumPlan::single`): one track, and not listening any more. While it plays, the first track of an album looks the same. It only changes
words and what goes to an AI, never a gain. Two tracks are still an album.

- **Bass**: a third octave from 30 to 300 Hz against the one on each side. 3 dB over both is a bump, 5 dB under both is a hole, two places at most. A bump
  next to a hole is one fact, and what Resonance names is not told again. A script with the same rule found such places in 4 of 13 real songs, 3.6 to 12.2 dB.
- **Level**: a true peak over 0 dBTP is a fault. When the peak is fine and only the target turns the song down, that is optional.
- **Not measured** (`missingPart`): `wholeHeard` is false for holes of 1 s in all, or when none of the 3 frames before the first or after the last sound
  was measured. A DAW that stops with the last sound gives the last case. It looks the same as a stop in the middle of the song, so the advice names both.
  `measureNext` needs `wholeHeard` too: the start and end of an open song can still move, and with them the key of its levels. With a Shortest gap
  of 1 s, one hole of a second or more cuts the song in two, and then it is no single.

`Advice::kind` sorts the list: to fix, to check by ear, what the plugin does. Notes of an AI have none.

`Ai/Engineer` sends the same facts, with these findings in them, so an AI that agrees is no second opinion. `processingLoss` is there because
`gain` also makes up for what filters, compressors and limiter take: loudness + gain - loss + upward compression is the expected loudness. A single goes without the comparison
with the album, and with its loudness in at most 30 steps. OpenAI itself gets them through
its Responses API, with `store: false` because it keeps requests otherwise. All others get an OpenAI compatible
`/chat/completions`. Both with `prompts/mastering_engineer.md` as the system prompt. It lists the
models with the key, asks for JSON, and drops what is malformed. The user sees only the
HTTP status of an error. By hand it goes through `getOwnRequest` and `useOwnAnswer`: the same prompt and facts with
`prompts/own_analysis.md` in front, and the answer through the same check. No redirects are followed. https only, except this computer.

The account is in `AlienMind/Loudnalyzer/ai.json` under `%APPDATA%` on Windows, with the key encrypted
by DPAPI, and under `~/Library/Application Support` on macOS, mode 600 and not encrypted.

## Times in the advice

`findTimes` finds the times in a text and turns them into places on the timeline. They count from the start of the song, unless the text says
"DAW timeline" or the song is too short for them. It works on finished text, so the notes of an AI can be clicked too.

## PDF report

`PdfReport.cpp` has a small writer for text, lines and rectangles, because JUCE has none. It uses the Helvetica that every reader brings, with its
widths for the line breaks. The marks in the spectrum are `Advice::hz`. Titles are in the report and in Copy all, never in what goes to an AI.

## Takes

A take (`Core/Takes.h`) is the measurement of one moment: per track the numbers that `compareTakes` needs, the settings and a name. No sound, and never
sent to an AI. At most 20, as JSON in the project, in the app in `options.json`. `clearAlbum` leaves them alone, because a new mix is measured after a reset.

`compareTakes` compares two or three, each with the one on its left. It gives a verdict only where one direction is better for any music, and only for a
difference above a threshold. The rest is shown without one. Tone is each band against the loudness of the take, in four fixed bands: the bands of the
plan move with the album, and two takes would not have the same ones. When settings or length differ, a note says so.

## Releases

`release.yml` builds and tests each version, and a tag `v*` publishes it. The Windows 7 version is the same code with JUCE 7.
`tools/loudnalyzer-diagnose.cmd`, a file of the release, tells why a DAW does not find the plugin.

## State

What the user last chose by hand is also in `options.json`, next to `ai.json`, for the next new plugin: only the
parameters touched, and Record, never the mode. A project that loads overrules all of it. All switches are on by default; `setStateInformation`
switches off those that a project does not know, because it was made without them.

Parameters, joins, trims, songs left alone, measured levels, the AI's answer, and the frames zipped (spectrum once a second, all in
1/100 dB). 9 KB for the 70 s test album.
