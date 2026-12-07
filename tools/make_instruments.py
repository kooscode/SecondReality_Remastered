#!/usr/bin/env python3
# SPDX-License-Identifier: Unlicense
# SPDX-FileCopyrightText: 2026 Second Reality Remastered contributors
"""Synthesises the remastered score's new instruments into assets/instruments/ (src/audio/instruments.cpp plays them in
place of the 1993 samples): 48 kHz, 16-bit, mono WAV files, a sustained one with its loop in a sampler chunk.

usage: make_instruments.py [OUTPUT_FOLDER]   (default: assets/instruments beside this tool's folder)

Plain Python, no packages: each instrument is drawn sample by sample from oscillators, noise and the Audio EQ Cookbook's
filters (R. Bristow-Johnson), with a fixed random seed, so the files come out the same on every run. They are this
project's own, under its licence (Unlicense).

Each is shaped to the 1993 instrument it replaces (its balance of lows, mids and highs over its first second), so the
score keeps its character with the 8-bit grain gone and the highs the 1993 samples could not hold:

    hall_drum.wav     Skaven's hall drum
    march_snare.wav   Skaven's march snare
    string_bass.wav   Skaven's string bass, a loop of 64 cycles at 57.76 Hz
    crash.wav         Skaven's big cymbal
    techno_kick.wav   Purple Motion's kick (as heard at C-5)
    snap_snare.wav    Purple Motion's backbeat snare layer (at C-5)
    hi_hat.wav        Purple Motion's hi-hat (at C-4)
"""
import math
import os
import random
import struct
import sys

RATE = 48000
TAU = 2.0 * math.pi


# --- Building blocks

class Biquad:
    """A filter of the Audio EQ Cookbook: kind is lowpass, highpass, bandpass (0 dB peak) or peaking."""

    def __init__(self, kind, frequency, q=0.7071, gain_db=0.0):
        w = TAU * frequency / RATE
        cos_w, alpha = math.cos(w), math.sin(w) / (2.0 * q)
        a = 10.0 ** (gain_db / 40.0)
        if kind == "lowpass":
            b = ((1 - cos_w) / 2, 1 - cos_w, (1 - cos_w) / 2)
            den = (1 + alpha, -2 * cos_w, 1 - alpha)
        elif kind == "highpass":
            b = ((1 + cos_w) / 2, -(1 + cos_w), (1 + cos_w) / 2)
            den = (1 + alpha, -2 * cos_w, 1 - alpha)
        elif kind == "bandpass":
            b = (alpha, 0.0, -alpha)
            den = (1 + alpha, -2 * cos_w, 1 - alpha)
        else:
            b = (1 + alpha * a, -2 * cos_w, 1 - alpha * a)
            den = (1 + alpha / a, -2 * cos_w, 1 - alpha / a)
        self.b0, self.b1, self.b2 = (value / den[0] for value in b)
        self.a1, self.a2 = den[1] / den[0], den[2] / den[0]
        self.x1 = self.x2 = self.y1 = self.y2 = 0.0

    def __call__(self, x):
        y = self.b0 * x + self.b1 * self.x1 + self.b2 * self.x2 - self.a1 * self.y1 - self.a2 * self.y2
        self.x2, self.x1, self.y2, self.y1 = self.x1, x, self.y1, y
        return y


def chain(*filters):
    def run(x):
        for stage in filters:
            x = stage(x)
        return x
    return run


def decay(t, seconds):
    return math.exp(-t / seconds)


def attack(t, seconds):
    return min(1.0, t / seconds) if seconds > 0 else 1.0


def saturate(x, drive):
    return math.tanh(drive * x) / math.tanh(drive)


def normalise(samples, peak=0.89):
    top = max(abs(value) for value in samples) or 1.0
    return [value * peak / top for value in samples]


def fade_tail(samples, seconds=0.02):
    count = min(len(samples), int(seconds * RATE))
    for index in range(count):
        samples[len(samples) - count + index] *= 1.0 - (index + 1) / count
    return samples


def write_wav(path, samples, loop=None):
    """16-bit mono at RATE; loop = (first, last + 1) goes into a sampler chunk."""
    data = struct.pack(f"<{len(samples)}h", *(max(-32768, min(32767, round(value * 32767.0))) for value in samples))
    chunks = [b"fmt " + struct.pack("<IHHIIHH", 16, 1, 1, RATE, RATE * 2, 2, 16), b"data" + struct.pack("<I", len(data)) + data]
    if loop is not None:
        sampler = struct.pack("<9I", 0, 0, round(1e9 / RATE), 60, 0, 0, 0, 1, 0)
        sampler += struct.pack("<6I", 0, 0, loop[0], loop[1] - 1, 0, 0)
        chunks.append(b"smpl" + struct.pack("<I", len(sampler)) + sampler)
    body = b"WAVE" + b"".join(chunks)
    with open(path, "wb") as file:
        file.write(b"RIFF" + struct.pack("<I", len(body)) + body)


