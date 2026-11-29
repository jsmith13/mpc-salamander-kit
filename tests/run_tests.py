"""Compile and run focused sampler regressions using the SDK's toolchain."""

import argparse
import importlib.util
import json
import math
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import wave


def check_preparation(project):
    spec = importlib.util.spec_from_file_location("prepare_samples", project / "prepare_samples.py")
    preparation = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(preparation)
    with tempfile.TemporaryDirectory(prefix="salamander-peaks-") as temporary:
        folder = Path(temporary)

        def source(name, scale=1, cancel=False):
            raw = bytearray(1000 * 6)
            for frame, left, right in ((100, 2621440, -2097152), (120, -4194304, 2097152),
                                       (200, 2097152, -1048576)):
                left //= scale
                right = -left if cancel else right // scale
                raw[frame * 6:frame * 6 + 3] = left.to_bytes(3, "little", signed=True)
                raw[frame * 6 + 3:frame * 6 + 6] = right.to_bytes(3, "little", signed=True)
            path = folder / name
            with wave.open(str(path), "wb") as writer:
                writer.setparams((2, 3, 48000, 0, "NONE", "not compressed"))
                writer.writeframes(raw)
            return path

        def samples(path):
            with wave.open(str(path), "rb") as reader:
                raw = reader.readframes(reader.getnframes())
                return [int.from_bytes(raw[i:i + 2], "little", signed=True) for i in range(0, len(raw), 2)]

        high = source("high.wav")
        mono = folder / "mono.wav"
        result = preparation.prepare_wav(high, mono, mono=True)
        assert abs(result["mono_peak_compensation_db"] - 20 * math.log10(4)) < 1e-9
        assert max(abs(v) for v in samples(mono)) == 16384
        assert samples(mono)[120 - result["trim_start_frames"]] == -16384
        low = folder / "low-mono.wav"
        preparation.prepare_wav(source("low.wav", scale=2), low, mono=True)
        assert max(abs(v) for v in samples(low)) == 8192
        stereo = folder / "stereo.wav"
        result = preparation.prepare_wav(high, stereo)
        assert result["mono_peak_compensation_db"] == 0
        assert max(abs(v) for v in samples(stereo)) == 16384
        try:
            preparation.prepare_wav(source("cancel.wav", cancel=True), folder / "cancel-mono.wav", mono=True)
        except ValueError as error:
            assert "silent mono" in str(error)
        else:
            raise AssertionError("Completely cancelling stereo channels were silently accepted")
    print("PASS per-recording mono peak restoration, preserved dynamics/polarity and cancellation error")


