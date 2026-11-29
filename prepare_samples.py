"""Prepare a compact CC BY-SA Salamander subset; originals remain untouched."""

import argparse
import array
import json
import math
from pathlib import Path
import re
import shutil
import sys
import wave


# Low-to-high velocity layers, retaining the original SFZ boundaries and levels.
KIT = [
    ("Kick", "kick", [(1, 39, "P", 9, -7), (40, 79, "F", 11, -7), (80, 127, "FF", 12, -7)]),
    ("Snare", "snare", [(1, 29, "Ghost", 10, 0), (30, 59, "MP", 14, 0),
                      (60, 100, "F", 12, 0), (101, 127, "FF", 9, 0)]),
    ("CHat", "hihatClosed", [(1, 65, "P", 20, -15), (66, 127, "F", 20, -15)]),
    ("OHat", "hihatOpen", [(1, 50, "P", 7, -5), (51, 89, "F", 5, -7), (90, 127, "FF", 6, -12)]),
    ("LTom", "loTom", [(1, 30, "PP", 6, -3), (31, 79, "MP", 10, -3), (80, 127, "FF", 8, -3)]),
    ("HTom", "hiTom", [(1, 30, "P", 9, -3), (31, 79, "F", 10, -3), (80, 127, "FF", 12, -3)]),
    ("Ride", "ride1", [(1, 90, "MP", 8, -12), (91, 127, "FF", 4, -12)]),
    ("Crash", "crash1", [(1, 59, "P", 5, -19), (60, 127, "FF", 6, -12)]),
    ("Accent", "china1", [(1, 127, "FF", 8, -10)]),
    ("Cowbell", "cowbell", [(1, 39, "P", 10, -6), (40, 79, "MP", 9, -6), (80, 127, "FF", 9, -6)]),
]

ALTERNATIVES = {
    0: [("kick2", [(1, 39, "P", 9, -7), (40, 79, "F", 11, -7), (80, 127, "FF", 12, -7)])],
    1: [("snare2", [(1, 29, "Ghost", 10, -2), (30, 59, "MP", 14, -2),
                    (60, 100, "F", 12, -2), (101, 127, "FF", 8, -2)]),
        ("snareStick", [(1, 127, "F", 10, -11)])],
    2: [("hihatFoot", [(1, 127, "MP", 12, -19)]),
        ("hihatFootStomp", [(1, 127, "MP", 4, -20)])],
    3: [(f"hihatSemiOpen{position}", [(1, 63, "P", 5, -13), (64, 127, "F", 5, -13)])
        for position in (2, 5, 1, 3, 4, 6, 7)],
    6: [("ride2", [(1, 30, "PP", 4, -12), (31, 80, "MP", 8, -12), (81, 127, "FF", 5, -12)])],
    7: [("crash2", [(1, 59, "P", 4, -18), (60, 127, "FF", 8, -17)]),
        ("crash3", [(1, 127, "FF", 8, -17)])],
    8: [("china2", [(1, 127, "FF", 6, -8)]),
        ("splash1", [(1, 59, "P", 5, -27), (60, 127, "F", 5, -15)])],
}


MONO_DRUMS = {"Kick", "Snare", "LTom", "HTom", "Cowbell"}


