# TODO

## First

- Try v0.1.0 in Live: the window follows the track during an export with Record on; Upward compression, A against B on
  a track that falls short; Export as split tracks. The stereo hints were seen there on a real album. Then an export in Correct the sound, saving and
  reopening the set, and that the space bar still starts Live.
- Peak control in Live, on the real album: A against B with Match volume on songs 1, 2, 3, 5 and 6. Do hits lose punch? Does
  Result match Expected? Then with Upward compression on too. Only tested without a DAW so far.
- The player in other DAWs: some stop calling plugins that get no sound. The window says so. Seen working in
  Live on Windows: click to play while stopped, A/B, and silence as soon as Live plays.
- Ask AI engineer in Live with a whole album: time it now that it asks for short thinking, and judge the answers. Seen
  so far: the key is accepted. Two tracks, outside the plugin: gemini-4-neon 14.5 s (29.5 s before), gemini-4-helium 4 s.
- Run the AU and VST3 on a Mac. macOS is off in CI for now, except when started by hand: GitHub often has no runner
  free. So v0.1.0 has no macOS files: the site and README must say so.
- A Windows 7 user reports that FL Studio finds neither version. Waiting for the report of
  `tools/loudnalyzer-diagnose.cmd`, itself not yet run on a real Windows 7.
- v0.1.1-beta1 is for Windows 7 only and a VST2, for that user. The DLL passes a load test on Windows 11, which shares its
  header with the plugin. Still to see: a real DAW, and FL Studio on Windows 7. If the VST3 did not load because Windows 7 lacks
  something, the VST2 will not load either: the report tells.
- Before the next release for all: the jobs that `release.yml` leaves out for v0.1.1-beta, and VST2, VST3 or both for Windows 7.
- Run the Windows 7 version on a real Windows 7: load, sound, window, and Ask AI engineer, because https needs
  TLS 1.2 there.
- Try VST3 in Reaper, Cubase, Bitwig. AAX in Pro Tools Developer.

## Plan: more mastering, without going back to the mix

Nothing here is decided or started. The measure for each: does it make an album of good mixes neater without anyone
hearing it work? Each one off by default, with a cap, one fixed setting per song, and heard in A/B.

From the maintainer's own album (12 songs, target -14 LUFS, everything optional off): 10 songs stay short because of peaks, by
0.4 to 8.4 dB, often in 5 places or fewer. By the numbers Peak control brings songs 1, 2, 3, 5 and 6 to the target.
Bands differ by up to 34 dB between songs: that is style, not a fault.

| | Possible | Desirable | Works on |
|---|---|---|---|
| Mono repair | yes, some work | yes, where something really cancels | each song |
| EQ, tone match | yes | yes, if small | each song |
| EQ, album tone | yes, easy | maybe | the whole album |
| Reference | yes | as a picture yes, as a correction carefully | the whole album |
| Better limiter | yes, much work | for quality, not for more loudness | each song |
| Saturation | yes | no, not here | the whole album |

### One EQ per song, or one for the album?

Two different jobs, so not one answer:

- **Per song: repair.** One song is dull or boomy next to the others. An EQ over the album cannot fix that: it moves all
  songs alike and leaves the difference. This is the job that fits Loudnalyzer, because it knows the whole album.
- **Whole album: taste.** All songs a little brighter or warmer. It cannot make the songs fit together.
- Start with the one per song. A by-hand EQ for each song is not planned: every DAW has one, and it belongs on that song.

### Steps, in this order

1. **Measure the corrected sound from the recording.** Run the chain over the recording and measure the result, then correct the
   gain. EQ and mono repair change the peaks in a way the 100 ms measurements cannot tell. Needed for steps 3 and 4, and it
   solves "Better numbers" below. Without a recording: a second pass, as today with the Result columns.
2. **Switch off per song.** A right-click on a track: leave its sound alone, only the gain. The interlude that is meant to
   be thin must stay thin. Needed before anything automatic changes the tone.
3. **Mono repair**, for bands that cancel (songs 5 and 9). Not by narrowing or bass to mono: a mono speaker plays only the mid, so
   less side changes nothing there, and in stereo the cancelled sound is lost too. It has to get back into the mid.
   - **Side into mid**: in that band only, add the side to the mid, turned by 90 degrees so that it cannot cancel again. What is in
     the centre stays as it is, because it has no side. On made-up noise at 70 %: a sound with one side flipped went from
     gone in mono to 3 dB under its old stereo level. The price: a narrower image and up to 1.7 dB more level in that band
     (3 dB when the sides are 120 degrees apart). The direction of the turn matters then: take the one that measures better.
   - **Turn one channel**: when the whole band has one steady phase difference (flipped cable, delayed copy), turning it back
     repairs all of it, with no change of level. It does nothing for unrelated sides or when a strong centre hides the fault.
   - Choose by measuring: work out the mono level for both, and do nothing under 1 dB of gain. A correlation near 0 is
     normal width, not a fault. Turning needs the phase per band; the analyser only stores left times right.
   - The turn needs all-pass filters over the whole sound. Listen for softer hits, and compare in mono and in stereo.
   - Show the mono loss per band in dB instead of only the correlation. A button to hear A and B in mono.
4. **Tone match.** Three or four wide, fixed, minimum phase filters per song, 2 dB at most, before the compressors.
   - Aim for the edge of what is normal in this album, not for the median. Inside that range do nothing.
   - Over some 8 dB of difference it is meant: do nothing and ask. The tone advice should do the same now, it still says
     "Cut about 4 dB" there.
   - Multiband already answers the same excess. Tone match takes the steady part, Multiband only what is left, or the
     same fault is corrected twice.
   - Needs three songs at least. With fewer there is no album to compare with.
