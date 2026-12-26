#!/usr/bin/env python3
"""Writes the drums (plugin/samples) and the recorded instruments (plugin/samples/instruments).

808:          recordings of a real TR-808 by Michael Fischer, CC0
              (https://github.com/tidalcycles/sounds-tr808-fischer). Only trimmed and levelled.
909:          computed here after the 909's circuit (kick: swept triangle, diode shaper, click, noise;
              hats and clap: noise and square waves through filters), because the free 909 recordings
              we found may not be sold along.
Acoustic drums and instruments:
              Versilian Community Sample Library, CC0 (https://github.com/sgossner/VCSL). Trimmed,
              tuned, levelled, held notes looped. Every instrument is one Ogg file with its recordings
              one after the other and an entry in instruments.json.

usage: make_samples.py <clone of sounds-tr808-fischer> <clone of VCSL>       (needs numpy, git, ffmpeg)
"""
import io, json, pathlib, subprocess, sys, tempfile, wave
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


def band(x, low, high):
    """Keep low..high Hz, soft edges."""
    f = np.fft.rfftfreq(len(x), 1 / RATE)
    keep = 1 / (1 + (low / np.maximum(f, 1)) ** 6) / (1 + (f / high) ** 8)
    return np.fft.irfft(np.fft.rfft(x) * np.sqrt(keep), len(x))


def hat909(seconds, decay):
    n = int(RATE * (seconds + 0.1))
    t = np.arange(n) / RATE
    metal = sum(np.sign(np.sin(2 * np.pi * f * t)) for f in (263, 400, 421, 474, 587, 845)) / 6
    noise = np.random.default_rng(42).standard_normal(n) * 0.5
    x = band(metal * 0.8 + noise, 6500, 15500)
    return (x * (np.exp(-t / decay) + 0.5 * np.exp(-t / 0.004)))[: int(RATE * seconds)]


def clap909():
    n = int(RATE * 0.5)
    t = np.arange(n) / RATE
    x = band(np.random.default_rng(39).standard_normal(n), 900, 3800)
    amp = 0.55 * np.exp(-t / 0.085) * (t > 0.028)
    for at in (0.0, 0.010, 0.020, 0.030):                           # three quick hands and the room
        amp += np.where(t >= at, np.exp(-(t - at) / 0.0035), 0)
    return np.tanh(1.8 * x * amp)


def recording(repo, path):
    """Left channel of a file in the clone, at 44.1 kHz."""
    data = subprocess.run(["git", "-C", repo, "show", "HEAD:" + path], capture_output=True, check=True).stdout
    raw = subprocess.run(["ffmpeg", "-v", "error", "-i", "-", "-af", "pan=mono|c0=c0", "-ar", str(RATE), "-f", "f32le", "-"],
                         input=data, capture_output=True, check=True).stdout
    return np.frombuffer(raw, "<f4").astype(float)


NAMES = {"C": 0, "C#": 1, "D": 2, "D#": 3, "E": 4, "F": 5, "F#": 6, "G": 7, "G#": 8, "A": 9, "A#": 10, "B": 11}


def midi(name):
    return NAMES[name[:-1].upper()] + 12 * (int(name[-1]) + 1)


def tuning(x, note):
    """The exact pitch near a note, from the phase drift of the strongest low partial."""
    best = (0, note)
    y = x[int(0.12 * RATE): int(1.1 * RATE)]
    size = 1 << 17
    spec = np.abs(np.fft.rfft(y * np.hanning(len(y)), size))
    freq = np.arange(len(spec)) * RATE / size
    for part in (1, 2):
        f = 440 * 2 ** ((note - 69) / 12) * part
        near = (freq > f * 2 ** (-0.6 / 12)) & (freq < f * 2 ** (0.6 / 12))
        k = np.flatnonzero(near)[np.argmax(spec[near])]
        if spec[k] > 2 * best[0]:
            best = (spec[k], 69 + 12 * np.log2(freq[k] / part / 440))
    return best[1], best[0] / spec.max()


