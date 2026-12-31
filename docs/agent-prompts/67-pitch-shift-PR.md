# 67 — Clip pitch-shift (spec 64)

Branch `feature/pitch-shift`. Implements `docs/agent-prompts/64-pitch-shift.md`:
a clip's `pitchSemis` (±12, default 0) transposes it at the same timeline
length. `Clip::pitchSemis` was already modeled and serialized, so this package
is the policy, the DSP composition and the UI. Record written by the
orchestrator from the finished tree (the agent's run ended before the record).

## What changed, per file

- **`src/model/ClipStretch.h`** — `kMinPitchSemis`/`kMaxPitchSemis` (-12..+12),
  `ClampPitchSemis`, `PitchFactor` (2^(semis/12)), `ClipPitchFactor`, and the
  single helper `ClipStretchStage(c)` that the engine, the exporter and the
  drawing all call, so they cannot disagree about when the stage runs or what
  ratio it gets. Pitch composes the two stages that already exist: read the
  source P times faster, hand the `Stretcher` the ratio `stretchRatio * P`,
  which keeps the consumed source span (lengthFrames / ratio) and the timeline
  length exact. At 0 semitones `needed` is false and the path is byte-identical
  to M7.2.
- **`src/model/Project.h`** — documents the `pitchSemis` contract on `Clip`.
- **`src/model/ProjectIO.cpp`** — clamps the stored pitch into ±12 on load.
- **`src/model/Commands.h/.cpp`** — `SetClipPitchCommand` (narrow: pitch only,
  so a pitch edit never swaps the stretch ratio; coalesces with the previous
  pitch command on the same clip).
- **`src/model/ProjectTimebase.cpp`** — the rescale path accounts for the
  composed stage.
- **`src/engine/Engine.{h,cpp}`, `src/engine/Exporter.cpp`** — both drive
  `ClipStretchStage`: the read-rate factor becomes the resample factor and the
  stretcher gets the composed ratio, so a bounce matches playback by
  construction.
- **`src/ui/TimelineView.{h,cpp}`** — a pitch field on the clip strip
  (`ClipPitchFieldRect`) with a `±n st` badge beside the stretch badge; click,
  drag and the step keys edit through `SetClipPitchAt` →
  `SetClipPitchCommand`; drawing calls `ClipStretchStage`.
- **`docs/`** — CHANGELOG, README, ARCHITECTURE, PLAN_1.0, ROADMAP, USER_GUIDE
  lose the "pitch-shift is out" line and describe the feature.

## Tests

- `tests/stretch_tests.cpp` (+195 lines, **157 checks**): `ClampPitchSemis`,
  the exact `PitchFactor` endpoints (2.0 / 1.0 / 0.5), the composed ratio and
  the unchanged consumed span, 0 semitones taking the old path, the stretcher's
  pitch on a known tone.
- `tests/exporter_stretch_tests.cpp` (+92 lines, **46 checks**): the bounce of
  a pitched clip equals the direct path — the "a bounce sounds identical to
  playback" rule.
- `tests/projectio_tests.cpp` (+74 lines, **299 checks**): `clipstretch`
  round-trip of `pitchSemis`, clamp on load, byte-identity at 0.
- `tests/ui_pitch_shift.h` (248 lines) + call in `tests/ui_functional_tests.cpp`
  (`TestClipPitch`): posts the clip pitch edit through the timeline, asserts the
  model, the badge rect, Undo and the stretch ratio staying put.

## Verification

- `cmake -S . -B build-host && cmake --build build-host -j8 && ctest --test-dir build-host`:
  **80/80 passed** (stretch_tests 157 checks, exporter_stretch_tests 46,
  projectio_tests 299).
- `sh scripts/haiku_syntax_check.sh` on every touched `.cpp`: **all OK**
  (the four `Flac*/Vorbis*` FAILs in a full run are pre-existing).
- Haiku VM build / `ui_functional_tests` / `DAW_UI_SHOTS`: not run in the
  worktree — `TestClipPitch` is added for the owner's VM pass.

## Open items

- VM `ui_functional_tests` and the screenshot review of the pitch field and
  badge (System + Dark, 100 % and 150 %) remain for the owner.
- WSOLA quality at the extremes of the ±12 range is not measured by ear.
- A pitch edit still rebuilds the clip's audio on the disk thread (the same
  cost as a stretch change).
