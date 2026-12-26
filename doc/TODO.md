# TODO

Only open work. What is built is in `ARCHITECTURE.md`.

## Built, still to be tried

- Peak control: built and passes its tests. On a real album track 1 came out at -13.8 LUFS, -14.0 expected, under the ceiling. Still
  open: Result against Expected on the other tracks, and the sound: A against B with Match volume where it takes 3 dB. Do hits
  lose punch?
- The rest of 0.2.0, only tested without a DAW and with made-up sound: levels measured from the recording (does Result match the target?),
  C Difference, Mono repair and Tone match on real songs, Only the gain for this track, titles, and the PDF report. The maintainer's songs 5
  and 9 have bands that cancel. Listen for softer hits with Mono repair, and check that the image does not get too narrow.
- In Live: Export as split tracks with a real album, the window following the track during an export with Record on, saving and
  reopening the set, and that the space bar still starts Live.
- The player in other DAWs: some stop calling plugins that get no sound. The window says so. Seen working in
  Live on Windows: click to play while stopped, A/B, and silence as soon as Live plays.
- Ask AI engineer with a real key: OpenAI, which gets its own API since 0.2.0 and was only tested against a stand-in, and Gemini with
  a whole album: time and quality. By hand, with ChatGPT and a whole album, it works.
- Run the AU and VST3 on a Mac, in a DAW, and the installer. So far only the automatic checks on GitHub ran.
- A Windows 7 user reports that FL Studio finds neither version. Waiting for the report of
  `tools/loudnalyzer-diagnose.cmd`, itself not yet run on a real Windows 7.
- v0.1.1-beta1 is for Windows 7 only and a VST2, for that user. The DLL passes a load test on Windows 11, which shares its
  header with the plugin. Still to see: a real DAW, and FL Studio on Windows 7. If the VST3 did not load because Windows 7 lacks
  something, the VST2 will not load either: the report tells.
- The VST2 shows that the DAW plays but measures nothing in Live 13 beta, so 0.2.1 was withdrawn on 26 December 2026. Find out why, and test it in a real
  DAW before any release has it again. `LoudnalyzerVst2Load` did not see it.
- Run the Windows 7 version on a real Windows 7: load, sound, window, and Ask AI engineer, because https needs
  TLS 1.2 there.
- Try VST3 in Reaper, Cubase, Bitwig. AAX in Pro Tools Developer.
- Try both installers on a clean machine.

## Next, in this order

Each one off by default, with a cap, and heard in A/B. The measure: does it make an album of good mixes neater without anyone
hearing it work?

1. **Reference as a picture.** Drop a finished song or album on the window: its spectrum, loudness and range next to ours. Changes nothing.
2. **Album tone.** One low and one high shelf, 2 dB at most, the same for all songs, set by hand. It is taste, where Tone match is
   repair: it cannot make songs fit together. Later perhaps a suggestion from the reference: a part of the way, one curve for the whole
   album. Never match each song to the reference: that wipes out the differences between them.
3. **Better limiter.** Only when Peak control is heard working. Quality at the same 3 dB: a release that follows the music, and
   perhaps a clipper for the shortest hits. First a test that measures the distortion, or there is no way to tell better
   from worse. Going after 6 dB and more is another product: services turn loud masters down again.
4. **Mono repair by turning one channel.** When a whole band has one steady phase difference (flipped cable, delayed copy), turning it
   back repairs all of it, with no change of level and no narrower image. Needs the phase per band; the analyser only stores left times right.

### Not planned

- **Saturation.** It is a colour, not a repair: no measurement says how much is right. It adds harmonics, which need oversampling
  to stay clean. It works against "neater without being heard". A plugin before Loudnalyzer does it.
- **Widening, dynamic EQ, a loudness contest.** For the same reasons.

### Smaller things a mastering engineer would miss

- **Dither** for 16 bit files in Export as split tracks. It writes 24 bit now.
- **Own AI analysis**: the maintainer compares other models by hand. When one is better, add it as a service in AI settings.
- **Clipped samples** per song, next to the loudness and true peak that the panel of the split files shows.
- **Letters outside Western Europe** in the PDF report: they become a question mark. Needs the Inter font inside the file.

## Export from Live itself

Export as split tracks does the job. Only when someone needs Live's own export, to look at:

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
- Fill the table from files dropped on the window, without a DAW playing. Today they are only cut and measured there.
- Cuts by hand, for albums without silence between the tracks.

## Release

- An About panel with the version. Ask the designer for an icon with fewer bars for small sizes.
- Signing: Windows, Apple Developer ID and notarization, PACE for AAX.
- macOS: keep the AI key in the Keychain instead of a plain file. Check that hosts do not ask for
  the password every time: the Keychain gives access per application, and here that is the DAW.
- Trademark check of the name.
