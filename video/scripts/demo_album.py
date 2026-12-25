"""The album of the video: three pieces of the maintainer's own music, 20 s each, with silence between them.

Their levels are set apart on purpose, like songs mixed on different days. Everything the video then shows about them
is measured and corrected by the real plugin (scripts/shots.mjs). Needs numpy, and jam.wav, unbroken.wav and bed.wav in
tmp/promo/source (see doc/VIDEO.md).
"""
import pathlib
import wave

import numpy as np

RATE = 48000
SONG, GAP = 20.0, 1.5
# file, first second, gain in dB
SONGS = [("jam", 112.0, -9.0), ("unbroken", 222.2, 2.5), ("bed", 10.0, 4.0)]

source = pathlib.Path(__file__).resolve().parents[2] / "tmp" / "promo" / "source"


def read(name):
    with wave.open(str(source / f"{name}.wav")) as w:
        assert (w.getframerate(), w.getnchannels(), w.getsampwidth()) == (RATE, 2, 2), name
        return np.frombuffer(w.readframes(w.getnframes()), "<i2").reshape(-1, 2) / 32768.0


def write(name, a):
    with wave.open(str(source / f"{name}.wav"), "wb") as w:
        w.setnchannels(2)
        w.setsampwidth(2)
        w.setframerate(RATE)
        w.writeframes((np.clip(a, -1, 1) * 32767).astype("<i2").tobytes())


# For the Windows 7 line: up to a peak of -1 dB, as loud as the voice.
tada = read("tada-original")
write("tada", tada * 10 ** (-1 / 20) / np.abs(tada).max())

pieces = [np.zeros((RATE, 2))]
for name, start, gain in SONGS:
    a = read(name)[int(start * RATE):int((start + SONG) * RATE)] * 10 ** (gain / 20)
    fade_in, fade_out = int(0.02 * RATE), int(1.0 * RATE)
    a[:fade_in] *= np.linspace(0, 1, fade_in)[:, None]
    a[-fade_out:] *= np.linspace(1, 0, fade_out)[:, None]
    pieces += [a, np.zeros((int(GAP * RATE), 2))]
album = np.concatenate(pieces)
write("album", album)
print(f"album.wav {len(album) / RATE:.1f} s, {len(SONGS)} songs")
