# Promo video

About a minute, made like the one of DAWCam (`../dawcam/doc/VIDEO.md`): scenes in a script, the voice of the maintainer by
ElevenLabs, put together with Remotion. The plugin is a last touch for a whole album. The video never calls it mastering.

```
cd video
pnpm install
pnpm album             # tmp/promo/source/album.wav: three songs with uneven levels
node scripts/shots.mjs promo   # tmp/promo/shots: the real window, frame by frame, and the real sound of its A/B player
node --env-file=../../strdltn/.env scripts/make_voice_elevenlabs.mjs
pnpm render:draft      # half size, to look at
pnpm render            # tmp/promo/out/loudnalyzer-promo.mp4
pnpm render:vertical   # 9:16 for Reels and Shorts
```

`pnpm shots` needs a Release build of `LoudnalyzerTests`. It draws the window without a DAW, so no DAW is ever in the picture.

Sources, not in git, all in `tmp/promo/`: `source/jam.wav` (sound of the performance "Dark Cyber Jam"), `source/unbroken.wav`
("SIERRA VEINS - Unbroken - AlienMind Extended Club Mix v4", at 48 kHz and 16 bit), `source/bed.wav` (music under the voice), `source/tada-original.wav` (the old
Windows sound, 48 kHz; the album step brings it to the level of the voice), `source/cover.png` (the artwork, from the maintainer), `icon.png` and `icon-dark.png` (`doc/design/B_icon`), `fonts/`
(`doc/design/fonts`).

## The video of 0.3.0

Two minutes, 16 scenes, in `video/script-0.3.0.json`. Everything it needs is in `tmp/promo3/`, laid out like `tmp/promo/`.

```
cd video
pnpm shots             # tmp/promo3/shots, with report.pdf
node --env-file=../../strdltn/.env scripts/make_voice_elevenlabs.mjs promo3
pnpm render:3          # tmp/promo3/out/loudnalyzer-0.3.0.mp4
```

- `scripts/long_bed.py` makes the music long enough: it joins it to itself on the beat.
- The report is a real one, of an album with twelve songs: pages 1 and 6, in `shots/report/` as `0000.jpg` and `0001.jpg`.
  Any PDF tool makes them (pypdfium2, scale 2.4). `shots/report.pdf` is the one of the demo, with three songs.
- All corrections are on, as in a new installation. The levels next to the comparison are the ones the window shows.
- The pictures of the AI settings never hold a key or a model: `LoudnalyzerTests --video` empties the fields.
- Windows 7 comes last, after the address and two silent seconds. VST2 is one of the formats, not an old one.

## Decisions

- **Do not oversell.** Even loudness and small corrections. One line says that it does not master the album.
- **A against B is real.** The sound comes out of the plugin's own player, at one volume for both, with nothing else playing.
  The levels of the three songs were set apart for the demo. The end card says so.
- **Song titles are made up** for the picture of the export window.
- **The Windows 7 line is a joke for a friend** who tests the plugin there. Dry and sarcastic, no name, no logo of Microsoft.
- Any DAW: none is named or shown.
- `say` in `script.json` holds directions for the voice in brackets, like `[sarcastic]`. The caption comes from `voice`.
- Rendered videos stay in `tmp/promo/out`. The maintainer uploads them.
