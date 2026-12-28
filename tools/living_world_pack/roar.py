#!/usr/bin/env python3
"""Writes roar.wav, the sound of the tornado: 14 seconds of shaped noise that loop without a seam.

    python3 tools/living_world_pack/roar.py <roar.wav>
"""
import sys
import wave

import numpy as np

RATE, SECONDS = 22050, 14
# level (dB) around each frequency (Hz): a low rumble, a howl near 400 Hz and little hiss
SHAPE = [(15, -30), (25, -18), (40, -17), (63, -17), (100, -19), (160, -20.5), (250, -22), (400, -21.5), (630, -24), (1000, -27.5),
         (1600, -30), (2500, -33), (4000, -40), (6300, -47), (10000, -54)]


def noise(rng, n, low, high):
    """Noise of one band that repeats after n samples."""
    f = np.fft.rfftfreq(n, 1 / RATE)
    s = (rng.normal(size=f.size) + 1j * rng.normal(size=f.size)) * ((f >= low) & (f < high))
    x = np.fft.irfft(s, n)
    return x / x.std()


def main():
    rng, n = np.random.default_rng(1967), RATE * SECONDS
    f = np.fft.rfftfreq(n, 1 / RATE)
    level = np.interp(np.log(np.maximum(f, 1)), np.log([a for a, _ in SHAPE]), [b for _, b in SHAPE])
    # the levels are of third-octave bands: noise of even power a hertz loses what a band is wider
    gain = 10 ** (level / 20) / np.sqrt(np.maximum(f, 15))
    low, high = (np.fft.irfft(np.fft.rfft(noise(rng, n, 1, RATE)) * gain * m, n) for m in (f < 200, f >= 200))
    # the rumble and the howl swell each in its own time
    x = low / low.std() * (1 + 0.22 * noise(rng, n, 0.07, 0.8)) + 0.75 * high / high.std() * (1 + 0.28 * noise(rng, n, 0.07, 1.6))
    x = np.tanh(x / x.std() * 0.36)
    with wave.open(sys.argv[1], "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(RATE)
        w.writeframes((x * 0.93 * 32767).astype("<i2").tobytes())


main()
