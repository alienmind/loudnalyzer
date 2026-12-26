# Design assets

The Loudnalyzer logo, made from the brief in [LOGO_PROMPT.md](../LOGO_PROMPT.md). The chosen
concept is the first one: three waveforms of different heights, each with its own shape, on one
shared target line. Delivered on 2026-12-24 as `Loudnalyzer_Logo_Assets.zip` and unpacked here.
The zip itself is not in git.

## Colours

| Colour | Hex | Use |
|---|---|---|
| Night | `#0B0E14` | Background |
| Cyan | `#5FD4E6` | Main colour, "Loud" |
| Amber | `#FFB454` | Accent, the parts being adjusted |
| Silver white | `#E6EAF2` | Brackets, "nalyzer" |
| White | `#FFFFFF` | One-colour version |

No red, pink or magenta: in this product red means "too loud".

## Wordmark

"Loudnalyzer", one word, no space or hyphen, "Loud" in cyan and "nalyzer" in silver white. Under it
`VST3 | AU | AAX` and `ALBUM LOUDNESS PLUGIN`. Fonts named by the designer: Rubik Bold for the
wordmark, Inter Regular for text, DM Sans Medium for accents.

## Files

### A_main_logo

| File | What it is |
|---|---|
| `loudnalyzer_main_logo_2720x1530.png` | Main logo, 16:9, on `#0B0E14` |

### B_icon

| File | What it is |
|---|---|
| `loudnalyzer_icon_dark_1024x1024.png` | Icon without text, dark background |
| `loudnalyzer_icon_transparent_1024x1024.png` | Icon without text, transparent |

### C_header_lockup

Icon on the left, wordmark on the right, transparent.

| File | What it is |
|---|---|
| `loudnalyzer_header_lockup_transparent_full.png` | Master, 4096x1024, soft glow |
| `loudnalyzer_header_lockup_transparent_cropped.png` | The same, cropped to the content, 3805x942 |
| `loudnalyzer_header_lockup_24px.png` | 96x24, for a plugin header |
| `loudnalyzer_header_lockup_48px@2x.png` | 192x48, for 200% displays |
| `loudnalyzer_header_lockup_96px@4x.png` | 384x96, for 400% displays |

The three small ones are drawn from the vectors without glow, so they stay readable.

### D_monochrome_white

Pure white on transparent, no glow.

| File | What it is |
|---|---|
| `loudnalyzer_icon_white_transparent_1024x1024.png` | Icon |
| `loudnalyzer_lockup_white_transparent_full.png` | Lockup, 4096x1024 |
| `loudnalyzer_lockup_white_transparent_cropped.png` | Meant to be the cropped lockup, see below |
| `loudnalyzer_lockup_white_24px.png` | Lockup, 96x24 |
| `loudnalyzer_lockup_white_48px@2x.png` | Lockup, 192x48 |

### E_vectors_svg

| File | What it is |
|---|---|
| `loudnalyzer-icon.svg` | Icon, transparent, with glow |
| `loudnalyzer-icon-dark.svg` | Icon on `#0B0E14`, with glow |
| `loudnalyzer-icon-white.svg` | Icon, white, no glow |
| `loudnalyzer-lockup.svg` | Lockup, with glow |
| `loudnalyzer-lockup-white.svg` | Lockup, white, no glow |

The wordmark is drawn as paths, so Rubik does not have to be installed to open the files or to
embed them in a plugin.

`README.txt` is the designer's own short guide.

## Checked on delivery

- Sizes, colours and transparency are as described, with one exception: the white "cropped" lockup
  is byte for byte the "full" one. It still has to be cropped.
- The icon has 21 bars; the brief asked for 7 at most. At 32x32 and in the 24 px lockup the bars
  run together into three shapes. It still reads, but a simpler small icon would be sharper.
- The glow in the SVG files is a filter (`feGaussianBlur`). Check that the renderer supports it
  before using them; the white ones have none.
- In the PNG files some bars blend cyan into amber. In the SVG files every bar is one plain colour.

## Where it is used

| File | Made from | Used by |
|---|---|---|
| `doc/logo.jpg` (1600x900) | The main logo | `README.md`, `doc/ABOUT.md`, the card on www.alienmind.eu |
| `Source/Theme.cpp` | `E_vectors_svg/loudnalyzer-lockup.svg`, `loudnalyzer-icon.svg`, `fonts/` | The plugin window. JUCE draws the SVG without the glow |

## In the plugin window

`Source/Theme.h` is the only place with colours, fonts and controls.

- Cyan is the sound, amber is what Loudnalyzer changes or wants changed, red means too loud. Only two buttons at the top stand out: green writes the result, red throws the measurement away.
- The album view uses the bars and the shared target line of the logo, the selected song its brackets.
- `fonts/` holds Inter in three weights: Latin characters only, digits of equal width, under the
  SIL Open Font License (`fonts/OFL.txt`). Rubik is only in the wordmark, as paths. DM Sans is not used.
