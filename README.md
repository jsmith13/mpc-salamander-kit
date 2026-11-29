# Salamander Kit

A compact, velocity-layered acoustic drum instrument for Akai MPC standalone,
built with the [inMusic MPC Plugin Builder SDK](https://github.com/inmusic-software/mpc-plugin-builder-sdk)
and samples from [Salamander Drumkit](https://archive.org/details/SalamanderDrumkit)
by **Alexander Holm**, licensed under **CC BY-SA 3.0**.
It humanizes a programmed or recorded groove without changing the MIDI notes.

## Features

- Thirteen playable drums and cymbals, with selectable alternate recordings.
- Shuffle, Cycle, Random and Fixed sample selection across velocity layers.
- Group-specific velocity, level, pitch and timing variation.
- Conservative side-stick/pedal substitutions and protected note omissions.
- Context-aware partial opening/closing hats, with explicit foot-hat choking.
- Seven factory presets, evolving or repeatable seeded playback, and editable notes.
- PCM16 sample buffers, mono non-cymbals and selected-bank-only loading.

The first official release is **1.0.0**, based on development build 1.9.0.
The instrument has been used successfully on an MPC One+.
Tight uses about **111.8 MiB** of sample buffers; actual device memory/CPU usage
depends on the kit and host. This is a **Plugin Program**, not a native Drum
Program or MIDI effect. It outputs one stereo mix and does not generate fills.

See the [user guide](docs/USER_GUIDE.md) for the pad layout, controls, factory
profiles, humanization behavior and limitations.

## Install

Download the complete MPC ZIP from the repository's GitHub Releases.
Unzip it and copy **`jsmith13 - VST - Salamander Kit`** into **`VST2 Plugins`**
at the root of an MPC-accessible drive. Replace the whole plugin folder when
upgrading; shut down the MPC before moving its SD card.

Requires **MPC OS 3.10.1 or later** and Preferences > Enhancements (Beta) >
**Enable Enhancements** and **External Plugin Support**. Load it from External
Plugins on a Plugin Program. This instrument does **not** run on the
effects-only MPC Sample.

Factory presets use the first sixteen C-major pads starting at C4, with
D4/E4/G5 empty. Choose a factory preset to install the current layout;
existing project states retain their saved note assignments.

## Build from source

Requires Git and Python 3.12 or later. The SDK revision and Zig compiler are
pinned; the compiler is installed through `requirements-build.txt`.

After cloning this repository:

```powershell
git submodule update --init --recursive
python -m venv .venv
.\.venv\Scripts\Activate.ps1
python -m pip install -r requirements-build.txt
```

On macOS/Linux, activate with `source .venv/bin/activate`; use `python3` when
needed and `python tests/run_tests.py` for the test runner.

### Prepare the sample library

Sample audio is **not tracked in Git**. Complete releases include the prepared
390-recording library and its license/provenance files.

For a source build, obtain Alexander Holm's
[original SalamanderDrumkit](https://archive.org/details/SalamanderDrumkit),
extract it, and point the preparation script at the folder containing `OH`
and the original `REAMDE` license notice:

```powershell
python prepare_samples.py "C:\path\to\SalamanderDrumkit"
```

Preparation leaves the originals untouched. It refuses to overwrite an
existing `Content` folder unless `--replace` is supplied for a recognized
previously prepared kit. The library occupies approximately **217.7 MiB** on
disk; only selected banks reside in sample RAM.

### Build, test and package

```powershell
python build.py
python tests\run_tests.py
python build.py --package
```

The wrapper rebuilds native metadata, regenerates labeled skins, builds
ARM32/ARM64, and runs SDK validation. `--package` also writes the complete ZIP
to `dist`, including the user guide and license notices. Run the full
regressions before publishing a release.

The pinned SDK needs two compatibility fixes: valid empty state extensions
must reach the plugin, and discrete controls must advertise normalized Q-Link
steps. `build.py` applies `patches/mpc-plugin-sdk.patch` idempotently and refuses
unexpected tracked SDK changes. The SDK submodule therefore shows as modified
after a build. **Keep the patch in this repository; do not commit it as a new,
unpublished SDK submodule revision.**

### Checks without sample audio

```powershell
python build.py --native-only
python tests\run_tests.py --without-samples
```

These check native compilation, generated UI/Q-Links, mono preparation math and
PCM parsing. They do **not** validate real-library playback. CI runs this
sample-free path; the complete sampler regressions require prepared `Content`.
The sample-free build is not an installable kit.

## Repository layout

| Path | Purpose |
|---|---|
| `src` | Instrument engine and factory presets |
| `ui.json`, `generate_skins.py` | Touch UI and Q-Link generation |
| `prepare_samples.py` | Reproducible sample preparation |
| `tests` | PCM, preparation, UI and sampler regressions |
| `sdk`, `patches` | Pinned upstream SDK and required compatibility patch |
| `docs`, `LICENSES` | User documentation and attribution |

`Content`, `skins`, `build`, `dist`, virtual environments, caches and reports
are generated/local artifacts and are ignored by Git. Publish installable
ZIPs as release assets rather than committing audio or binaries.

## License and attribution

Plugin code is **MIT licensed**; see [LICENSE](LICENSE).
The SDK and its compatibility patch are MIT licensed by inMusic Brands, Inc.;
see [LICENSES/SDK-MIT.txt](LICENSES/SDK-MIT.txt).
Full builds also copy this notice into `Content/SDK_LICENSE.txt`, keeping it
with the installed plugin's SDK code and UI graphics.

Salamander Drumkit is by **Alexander Holm**. The prepared sample library is an
adaptation under **CC BY-SA 3.0 Unported**, not MIT. See
[sample attribution](LICENSES/SALAMANDER-ATTRIBUTION.txt) and the
[original license notice](LICENSES/SALAMANDER-LICENSE.txt). Releases retain
the source, modification details and license notices.

MPC and Akai Professional are trademarks of inMusic Brands, Inc. This is an
independent instrument, not an official inMusic product.
