# Frame Window Counter — v0.1.0

An original Geometry Dash timing-analysis mod inspired by the concept of counting
input windows rather than counting 60 Hz frame-perfects.

**Target:** Geometry Dash **2.2081**, Geode SDK **5.11.2**, Windows x64 and Android64
build targets. This is source code, not a compiled or installable mod package.
The standalone scan algorithm passes its synthetic acceptance tests; the native
Geode integration still needs compilation and testing in GD.

## Getting the installable mod

### GitHub Actions (no compiler setup required)

1. Create a GitHub repository and extract this zip. Upload **all the contents** of
   the extracted folder to the repository root (not the outer folder).
   Include the hidden `.github/workflows/build.yml` file. GitHub Actions requires
   the workflow to be at that exact relative path.
2. Open **Actions → Build Frame Window Counter → Run workflow** (a push also starts it).
3. Wait for the Windows or Android64 build job to finish. Open its artifact
   `FrameWindowCounter-Windows` or `FrameWindowCounter-Android64`.
4. Download and extract the artifact, then put the resulting
   `fdlbricks.frame-window-counter.geode` file in your GD installation's
   `geode/mods` directory. On Android, import the package through Geode's mod installer.
5. Restart Geometry Dash. **Do not rename the source zip to .geode.**

If the job fails, read the Actions log before installing. The workflow has not
been run here; compatibility with the exact SDK must be verified there.

### Local Windows build

Install the [Geode CLI and development dependencies](https://docs.geode-sdk.org/)
and SDK **v5.11.2**; ensure `GEODE_SDK` points to that SDK. In this directory:

```powershell
geode build
```

The package/build directory is reported by the CLI. Alternatively use the CI route
above (it selects the SDK declared in mod.json).

## Using the counter

Start a classic, non-practice level from the beginning. Disable Click Between
Frames, Click on Steps, TPS bypass, noclip, randomization, macro/replay mods,
speedhack and physics-changing mods. Do not start from a start position. Close
other mods that may change input ordering, game state, or the pause screen.

- **Record:** Pause and click Record. The mod resets to the beginning and records
  jump button press/release transitions on the game's command ticks. Play to the
  end in one attempt. Dying while recording discards the failed attempt and starts
  a fresh tape on the normal retry. Reaching the end saves the tape in memory and
  returns to the start. A recording may include separate P1/P2 inputs.
- **Scan:** Pause and choose Scan. A baseline replay must reach the end before
  any windows are counted. The scanner replays the whole recorded attempt
  with one event shifted at a time, until it finds the first failure on either
  side or reaches its configured search radius. Other inputs stay fixed.
  It automatically restarts trials. Depending on level length, input count and
  scan radius, this may take minutes or many hours. Start with a very short level
  and a small radius while validating the mod.
- **Replay:** Once scanned, replay the original route with the HUD accumulating
  the corresponding measured windows at each recorded press or release. The
  most recent window is shown in the detail line.
- **Stop:** Cancel the current operation and return to the beginning. An already
  finished recording is kept, but an interrupted scan is discarded.
- **CSV:** Write scan data to `frame-windows.csv` in the mod's save directory.
  It is also written automatically when scanning finishes. The last successful
  export overwrites the previous CSV. Copy/rename it if you want to retain it.

The tape and results are kept for the current PlayLayer only; exiting the level
clears them. The CSV persists. A recording and scan operate as analysis runs,
requesting test mode and bypassing the normal level-complete handler. This is
not intended to earn progress or leaderboard credit; normal game statistics
behavior has not been runtime-tested.

## Reading the HUD

- Rows 01 through 20 count measured, uncapped windows of those exact widths.
- 21+ counts uncapped widths above 20.
- CAPPED counts measured lower bounds limited by the search radius, separately
  to avoid reporting them as exact. Replay displays a greater-or-equal prefix.
- TOTAL counts all measured events, including capped ones.
- The reddish 1–3 categories are the tightest timings.

One normal command step represents a nominal 1/240 s (about 4.167 ms).
For a given event, the width is:

```
window = successful earlier shifts + 1 (original input) + successful later shifts
```

Example: an event at tick 100 succeeds at 98, 99, 100, 101 and fails at 97 and
102. Its contiguous width is four steps. A different safe timing island beyond
a failing tick is deliberately excluded. The scanner also prevents shifts
that reverse the original order of presses/releases on the same key.
A capped value is a lower bound, not an exact width.

The CSV includes event index, nominal tick and milliseconds, player, action,
earlier/later bounds, width and a capped flag.

## Important accuracy limits

This is a full-route, single-input-perturbation measurement, **conditional on
the recorded route and all other unchanged input times**. It is not NaN GD's
original tool, source, UI, or proprietary precision metric. It does not calculate
sigma/second or fractional CBF timing windows. It cannot count a level's
route-independent, objective difficulty: multiple paths or mutually dependent
timings can give different results. The baseline verifies only that the selected
recording can reproduce a completion, not that random level state is identical
on every trial. Avoid random triggers and nondeterministic physics mods.

This prototype rejects platformer/practice/test mode and half-step input timing.
It uses a 10-second nominal tick timeout beyond the recorded ending. A shifted
route that takes longer is treated as unsuccessful. The scanner runs at the
game's ordinary speed, rather than attempting unsafe speedup or incomplete
physics snapshots. It does not support checkpoint-only scans, persistence of
the macro itself, automatic clicks outside the explicit scan/replay mode, or
CBF.

## Verification

Standalone test:
```sh
g++ -std=c++20 -Wall -Wextra -Werror -pedantic tests/test_scan.cpp -o fw-tests
./fw-tests
```

Synthetic regression coverage includes baseline failure, contiguous widths,
capped windows, press-only scans, key ordering, cross-key timing edits and
histogram accumulation. A native smoke test is still required:

1. Compile with the SDK and confirm mod loads and settings are visible.
2. Test a short one-jump classic level in normal mode with other mods disabled.
3. Record a completion; scan with radius 2 or 3; baseline must succeed.
4. Confirm that a replay grows the histogram at the matching inputs and does
   not grant completion progress.
5. Compare the CSV width of a single jump with controlled manual tick variations.
6. Confirm death, retry, pause, cancel, and returning to the menu do not crash.
7. Test dual inputs, portals and long levels separately before relying on results.

## References used for version/API verification

- Geode SDK release v5.11.2: https://github.com/geode-sdk/geode/releases/tag/v5.11.2
- Official build workflow: https://github.com/geode-sdk/build-geode-mod
- 2.2081 processCommands signature: https://gd-src.undefined0.dev/2.2081/GeometryDash.exe/GJBaseGameLayer__processCommands
