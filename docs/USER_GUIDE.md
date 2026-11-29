# Salamander Kit

A velocity-layered acoustic drum instrument for Akai MPC standalone hardware, by
jsmith13. It plays a compact subset of Alexander Holm's Salamander Drumkit, with
up to eight distinct recordings per velocity layer, 48 overlapping one-shot
voices and articulation-aware hi-hat damping. It is a Plugin Program, not a Drum
Program or MIDI effect. The output is one stereo mix.

**1.0.0 is the first official release**, based on development build 1.9.0.
Earlier version numbers below describe development history, not official releases.
The renumbering does not change the sounds, controls or saved-state compatibility.

## Playing

Factory presets use thirteen independent note assignments across the first
sixteen C-major pads, with D4/E4/G5 empty. In Pad Perform, use single-note
**Notes** mode, C Major starting at C4, not a chord mode. The octave convention
is **MIDI 72 = C4**, as confirmed on the MPC One+ display. The hidden legacy
root remains C4; current assigned notes do not follow that root.
Use the last/rightmost **NOTES** page to assign each component independently.
Values display note names, including sharps, across MIDI 0-127. Assigning the
same note to multiple components layers their sounds, subject to hat damping.
**China and Splash have separate keys and full controls.**

With Tight selected:

| Note | MIDI | Drum | Velocity layers | Recordings per layer |
|---|---|---|---|---|
| C4 | 72 | Kick / bass drum | 1-39 / 40-79 / 80-127 | 8 / 8 / 8 |
| D4 | 74 | Empty | - | - |
| E4 | 76 | Empty | - | - |
| F4 | 77 | Cowbell | 1-39 / 40-79 / 80-127 | 8 / 8 / 8 |
| G4 | 79 | Snare | 1-29 / 30-59 / 60-100 / 101-127 | 8 / 8 / 8 / 8 |
| A4 | 81 | Side-stick | 1-127 | 8 |
| B4 | 83 | Low tom | 1-30 / 31-79 / 80-127 | 6 / 8 / 8 |
| C5 | 84 | High tom | 1-30 / 31-79 / 80-127 | 8 / 8 / 8 |
| D5 | 86 | Closed hat | 1-65 / 66-127 | 8 / 8 |
| E5 | 88 | Pedal hat / Foot-close | 1-127 | 8 |
| F5 | 89 | Open hat | 1-50 / 51-89 / 90-127 | 7 / 5 / 6 |
| G5 | 91 | Empty | - | - |
| A5 | 93 | Ride | 1-90 / 91-127 | 8 / 4 |
| B5 | 95 | Splash | 1-59 / 60-127 | 5 / 5 |
| C6 | 96 | China 1 | 1-127 | 8 |
| D6 | 98 | Crash | 1-59 / 60-127 | 5 / 6 |

All thirteen playable components are always active. Semi hats are
**automatic-only**, with separate closing/opening transition banks and no
dedicated key or note control. Sound selectors have no
Off/None option. Cowbell, Side-stick and Splash have no sound selector because
each has only one available bank; their level and note controls remain.
Other notes are silent unless assigned. The ready notice/LED has been removed.
Note controls have 128 labeled steps rather than a normalized 0-1 sweep.
Sound selectors advertise both integer and normalized one-choice step sizes
to the host, with matching choice labels in the skin.

Old saved **Pads** mappings retain notes 36-43: kick, snare,
closed hat, open hat, low tom, high tom, ride, crash, respectively. Existing
projects retain their saved Pads/GM/C Major mode and root, including older
C3 roots. Mapping and Learn Root controls are no longer exposed; saved learning
is disarmed. Editing a primary component's note switches the entire kit to
assigned notes, using the old layout's primary notes as its starting point.
Editing only a manual Stick/Pedal note retains legacy aliases.

