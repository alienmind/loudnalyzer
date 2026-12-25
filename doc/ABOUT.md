---
title: "Loudnalyzer"
---

# Loudnalyzer

![Loudnalyzer](logo.jpg)

An audio plugin that makes the tracks of an album sit at a comparable loudness. Put it last on the
master bus, play the album once, and it finds each track, measures it and proposes one gain for
it. Every track keeps its own dynamics.

[Download](https://github.com/alienmind/loudnalyzer/releases/latest) |
[Source on GitHub](https://github.com/alienmind/loudnalyzer)

For Windows and macOS. In a DAW it was only tried on Windows so far: the macOS version passes the automatic checks, and nobody
has used it in a DAW yet.

<iframe src="https://www.youtube-nocookie.com/embed/b2PZzhNrTwg" title="Loudnalyzer in one minute" style="width: 100%; aspect-ratio: 16 / 9; border: 0; border-radius: 8px;" allow="encrypted-media; picture-in-picture; web-share" referrerpolicy="strict-origin-when-cross-origin" loading="lazy" allowfullscreen></iframe>

## New in 0.2.0

*25 December 2026*

![The Loudnalyzer window: a click on a time in the advice marks the passage on the timeline](window.png)

- **Closer to the target.** With Record on, the plugin measures each song after its own corrections, once your DAW stops, and
  sets the gain from that instead of an estimate.
- **Tone match and Mono repair**: small, capped corrections for a song that stands apart, or that loses sound on a mono speaker.
- **Hear what changes**: original, corrected, or only the difference, each of them in mono too.
- **Advice you can click.** A click on a time takes you to that passage. The timeline shows the time in the song and in your DAW.
- **Clearer advice**, in three parts: to fix, to check by ear, and what the plugin does by itself.
- **It knows when an album is finished.** Measure your export again and it tells you not to correct it twice.
- **PDF report**, with your song titles and graphs for each song.
- **macOS files**, for the first time in a full release.

In a new plugin every option is on, except the detailed timeline. Projects you saved before keep their own switches.

**0.2.1**, one day later, is the same plugin. Its Windows files also hold a VST2, for DAWs that only know the old format.

[Download the latest version for Windows and macOS](https://github.com/alienmind/loudnalyzer/releases/latest)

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
  strong or too weak against the rest of the album, mono and balance problems.
- A PDF report with a table and graphs for each song.
- Stereo field, levels, spectrum, spectrogram and loudness history, to see what the numbers mean.
- Optional AI engineer, with your own API key. It gets the measurements only, never audio or names,
  and only when you press the button. It gives advice and changes nothing.

It is not a mastering suite. It makes small, careful corrections and leaves the music alone.

## Formats

- **VST3** for Windows and macOS.
- **VST2** for Windows, only for DAWs without VST3. Not tried in a DAW yet. A project saved with one does not open with the other.
- **Audio Unit** for macOS. It passes Apple's check, and is not notarized: macOS asks you to allow the installer.
- **AAX: experimental.** It builds, but it has never run in Pro Tools, and it is not PACE-signed, so
  only Pro Tools Developer can load it.

From the maker of [DAWCam](/dawcam/index.html), which records your webcam together with the audio of
your set.
