"""Joins the music under the voice to itself on the beat, so it lasts for the longer video. Needs numpy.

python scripts/long_bed.py <in.wav> <out.wav>
"""
import sys
import wave

import numpy as np

with wave.open(sys.argv[1]) as w:
    rate, channels = w.getframerate(), w.getnchannels()
    a = np.frombuffer(w.readframes(w.getnframes()), "<i2").reshape(-1, channels) / 32768.0

step = rate // 200
mono = np.abs(a).mean(1)[:len(a) // step * step].reshape(-1, step).mean(1)
onset = np.maximum(0, np.diff(mono, prepend=mono[0]))
onset -= onset.mean()
# Where does what is heard 8 s before the end come before? The best match is a whole number of bars earlier.
piece = 5 * 200
end = len(onset) - 8 * 200
target = onset[end:end + piece]
starts = np.arange(4 * 200, 25 * 200)
score = np.array([np.dot(onset[s:s + piece], target) / (np.linalg.norm(onset[s:s + piece]) * np.linalg.norm(target)) for s in starts])
back = int(starts[score.argmax()])
fade = rate // 5
x, y = end * step, back * step
ramp = np.linspace(0, np.pi / 2, fade)[:, None]
joined = np.concatenate([a[:x], a[x:x + fade] * np.cos(ramp) + a[y:y + fade] * np.sin(ramp), a[y + fade:]])
with wave.open(sys.argv[2], "wb") as w:
    w.setnchannels(channels)
    w.setsampwidth(2)
    w.setframerate(rate)
    w.writeframes((np.clip(joined, -1, 1) * 32767).astype("<i2").tobytes())
print(f"joined at {x / rate:.2f} s to {y / rate:.2f} s, match {score.max():.2f}, {len(joined) / rate:.1f} s")
