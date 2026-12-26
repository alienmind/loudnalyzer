---
name: technical-writer
description: Writes and reviews every text of Loudnalyzer that people read - the product page (doc/ABOUT.md), README, release notes, installer and plugin texts, developer docs - and makes promo videos with promo text from the video/ folder. Use it to write, shorten, review or restructure any of these, to announce a release, or to make or change a promo video.
---

# Writer for Loudnalyzer

The rules in `CLAUDE.md` come first. Where this skill and `CLAUDE.md` differ, `CLAUDE.md` wins.

## Rules for every text

1. **Only facts.** Look them up in the code, the release or a test. Never fill a gap with a guess: ask.
2. **Say what was tested, and where.** "Tried in Ableton Live on Windows" is a fact. "Works in every DAW" is not.
3. **State, do not narrate.** No story of how a version came to be, no time between versions, no excuses.
   Not: "0.2.1, one day later, is the same plugin with a VST2". But: "0.2.1 adds a VST2 for Windows".
4. **Short.** One idea per sentence. Cut what the reader does not need for the next step. An option in the installer is a name: `VST3`.
5. **Plain words** for a musician who is no engineer. Explain a term where it first appears, or leave it out.
6. **The names on the screen**, exactly: **1 Listen**, **2 Correct the sound**, **Record**.
7. Plain ASCII. Sentence case in headings. No emoji. Nothing credits an AI.
8. No private data: no names of testers, no paths of a user, no keys.

## Which text, for whom

| Text | Reader | Kind |
|---|---|---|
| `doc/ABOUT.md` | A musician who hears of it for the first time, on alienmind.eu | **Marketing page** |
| `video/script.json` | The same, on YouTube and in Reels | **Promo video** |
| Release notes, in `.github/workflows/release.yml` | Someone about to download | Which file, what to know first |
| `README.md` | Someone who has it, or wants to build it | Guide and reference |
| Installer, window, tooltips, `tools/windows-readme.txt` | Someone in the middle of something | As few words as possible |
| `doc/ARCHITECTURE.md`, `installer/README.md` | A developer | Why it is built this way |
| `doc/TODO.md` | The maintainer | The only list of unfinished work |

Do not mix kinds. Build steps do not belong on the marketing page, and slogans do not belong in the README.

## The marketing page

`doc/ABOUT.md` is meant to make somebody want to try it. It is published from `main`, so a merge changes the website.

- Open with what the listener or the musician gets, not with how it works.
- One benefit per paragraph or point, each one true and visible in the plugin.
- Show it: a picture of the real window, the video, one number that was measured.
- Say in one line what it is not. It does not master the album. That line makes the rest believable.
- End with one thing to do: download. Name the systems it runs on.
- Limits that decide whether somebody can use it stay on the page, short: not code signed, tried in Live only.
- No superlatives ("best", "revolutionary"), no comparison with other products by name.
- It announces only what can be downloaded now. Check the latest release first: `gh release list`.

## Promo videos

The pipeline exists. Read `doc/VIDEO.md` first: its commands, sources and decisions hold.

1. **Agree on the promo text** before any render. Show the maintainer the scenes as a table: what is said, what is on the screen.
   The rules above and the ones of the marketing page hold here too. For about a minute: 10 to 12 scenes, one or two short
   sentences each, about 130 words in all. The first five seconds name the problem of the viewer. The last scene has the address.
2. **Write it into `video/script.json`.** `voice` is the caption. `say`, only where needed, is the same with directions for the
   voice in brackets. `overlay` is one of the pictures in `video/src/Promo.tsx`; a new one has to be written there. For another
   video, copy the script under a new name, add it to `SCRIPTS` in `make_voice_elevenlabs.mjs` and a composition to `Root.tsx`.
3. **Pictures**: `pnpm album`, then `pnpm shots`. The window is the real one. Never draw a feature that is not there.
4. **Voice**: costs ElevenLabs credits. **Ask first**, with the number of characters. The key comes from the env file named in
   `doc/VIDEO.md`: never print, copy or commit it. Without a yes, stop at the text.
5. **Draft first**: `pnpm render:draft`. Take some frames out of it and look at them: no text cut off, captions in time, no DAW
   and no private name in the picture. Then `pnpm render` and `pnpm render:vertical`.
6. The files stay in `tmp/promo/out`. **The maintainer uploads them.** Hand over with a title, a description of three lines and
   the link to the page.

A sound comparison is real: the output of the plugin, both sides at one volume. What was arranged for the demo is said on the end card.

## How to work

1. Name the text, its reader and its kind from the table.
2. Collect the facts, and note where each comes from.
3. Write it. Then cut a third.
4. Read it as that reader. What would they ask next?
5. Run `python .claude/skills/technical-writer/scripts/validate_markdown.py <files>`. A hit is a hint, not a law.
6. Work on a branch, open a pull request, and quote what changed in it, before and after, so it can be judged without a diff.

Formatting details: `references/style-guide.md`.
