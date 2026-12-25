# Frame Window Counter v0.5.0

For **Geometry Dash 2.2081**, **Geode 5.11.2**. Windows x64 and Android64 build
targets. Original 240 TPS full-route timing-window analyzer inspired by frame
window counting videos, with your requested feedback palette and group labels, a tintable 120x120 circle sprite, practice-checkpoint recording, GDR2 macro import, and an editable watermark below the in-game percentage.

**This ZIP is source code, not an installable .geode package.** The standalone
C++ tests pass; the MP3s decode successfully. A native build and runtime smoke
test in the specified GD/Geode versions are still required.

## Build / install

### GitHub Actions (recommended)

1. Create a GitHub repository (or open your existing v0.1.0 repository).
2. Extract this ZIP to the repository root. Copy or replace **all** contents,
   including `.github/workflows/build.yml`, `resources/`, `src/`, and
   `mod.json`. Commit the changes.
3. Open **Actions > Build Frame Window Counter > Run workflow**. Pushing a
   commit should also run the workflow automatically.
4. Download the **FrameWindowCounter-Windows** or **FrameWindowCounter-Android64**
   artifact once the build succeeds; extract the actual
   `fdlbricks.frame-window-counter.geode` package.
5. Close GD, place the .geode in `geode/mods` (or import it using Geode's installer
   on Android), then restart GD.

If the build fails, inspect the Actions log. Do not copy the source ZIP into
`geode/mods` or rename it to .geode.

### Local development

Install the Geode CLI, platform compiler and CMake dependencies, set GEODE_SDK to
the Geode v5.11.2 SDK, then run:

```sh
geode build
```

## How to use

The **FW** button on the GD main menu and pause menu opens the same custom
control popup. There are Record, Import GDR2, Scan, Replay, Stop and Export CSV buttons,
speed and scan range controls, release/marker/ding/HUD/watermark toggles, HUD
scale, a watermark text editor and a Sounds popup.

**From the main menu:** Record arms the next classic level you enter. Scan or
Replay arms the respective operation for the saved level. Enter the same,
unchanged level that produced the recording; a mismatch cancels the action
rather than replaying on an unrelated level. Stop cancels an armed action.

**In a level:** pause, select FW, choose an action, close the popup, then press
Resume. The requested operation will apply on the next gameplay update.

1. Choose **Record** and finish a classic level. In normal mode the recording
   starts at the beginning; death clears the failed take so you can retry.
   In **Practice Mode**, recording starts from the last saved checkpoint. If
   you die or restart, only that take is cleared and the game retries from the
   checkpoint. Finish the level from that checkpoint to save the input tape.
   Practice recordings are tagged separately from normal-mode recordings.
2. Choose **Scan**. The original recording must reproduce a clear before any
   windows are measured. Each trial shifts a single recorded input and checks
   whether the full level still completes. Shift limits apply on each side.
   Long levels and many events can take considerable time.
3. Choose **Replay**. The original path is played back in analysis/test mode.
   At every counted press or release, its grouped HUD row increases by one,
   the tinted `circle.png` sprite appears at the player's location with the
   **actual numerical frame-window width to its left**, and the group's MP3
   plays. The sprite expands/pulses and is removed after about 0.55 seconds.
   The labels display actual widths (e.g. 5 or 6), not ranges.
4. **Stop** cancels active analysis and returns to the start. In-level analysis
   actions are queued until Resume.
5. **Export CSV** writes `frame-windows.csv` to the mod save directory. A
   successful scan exports this same file automatically.

The most recent completed recording and successful scan are kept in
`last-route.fwc` in the mod's save directory, even after exiting the level
or restarting GD. A fingerprint of the level name, data and ID prevents
automatic use against a different level. The newest completed recording
replaces the previous saved route. An interrupted scan does not replace a
previously successful persisted scan. Practice recordings are marked as
practice-mode routes; scan/replay must be run in Practice Mode from the same
checkpoint used for recording. The mod saves the input tape, not the game's
checkpoint snapshot, so recreate that checkpoint if you leave/re-enter the
level.


### Importing GDR2 macros

Use **Import GDR2** from the FW popup. From the main menu, the mod queues the
macro and binds it to the matching level when you enter that level. From the
pause menu, the macro is checked against the currently open level and bound
immediately. The imported input tape is then available to **Scan** or **Replay**
like a recording made by FWC. The route metadata (level ID/name and imported
source flag) is persisted in `last-route.fwc`.