Old **GM** mappings retain aliases: kick 35/36, snare 38/40, closed/foot hat 42/44,
open hat 46, low tom 41/43/45, high tom 47/48/50, ride 51/59, crash 49/57.
After editing NOTES, only the displayed assigned notes apply, not GM aliases.
Unsupported notes do nothing; note-offs and sustain are ignored for one-shots.
CC 120 and 123 stop all sounding and pending delayed hits.

## Controls and presets

- **PLAY**: Master (-48 to 0 dB; default -12), quick drum levels, Selection,
  Vel Response, Variation (Evolve/Repeat), Seed, Level Random (0-3 dB),
  Pitch Random (0-15 cents), Late Random (0-10 ms), Protect Strong and
  four group Skip probabilities (0-25%).
  Version 1.6 adds a fixed **+3 dB playback gain** to every sound, including
  saved projects, without changing their stored Master or drum levels.
  Master is a trim relative to this calibration: the displayed default -12 dB
  produces -9 dB of master gain. Lower Master by 3 dB to undo the global boost.
- **DRUMS / CYMBALS / ACCENT**: primary components have Level (0-100%), Tune (+/-6 semitones),
  Length (10-100% of its prepared recording) and stereo balance Pan (+/-100%).
  Negative pan favors the left channel; positive favors the right. Labels use
  **25L**, **10R**, or **C** at center. The existing negative-left DSP is retained.
  Level, pan and master changes are smoothed; tune/length are captured per hit.
- **KIT**: independent Kick Sound, Snare Sound, Ride Sound and Crash Sound
  selectors, plus Closed Hat Sound, Open Hat Sound, China Sound, Pedal Sound,
  Closing Hat and Opening Hat. Every bank is active. Side-stick, Cowbell and
  Splash are fixed sounds and always available, with no redundant selectors.
  Stick/Pedal Chance and Hat Transition control substitutions; set an amount
  to zero to disable that substitution. Hat Window controls the maximum
  spacing between opposite hat events that permits a partial transition.
  Changes apply when playback stops; loading briefly mutes pads.
  Sound and note assignments are saved but not sequencer-automatable.
- **HUMANIZE**: press the PLAY screen button again to reach its second sub-page.
  Each row is Kick, Snare, Hats or Other, with Vel Spread, Level Amt, Pitch Amt
  and Late Amt. Other includes toms, ride, crash, China/Splash and cowbell.
  Extra articulations follow their parent's group. The three amounts are
  0-100% multipliers of the global random controls on PLAY; they do not scale
  the drum's ordinary level, tuning or length. For example, a 2 ms global
  Late Random with Snare Late Amt 50% gives 0-1 ms snare lateness.
  All six screen buttons remain in use, with NOTES still rightmost.
- **Shuffle** uses every recording in a layer before reshuffling, with no
  immediate repeat across pool boundaries. **Cycle** plays them in order.
  **Random** excludes the immediately preceding recording. **Fixed** always
  plays the first recording in the chosen velocity layer.
- **Vel Response** controls velocity-to-volume response (squared at 100%).
  It does not disable velocity-layer selection or flatten recorded dynamics.
- **Tight** (formerly Natural, same preset index) has global random maxima +/-0.25 dB,
  +/-1.5 cents and 0-0.5 ms lateness. **Round Robin** cycles
  a different kit with maxima +/-0.2 dB, +/-1 cent and 0-0.4 ms lateness.
  **Loose** uses maxima +/-0.6 dB, +/-4 cents and 0-3 ms lateness.
  Each factory preset now supplies its own per-group multipliers.
  Late Random only delays hits: a plugin cannot play before it receives a note.
- **Round Robin** selects Kick 2, Snare 1, Foot-close, Semi 2, Ride 1,
  Crash 2 and China 2. **Loose** uses Kick 1, Snare 2, Closed, Semi 5,
  Ride 2, Crash 3 and China 2.