def prepare_wav(source, destination, mono=False):
    with wave.open(str(source), "rb") as reader:
        if (reader.getnchannels(), reader.getsampwidth(), reader.getframerate()) != (2, 3, 48000):
            raise ValueError(f"Expected original stereo 24-bit/48kHz WAV: {source}")
        raw = reader.readframes(reader.getnframes())
    samples = array.array("i")
    for pos in range(0, len(raw), 3):
        value = raw[pos] | (raw[pos + 1] << 8) | (raw[pos + 2] << 16)
        samples.append(value - 0x1000000 if value & 0x800000 else value)
    peak = max(abs(value) for value in samples)
    if peak == 0:
        raise ValueError(f"Silent sample: {source}")
    # Keep 1 ms before the first -40 dB-relative crossing, preserving the attack.
    onset = next(i // 2 for i, value in enumerate(samples) if abs(value) >= peak * 0.01)
    start = max(0, onset - 48)
    # Retain room decay to -70 dB relative plus 100 ms, with a 5 ms end fade.
    last = next(i // 2 for i in range(len(samples) - 1, -1, -1) if abs(samples[i]) >= peak * 0.000316)
    end = min(len(samples) // 2, last + 4801)
    compensation = 1.0
    if mono:
        stereo_peak = mono_peak = 0.0
        for frame in range(start, end):
            fade = min(1.0, (frame - start) / 12, (end - 1 - frame) / 240)
            left, right = samples[frame * 2], samples[frame * 2 + 1]
            stereo_peak = max(stereo_peak, abs(left) * fade, abs(right) * fade)
            mono_peak = max(mono_peak, abs((left + right) / 2) * fade)
        if mono_peak == 0:
            raise ValueError(f"Stereo channels cancel to a silent mono sample: {source}")
        # Restore this recording's original peak, not a common normalization target.
        compensation = stereo_peak / mono_peak
    output = array.array("h")
    channels = 1 if mono else 2
    for frame in range(start, end):
        fade = min(1.0, (frame - start) / 12, (end - 1 - frame) / 240)
        for channel in range(channels):
            value = ((samples[frame * 2] + samples[frame * 2 + 1]) / 512 if mono
                     else samples[frame * 2 + channel] / 256)
            value = round(value * fade * compensation)
            output.append(max(-32768, min(32767, value)))
    output_peak = max(abs(value) for value in output) / 32768
    if sys.byteorder != "little":
        output.byteswap()
    with wave.open(str(destination), "wb") as writer:
        writer.setparams((channels, 2, 48000, 0, "NONE", "not compressed"))
        writer.writeframes(output.tobytes())
    return {"source": source.name, "file": destination.name,
            "trim_start_frames": start, "trim_end_frame": end,
            "output_frames": end - start, "channels": channels, "pcm_bits": 16,
            "peak": peak / 8388608, "prepared_peak": output_peak,
            "mono_peak_compensation_db": 20 * math.log10(compensation)}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path, help="Extracted original SalamanderDrumkit folder")
    parser.add_argument("--replace", action="store_true", help="Regenerate this script's existing prepared kit")
    args = parser.parse_args()
    content = Path(__file__).resolve().parent / "Content"
    if content.exists() and not args.replace:
        raise FileExistsError(f"Refusing to overwrite existing prepared samples: {content}")
    if content.exists() and (content / "kit.txt").read_text().splitlines()[0] not in ("SALAMANDER1", "SALAMANDER2", "SALAMANDER3", "SALAMANDER4"):
        raise ValueError("Refusing to replace an unrecognized Content folder")
    old_files = set()
    if content.exists():
        for item in json.loads((content / "preparation.json").read_text()):
            filename = item["file"]
            if not isinstance(filename, str) or not re.fullmatch(r"\d+_\d+(?:_\d+)?_\d+\.wav", filename):
                raise ValueError("Unsafe generated filename in previous preparation report")
            old_files.add(filename)
    # Check all inputs before creating the destination.
    inputs = []
    manifest = ["SALAMANDER4"]
    for drum, (name, prefix, layers) in enumerate(KIT):
        banks = [(prefix, layers)] + ALTERNATIVES.get(drum, [])
        for option, (bank, bank_layers) in enumerate(banks):
            for layer, (low, high, articulation, available, gain) in enumerate(bank_layers):
                count = min(8, available)
                manifest.append(f"{drum} {option} {layer} {low} {high} {count} {gain}")
                for hit in range(count):
                    number = 1 + math.floor(hit * (available - 1) / (count - 1)) if count > 1 else 1
                    # P_1 contains multiple hits spread over 44 seconds, not one usable one-shot.
                    if bank == "kick" and articulation == "P":
                        number = hit + 2
                    middle = "_" if bank == "cowbell" else "_OH_"
                    source = args.source / "OH" / f"{bank}{middle}{articulation}_{number}.wav"
                    if not source.is_file():
                        raise FileNotFoundError(source)
                    stem = f"{drum}_" + (f"{option}_" if option else "")
                    inputs.append((source, f"{stem}{layer}_{hit}.wav", name, option, bank, low, high))
    license_source = args.source / "REAMDE"
    license_text = license_source.read_text()
    if "creativecommons.org/licenses/by-sa/3.0" not in license_text:
        raise ValueError("Original sample license missing or unexpected")
    sample_folder = content / "Samples"
    sample_folder.mkdir(parents=True, exist_ok=args.replace)
    report = []
    bank_bytes = {}
    for source, filename, drum, option, bank, low, high in inputs:
        item = prepare_wav(source, sample_folder / filename, mono=drum in MONO_DRUMS)
        item.update(drum=drum, option=option, bank=bank, velocity_low=low, velocity_high=high)
        report.append(item)
        key = (drum, option)
        bank_bytes[key] = bank_bytes.get(key, 0) + item["output_frames"] * item["channels"] * 2
    shutil.copyfile(license_source, content / "ORIGINAL_LICENSE.txt")
    shutil.copyfile(Path(__file__).resolve().parent / "LICENSE", content / "CODE_LICENSE.txt")
    (content / "ATTRIBUTION.txt").write_text(
        "Salamander Drumkit by Alexander Holm\n"
        "Source: https://archive.org/details/SalamanderDrumkit\n"
        "License: Creative Commons Attribution-ShareAlike 3.0 Unported\n"
        "https://creativecommons.org/licenses/by-sa/3.0/\n\n"
        "Adapted for Salamander Kit by jsmith13: subset selected, onset/tail silence\n"
        "trimmed, short boundary fades applied, converted to 16-bit PCM.\n"
        "Kick, snare, toms and cowbell downmixed to mono by averaging left/right channels.\n"
        "Each mono recording peak-matched to its original post-trim/fade stereo peak;\n"
        "per-recording compensation is recorded in preparation.json.\n"
        "Hats and cymbals retain stereo. Original bank counts and tails unchanged.\n"
        "Additional selectable kick/snare/side-stick/hat/ride/crash/china/splash/cowbell banks\n"
        "use original SFZ velocity boundaries and layer gains, up to eight hits per layer.\n"
        "Foot-close and foot-stomp are separate choices, each extended to velocity 1-127.\n"
        "Malformed multi-event kick_OH_P_1.wav omitted; soft kicks use P_2-P_9.\n"
        "No common full-scale normalization or sample-rate conversion. This adapted sample\n"
        "library remains CC BY-SA 3.0. Plugin code is separately MIT licensed.\n",
        encoding="utf-8",
    )
    for filename in old_files - {item["file"] for item in report}:
        (sample_folder / filename).unlink(missing_ok=True)
    (content / "kit.txt").write_text("\n".join(manifest) + "\n", encoding="ascii")
    (content / "preparation.json").write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    size = sum(p.stat().st_size for p in sample_folder.glob("*.wav"))
    default_bytes = sum(bank_bytes[(name, 0)] for name, _, _ in KIT)
    minimum = sum(min(size for (drum, _), size in bank_bytes.items() if drum == name)
                  for name, _, _ in KIT if name not in ("Accent", "Cowbell"))
    maximum = sum(max(size for (drum, _), size in bank_bytes.items() if drum == name) for name, _, _ in KIT)
    print(f"Prepared {len(report)} samples across {len(bank_bytes)} banks: {size / 1048576:.1f} MiB on disk.")
    print(f"Primary source-bank PCM16 RAM (before optional roles): default {default_bytes / 1048576:.1f} MiB; "
          f"possible kits {minimum / 1048576:.1f}-{maximum / 1048576:.1f} MiB.")


if __name__ == "__main__":
    main()
