# Loudnalyzer

![Loudnalyzer](doc/logo.jpg)

[Watch the video](https://youtu.be/aR5QhkRwG_c) (two minutes)

**Gentle mastering for whole albums.** Loudnalyzer brings your songs to a comparable loudness, keeps
peaks under the ceiling and tidies the sound lightly, while leaving the dynamics of each song as intact
as possible. VST3, VST2 on Windows, AU and AAX, and an app that needs no DAW.

Put it last on the master channel and play the album once. It finds the tracks, measures them and gives
each one **one fixed gain**, changed only in the silence between tracks. Compression is gentle and capped,
and you can compare original and corrected at the same volume.

It is not a full mastering suite: there is no EQ to turn by hand, and it does not take part in the loudness war. Start
from mixes you already like.

Status: 0.3.0. In a DAW it was only tried on Windows: the macOS version passes the automatic checks, no more. Tried in Ableton Live: measuring by playing and by export, recording, and comparing
original and corrected. The rest is only tested without a DAW.

## Using it

1. Lay out the album on the timeline, on one track or several, with silence between the songs.
   Put Loudnalyzer last on the master.
2. **1 Listen**: play the album from start to end. The audio is not changed. Order does not
   matter: play one song again and only that song is measured again.
   Exporting that range in this step measures it too, usually faster than playing. Throw that file away.
3. Read the table: loudness, range, true peak and correlation of each track, the proposed
   **gain**, and a recommendation. Click a row to read everything about that track. Correct a
   gain with **Trim** if you like.
4. **2 Correct the sound**: the plugin now changes what passes through it. Leave this on and export
   from your DAW as usual. Your clips and faders stay as they are. The Result columns show what
   really came out.

When you export, turn off Normalize in the DAW: it would change the levels again. Leave the fader of
the master at 0 dB: it comes after the plugin. If you move a song on the timeline, press
**Reset measurement** and listen again. It forgets everything measured and keeps your options.

Right-click a track in the table for more:

- **Join with next track**: when a song has a long silence inside, it shows up as two tracks.
- **Type the title**: the table, Copy all, the PDF and the split files use it. A double click on a title edits it.
- **Only the gain for this track**: no filters, compression, repair or tone match. For the interlude that is meant to sound
  different.

With **Record** on, the gains are exact: once the DAW stops, the plugin measures each recorded song as it leaves the
filters and compressors, and corrects its gain. This takes some seconds per song. Without a recording the gains are estimates, usually within
half a dB. A song whose rumble is cut away often gets more gain this way.

**Export as split tracks** writes one corrected WAV per track straight from the recorded sound, without
the silence around it and without an export from the DAW. It needs **Record**, which is on in a new Loudnalyzer: play or
export the album once in 1 Listen. The files are 24 bit, at the rate of the project, in a new folder.

- **File names** follow a pattern: pick a common one, or write your own with `%n` track number, `%N` number of tracks,
  `%t` title, `%a` artist, `%b` album, `%Y` year and `%f` name of the dropped file. Any other text stays, so a prefix just goes in
  front. What is empty is left out. Your last choice is remembered.
- **Titles**: paste your track list, one title per line. Artist, album, year and titles are saved with the project.
- **MP3** (320 kbps), **FLAC** and **AIFF** can be written next to the WAV. MP3 changes peaks a little, so keep the ceiling at
  -1 dB or lower.
- **Artwork**: a JPG, PNG or GIF. The app takes the cover inside the opened files, if there is one. It goes into every file as the front cover, together with the texts.

You can also drop a finished export on the window (WAV, AIFF or FLAC) to have it cut:

- One file, the whole album: cut and numbered as in the table. If the file does not match the table, it
  is cut at its own silences, and the panel says so.
- Several files, from an export with one file per DAW track: each keeps only its song, numbered by its
  place on the timeline.

Names, texts and formats work the same here. The sound is copied sample for sample into a new folder next to the export,
at the same rate and bit depth. Nothing is overwritten. The panel shows the loudness and true peak of every song.

### Without a DAW

`Loudnalyzer.exe` (`Loudnalyzer.app` on macOS) is the same window as an app. It works on finished files (WAV, AIFF or FLAC) and
does not listen to anything else. **Open files**, or drop them or their folder on the window:

- **One file per song**: each file is a track, whatever silence is in it. Order and names come from the tags. Without tags, the number
  in the file name gives the order, like `01 - Title.wav`, and the folder gives artist, album and year, like `Artist - Album (Year)`.
- **One file with the whole album**: markers in a WAV, or a `.cue` sheet with the same name next to it, say where the songs start.
  Without them the songs are found by silence, as in a DAW.

It reads and measures the album at once. Compare original and corrected, change what you like, then **Export songs** writes the
corrected files into a new folder. A song that came as a file keeps its exact length. Your own files are never changed. When
the files have different sample rates, all are brought to the highest one. **Output** chooses the sound card. An album is not
saved as a project: open the files again. Your options are remembered.

**Copy all** puts everything on the clipboard: the table, all recommendations of every track, and what the AI engineer says
about the whole album. It pastes into a spreadsheet.

**PDF report** saves the same to read, print or send, with a page part for each track: its loudness over time with the peaks that hold
it back, and its spectrum against the album with the frequencies that the advice is about.

**Takes** compares versions of a mix. Measure a song or an album, press **Takes** and **Keep this take**. Change the mix, measure
again, and choose two or three takes to see them side by side. A green + says better than the take on its left, a red - says worse, for what
can be judged: true peak, reaching the target, bumps and gaps in the bass, mono, balance, and room for hits. Loudness, range, width and tone are a matter of
taste and get no mark. A take is only numbers, no sound. Up to 20 are saved with the project, and **Reset** keeps them.

| Control | What it does |
|---|---|
| Target | Integrated loudness for every track. A profile fills in target and ceiling |
| Ceiling | True peak limit, your headroom. A track that would go over is raised less |
| Peak control | For tracks that a few peaks keep short of the target: raises them further and lets the limiter take those peaks off, by 3 dB at most. Tracks that reach the target are not touched. With Upward compression on too, it goes first |
| Upward compression | For tracks whose peaks hit the ceiling before the track is loud enough: lifts everything under the peaks, by 3 dB at most, and leaves the peaks alone. Tracks that reach the target are not touched |
| Low and high cut | 12 dB per octave, the same for the whole album |
| Multiband | Gentle 4 band compression. Bands come from the album's spectrum. A track gets more of it where it stands out from the album |
| Glue | One slow compressor over the whole sound, for the louder half of each song. Switch it off when a glue compressor already sits before Loudnalyzer |
| Mono repair | For songs where left and right cancel on a mono speaker: puts part of the sides into the middle, turned so that it cannot cancel, only in the bands that need it. They get a little narrower in stereo |
| Tone match | A small fixed EQ for a song that is darker, brighter or bassier than the rest of the album: 2 dB at most, and only up to the edge of what the others do. From 8 dB on it is taken for style and left alone. Needs 3 songs |
| Max compression | Multiband and Glue together never turn a band down by more than this. 2 dB by default |
| Silence below, Shortest gap | What counts as a cut between tracks |

All switches for the sound are on in a new Loudnalyzer. Each one only works on songs that need it, except the cuts, Multiband and Glue, which
work gently on all. A project saved before a switch existed keeps it off, so it sounds as it did.

**Advanced** opens the rest. The defaults are meant to be left alone, and Reset brings them back.
Max compression and the ceiling hold whatever is set here.

| Advanced | Default | What it does |
|---|---|---|
| Stands out from | 1 dB | A band this much over the rest of the album is brought back |
| Bring back | 50 % | How much of that difference is taken away |
| Ratio, strong band and other bands | 2 : 1, 1.5 : 1 | For bands that stand out, and for the others |
| Loudest moments | 5 % | The part of the song the other bands work on |
| Attack, Release | 30 ms, 250 ms | Multiband |
| Glue: Ratio, Works on the loudest | 2 : 1, 50 % | The threshold follows from the share, for each song |
| Glue: Speed, Ignore bass below | 300 ms, 100 Hz | |
| Take off peaks at most | 3 dB | Peak control. More than this can be heard |
| Upward: Lift at most, Ratio | 3 dB, 2 : 1 | Counted down from the ceiling. A higher ratio makes the track denser |
| Upward: Release | 150 ms | How soon the lift is back after a peak |
| Tone match: Change at most | 2 dB | For each of the four bands |
| Raise at most | 12 dB | Beyond this the mix is the better place |
| Limiter release | 100 ms | How soon the limiter lets go after a peak |
| Silence kept | 0.1 s | On both sides of a track in Export as split tracks |

Your options are remembered: a new Loudnalyzer starts with the ones you last chose, always in 1 Listen. A saved project keeps its own.

**Profiles** fill in target and ceiling for where you publish. The choice is saved with the project,
and turns to Custom when you change either number.

| Profile | LUFS | dBTP | Where the figures come from |
|---|---|---|---|
| All streaming services | -14 | -1 | Our choice: one master for every service |
| Spotify | -14 | -1 | [Spotify](https://support.spotify.com/us/artists/article/loudness-normalization/) |
| Apple Music | -16 | -1 | [Reported](https://beamtracer.com/blog/streaming-loudness-targets), no stereo figure from Apple found |
| YouTube, Tidal | -14 | -1 | Reported, not official |
| Amazon Music | -14 | -2 | Reported, and sources differ on the ceiling |
| Deezer | -15 | -1 | Reported, not official |
| Dynamic album | -18 | -1 | Our choice, not a service |
| Broadcast | -23 | -1 | EBU R128 |

These are the levels the services play at, not delivery rules. They change: check before a release.

A true peak limiter sits at the end. Without Peak control it is a safety net: the gains are chosen so it
should not work. With it, the limiter takes off what was planned. The meter turns amber, then red, when it takes more.

## Comparing original and corrected

**Record** above the graph is on in a new Loudnalyzer. Play or export the album in 1 Listen. After that choose
2 Correct the sound and, with the DAW stopped, click any place in the graph to hear it from there. In 1 Listen
there is no player: that mode never changes the sound.

- **A Original** and **B Corrected** change at once, at the same place. B is what an export would give
  with the settings of this moment, so you can turn a knob and listen.
- **C Difference** plays only what the correction changes in the sound: B without A. Hear what the compressors take away, and what
  Mono repair or Tone match add. Silence means that only the gain works there. The low and high cut are not part of it.
- **Mono** plays A, B or C as a mono speaker does, like many phones. What gets much quieter then cancels between left and right. Compare
  A and B in mono to hear what Mono repair does. The export stays stereo.
- **Match volume** is on: both play equally loud, so you hear only what the correction does to the tone. Switch it off to hear
  the real difference, volume included. The export does not change.
- As soon as the DAW plays or exports, the player is silent. It can never end up in your export.
- Record takes about 1 GB per hour, in a temporary file on your computer, which is
  deleted when you switch it off, press Reset measurement or close the project. Silence takes no room.

## Recommendations

The table always has advice worked out from the measurements: which peaks hold a track back and
by how much, which band is too strong or weak against the album and which track to compare with,
which frequencies cancel in mono and when, balance, tracks that are already dense, and noise that a large gain brings up.
A difference of 8 dB or more is usually style, so there it asks once for the whole album instead of telling you to change it.

The list has three parts. **To fix**: do this in the mix. **To check by ear**: a question, leave it if you like what you hear.
**What Loudnalyzer does**: nothing to do for you.

Measured an album that Loudnalyzer already exported? When its tracks are at the target, or under it with their peaks at the ceiling, the
window says that the **album looks finished**. Do not correct it again: that processes the sound twice. To change something, go back to the mix.

Times count from the start of the track, wherever it lies on the timeline. The timeline position is
next to them. **Click a time**, in the advice or in the table, to go there: the graph zooms in and marks the place, and in
2 Correct the sound it plays from two seconds before. It cannot move the play head of the DAW. While you play or export in Listen, the window goes to the track being measured and shows
what can be told so far. The rest comes when the track ends, and nothing is compared with the album before you stop. Comparing the tone needs at least 3 tracks. A track that
was not played from start to end says so.

**One song on its own** is a single. Nothing is compared with an album then. Its bass is compared with itself: a narrow range from 30 to
300 Hz that stands 3 dB over both sides, or lies 5 dB under them, is named as a place to listen to, two at most. The advice says when only the target
turns the song down, which is optional, and which part was not measured. Let the DAW play or export a few seconds past the end:
otherwise the plugin cannot know that the song was over.

## What you see

- **Album**: all songs, sized to fit. Under it the time inside each song and the time on the DAW timeline. Point at the graph to read both. If playback runs on in silence, the graph stays on the songs.
  **Detail** draws every pixel with scales: the loudest moments (light), the average (solid) and where
  the gain puts the loudest (amber line). Both show the same measurements. Zoom with the mouse wheel or with
  **-** and **+**, move sideways with Shift and the wheel, and go back with **All**.
- **Levels and stereo field**, live: peak and RMS of left and right, a polar plot of the stereo
  image, correlation and balance. The table has correlation, width and balance of each track.
- **Spectrum**: the selected track against the album, and what plays now. The dashed line is how the ear hears
  (equal loudness curve, Fletcher-Munson, ISO 226 at 80 phon): every point sounds as loud as the track's level
  at 1 kHz. It holds for single tones, so for music it is a guide, not a target.
- **Spectrogram** of the selected track.
- **History** of the selected track: momentary and short term loudness, integrated loudness, target,
  the peaks that hold it back, and correlation below.

**Ask AI engineer** is optional and uses your own key. Under AI settings pick your service, or enter an API address
that speaks the OpenAI chat format (OpenAI, Gemini, OpenRouter, or a local server on
`http://localhost`), your key, and a model. Then:

- It sends only measurements, and only when you press the button. No audio, names or project data.
- The key stays on this computer, never in the DAW project. On Windows it is encrypted for your user.
  On macOS it is not encrypted yet: it is in a file that only your user can read.
- OpenAI is asked not to store the request. What a service keeps anyway is in its own terms.
- The answers are saved with the project. They are advice: the AI changes nothing.

The prompt is [prompts/mastering_engineer.md](prompts/mastering_engineer.md).

**Run my own AI analysis** does the same by hand, with any AI and without a key. It copies or saves one text with the
prompt, how to answer and the measurements as JSON. Give it to the AI, with your songs if it can listen, and paste
the answer back. The plugin sends nothing.

## What comes next

Plans, not promises. Each one off by default, with a cap, and to be heard in A/B:

1. **Reference**: a finished album next to yours, as a picture.
2. **Album tone**: a low and a high shelf, set by hand, the same for all songs.

Not planned: saturation, widening, or making things as loud as possible. Details are in [doc/TODO.md](doc/TODO.md).

## Limits

- The host must report a timeline position. Without one the tracks cannot be told apart.
- Tracks that run into each other without silence count as one.
- Up to 64 tracks and 4 hours. Mono or stereo.
- AAX is experimental: never run in Pro Tools and not PACE-signed, so only Pro Tools Developer
  can load it. The AU passes
  Apple's check on GitHub but has not been tried in a DAW.

## If the DAW does not find it (Windows)

Download [loudnalyzer-diagnose.cmd](https://github.com/alienmind/loudnalyzer/releases/latest/download/loudnalyzer-diagnose.cmd)
and double click it. It checks whether the plugin is in the right folder, is the right version, and
loads on this computer, and looks at what FL Studio found. It writes `Loudnalyzer-report.txt` to the
desktop. It changes nothing and sends nothing. The report holds no user or
computer name: read it before you send it.

## Building

You need CMake and Git, and Visual Studio 2026 with "Desktop development with C++" (CMake 4.2 or
later) on Windows, or Xcode (CMake 3.22 or later) on macOS. The first configure clones JUCE.

Windows:

```
cmake -B build -G "Visual Studio 18 2026" -A x64
cmake --build build --config Release --target Loudnalyzer_VST3 --target Loudnalyzer_VST --target Loudnalyzer_AAX --target LoudnalyzerTests
```

For a 32 bit DAW, VST3 and VST2. It needs Windows 10 or later too, like JUCE 8:

```
cmake -B build-x86 -G "Visual Studio 18 2026" -A Win32
cmake --build build-x86 --config Release --target Loudnalyzer_VST3 --target Loudnalyzer_VST --target LoudnalyzerTests
```

For Windows 7 and 8 the same code is built with JUCE 7.0.12, as a VST3 and a VST2. This needs Visual Studio
2022: the 2026 compiler no longer supports Windows 7. Use `-A Win32` for a 32 bit DAW.

```
cmake -B build-win7 -G "Visual Studio 17 2022" -A x64 -DLOUDNALYZER_WINDOWS7=ON
cmake --build build-win7 --config Release --target Loudnalyzer_VST3 --target Loudnalyzer_VST --target LoudnalyzerTests --target LoudnalyzerVst2Load
```

The VST3 is the same plugin for a DAW as the one for Windows 10, so a project opens with either.
The Windows 7 version has not been tried on a real Windows 7 yet.

The VST2, in all Windows builds, is for DAWs that do
not find the VST3: copy `Loudnalyzer.dll` into the VST folder of the DAW. A DAW sees VST2 and VST3 as two plugins, and a project
saved with one does not open with the other, so install only one of them.
It passes a load test and has not been tried in a DAW yet.

VST2 needs headers that Steinberg no longer gives out. The build downloads [FST](https://git.iem.at/zmoelnig/FST), written
without them, under GPLv3.

macOS, universal (Apple Silicon and Intel) for 10.13 and later:

```
cmake -B build -G Xcode
cmake --build build --config Release --target Loudnalyzer_VST3 --target Loudnalyzer_AU --target Loudnalyzer_AAX --target LoudnalyzerTests
```

There is no Linux build.

The plugins land in `build/Loudnalyzer_artefacts/Release/`. Copy them to your plugin folder, or
configure with `-DLOUDNALYZER_COPY_AFTER_BUILD=ON`:

| | Windows | macOS |
|---|---|---|
| VST3 | `C:\Program Files\Common Files\VST3`, for 32 bit on 64 bit Windows `C:\Program Files (x86)\Common Files\VST3` | `~/Library/Audio/Plug-Ins/VST3` |
| AU | | `~/Library/Audio/Plug-Ins/Components` |

For a release add `-DLOUDNALYZER_LTO=ON`: smaller and faster code, but links take minutes.

GitHub builds and tests Windows and macOS on every push to `main`, and only Windows for a pull request, because a macOS
machine is not always free. Pushing a tag `v*` also makes a
release with installers and zips; a tag with a suffix, like `v0.2.0-beta1`, is a pre-release. See
[installer/README.md](installer/README.md).

`LoudnalyzerTests` runs all checks; `LoudnalyzerTests --snapshot ui.png` draws the window,
`LoudnalyzerTests --report report.pdf` writes a report,
and `LoudnalyzerTests --speed` measures how fast an export can go.

How it works: [doc/ARCHITECTURE.md](doc/ARCHITECTURE.md). What is left: [doc/TODO.md](doc/TODO.md).

## License

[MIT](LICENSE). The Inter font in the plugin is under the [SIL Open Font License](doc/design/fonts/OFL.txt). MP3 files are written with
[LAME](https://lame.sourceforge.io) 3.100, unchanged, under the LGPL. JUCE is used under its AGPLv3 option. Distributing binaries brings in AGPLv3
obligations. The Windows VST2 uses FST under GPLv3. The Windows 7 version uses JUCE 7 under GPLv3, so its binaries are under GPLv3.
