"""Build Salamander Kit against its pinned SDK and compiler."""

import argparse
import importlib.metadata
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import zipfile


PROJECT = Path(__file__).resolve().parent
SDK_REVISION = "c2a720c87dd68cec2d95fe0382099f9b279c3707"
ZIG_VERSION = "0.17.1"


def prepare_sdk():
    sdk = PROJECT / "sdk"
    if not (sdk / "framework" / "mpc_plugin.h").is_file():
        raise SystemExit("SDK missing. Run: git submodule update --init --recursive")
    revision = subprocess.run(
        ["git", "-C", str(sdk), "rev-parse", "HEAD"], check=True, capture_output=True, text=True
    ).stdout.strip()
    if revision != SDK_REVISION:
        raise SystemExit(f"SDK revision mismatch: expected {SDK_REVISION}, found {revision}.")
    try:
        version = importlib.metadata.version("ziglang")
    except importlib.metadata.PackageNotFoundError as error:
        raise SystemExit("Compiler missing. Run: python -m pip install -r requirements-build.txt") from error
    if version != ZIG_VERSION:
        raise SystemExit(f"Expected ziglang {ZIG_VERSION}, found {version}. Install requirements-build.txt.")
    os.environ["ZIG"] = sys.executable
    patch = PROJECT / "patches" / "mpc-plugin-sdk.patch"
    changes = subprocess.run(
        ["git", "-C", str(sdk), "--no-pager", "diff", "--binary", "HEAD"],
        check=True, capture_output=True, text=True
    ).stdout
    if changes:
        if changes != patch.read_text(encoding="utf-8"):
            raise SystemExit("SDK has unexpected tracked changes. Preserve them before restoring the pinned SDK.")
    else:
        subprocess.run(["git", "-C", str(sdk), "apply", "--check", str(patch)], check=True)
        subprocess.run(["git", "-C", str(sdk), "apply", str(patch)], check=True)
    return sdk


def check_content():
    content = PROJECT / "Content"
    manifest = content / "kit.txt"
    if not manifest.is_file():
        raise SystemExit("Samples missing. Run prepare_samples.py with the original SalamanderDrumkit folder.")
    rows = manifest.read_text(encoding="ascii").splitlines()
    if not rows or rows[0] != "SALAMANDER4":
        raise SystemExit("Unrecognized sample manifest. Regenerate Content with prepare_samples.py.")
    for row in rows[1:]:
        drum, bank, layer, low, high, count, gain = row.split()
        for hit in range(int(count)):
            stem = f"{drum}_" + (f"{bank}_" if int(bank) else "")
            sample = content / "Samples" / f"{stem}{layer}_{hit}.wav"
            if not sample.is_file():
                raise SystemExit(f"Prepared sample missing: {sample}")
    for name in ("ATTRIBUTION.txt", "ORIGINAL_LICENSE.txt", "CODE_LICENSE.txt", "preparation.json"):
        if not (content / name).is_file():
            raise SystemExit(f"Sample provenance/license missing: {name}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--native-only", action="store_true", help="Build native metadata/skins without requiring samples")
    parser.add_argument("--package", action="store_true", help="Also create the complete MPC release ZIP")
    args = parser.parse_args()
    if args.native_only and args.package:
        parser.error("--package requires a full build, not --native-only")
    sdk = prepare_sdk()
    if not args.native_only:
        check_content()
        shutil.copyfile(PROJECT / "LICENSE", PROJECT / "Content" / "CODE_LICENSE.txt")
        shutil.copyfile(PROJECT / "LICENSES" / "SDK-MIT.txt", PROJECT / "Content" / "SDK_LICENSE.txt")
    command = [sys.executable, str(sdk / "tools" / "build.py"), str(PROJECT)]
    subprocess.run(command + ["--target", "native", "--no-ui", "--no-validate"], check=True, cwd=PROJECT)
    subprocess.run([sys.executable, str(PROJECT / "generate_skins.py")], check=True, cwd=PROJECT)
    if args.native_only:
        return
    subprocess.run(command, check=True, cwd=PROJECT)
    if args.package:
        subprocess.run([sys.executable, str(sdk / "tools" / "package.py"), str(PROJECT)], check=True, cwd=PROJECT)
        version = json.loads((PROJECT / "plugin.json").read_text(encoding="utf-8"))["version"]
        archive = PROJECT / "dist" / f"salamander-kit-{version}-mpc.zip"
        documents = [PROJECT / "LICENSE", PROJECT / "docs" / "USER_GUIDE.md",
                     *sorted((PROJECT / "LICENSES").glob("*.txt"))]
        with zipfile.ZipFile(archive, "a", compression=zipfile.ZIP_DEFLATED) as release:
            for document in documents:
                release.write(document, document.relative_to(PROJECT).as_posix())
        print(f"Release includes the user guide and all license notices: {archive}")


if __name__ == "__main__":
    main()