5. **Reference as a picture.** Drop a finished song or album on the window: its spectrum, loudness and range next to ours. Changes nothing.
6. **Album tone.** One low and one high shelf, 2 dB at most, the same for all songs, set by hand. Later perhaps
   a suggestion from the reference: a part of the way, one curve for the whole album. Never match each song to
   the reference: that wipes out the differences between them.
7. **Better limiter.** Only when Peak control is heard working. Quality at the same 3 dB: a release that follows the music, and
   perhaps a clipper for the shortest hits. First a test that measures the distortion, or there is no way to tell better
   from worse. Going after 6 dB and more is another product: services turn loud masters down again.

### Not planned

- **Saturation.** It is a colour, not a repair: no measurement says how much is right. It adds harmonics, which need oversampling
  to stay clean. It works against "neater without being heard". A plugin before Loudnalyzer does it.
- **Widening, dynamic EQ, a loudness contest.** For the same reasons.

### Smaller things a mastering engineer would miss

- **Hear the difference**: a third button next to A and B that plays only what was changed. The most honest check of all of the above.
- **Dither** for 16 bit files in Export as split tracks. It writes 24 bit now.
- **Own AI analysis**: the maintainer compares other models by hand. When one is better, add it as a service in AI settings.
- **Report** per song after export: loudness, true peak, clipped samples.
- **Report as PDF** (idea of the maintainer, after 0.1.0): the table, all recommendations, and per track a picture of the
  graph around each peak or band that is named, with the place marked. JUCE cannot write PDF, so it needs a small writer:
  text and JPEG pictures are enough. The pictures come from the panels that exist, drawn off screen.

## Better numbers

- Peaks after processing: the gain is limited by the input peak, but low cut and compressor lower
  peaks (3.8 dB in a test track full of sub bass), so such a track ends lower than it could. Use
  the peak measured in Apply to raise the gain on a second pass.
- Expected loudness was up to 0.4 dB too high in the tests. Correct it from the Result too.

## Export helper (asked for)

Goal: one file per track, without selecting and exporting each one by hand in Live. Options, to
decide after a look at what each really allows:

- **Done: Export as split tracks** writes them from the recorded sound. To try in Live. An exported album, or one
  file per track, can also be dropped on the window. To try: in Live and on a Mac, with a real export.
- **Live, today, when each song is on its own Live track**: export with Rendered Track set to All
  Individual Tracks and Include Return and Main Effects on. Gives a file per track, but each is as
  long as the selection. Try it with the plugin on Main. Every pass is silent where the other songs
  are, so it must run in Correct the sound, and the Result columns are probably wrong afterwards.
- **Live's own export**, through the Max for Live companion: set the arrangement loop or selection
  to each track, then export. Confirm first in the Live Object Model whether export can be started
  from a script at all. If not, the companion can only prepare the range, one click per track.
- **Locators** on the timeline as exact cuts instead of silence, also for gapless albums, and their
  names as track and file names. A VST3 is not expected to see them: that needs the companion.
  Without it: type or paste the times.

## Inside Live: extension and satellites

A VST3 cannot call Ableton's Extensions SDK: an extension is a separate Node.js program that Live
runs. Two parts can work together. Looked up in December 2026, partly from community notes, not tried:

- **Extension** (public beta, Live 12.4.5 Suite beta or later; Live 13 beta to be confirmed). Started
  by right-click, runs once and stops. Reads locators (`cuePoints`), arrangement clips with name,
  start, end and file, and device parameters. Has the full Node.js, so it can hand these to the
  plugin through a file or localhost. `renderPreFxAudio` renders before the effects only: good for
  measuring a song offline, useless for exporting the corrected sound. The SDK itself may not be
  redistributed. This would replace most of the Max for Live companion below.
- **Satellites**: a small Loudnalyzer on each track that talks to the one on Main, in any DAW. Knows
  which track plays, so no guessing from silence, and could set the gain before the effects on
  Main. Two instances in one host can share memory; some hosts run plugins in separate processes,
  so check that. Mind the latency and what happens when one is missing.

Neither now. The extension only for gapless albums and song names. Satellites are probably not worth it.

## Ideas

- **Max for Live companion** (Live only; Max for Live comes with Suite). Do not port the DSP: a small
  device that reads the set through the Live API and talks to the plugin. Confirm each property in
  the Live Object Model reference first.
  - Exact tracks: arrangement clips give start, end and name. No guessing from silence, gapless
    albums work, names in the table.
  - **Offline analysis**: the clip gives the path of its file. Read and measure the files directly,
    a whole album in seconds. Caveat: warping, clip gain, track devices and the master chain before
    Loudnalyzer are not in the file, so it fits an album of finished mixes.
  - Fix at the source: write the proposed gain to the clip gain or track volume, with a preview
    and one undo step. Caveat: before a compressor on the master (Glue in the current set) +2 dB on
    the clip is not +2 dB at the end. Measure again afterwards.
  - Finer: put the plugin on single tracks or stems and compare those, for real clash detection.
    The master alone cannot tell which instrument clashes.
- Offline analysis without Live: drop audio files on the window. Same Analyser, any DAW.
- Cuts by hand, for albums without silence between the tracks.
- Name the tracks.

## Release

- v0.1.0 also brings the diagnostics script, `tools/loudnalyzer-diagnose.cmd`: as a file of the release and inside both
  Windows 7 zips. The workflow does it. Check that it is there.
- An About panel with the version. Ask the designer for an icon with fewer bars for small sizes.
- Try both installers on a clean machine. Signing: Windows, Apple Developer ID and notarization, PACE for AAX.
- macOS: keep the AI key in the Keychain instead of a plain file. Check that hosts do not ask for
  the password every time: the Keychain gives access per application, and here that is the DAW.
- Trademark check of the name.