def looped(x, root):
    """Held notes: a stretch that repeats without a seam."""
    period = RATE / (440 * 2 ** ((root - 69) / 12))
    a, fade = int(0.9 * RATE), int(0.4 * RATE)
    b0 = min(len(x) - fade // 2, a + int(1.6 * RATE)) - int(8 * period)
    ref, best = x[a - fade: a], (-2, b0)
    for b in range(b0 - int(20 * period), b0 + int(6 * period)):
        w = x[b - fade: b]
        c = np.dot(ref, w) / (np.linalg.norm(ref) * np.linalg.norm(w) + 1e-9)
        if c > best[0]:
            best = (c, b)
    b = best[1]
    t = np.linspace(0, 1, fade)
    keep = np.sqrt(1 - t) if best[0] < 0.5 else 1 - t
    y = x[: b + 8].copy()
    y[b - fade: b] = x[b - fade: b] * keep + ref * (np.sqrt(t) if best[0] < 0.5 else t)
    y[b: b + 8] = y[a: a + 8]
    return y, a, b


IDIO, STRUCK = "Idiophones/", "Idiophones/Struck Idiophones/"
# id, name, folder, file name with {} for the note, notes, seconds (0 = looped), octave shift of the names
INSTRUMENTS = [
    ("fluegel", "Flügel", "Chordophones/Zithers/Grand Piano, Steinway B/Sus/", "JHPiano_Sus_Close_{}_vl3_rr1.wav", "E1 C2 G#2 E3 C4 G#4 E5 C6", 4.0, 0),
    ("harfe", "Harfe", "Chordophones/Composite Chordophones/Concert Harp/", "KSHarp_{}_mf1.wav", "D2 A2 E3 B3 F4 C5 G5 D6", 3.0, 0),
    ("marimba", "Marimba", STRUCK + "Marimba/", "Marimba_hit_Outrigger_{}_med_01.wav", "F1 C2 G2 F3 C4 G4 F5 C6", 1.6, 0),
    ("vibraphon", "Vibraphon", STRUCK + "Vibraphone/Soft Mallets/", "Vibes_soft_{}_v2_rr1_Main.wav", "F2 C3 G3 D4 A4 E5", 3.0, 0),
    ("handglocken", "Handglocken", STRUCK + "Hand Chimes/", "sus_{}_r01_main.wav", "C3 F#3 C4 F#4 C5 F#5 C6", 3.0, 0),
    ("roehrenglocken", "Röhrenglocken", STRUCK + "Tubular Bells 1/", "chimes_{}_{v}.wav", "C3 E3 G#3 C4 E4", 3.5, 1),
    ("kalimba", "Kalimba", IDIO + "Plucked Idiophones/Kalimba, Kenya/", "Mbira6_Normal_MainSpirit_{}_{v}_vl3_rr2.wav", "B2 D#3 G#3 C#4 F#4 B4", 1.8, 0),
    ("zither", "Dan-Tranh-Zither", "Chordophones/Zithers/Dan Tranh/Normal/", "{}_f_1.wav", "B1 D#2 G#2 C#3 F#3 B3 F#4 B4", 2.6, 0),
    ("glasharfe", "Glasharfe", IDIO + "Friction Idiophones/Wine Glasses/Sustains/Slow/", "{v}_Main.wav", "D#4 F#4 A#4 D5", 0, 0),
    ("orgel", "Pfeifenorgel", "Aerophones/Edge-blown Aerophones/Pipe Organ/Quiet/", "NT5_Man3Quiet_{}_rr1.wav", "C1 F#1 C2 F#2 C3 F#3 C4 F#4 C5 F#5", 0, 0),
    ("streichpsalter", "Streichpsalter", "Chordophones/Zithers/Psaltery, Bowed and Plucked/LongBow/", "BowedPsaltery_{}_Main_LongBow_{v}.wav", "A#3 D4 F#4 A#4 D5 F#5", 0, 0),
    ("fm-piano", "FM-Piano", "Electrophones/TX81Z/FM Piano/", "FMPiano_{}_vl2.wav", "C1 G#1 E2 C3 G#3 E4 C5 G#5", 3.0, 0),
    ("saxofon", "Saxofon", "Aerophones/Reed Aerophones/Tenor Saxophone/Non-Vibrato/", "BrettTenor_NV_Main_{}_vl2_rr1.wav", "A#1 E2 A#2 E3 A#3 E4 A#4", 0, 0),
    ("gestrichen", "Gestrichenes Vibraphon", STRUCK + "Vibraphone/Bowed/", "Vibes_bowed_{}_rr1_Main.wav", "A2 E3 G3 D4 A4 E5", 0, 0),
]
EXTRA = {   # what else differs in the file names
    ("roehrenglocken", "C3"): "f_rr1", ("roehrenglocken", "E3"): "ff_rr2", ("roehrenglocken", "G#3"): "ff_rr1", ("roehrenglocken", "C4"): "ff_rr2", ("roehrenglocken", "E4"): "ff_rr2",
    ("kalimba", "B2"): "k8", ("kalimba", "D#3"): "k6", ("kalimba", "G#3"): "k4", ("kalimba", "C#4"): "k2", ("kalimba", "F#4"): "k14", ("kalimba", "B4"): "k15",
    ("glasharfe", "D#4"): "glass1_D#4_Slow_1", ("glasharfe", "F#4"): "glass2_F#4_Slow_1", ("glasharfe", "A#4"): "glass3_A#4_Slow_1", ("glasharfe", "D5"): "glass4_D5_Slow_2",
    ("streichpsalter", "A#3"): "rr2", ("streichpsalter", "D4"): "rr1", ("streichpsalter", "F#4"): "rr1", ("streichpsalter", "A#4"): "rr2", ("streichpsalter", "D5"): "rr2", ("streichpsalter", "F#5"): "rr2",
}


def instruments(vcsl):
    out = OUT / "instruments"
    out.mkdir(parents=True, exist_ok=True)
    table = []
    for id, name, folder, pattern, notes, seconds, octave in INSTRUMENTS:
        pieces, zones, at = [], [], 0
        for n in notes.split():
            x = recording(vcsl, folder + pattern.replace("{}", n).replace("{v}", EXTRA.get((id, n), "")))
            loud = np.abs(x) > 0.02 * np.abs(x).max()
            x = x[max(0, np.flatnonzero(loud)[0] - 60):]
            note = midi(n) + 12 * octave
            root, sure = tuning(x, note)
            zone = {"root": round(float(root), 3), "at": at}
            if seconds == 0:
                x, a, b = looped(x, root)
                zone |= {"loopA": a, "loopB": b}
            else:
                x = x[: int(seconds * RATE)].copy()
                k = min(len(x), int(0.4 * RATE))
                x[-k:] *= np.linspace(1, 0, k) ** 1.5
            x[:40] *= np.linspace(0, 1, 40)
            rms = np.sqrt(np.mean(x[: int(0.6 * RATE)] ** 2))
            x *= min(0.11 / rms, 0.95 / np.abs(x).max())
            zone["size"] = len(x)
            print(f"{id:15} {n:4} root {root:7.2f} ({root - note:+.2f}, {sure:.2f}) {len(x) / RATE:.1f} s", "loop" if seconds == 0 else "")
            pieces += [x, np.zeros(2048)]
            at += len(x) + 2048
            zones.append(zone)
        pcm = (np.concatenate(pieces) * 32767).astype("<i2").tobytes()
        subprocess.run(["ffmpeg", "-v", "error", "-y", "-f", "s16le", "-ar", str(RATE), "-ac", "1", "-i", "-", "-c:a", "libvorbis", "-q:a", "5",
                        "-map_metadata", "-1", "-fflags", "+bitexact", "-flags:a", "+bitexact", str(out / (id.replace("-", "_") + ".ogg"))], input=pcm, check=True)
        table.append({"id": id, "name": name, "zones": zones})
    (out / "instruments.json").write_text(json.dumps(table, ensure_ascii=False, indent=1) + "\n", encoding="utf-8")


if __name__ == "__main__":
    tr808, vcsl = pathlib.Path(sys.argv[1]), sys.argv[2]
    OUT.mkdir(parents=True, exist_ok=True)
    for name, f in {"kick808_kurz": "BD5025", "kick808_rund": "BD2550", "kick808_lang": "BD5010", "kick808_tief": "BD0075"}.items():
        write(name + ".wav", read(tr808 / "bd8" / (f + ".WAV")))
    write("kick909_klassisch.wav", kick909(50, 4.2, 0.115, 0.42, 1.25, 1.0))
    write("kick909_kurz.wav", kick909(54, 4.6, 0.060, 0.50, 1.2, 0.6))
    write("kick909_lang.wav", kick909(47, 4.0, 0.230, 0.36, 1.3, 1.8))
    write("kick909_hart.wav", kick909(52, 5.2, 0.130, 0.70, 3.2, 1.1))
    for name, f in {"hat808_zu": "hc8/HC00", "hat808_auf": "oh8/OH25", "shaker808": "ma8/MA", "clap808": "cp8/CP"}.items():
        write(name + ".wav", read(tr808 / (f + ".WAV")))
    write("hat909_zu.wav", hat909(0.12, 0.022))
    write("hat909_auf.wav", hat909(0.7, 0.16))
    write("clap909.wav", clap909())
    drum = STRUCK
    for name, (f, seconds) in {"hatbecken_zu": ("Hi-Hat Cymbal/HiHat_HitC_v3_rr1_Mid.wav", 0.25), "hatbecken_auf": ("Hi-Hat Cymbal/HiHat_HitLoose_rr1_Mid.wav", 1.0),
                               "shaker_klein": ("Shaker, Small/Mid_ShakerHighFaster_Down_rr1.wav", 0.25), "shaker_gross": ("Shaker, Large/LShaker_Hit_rr1_Mid.wav", 0.3),
                               "shaker_cabasa": ("Cabasa/Cabasa1_Hit_rr1_Mid.wav", 0.3), "clap_haende": ("Claps/Clap_rr2.wav", 0.5)}.items():
        x = recording(vcsl, drum + f)
        x = x[max(0, np.flatnonzero(np.abs(x) > 0.05 * np.abs(x).max())[0] - 60):][: int(seconds * RATE)]
        write(name + ".wav", x)
    instruments(vcsl)