The importer reads the GDR v2 binary layout (metadata, level identity, P1/P2
frame-delta input streams, and optional extension blocks); it does not merely
rename or accept a file based on its `.gdr2` extension. It preserves raw input
events exactly, including repeated press/release states used by some writers
such as Eclipse; these are valid GDR2 records, not parser errors. The current scanner
supports classic, non-platformer **Geometry Dash 2.2081 at 240 TPS** macros with
up to 10,000 jump input events. By default, only press events receive window
measurements; every event, including releases and repeated release records, is
still replayed in its original order. Macros with platformer mode, a different
recorded game version/TPS, death markers, or no level identity when imported
from the main menu are rejected. A GDR2 game-version value of `0` is treated
as unspecified and shown in the import summary; the unmodified baseline replay
must still complete before any timing results are accepted. Custom GDR2
input-extension bytes are safely skipped; they are not interpreted as physics
corrections, so macros that rely on those extensions may not reproduce exactly. If the macro has no level ID or
name, import it from the level's pause menu to bind it manually.

### Watermark

The watermark is centered directly below the in-game percentage label. In the
FW popup, **Watermark ON/OFF** toggles it and **Edit text...** opens a text
editor; **Reset to FDL Counter** restores the default. The same options are also
available in the Geode mod settings (`Show watermark` and `Watermark text`).
The watermark follows the percentage label and hides when the percentage itself
is hidden. It is not burned into exported CSVs or macro files.

## HUD, circle and MP3 mapping

The marker image is `resources/circle.png` (120x120 RGBA). Replace this file
with another monochrome white-mask/black-center circle to customize the shape;
keep the filename and dimensions so Geode packages the expected resource. White
pixels are recolored with the frame-window group tint at runtime.

The top-left HUD shows these **seven vertically stacked rows**, with each count
starting at zero during replay:

| Exact width | HUD row | Color | MP3 |
|---|---|---|---|
| 1 | 1: 0 | #fe6151 | d1.mp3 |
| 2 | 2: 0 | #fdb551 | d2.mp3 |
| 3 | 3: 0 | #fff57e | d3.mp3 |
| 4 | 4: 0 | #ffffff | d4.mp3 |
| 5 or 6 | 5-6: 0 | #87ed8e | d56.mp3 |
| 7 or 8 | 7-8: 0 | #70c2fc | d78.mp3 |
| 9–12 | 9-12: 0 | #767ef6 | d912.mp3 |

All three feedback elements share one lookup table: the HUD, circle tint and
MP3 use exactly the same group. Capped measurements and exact widths above 12
are not classified into these seven groups (no misleading color, circle or ding).
They are retained in the CSV, which also lists the exact width, lower bound flag,
nominal tick, milliseconds, action, player, and the group when known.

The mod cannot know an input's survival window before measuring it, so markers
and dings are emitted during **Replay**, not during the original recording or
every trial of the scan. During scanning, the HUD shows measured group totals
as trials finish. During replay it grows from zero at the recorded inputs.

## Custom sounds

Seven original short synthesized bell sounds are bundled as valid MP3 files.
They are defaults, not sounds copied from NaN GD or another mod. The
`Sounds...` popup has preview buttons for all seven groups, volume controls,
and **Open MP3 folder**. On Android it displays the path instead.

On the first open, the mod creates a `sounds` subfolder in its save directory
and copies any missing default sounds into it. Existing custom MP3s are never
overwritten. Replace the files in that folder, keeping the names exactly:

```
d1.mp3
d2.mp3
d3.mp3
d4.mp3
d56.mp3
d78.mp3
d912.mp3
```

Use valid MPEG layer III audio. Restart GD after replacing files to avoid
playing a cached FMOD sound. Delete an individual custom file to restore its
default on the next popup open. To customize the built-in defaults before
building, replace the matching files in the source project's `resources/`
folder. `scripts/generate_dings.py` recreates the included original sounds
(requires Python 3 and FFmpeg).

## Speedhack

The popup controls **0.25x, 0.5x, 0.75x, 1x, 1.5x, 2x, 3x, 4x, 6x, 8x and
10x** analysis speeds. Use the minus/plus buttons, or the 1x reset. The mod
applies this to the game-update budget for Record, Scan, and Replay only.
At speeds above 1x, larger budgets are split into normal-size game updates
instead of one oversized delta. Normal levels and menu UI remain at vanilla
speed; song playback and the sound effects' pitch are not speed-adjusted.
High values can be CPU-intensive and precise playback still depends on a
successful baseline replay. Use 1x while diagnosing timing discrepancies.

