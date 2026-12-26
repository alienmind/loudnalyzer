---
title: "Loudnalyzer"
---

# Loudnalyzer

![Loudnalyzer](logo.jpg)

An audio plugin and app that makes the tracks of an album sit at a comparable loudness. Put it last on the
master bus, play the album once, and it finds each track, measures it and proposes one gain for
it. Every track keeps its own dynamics.

[Download](https://github.com/alienmind/loudnalyzer/releases/latest) |
[Source on GitHub](https://github.com/alienmind/loudnalyzer)

For Windows and macOS. Tested in a DAW on Windows. The macOS version passes the automatic checks and is not tested in a DAW.

<iframe src="https://www.youtube-nocookie.com/embed/aR5QhkRwG_c" title="Loudnalyzer 0.3.0 in two minutes" style="width: 100%; aspect-ratio: 16 / 9; border: 0; border-radius: 8px;" allow="encrypted-media; picture-in-picture; web-share" referrerpolicy="strict-origin-when-cross-origin" loading="lazy" allowfullscreen></iframe>

## New in 0.3.0

*26 December 2026*

![The Loudnalyzer window: a click on a time in the advice marks the passage on the timeline](window.png)

- **An app that works without a DAW.** Drop the finished WAV, AIFF or FLAC files of an album on it, listen to the correction,
  and export them. Titles, artist, album, year and cover are taken from the files.
- **VST2 for Windows**, next to the VST3, for DAWs that need it.
- **Clearer buttons**: exporting is green, a new measurement is red, both at the top of the window.

Install either the VST3 or the VST2, not both: a project saved with one does not open with the other.

[Download 0.3.0 for Windows and macOS](https://github.com/alienmind/loudnalyzer/releases/latest)

## How it works

1. **Listen**: play the album from start to end. The audio is not changed. Tracks are told apart
   by the silence between them.
2. **Read the table**: loudness, range, true peak and stereo correlation of each track, the
   proposed gain, and what to look at in the mix.
3. **Correct the sound**: the plugin changes what passes through it. Export from your DAW as usual. The
   table then shows what really came out.

## What it does

- One fixed gain per track, changed only in the silence between tracks.
- You choose the target loudness and the true peak ceiling, by hand or from a profile:
  Spotify, Apple Music, YouTube, Amazon Music, Tidal, Deezer, or one master for all of them. A track
  that would go over the ceiling is raised less.
- Optional gentle 4 band compression, at most 2 dB per band by default. The bands are found from the
  album, and a track gets more of it where it stands out from the others.
- Small repairs, each with its own switch: Tone match for a song that is darker or brighter than the others, Mono repair
  for what gets lost on a mono speaker, and Peak control for songs that a few peaks keep too quiet.
- Compare original and corrected in the plugin, and hear only what was changed.
- Recommendations worked out from the measurements: which peaks hold a track back, which band is too
  strong or too weak against the rest of the album, mono and balance problems. Click a time to go there.
- A PDF report with a table and graphs for each song, and what to fix in the mix, to work through by hand.
- Export of the songs as WAV, FLAC, AIFF or MP3, with names, tags and cover.
- Stereo field, levels, spectrum, spectrogram and loudness history, to see what the numbers mean.
- Optional AI engineer, with your own API key. It gets the measurements only, never audio or names,
  and only when you press the button. It gives advice and changes nothing.

It is not a mastering suite. It makes small, careful corrections and leaves the music alone.

## Formats

- **VST3** for Windows and macOS.
- **VST2** for Windows. Tried in Ableton Live only.
- **App** for Windows and macOS, for finished files, without a DAW.
- **Audio Unit** for macOS. It passes Apple's check, and is not notarized: macOS asks you to allow the installer.
- **AAX: experimental.** Not tested in Pro Tools and not PACE-signed: only Pro Tools Developer can load it.

From the maker of [DAWCam](/dawcam/index.html), which records your webcam together with the audio of
your set.
