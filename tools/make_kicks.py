#!/usr/bin/env python3
"""Writes the kick drums in plugin/samples.

808: recordings of a real TR-808 by Michael Fischer, CC0
     (https://github.com/tidalcycles/sounds-tr808-fischer). Only trimmed and levelled.
909: computed here after the 909's circuit (swept triangle, diode shaper, click, noise),
     because the free 909 recordings we found may not be sold along.

usage: make_kicks.py <folder of sounds-tr808-fischer>
"""
import pathlib, sys, wave
import numpy as np

RATE = 44100
OUT = pathlib.Path(__file__).resolve().parent.parent / "plugin" / "samples"


def level(x):
    """End where it has died away, fade the end, peak at -1 dB."""
    x = x - np.mean(x[-200:])
    loud = np.nonzero(np.abs(x) > 0.0015 * np.max(np.abs(x)))[0]
    first, last = max(0, loud[0] - 8), min(len(x), loud[-1] + 1)
    x = x[first:last].copy()
    n = min(len(x) // 4, 1200)
    x[-n:] *= np.linspace(1, 0, n) ** 2
    return x * (10 ** (-1 / 20) / np.max(np.abs(x)))


def write(name, x):
    with wave.open(str(OUT / name), "wb") as w:
        w.setnchannels(1); w.setsampwidth(2); w.setframerate(RATE)
        w.writeframes((np.clip(level(x), -1, 1) * 32767).astype("<i2").tobytes())


def read(path):
    with wave.open(str(path), "rb") as w:
        assert w.getframerate() == RATE and w.getsampwidth() == 2
        x = np.frombuffer(w.readframes(w.getnframes()), "<i2").astype(float) / 32768
        return x.reshape(-1, w.getnchannels()).mean(axis=1)


def kick909(tune, sweep, decay, attack, drive, seconds):
    n = int(RATE * seconds)
    t = np.arange(n) / RATE
    # Two time constants: the fast one is heard as the knock, the slow one as the fall.
    freq = tune * (1 + sweep * np.exp(-t / 0.007) + 0.55 * np.exp(-t / 0.045))
    phase = np.cumsum(freq) / RATE
    tri = 2 * np.abs(2 * ((phase + 0.25) % 1) - 1) - 1
    body = np.tanh(1.55 * tri) / np.tanh(1.55)                      # diodes round the triangle
    hold = 0.035
    amp = np.where(t < hold, 1.0, np.exp(-(t - hold) / decay))
    rng = np.random.default_rng(909)
    noise = rng.standard_normal(n)
    smooth = np.convolve(noise, np.hanning(9) / np.hanning(9).sum(), "same")
    click = np.exp(-t / 0.0011) * np.sin(2 * np.pi * 1900 * t) + 0.55 * smooth * np.exp(-t / 0.006)
    x = body * amp + attack * click
    return np.tanh(drive * x) / np.tanh(drive)


if __name__ == "__main__":
    src = pathlib.Path(sys.argv[1]) / "bd8"
    OUT.mkdir(parents=True, exist_ok=True)
    for name, f in {"kick808_kurz": "BD5025", "kick808_rund": "BD2550", "kick808_lang": "BD5010", "kick808_tief": "BD0075"}.items():
        write(name + ".wav", read(src / (f + ".WAV")))
    write("kick909_klassisch.wav", kick909(50, 4.2, 0.115, 0.42, 1.25, 1.0))
    write("kick909_kurz.wav", kick909(54, 4.6, 0.060, 0.50, 1.2, 0.6))
    write("kick909_lang.wav", kick909(47, 4.0, 0.230, 0.36, 1.3, 1.8))
    write("kick909_hart.wav", kick909(52, 5.2, 0.130, 0.70, 3.2, 1.1))