def render(seconds, sample_at):
    return [sample_at(index / RATE) for index in range(int(seconds * RATE))]


# --- Skaven's orchestral percussion and bass

def hall_drum():
    """A big drum in a hall: a body that falls from 190 to 95 Hz, a second mode above it, the beater's slap, the skin's
    mid-range noise and a short dark room tail, balanced like the 1993 reverbed hall drum but without its grain."""
    noise = random.Random(10)
    slap = chain(Biquad("bandpass", 3400.0, 0.9), Biquad("peaking", 1200.0, 0.8, 4.0))
    skin = chain(Biquad("highpass", 300.0), Biquad("lowpass", 2000.0))
    room = chain(Biquad("highpass", 60.0), Biquad("lowpass", 1400.0))
    phase = [0.0, 0.0]

    def sample(t):
        frequency = 95.0 + 95.0 * decay(t, 0.035)
        phase[0] += TAU * frequency / RATE
        phase[1] += TAU * frequency * 1.6 / RATE
        body = 0.6 * math.sin(phase[0]) * (0.7 * decay(t, 0.18) + 0.3 * decay(t, 0.6)) * attack(t, 0.001)
        mode = 0.2 * math.sin(phase[1]) * decay(t, 0.12)
        white = noise.uniform(-1.0, 1.0)
        hit = 1.8 * slap(white) * decay(t, 0.018) + 0.5 * skin(white) * decay(t, 0.09)
        tail = 0.35 * room(white) * attack(t, 0.01) * decay(t, 0.5)
        return saturate(body + mode + hit + tail, 1.3)

    return fade_tail(normalise(render(1.5, sample)), 0.1)


def march_snare():
    """A march snare: a thump and two drum-head modes, the wires' noise, the stick's crack and the shell's ring."""
    noise = random.Random(11)
    wires = chain(Biquad("highpass", 900.0), Biquad("lowpass", 8000.0), Biquad("peaking", 3500.0, 1.0, 3.0))
    shell = chain(Biquad("highpass", 300.0), Biquad("lowpass", 1500.0))
    crack = Biquad("highpass", 2000.0)
    phase = [0.0, 0.0, 0.0]

    def sample(t):
        phase[0] += TAU * (175.0 + 55.0 * decay(t, 0.008)) / RATE
        phase[1] += TAU * 290.0 / RATE
        phase[2] += TAU * 110.0 / RATE
        heads = (0.7 * math.sin(phase[0]) + 0.4 * math.sin(phase[1])) * decay(t, 0.07) + 0.4 * math.sin(phase[2]) * decay(t, 0.05)
        white = noise.uniform(-1.0, 1.0)
        rattle = 0.55 * wires(white) * attack(t, 0.0008) * (0.7 * decay(t, 0.07) + 0.3 * decay(t, 0.16))
        ring = 0.25 * shell(white) * decay(t, 0.12)
        return saturate(heads + rattle + ring + 0.4 * crack(white) * decay(t, 0.003), 1.4)

    return fade_tail(normalise(render(0.7, sample)))


def string_bass():
    """A loop of 64 cycles of 831 samples (57.76 Hz at 48 kHz): sawtooth harmonics shaped like a bowed bass's body,
    each a pair of partials a cycle apart over the loop, so the tone moves like a section without breaking the loop."""
    period, cycles = 831, 64
    length = period * cycles
    harmonics = random.Random(12)
    partials = []
    fundamental = RATE / period
    for n in range(1, 200):
        frequency = n * fundamental
        if frequency > 9000.0:
            break
        # A sawtooth's 1/n, rolled off gently above 900 Hz, with the wood's resonance near 250 Hz.
        roll = 1.0 / math.sqrt(1.0 + (frequency / 900.0) ** 2)
        resonance = 1.0 + 0.8 * math.exp(-((math.log2(frequency / 250.0)) ** 2) / 0.3)
        amplitude = roll * resonance / n
        spread = harmonics.choice((-1, 1))
        partials.append((n * cycles, amplitude * 0.62, harmonics.uniform(0, TAU)))
        partials.append((n * cycles + spread, amplitude * 0.38, harmonics.uniform(0, TAU)))
    samples = [0.0] * length
    for cycles_in_loop, amplitude, offset in partials:
        step = TAU * cycles_in_loop / length
        for index in range(length):
            samples[index] += amplitude * math.sin(step * index + offset)
    return normalise(samples, 0.85), (0, length)