def check_skins(project, sdk):
    sys.path.insert(0, str(sdk / "tools"))
    import gen_ui

    def field(obj, name):
        return next(value for key, value in obj if key == name)

    tui = json.loads((project / "skins" / "TUI.json").read_text(), object_pairs_hook=gen_ui.Obj)
    data = field(tui, "pageData")
    tabs = field(data, "tabs")
    assert [field(tab, "tabName") for tab in tabs] == ["PLAY", "KIT", "DRUMS", "CYMBALS", "ACCENT", "HUMANIZE", "NOTES"]
    positions = [(field(tab, "fnKeyIndex"), field(tab, "fnKeySubIndex")) for tab in tabs]
    assert positions == [(0, 0), (1, 0), (2, 0), (3, 0), (4, 0), (0, 1), (5, 0)]
    notes = field(field(tabs[-1], "componentDefinition"), "componentsData")
    assert len([c for c in notes if field(field(c, "componentData"), "type").startswith("knob")]) == 13
    assert "readyIndicator" not in (project / "skins" / "TUI.json").read_text()
    assert "Kit Ready" not in (project / "skins" / "TUI.json").read_text()
    assert not (project / "skins" / "ready-led.png").exists()
    replacements = {field(r, "key"): field(r, "value") for r in field(data, "replacementStrings")}
    for index in [*range(56, 65), 71, *range(75, 78), 111]:
        labels = replacements[f"Parameter {index}"]
        assert len(labels) == 128 and labels[72] == "C4" and labels[88] == "E5"
    for index in (44, 45, 46, 48, 112, 50, 51, 113, 114, 115):
        assert len(replacements[f"Parameter {index}"]) >= 2
        assert "Off" not in replacements[f"Parameter {index}"]
    assert len(replacements["Parameter 51"]) == 8
    assert len(replacements["Parameter 114"]) == 7
    assert set(replacements["Parameter 51"][1:]) == {f"Semi {n}" for n in range(1, 8)}
    assert set(replacements["Parameter 114"]) == {f"Semi {n}" for n in range(1, 8)}
    assert set(replacements["Parameter 115"]) == {f"Semi {n}" for n in range(1, 8)}
    assert replacements["Parameter 112"] == ["China 1", "China 2"]
    qlinks = json.loads((project / "skins" / "Q-Links.json").read_text(), object_pairs_hook=gen_ui.Obj)
    screen = field(field(qlinks, "Screen Mode Q-Links"), "map")
    assert [(field(tab, "Tab") - 1, field(tab, "SubTab") - 1) for tab in screen] == positions
    assert 9 not in [v for _, v in field(qlinks, "Program Mode Q-Links")]
    assert 67 in [v for _, v in field(qlinks, "Program Mode Q-Links")]
    assert 107 in [v for _, v in field(qlinks, "Program Mode Q-Links")]
    assert all(9 not in [v for _, v in field(tab, "Q-Links")] for tab in screen)
    assert not {66, 72, 73, 74, 77, 105, 106} & {
        v for tab in screen for _, v in field(tab, "Q-Links")}
    assert set(v for _, v in field(screen[-1], "Q-Links") if v >= 0) == {*range(56, 65), 71, 75, 76, 111}
    assert set(v for _, v in field(screen[-2], "Q-Links") if v >= 0) == {
        85 + group * 5 + parameter for group in range(4) for parameter in range(4)}
    print("PASS directional semi-open choices, automatic-only hats and thirteen labeled assignments")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--without-samples", action="store_true",
                        help="Run preparation, UI and PCM parser checks only; skip sample-dependent playback")
    args = parser.parse_args()
    project = Path(__file__).resolve().parents[1]
    sys.path.insert(0, str(project))
    from build import prepare_sdk, check_content
    sdk = prepare_sdk()
    if not args.without_samples:
        check_content()
    check_preparation(project)
    check_skins(project, sdk)
    spec = importlib.util.spec_from_file_location("mpc_build", sdk / "tools" / "build.py")
    build = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(build)
    compiler = build.find_zig()
    executable = project / "build" / ("instrument-tests.exe" if os.name == "nt" else "instrument-tests")
    executable.parent.mkdir(exist_ok=True)
    command = compiler + ["c++", "-std=c++17", "-O2", "-Wall", "-Wextra",
                          "-I" + str(sdk / "framework")]
    command += build.native_target_flags_for_zig()
    command += ["-o", str(executable), str(project / "tests" / "instrument_tests.cpp")]
    subprocess.run(command, check=True)
    if args.without_samples:
        subprocess.run([str(executable), "--pcm-only"], check=True)
        print("PASS sample-free checks; full playback regressions require prepared Content")
        return
    env = dict(os.environ, MPC_PLUGIN_FOLDER=str(project))
    subprocess.run([str(executable)], check=True, env=env)
    with tempfile.TemporaryDirectory(prefix="salamander-missing-") as missing:
        env["MPC_PLUGIN_FOLDER"] = missing
        subprocess.run([str(executable), "--missing"], check=True, env=env)
    pcm = (project / "Content" / "Samples" / "0_0_0.wav").read_bytes()
    unsupported = bytearray(pcm)
    unsupported[20:22] = b"\x03\x00"
    for damaged in (pcm[:-1], unsupported):
        with tempfile.TemporaryDirectory(prefix="salamander-invalid-") as invalid:
            content = Path(invalid) / "Content"
            (content / "Samples").mkdir(parents=True)
            (content / "kit.txt").write_bytes((project / "Content" / "kit.txt").read_bytes())
            (content / "Samples" / "0_0_0.wav").write_bytes(damaged)
            env["MPC_PLUGIN_FOLDER"] = invalid
            subprocess.run([str(executable), "--invalid"], check=True, env=env)
    with tempfile.TemporaryDirectory(prefix="salamander-switch-") as partial:
        content = Path(partial) / "Content"
        (content / "Samples").mkdir(parents=True)
        shutil.copyfile(project / "Content" / "kit.txt", content / "kit.txt")
        for source in (project / "Content" / "Samples").glob("*.wav"):
            if source.name not in {"1_1_0_0.wav", "3_3_0_0.wav"}:
                shutil.copyfile(source, content / "Samples" / source.name)
        env["MPC_PLUGIN_FOLDER"] = partial
        for case in ("--reload-missing", "--reload-extra-missing"):
            subprocess.run([str(executable), case], check=True, env=env)


if __name__ == "__main__":
    main()