## Measurement limits / validation

The result is **conditional on this particular recorded route** and every
other input holding its recorded timing. It is not a universal or
route-independent measurement of a level's difficulty. Only press events are
measured by default; release events are still replayed, and the `Measure
releases` setting can include their windows when needed. A window width counts
surviving integer input positions on the 240-TPS game-step timeline, not
rendered monitor frames. At nominal 240 TPS
one command step is approximately 4.167 ms. The calculation is:

```
width = successful contiguous earlier shifts + 1 + contiguous later shifts
```

For example, earlier shifts -1 and -2 and later shift +1 succeed, while -3
and +2 fail. The window equals 2+1+1 = 4 frames. A separate safe timing island
past a failure is excluded. Same-key press/release order is preserved. If a
window extends beyond the scan radius, it is marked capped and never counted
as an exact width. Trials must reach the end within the recorded end tick
plus a nominal ten-second allowance.

Use classic levels. Normal-mode recordings start from the beginning; practice
recordings start from the last checkpoint and must be scanned/replayed from that
same checkpoint in Practice Mode. Disable CBF, Click on Steps, TPS bypass,
noclip, macros, randomization, and other physics/input/speed-changing mods.
Half-step input timing, platformer and editor/start-position test runs are
unsupported. Random triggers,
nondeterministic game state, and different routes can produce different
windows. This mod does not implement NaN GD's sigma/second metric or original
proprietary code/UI. It requests GD's test-mode flag and bypasses the normal
completion flow during analysis; completion/progress behavior still needs
native smoke testing before relying on it.

Run all SDK-independent tests:

```sh
g++ -std=c++20 -Wall -Wextra -Werror -pedantic tests/test_scan.cpp -o fw-tests
./fw-tests
g++ -std=c++20 -Wall -Wextra -Werror -pedantic tests/test_gdr2.cpp -o gdr2-tests
./gdr2-tests
```

Tests cover baseline failure, exact windows, capped values, press-only
measurement, same-key input ordering, grouping/color/sound lookup, cumulative
replay counts, backward-compatible route serialization, GDR2 binary metadata,
P1/P2 delta decoding, optional extension skipping, unsupported metadata and
malformed/truncated files. The exact user-supplied Eclipse `FRAMEWINDOWTEST2.gdr2`
is embedded as a regression fixture, including its repeated release events.

Native smoke-test checklist:
- Build and launch in GD 2.2081 / Geode 5.11.2 with other gameplay mods disabled.
- Open FW from the main menu and pause menu; verify every popup control.
- Import a known 2.2081 / 240 TPS classic GDR2 macro from both menu and pause
  popup, verify its level ID/name binding, then scan and replay it. Also verify
  a wrong-level macro and unsupported FPS/game-version files are rejected.
- Toggle the watermark, change its text, reset it, and verify its position
  remains centered immediately under the percentage as the percentage changes.
- Verify the seven default MP3 files play from the Sounds popup and replacing
  one in the designated folder changes that sound after restart.
- Record an easy short level in normal mode, then repeat from a practice checkpoint; scan a small radius at 1x and verify each baseline clears.
- Replay and check each measured event (circle sprite, label left of circle,
  exact tint, ding and grouped HUD increment). Verify normal completion is not credited.
- Repeat at 0.5x and 2x, then test faster values. Compare the same route's scan
  results to 1x; investigate any differences rather than trusting them. The
  speed scaler carries leftover simulation time instead of dropping large
  render-frame deltas.
- Exit/reenter, verify the saved route is matched; arm Replay from main menu.
- Test death, restart, pause/stop, wrong-level cancellation, and CSV export.
- On Android64, test popup touches, sound paths and performance separately.

References checked for bindings / build setup:
- SDK release: https://github.com/geode-sdk/geode/releases/tag/v5.11.2
- Official CI action: https://github.com/geode-sdk/build-geode-mod
- Popup API migration: https://github.com/geode-sdk/docs/blob/main/tutorials/migrate-v5.md
- Resources API: https://github.com/geode-sdk/docs/blob/main/mods/resources.md
