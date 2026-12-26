# CLAUDE.md - working rules for agents in this repo

Loudnalyzer is a JUCE plugin (VST3, AU, AAX) for the end of a master channel. It measures an
album and gives each track one gain. Read `doc/ARCHITECTURE.md` first. Sibling project: `../dawcam`.

## Hard rules

1. **Never change the level inside a track.** One fixed gain per track, changed only in the gap.
   Two exceptions. The compressors: gentle, capped by Max compression, and by Lift at most for the
   upward one. Peak control: the limiter may lower single peaks,
   planned to take no more than its cap. With it off the limiter has nothing to do.
2. **Never go over the ceiling.** No target, trim or option may ask for more than the peaks allow.
3. **Never block or allocate on the audio thread.** Everything reached from `processBlock`. The
   tests count allocations.
4. **Measure mode leaves the audio bit for bit the same**, only delayed by the reported latency.
5. **The AI only advises.** It never sets a parameter. It gets measurements only, on a button
   press. The key never goes into the plugin state, a log, an error text, or a redirect.
6. **Never change** `PLUGIN_CODE`, `PLUGIN_MANUFACTURER_CODE`, `BUNDLE_ID` or a parameter id after
   a release: saved projects find the plugin by them. The same goes for `AppId` in the installer.
7. **Never invent a JUCE API.** Read `build/_deps/juce-src/modules/`.
8. Do not install the plugin or start a DAW unasked.

## Checks

Build `LoudnalyzerTests` and run it before saying something works. Sections can run at the same
time: `meters clock album mono dsp upward peaks options stereo follow editing split player tracks songs
repair report files load advanced advice ai`. A host's behaviour is only proven in that host:
say what was seen and where.

## Writing and git

Plain ASCII, short sentences. Comments say what the code cannot. `doc/TODO.md` is the only list of
unfinished work. Scratch goes in `tmp/`. The maintainer decides when to commit and push. One line
commit messages, `type: what changed`. Nothing credits an AI.
For texts that people read, and for promo videos, use the skill `technical-writer`. The rules here come first.

Work only in branches, `type/topic`, releases too. Never commit or push to `main` directly: the
maintainer decides when a branch is merged. A release is tagged only after they tested it and said so.
