# TODO

## First

- Try it in Live: load, Listen to an album, Correct the sound, export, save and reopen the set. Check typing and
  pasting in AI settings, and that the space bar still starts Live.
- Ask AI engineer with a real key. Only tested against a fake local service so far.
- Run the AU and VST3 on a Mac. CI only compiles them and runs the tests.
- A Windows 7 user reports that FL Studio finds neither version. Waiting for the report of
  `tools/loudnalyzer-diagnose.cmd`, itself not yet run on a real Windows 7.
- Run the Windows 7 version on a real Windows 7: load, sound, window, and Ask AI engineer, because https needs
  TLS 1.2 there.
- Try VST3 in Reaper, Cubase, Bitwig. AAX in Pro Tools Developer.

## Better numbers

- Peaks after processing: the gain is limited by the input peak, but low cut and compressor lower
  peaks (3.8 dB in a test track full of sub bass), so such a track ends lower than it could. Use
  the peak measured in Apply to raise the gain on a second pass.
- Expected loudness was up to 0.4 dB too high in the tests. Correct it from the Result too.

## Export helper (asked for)

Goal: one file per track, without selecting and exporting each one by hand in Live. Options, to
decide after a look at what each really allows:

- **Done: 3 Split into songs.** Drop the exported album, or one file per track, on the window. To try: dropping
  a file on the plugin window in Live and on a Mac, and a real export.
- **The plugin writes the files itself** while an export or playback runs. Probably not needed any more.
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
- Reference track: compare against its spectrum and loudness.
- Name the tracks.

## Release

- After the first release: the card and the page, see `doc/PUBLISHING.md`.
- An About panel with the version. Ask the designer for an icon with fewer bars for small sizes.
- Try both installers on a clean machine. Signing: Windows, Apple Developer ID and notarization, PACE for AAX.
- macOS: keep the AI key in the Keychain instead of a plain file. Check that hosts do not ask for
  the password every time: the Keychain gives access per application, and here that is the DAW.
- Trademark check of the name.