- **Alternate** selects Kick 2, Snare 2, Closed, Semi 2, Ride 2, Crash 2
  and China 1; global variation maxima are +/-0.35 dB, +/-2 cents and 0-1 ms lateness.
  **Side Stick** uses Kick 1, Side-stick, Foot-close, Semi 5, Ride 1, Crash 1
  and China 1; global variation maxima are +/-0.3 dB, +/-2 cents and 0-0.8 ms.
  **China** uses Kick 2, Snare 2, Foot-stomp, Open, Ride 2, Crash 3 and China 1;
  global variation maxima are +/-0.4 dB, +/-2.5 cents and 0-1.5 ms.
  All presets include Splash, Cowbell, Stick, Pedal and automatic transition
  banks and use a wider spread: kick centered,
  snare 10L, hats 30L, low tom 35R, high tom 25L, ride 40R, crash 45L,
  China 45R, Splash 20L and cowbell 35L.
- **Evolve** is now the default: selection and variation continue across loop
  wraps, so the same recorded MIDI velocities do not produce the same
  performance on every pass. **Repeat** reseeds on a backward transport jump,
  including a loop wrap, for identical variations on each loop. Both modes
  restart their seeded performance on a new transport start.
  Each layer and role has independent random streams.
  State load and resume always restart selection. Identical seed, parameters,
  transport and MIDI events produce identical playback; the exact mid-pattern
  random-generator position is not saved. Changing Seed or Selection restarts
  selection without stopping existing tails.
- A missing/invalid kit mutes the instrument and logs the failing file;
  there is no substitute sound. The old status parameter stays hidden for
  state compatibility and is excluded from all UI/Q-Link mappings.

Closed/pedal articulations fade older open and semi-open ringing over 5 ms at
their actual (possibly delayed) onset. Partial closing transitions gently
fade older fully or partially open ringing over 30 ms. Partial opening
recordings can overlap other semi hats; opening does not indiscriminately
choke earlier tails. Older pending openings are cancelled, but newer opening events
are protected from an older delayed closing event. Omitted hits do not choke.
At 48 simultaneous voices the oldest is stolen. Extreme stacking can hit the
output safety clamp; lower Master if the sound becomes distorted.
The +3 dB calibration reduces output headroom by 3 dB; high Master settings
and dense stacking can clip even though the default test render is unclipped.

## Kit choices

| Slot | Choices | Recordings in each bank |
|---|---|---|
| Kick | Kick 1 / Kick 2 | 24 / 24 |
| Snare | Snare 1 / Snare 2 / Side-stick | 32 / 32 / 8 |
| Closed hat | Closed / Foot-close / Foot-stomp | 16 / 8 / 4 |
| Open hat | Open / Semi 1-7 | 18 / 10 per semi position |
| Low / high tom | Original low / high tom | 22 / 24 |
| Ride | Ride 1 / Ride 2 | 12 / 17 |
| Crash | Crash 1 / Crash 2 / Crash 3 | 11 / 12 / 8 |
| China | China 1 / China 2 | 8 / 6 |
| Splash | Splash (fixed) | 10 |
| Percussion | Cowbell (fixed) | 24 |
| Manual Stick | Side-stick (fixed) | 8 |
| Manual Pedal | Foot-close / Foot-stomp | 8 / 4 |
| Automatic closing | Semi 1-7 | 10 per semi position |
| Automatic opening | Semi 1-7 | 10 per semi position |

The primary Snare Sound selector can still replace the snare with side-stick.
The independent Stick slot also lets it coexist with a main snare.
There are no second tom families in this
sample set. All seven semi-open positions are available on Open Hat Sound,
Closing Hat and Opening Hat, each with five soft (1-63) and five loud (64-127)
recordings.
The existing 2/5 recording banks and WAV filenames are retained, with
1/3/4/6/7 appended. Numbered source recordings are used; the stray unreferenced
`hihatSemiOpen1_OH_P_.wav` is not included.
Foot-close and foot-stomp retain the original -19/-20 dB gains but are separate
choices covering velocity 1-127, rather than switching at velocity 100 as in
the original SFZ. Side-stick, foot hats, Crash 3 and both chinas have one recorded velocity layer;
Vel Response still controls their volume. Ride 2 adds a soft 1-30 layer, with
medium hits at 31-80 and loud hits at 81-127.

