# TODO

## First

- Try it in Live: load, Measure an album, Apply, export, save and reopen the set. Check typing and
  pasting in AI settings, and that the space bar still starts Live.
- Ask AI engineer with a real key. Only tested against a fake local service so far.
- Run the AU and VST3 on a Mac. CI only compiles them and runs the tests.
- Try VST3 in Reaper, Cubase, Bitwig. AAX in Pro Tools Developer.

## Better numbers

- Peaks after processing: the gain is limited by the input peak, but low cut and compressor lower
  peaks (3.8 dB in a test track full of sub bass), so such a track ends lower than it could. Use
  the peak measured in Apply to raise the gain on a second pass.
- Expected loudness was up to 0.4 dB too high in the tests. Correct it from the Result too.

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
- Logo in the plugin: the header and an About panel. Assets in `doc/design/`. Ask the designer for
  the cropped white lockup and an icon with fewer bars for small sizes.
- Try both installers on a clean machine. Signing: Windows, Apple Developer ID and notarization, PACE for AAX.
- macOS: keep the AI key in the Keychain instead of a plain file. Check that hosts do not ask for
  the password every time: the Keychain gives access per application, and here that is the DAW.
- Trademark check of the name.
