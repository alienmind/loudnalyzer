# Loudnalyzer

![Loudnalyzer](doc/logo.jpg)

Loudness normalizer and analyzer for whole albums. Put it last on the master channel, play the
album once, and it finds the tracks, measures them and proposes one gain per track so they all
sit at a comparable loudness. VST3, AU and AAX.

It is not a mastering suite. Each track gets **one fixed gain**, changed only in the silence
between tracks, so every track keeps its dynamics. Peaks never go over the ceiling you set.

Status: 0.1.0 beta. An early build measured an album in Ableton Live; the rest is only tested without a DAW.

## Using it

1. Lay out the album on the timeline, on one track or several, with silence between the songs.
   Put Loudnalyzer last on the master.
2. **1 Listen**: play the album from start to end. The audio is not changed. Order does not
   matter: play one song again and only that song is measured again.
3. Read the table: loudness, range, true peak and correlation of each track, the proposed
   **gain**, and a recommendation. Click a row to read everything about that track. Correct a
   gain with **Trim** if you like.
4. **2 Correct the sound**: the plugin now changes what passes through it. Leave this on and export
   from your DAW as usual. Your clips and faders stay as they are. The Result columns show what
   really came out.

The **?** button shows these steps with pictures, and links to the manuals of other DAWs.

When you export, turn off Normalize in the DAW: it would change the levels again. Leave the fader of
the master at 0 dB: it comes after the plugin. If you move a song on the timeline, press Clear and
listen again.

If a song has a long silence inside, it shows up as two tracks: right-click, Join with next track.
**3 Split into songs** cuts a finished export into one numbered WAV per song, without the silence around it.
Press the button or drop the file on the window (WAV, AIFF or FLAC):

- One file, the whole album: cut and numbered as in the table. If the file does not match the table, it
  is cut at its own silences, and the panel says so.
- Several files, from an export with one file per DAW track: each keeps only its song, numbered by its
  place on the timeline.

The sound is copied sample for sample into a new folder next to the export, at the same rate and bit
depth. Nothing is overwritten. The panel shows the loudness and true peak of every song.

Copy table puts everything on the clipboard for a spreadsheet, for doing the changes by hand.

| Control | What it does |
|---|---|
| Target | Integrated loudness for every track. A profile fills in target and ceiling |
| Ceiling | True peak limit, your headroom. A track that would go over is raised less |
| Equal tracks | When a track cannot reach the target, lowers it for all, so they still match |
| Low and high cut | 12 dB per octave, the same for the whole album |
| Multiband | Gentle 4 band compression. Bands come from the album's spectrum. A track gets more of it where it stands out from the album |
| Glue | Off by default. One slow compressor over the whole sound, for the louder half of each song. Not needed when a glue compressor already sits before Loudnalyzer |
| Max compression | Multiband and Glue together never turn a band down by more than this. 2 dB by default |
| Silence below, Shortest gap | What counts as a cut between tracks |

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
| Raise at most | 12 dB | Beyond this the mix is the better place |
| Safety limiter release | 100 ms | |
| Silence kept | 0.1 s | On both sides of a song in 3 Split into songs |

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

A true peak limiter sits at the end as a safety net. The gains are chosen so it should not work;
the meter shows it when it does.

## Recommendations

The table always has advice worked out from the measurements: which peaks hold a track back and
by how much, which band is too strong or weak against the album and which track to compare with,
mono and balance problems, tracks that are already dense.

Times count from the start of the track, wherever it lies on the timeline. The timeline position is
next to them. While you play in Listen, a track gets its advice when it ends, and nothing is
compared with the album before you stop. Comparing the tone needs at least 3 tracks. A track that
was not played from start to end says so.

## What you see

- **Levels and stereo field**, live: peak and RMS of left and right, a polar plot of the stereo
  image, correlation and balance. The table has correlation, width and balance of each track.