Cowbell uses three original velocity layers, each at -6 dB, with eight
recordings per layer. It is downmixed to mono and occupies **1.9 MiB** of
sample RAM. The selected sample set contains no woodblock family.

Only selected banks occupy sample RAM. The full **27-bank, 390-recording**
library uses **217.7 MiB on the SD card**. All 340 prior WAVs are unchanged;
the five restored semi-open families add 50 stereo recordings. Splash reuses
its existing recordings rather than duplicating them on disk.
Across all thirteen playable components and two automatic transition banks,
PCM buffers range **57.3-139.0 MiB**.
Current factory sample RAM: Tight **111.8 MiB**, Round Robin **82.3 MiB**,
Loose **88.7 MiB**, Alternate **98.0 MiB**, Side Stick **85.9 MiB**,
China **114.1 MiB**, Expressive **108.9 MiB**.
Tight's second transition bank adds **4.9 MiB** versus 1.8.1; no WAVs were added.
Selecting an unused semi family does not load all seven.
Extra banks share immutable PCM with identical primary banks,
but have independent sample-selection histories. Muting a component with its
Level control does not unload its recordings.
These numbers exclude host/plugin overhead and temporary single-file loading
buffers, and do not predict the MPC's total memory percentage.

During playback a changed choice is queued and the current kit keeps playing.
When stopped, the audio callback silences voices and hands the banks
to a background loader. It frees each changed bank before loading its
replacement; unchanged banks are reused. Pads are muted during **Loading**,
and selection is reseeded on completion. Rapid edits are coalesced, and later
edits during a load are applied afterward. No files, allocations, deallocations
or locks are used in the audio callback.

Allow loading to complete after choosing a kit or opening a saved project:
notes sent while loading are discarded. Individual sound selectors preserve Root MIDI
and the other controls; factory presets reset them to their preset values.
New projects default to Tight, with all thirteen playable components enabled and subtle
automatic substitutions/omissions. Selecting a factory preset installs the
new note assignments; opening an existing state retains its saved layout.
Older states retain their saved primary selections, controls and root.
Previously crash-selected China/Splash moves to its separate slot on the old
crash key, carrying its controls and seeded selection stream; the physical
crash takes an unused key. Pre-1.8 Splash selections in the old Accent slot
move their note and four controls to the independent Splash slot.
Version 1.8.1 activates every component even when an older state saved it Off,
using the first bank where no sound was selected. Existing alternate choices
are migrated without shifting to a different sound. Newly introduced manual
keys in older states avoid collisions with saved assignments.
Version 1.9 removes manual semi-note routing, even in older states. Saved
primary note assignments remain; choose a factory preset to install the new
thirteen-key layout. Older semi-bank choices become closing-bank choices.
Migrated layouts and controls persist when re-saved. Selecting a factory preset
resets all assignments and controls to that preset's values.
A failed bank load
logs the error, releases sample buffers and mutes all pads; choose a valid
bank to recover, or reinstall the complete folder if its files are missing.
An unsupported state extension logs an error and mutes playback; restore a valid
state or reload the plugin.

## Automatic performance variation

**Vel Spread** (0-20%) is the maximum width around each incoming recorded
velocity, not a fixed MIDI-unit offset or a standard deviation. A
centre-weighted triangular distribution favors small changes: at 5%, velocity
20 varies roughly 19-21 and velocity 100 varies 95-105. The width narrows
symmetrically near 1/127, preserving the recorded mean rather than biasing it
by clipping. At 1 and 127 it is zero. Integer rounding can make very small
spreads on quiet notes inaudible.

The varied velocity chooses the recorded velocity layer and controls playback
gain through Vel Response. Layer crossings can be more audible than the
numeric change suggests. Start around 2-7%, keeping global Level Random small
so its additional gain jitter does not overwhelm the velocity variation.
Every preset now uses a distinct group profile, with Kick Late Amt and
Kick Pitch Amt 0% to keep the pulse steady.