def crash():
    """A big cymbal: 110 inharmonic partials, the high ones ringing shorter, over a gong-like low body (the 1993 hit
    was mixed with one), and shimmering noise."""
    noise = random.Random(13)
    partials = []
    for index in range(110):
        low = index < 25
        frequency = math.exp(noise.uniform(math.log(90.0), math.log(400.0))) if low else math.exp(noise.uniform(math.log(500.0), math.log(9000.0)))
        length = (1.6 if low else 2.6 * (1200.0 / frequency) ** 0.35)
        level = noise.uniform(0.4, 1.0) * (1.3 if low else 1.0 / (frequency / 500.0) ** 0.15)
        partials.append((TAU * frequency / RATE, level, length, noise.uniform(0, TAU)))
    shimmer = chain(Biquad("highpass", 2500.0), Biquad("lowpass", 9000.0))
    samples = []
    for index in range(int(3.0 * RATE)):
        t = index / RATE
        tone = 0.0
        for step, amplitude, length, offset in partials:
            tone += amplitude * math.sin(step * index + offset) * math.exp(-t / length)
        white = noise.uniform(-1.0, 1.0)
        hiss = 0.8 * shimmer(white) * (0.6 * decay(t, 0.12) + 0.4 * decay(t, 1.3))
        samples.append(0.05 * tone * attack(t, 0.002) + hiss)
    return fade_tail(normalise(samples), 0.2)


# --- Purple Motion's drum machine

def techno_kick():
    """A drum machine's kick as the 1993 one sounds at C-5: a sine falling from 220 to 70 Hz, a click and a knock."""
    noise = random.Random(14)
    click = chain(Biquad("highpass", 1500.0), Biquad("lowpass", 7000.0))
    knock = Biquad("bandpass", 900.0, 1.2)
    phase = [0.0]

    def sample(t):
        frequency = 70.0 + 150.0 * decay(t, 0.035)
        phase[0] += TAU * frequency / RATE
        body = math.sin(phase[0]) * (decay(t - 0.015, 0.09) if t > 0.015 else 1.0) * attack(t, 0.0007)
        white = noise.uniform(-1.0, 1.0)
        return saturate(body + 0.9 * click(white) * decay(t, 0.004) + 0.3 * knock(white) * decay(t, 0.04), 2.0)

    return fade_tail(normalise(render(0.45, sample)))


def snap_snare():
    """The snare layer on the backbeat (at C-5): a 260 Hz body, the mid-range of its noise and a bright snap."""
    noise = random.Random(16)
    snap = chain(Biquad("highpass", 3500.0), Biquad("lowpass", 11000.0), Biquad("peaking", 7000.0, 1.0, 3.0))
    middle = chain(Biquad("highpass", 400.0), Biquad("lowpass", 1500.0))
    phase = [0.0]

    def sample(t):
        phase[0] += TAU * (260.0 + 80.0 * decay(t, 0.006)) / RATE
        body = 0.8 * math.sin(phase[0]) * decay(t, 0.07) * attack(t, 0.0005)
        white = noise.uniform(-1.0, 1.0)
        return saturate(body + 0.35 * middle(white) * decay(t, 0.06) + 0.6 * snap(white) * decay(t, 0.1), 1.3)

    return fade_tail(normalise(render(0.25, sample)))


def hi_hat():
    """A hi-hat (at C-4): six square waves at inharmonic ratios (the classic drum machines' metal) and noise, band-passed
    around 6 kHz, with a slower part of its decay for the open sound the 1993 one has."""
    noise = random.Random(17)
    ratios = (2.0, 3.0, 4.16, 5.43, 6.79, 8.21)
    steps = [263.0 * ratio * 2.0 / RATE for ratio in ratios]
    phases = [noise.random() for _ in ratios]
    metal = chain(Biquad("bandpass", 6000.0, 0.7), Biquad("highpass", 3500.0), Biquad("highpass", 3500.0))
    air = chain(Biquad("highpass", 5000.0), Biquad("lowpass", 10000.0))

    def sample(t):
        square = 0.0
        for index, step in enumerate(steps):
            phases[index] = (phases[index] + step) % 1.0
            square += 1.0 if phases[index] < 0.5 else -1.0
        envelope = (0.5 * decay(t, 0.07) + 0.5 * decay(t, 0.45)) * attack(t, 0.0004)
        return (metal(square / len(steps)) + 0.45 * air(noise.uniform(-1.0, 1.0))) * envelope

    return fade_tail(normalise(render(1.0, sample)))


# --- Writing them

INSTRUMENTS = {
    "hall_drum.wav": hall_drum,
    "march_snare.wav": march_snare,
    "string_bass.wav": string_bass,
    "crash.wav": crash,
    "techno_kick.wav": techno_kick,
    "snap_snare.wav": snap_snare,
    "hi_hat.wav": hi_hat,
}


def main():
    folder = sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "assets", "instruments")
    os.makedirs(folder, exist_ok=True)
    for name, make in INSTRUMENTS.items():
        made = make()
        samples, loop = made if isinstance(made, tuple) else (made, None)
        write_wav(os.path.join(folder, name), samples, loop)
        print(f"{name}: {len(samples) / RATE:.2f} s" + (f", loop {loop[0]}-{loop[1]}" if loop else ""))


if __name__ == "__main__":
    main()