- **Spectrum**: the selected track against the album, and what plays now.
- **Spectrogram** of the selected track.
- **History** of the selected track: momentary and short term loudness, integrated loudness, target,
  the peaks that hold it back, and correlation below.

**Ask AI engineer** is optional and uses your own key. Under AI settings enter an API address
that speaks the OpenAI chat format (OpenAI, Gemini, OpenRouter, or a local server on
`http://localhost`), your key, and a model. Then:

- It sends only measurements, and only when you press the button. No audio, names or project data.
- The key stays on this computer, never in the DAW project. On Windows it is encrypted for your user.
  On macOS it is not encrypted yet: it is in a file that only your user can read.
- The answers are saved with the project. They are advice: the AI changes nothing.

The prompt is [prompts/mastering_engineer.md](prompts/mastering_engineer.md).

## Limits

- The host must report a timeline position. Without one the tracks cannot be told apart.
- Tracks that run into each other without silence count as one.
- Up to 64 tracks and 4 hours. Mono or stereo.
- AAX is experimental: never run in Pro Tools and not PACE-signed, so only Pro Tools Developer
  can load it. The AU passes
  Apple's check on GitHub but has not been tried in a DAW.

## If the DAW does not find it (Windows)

Download [loudnalyzer-diagnose.cmd](https://github.com/alienmind/loudnalyzer/releases/download/v0.1.0-beta3/loudnalyzer-diagnose.cmd)
and double click it. It checks whether the plugin is in the right folder, is the right version, and
loads on this computer, and looks at what FL Studio found. It writes `Loudnalyzer-report.txt` to the
desktop. It changes nothing and sends nothing. The report names the other VST3 plugins and holds no
user or computer name: read it before you send it.

## Building

You need CMake and Git, and Visual Studio 2026 with "Desktop development with C++" (CMake 4.2 or
later) on Windows, or Xcode (CMake 3.22 or later) on macOS. The first configure clones JUCE.

Windows:

```
cmake -B build -G "Visual Studio 18 2026" -A x64
cmake --build build --config Release --target Loudnalyzer_VST3 --target Loudnalyzer_AAX --target LoudnalyzerTests
```

For a 32 bit DAW, the VST3 only. It needs Windows 10 or later too, like JUCE 8:

```
cmake -B build-x86 -G "Visual Studio 18 2026" -A Win32
cmake --build build-x86 --config Release --target Loudnalyzer_VST3 --target LoudnalyzerTests
```

For Windows 7 and 8 the same code is built with JUCE 7.0.12, the VST3 only. This needs Visual Studio
2022: the 2026 compiler no longer supports Windows 7. Use `-A Win32` for a 32 bit DAW.

```
cmake -B build-win7 -G "Visual Studio 17 2022" -A x64 -DLOUDNALYZER_WINDOWS7=ON
cmake --build build-win7 --config Release --target Loudnalyzer_VST3 --target LoudnalyzerTests
```

Both versions are the same plugin for a DAW, so a project opens with either. Install only one of them
on a computer. The Windows 7 version has not been tried on a real Windows 7 yet.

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

GitHub builds and tests both platforms on every push to `main`. Pushing a tag `v*` also makes a
release with installers and zips; a tag with a suffix, like `v0.1.0-beta1`, is a pre-release. See
[installer/README.md](installer/README.md).

`LoudnalyzerTests` runs all checks; `LoudnalyzerTests --snapshot ui.png` draws the window.

How it works: [doc/ARCHITECTURE.md](doc/ARCHITECTURE.md). What is left: [doc/TODO.md](doc/TODO.md).

## License

[MIT](LICENSE). The Inter font in the plugin is under the [SIL Open Font License](doc/design/fonts/OFL.txt). JUCE is used under its AGPLv3 option. Distributing binaries brings in AGPLv3
obligations. The Windows 7 version uses JUCE 7 under GPLv3, so its binaries are under GPLv3.