**Skip** omits an incoming hit without inserting a replacement. **Protect
Strong**, enabled by default, applies full omission probability through
velocity 32, reduces it linearly to zero at 96, and never omits velocities
96-127. This is a velocity heuristic, not knowledge of downbeats or backbeats.
All factory presets keep Kick Skip 0% and enable protection, while allowing
conservative omissions on softer snare and hat hits.
The manual foot-hat key is exempt from Hats Skip: an explicit pedal closure
always happens, even at a quiet velocity or with its Level muted.

| Preset | Vel Spread Kick/Snare/Hats/Other (%) | Skip Snare/Hats (%) | Stick/Pedal Chance (%) | Hat Transition (%) | Closing/Opening positions |
|---|---|---|---|---|---|
| Tight | 2/5/5/3 | 1/2 | 3/1 | 25 | 2/5 |
| Round Robin | 2/4/5/2 | 1/2 | 4/0 | 25 | 1/5 |
| Loose | 3/8/10/5 | 4/6 | 7/3 | 55 | 3/7 |
| Alternate | 2/6/7/3 | 2/3 | 5/2 | 35 | 3/5 |
| Side Stick | 1/5/6/2 | 2/3 | 0/0 | 25 | 1/7 |
| China | 2/6/8/4 | 2/4 | 6/0 | 40 | 3/5 |
| Expressive | 2/6/7/3 | 3/4 | 6/2 | 40 | 2/5 |

These are nominal odds. Strong-hit protection reduces Skip and Stick Chance,
not hat-position variation.
Loose also permits Other Skip 1%; the other presets leave it zero.
Side Stick does not redundantly substitute side-stick for a main side-stick.
Presets with a foot sound in the closed-hat slot leave Pedal Chance zero.

On **KIT**, Stick/Pedal Chance (0-25%) select alternate recordings
instead of layering another sound:

- Stick Chance can replace main snare hits when the main snare is not already
  side-stick. Protect Strong also reduces this
  probability on louder snares.
- Pedal Chance can replace the main closed-hat sound, but does not turn
  explicitly selected foot-hat sounds into another articulation.

**Hat Transition** (0-100%) replaces the old unconditional Semi Chance.
The engine remembers the most recent surviving hat event's intended position
and MIDI-event spacing. An opposite closed/open hit within **Hat Window**
(20-500 ms; factory default 200 ms) can use its Closing Hat or Opening Hat
recording. The first hit after a long gap is normal, and subsequent hits at the
same intended position return to their normally selected sound, even if the
previous hit used a partial recording. Other drums do not reset this history.
This is a practical inference from note events, not a continuous pedal-position
simulation or look-ahead at future notes.

Set Hat Transition to zero for ordinary hats without partial replacements.
At 120 BPM, sixteenth notes are 125 ms apart and fit the default window;
eighth notes are 250 ms apart and need a larger window. Opening from a recent
manual foot closure is eligible too. Explicit foot articulations are never
replaced with semi hats, and identical primary/transition banks are not
substituted redundantly.

Pedal and partial-closing substitutions are mutually exclusive and share one
draw. Pedal Chance retains its probability; Hat Transition uses up to the
remaining probability, so their sum cannot exceed 100%.
Skipped stick-hat notes do not change the inferred position or choke tails.
Transport starts, Repeat loop wraps, Seed/Selection changes and CC 120/123
clear transition history; Evolve carries it across loop wraps.

Manual Stick/Pedal inherit Snare/CHat Tune, Length and Pan,
respectively, with their own Level controls on ACCENT. Automatic substitutions
retain the incoming component's level, tune, length and pan; the chosen extra's
Level supplies an additional trim. **Hat Trim** controls both automatic
closing and opening recordings. Muting the main snare therefore also mutes
its automatic side-stick substitutions, without muting the manual stick key.
Assign extras independently on the rightmost NOTES page. Duplicate hat keys
still follow the chronological damping rules.

