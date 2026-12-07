#!/usr/bin/env python3
"""Regenerate PinkMountain's synthesized Lesson 19 WAV files.

The WAVs are generated assets, so the repository can carry this text script
instead of depending on binary files being copied by hand.  Only Python's
standard library is used.

Usage:
    python tools/generate_audio.py
    python tools/generate_audio.py --output-dir Sandbox/assets/audio
"""

from __future__ import annotations

import argparse
import math
import random
import struct
import wave
from pathlib import Path


def clamp_sample(value: float) -> int:
    return max(-32768, min(32767, round(value * 32767.0)))


def write_wav(path: Path, sample_rate: int, channels: list[list[float]]) -> None:
    if not channels:
        raise ValueError("at least one channel is required")
    frame_count = len(channels[0])
    if any(len(channel) != frame_count for channel in channels):
        raise ValueError("all channels must have the same length")

    path.parent.mkdir(parents=True, exist_ok=True)
    frames = bytearray()
    for frame in range(frame_count):
        for channel in channels:
            frames += struct.pack("<h", clamp_sample(channel[frame]))

    with wave.open(str(path), "wb") as output:
        output.setnchannels(len(channels))
        output.setsampwidth(2)  # 16-bit PCM
        output.setframerate(sample_rate)
        output.writeframes(bytes(frames))


def normalize(samples: list[float], peak: float) -> list[float]:
    current_peak = max((abs(sample) for sample in samples), default=0.0)
    if current_peak == 0.0:
        return samples
    scale = peak / current_peak
    return [sample * scale for sample in samples]


def impact() -> tuple[int, list[list[float]]]:
    """Mono thud: pitch-dropping body plus a short deterministic knock."""
    sample_rate = 44_100
    duration = 0.28
    frame_count = round(sample_rate * duration)
    rng = random.Random(19)
    phase = 0.0
    noise_state = 0.0
    samples: list[float] = []

    for frame in range(frame_count):
        t = frame / sample_rate
        progress = frame / frame_count
        frequency = 45.0 + 75.0 * math.exp(-18.0 * t)
        phase += 2.0 * math.pi * frequency / sample_rate

        # One-pole low-passed noise gives the contact knock without the
        # harshness of white noise.
        noise_state += 0.18 * (rng.uniform(-1.0, 1.0) - noise_state)
        body = math.sin(phase) * math.exp(-11.0 * t)
        knock = noise_state * math.exp(-55.0 * t)
        fade = min(1.0, frame / 32.0, (frame_count - frame) / 256.0)
        samples.append((0.82 * body + 0.55 * knock) * fade * (1.0 - 0.15 * progress))

    return sample_rate, [normalize(samples, 0.92)]


def click() -> tuple[int, list[list[float]]]:
    """Short mono UI tick."""
    sample_rate = 44_100
    frame_count = round(sample_rate * 0.06)
    samples: list[float] = []

    for frame in range(frame_count):
        t = frame / sample_rate
        envelope = math.exp(-70.0 * t)
        tone = math.sin(2.0 * math.pi * 1_760.0 * t)
        harmonic = 0.35 * math.sin(2.0 * math.pi * 3_520.0 * t)
        fade = min(1.0, frame / 16.0, (frame_count - frame) / 128.0)
        samples.append((tone + harmonic) * envelope * fade)

    return sample_rate, [normalize(samples, 0.72)]


def hum() -> tuple[int, list[list[float]]]:
    """One-second mono loop; every partial completes an integer cycle count."""
    sample_rate = 22_050
    frame_count = sample_rate
    partials = ((110.0, 1.0), (220.0, 0.42), (330.0, 0.18), (440.0, 0.07))
    samples = [
        sum(
            amplitude * math.sin(2.0 * math.pi * frequency * frame / sample_rate)
            for frequency, amplitude in partials
        )
        for frame in range(frame_count)
    ]
    return sample_rate, [normalize(samples, 0.62)]


def ambient() -> tuple[int, list[list[float]]]:
    """Two-second stereo pad with integer-cycle partials for a clean loop."""
    sample_rate = 22_050
    duration = 2.0
    frame_count = round(sample_rate * duration)
    partials = ((110.0, 0.55), (165.0, 0.34), (220.0, 0.42), (275.0, 0.20))
    channels: list[list[float]] = [[], []]

    for channel in range(2):
        phase_offset = 0.0 if channel == 0 else math.pi / 5.0
        samples: list[float] = []
        for frame in range(frame_count):
            t = frame / sample_rate
            # One complete swell over the loop, so the seam has no jump.
            swell = 0.82 + 0.18 * math.sin(2.0 * math.pi * t / duration - math.pi / 2.0)
            value = sum(
                amplitude
                * math.sin(2.0 * math.pi * frequency * t + phase_offset * index)
                for index, (frequency, amplitude) in enumerate(partials)
            )
            samples.append(value * swell)
        channels[channel] = normalize(samples, 0.58)

    return sample_rate, channels


GENERATORS = {
    "impact.wav": impact,
    "click.wav": click,
    "hum.wav": hum,
    "ambient.wav": ambient,
}


def main() -> None:
    repo_root = Path(__file__).resolve().parents[1]
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--output-dir",
        type=Path,
        default=repo_root / "Sandbox" / "assets" / "audio",
        help="directory for the generated WAV files",
    )
    args = parser.parse_args()

    for filename, generator in GENERATORS.items():
        sample_rate, channels = generator()
        destination = args.output_dir / filename
        write_wav(destination, sample_rate, channels)
        duration = len(channels[0]) / sample_rate
        print(
            f"{destination}: {len(channels)} channel(s), "
            f"{sample_rate} Hz, {duration:.2f} s"
        )


if __name__ == "__main__":
    main()