**Expressive** starts from Tight with China 2, closing Semi 2/opening Semi 5,
Stick/Pedal Chance 6/2%, Hat Transition 40%, Snare/Hats Skip 3/4%,
and velocity spreads 2/6/7/3%.
Protection reduces the actual skip/side-stick odds on stronger hits.
Kick Skip, Kick Late Amt and Kick Pitch Amt are zero. This is the recommended
starting point for a played groove that should subtly change on each loop.

These features change the instrument's audio, not the stored MPC MIDI notes.
They do not insert new notes into rests, create fills, infer hand identity or
understand phrase structure. Timing variation only adds lateness.
Seed, settings and MIDI events determine the performance; independent random
streams keep velocity spread, omissions and substitutions from disturbing
existing pitch/level/delay draws. Disabling those features consumes no draws
from their streams. Loading a pre-1.7 state resets velocity spread, omissions
and substitution chances rather than retaining a previous Expressive profile.
Manual sounds remain available.
The skin uses the SDK's documented sub-tab format. The instrument has been
used successfully on an MPC One+; check CPU/memory use on your own device
and kit rather than treating desktop host measurements as MPC benchmarks.

## Build

See the root README for Python requirements and virtual-environment setup.
Run these commands from the standalone repository root:

```
git submodule update --init --recursive
python -m pip install -r requirements-build.txt
python prepare_samples.py "C:\path\to\SalamanderDrumkit"
python build.py
python tests\run_tests.py
python build.py --package
```

Sample preparation refuses to overwrite Content unless explicitly run with
`--replace` to regenerate this script's previously prepared kit.
It leaves the original library untouched. The manifest and preparation report
record the exact source recordings, trims and channel counts. All samples stay
at 48 kHz. Kick, snare, both toms and cowbell are mono (left/right averaged); closed/open
hats and cymbals remain stereo. Original recording counts and tails are unchanged.
Sample buffers remain signed 16-bit PCM in RAM. Only the values needed for
playback are converted to float, with sample-rate-correct linear interpolation
and mixing into the MPC's required 32-bit float stereo output.

Mono recordings now receive **per-recording peak-loss compensation** during
preparation. After the same trims and fades, the averaged mono waveform is
scaled to the larger absolute peak of its original left/right channels.
Each recording retains its own original peak: this is not normalization of
all hits or velocity layers to a shared level. Both positive and negative
peaks are considered; fully cancelling channels are rejected rather than
producing silence. PCM16 rounding is the only remaining peak discrepancy.
`preparation.json` records the applied compensation and actual prepared peak.
Stereo recordings receive no such compensation.

The original eight banks alone occupy **83.9 MiB**, down from **196.7 MiB**
in 1.1.1 (57.4% less). Peak compensation changes mono sample amplitudes, not
recording counts, trims, tails, channel counts or RAM/storage size.
Current kit totals above include the additional playable/transition banks.
The project-local skin generator preserves the SDK's ordered/repeated JSON
fields and adds the 128 note-label replacements for discrete note controls.
Run it after rebuilding native parameter metadata when changing the UI;
the normal SDK build copies these generated `skins` verbatim.

## Install

Copy the **entire** `build\jsmith13 - VST - Salamander Kit` folder into a
`VST2 Plugins` folder at the root of an MPC-accessible drive. Both ARM builds,
Plugin Skins and Content must travel together. Requires **MPC OS 3.10.1 or
later** and Preferences > Enhancements (Beta) > **Enable Enhancements** and
**External Plugin Support**. Load from External Plugins on a Plugin Program.
This instrument does **not** run on the effects-only MPC Sample.

For an upgrade, shut down the MPC before moving the SD card, replace the
whole plugin folder and restart. Do not combine new Content with an older
binary: 1.6.0 pairs compensated mono samples with the +3 dB calibration;
1.5.0 added cowbell to the bank manifest, 1.4.0 separated Accent,
1.3.0 introduced bank selectors,
and versions before 1.2.0
also require stereo samples.

## Samples and license

Salamander Drumkit by **Alexander Holm**:
https://archive.org/details/SalamanderDrumkit

The samples and this adapted sample library are **CC BY-SA 3.0 Unported**:
https://creativecommons.org/licenses/by-sa/3.0/

Changes: subset selection (evenly spaced source indices where there are more
than eight hits), leading/trailing silence trimming, short boundary fades and
conversion from 24-bit to 16-bit PCM, and mono downmixing of kick, snare, toms and cowbell.
Mono peaks are restored to each recording's original post-trim/fade stereo
peak; there is no common full-scale normalization. Original SFZ
velocity boundaries and layer gain offsets are retained for the selected
drums, except the selectable foot hats' extended velocity ranges; this is not
a full SFZ player. Snares-off and ride-bell
articulations are not included in this version.
The malformed `kick_OH_P_1.wav` contains multiple events over 44 seconds and is
excluded; the soft kick pool uses recordings P_2 through P_9 instead.

`Content\ORIGINAL_LICENSE.txt` preserves the original author's license notice;
`Content\ATTRIBUTION.txt` credits the source and marks modifications. The plugin
code uses the MIT-licensed SDK and is separately MIT licensed (see LICENSE).
The author's expanded license note says ShareAlike applies to modified samples
and sample libraries, not to produced music.

## Limitations and validation

No on-device sample import, sample-browser integration, separate audio outputs,
SFZ loading or continuous pedal openness.
Only hats have automatic choking; separate cymbal choke recordings are not used.
The original kit loads at construction; changed banks load on a worker after
audio processing yields ownership. The loader accepts PCM16 mono/stereo WAVs
only. Each instance owns its selected PCM16 samples.
Mono downmixing can change timbre or level if the source channels differ in
phase, so audition the drums after upgrading. Actual CPU and touchscreen behavior
still require testing on hardware; a native simulator is not a hardware
performance guarantee.

Focused regressions cover every bank's audio and gain, selected-only memory,
stopped-only loading/muting, concurrent selector edits, resets during loading,
old/new saved states, startup restoration, failed-load recovery and heap
allocation/deallocation detection inside the audio callback.

Version 1.6.0 validates native/ARM32/ARM64 builds, note assignments/layering,
pan labels and left/right routing, all new banks, foot/semi-open choking,
old-state migration, cowbell and discrete Q-Link metadata. Factory audio intentionally
changes because every preset has variation, distinct sounds and wider panning.
All 150 stereo WAVs remain byte-identical to 1.5.0; the 190 mono recordings
have their original stereo peaks restored. Peak-compensation edge cases and
the fixed +3 dB gain at default/custom/saved Master trims are tested.
Existing project levels are intentionally louder after upgrading; saved
control values and routing remain unchanged. Touchscreen behavior,
physical output routing and actual MPC CPU/memory usage require hardware audition.

This project includes a small SDK adjustment in `sdk\framework\mpc_plugin.h`,
applied by the build wrapper from `patches\mpc-plugin-sdk.patch`:
valid empty extra-state blocks are delivered to `loadExtraState()` too.
Pre-selector chunks have empty extensions; delivering them lets the plugin
restore original banks rather than retaining a previously chosen alternative.
New chunks include a versioned extension and store sound/note choices as parameters.
The UID and all earlier parameter IDs/order are unchanged.
The SDK also reports normalized one-step increments for discrete parameters
through `effGetParameterProperties`; older metadata only supplied integer steps.
The generated UI provides matching sound-choice and note labels. Hardware
Q-Link behavior still needs confirmation on the MPC.

Run the SDK host simulator after building:

```
sdk\.sdk-tools\host_sim.exe "build\native\salamander-kit.dll" test --playing --notes 72,77,79,81,83,84,86,88,89,93,95,96,98 --seconds 3 --wav "build\test.wav"
```

Run focused instrument regressions (audio comparisons, selection, velocity
edges, MIDI, choke behavior, state, replay and missing samples):

```
python tests\run_tests.py
```
