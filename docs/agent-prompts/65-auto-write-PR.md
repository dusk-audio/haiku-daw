# 65 — Automation write / touch / latch (package 62)

Branch `feature/auto-write`. Implements `docs/agent-prompts/62-automation-write.md`
against the current tree (every anchor in the spec was verified by reading the
file: the "header Auto box" of `TimelineView.cpp:315` turned out to be the
`CycleAuto` lane-view cycle, not a header control — see **Deviations**).

## What changed, per file

- **`src/model/AutoWrite.h` (new)** — kit-free (STL only): `AutoMode`
  (`Read`/`Write`/`Touch`/`Latch`), `ClampAutoMode` (0..3, Latch for anything
  above, Read below), `AutoModeName`, `AutoWriteTarget` (track + gain/pan/fx +
  fxIndex/slot, ordered so it keys a map), and `WriteSession`:
  `OnTouchDown/OnTouchUp`, `RecordPoint` (UI-pulse sampling; Touch/Latch only
  while held), `Finish(stopFrame, oldLane)` → the post-pass lane. Write erases
  `[passStart, stopFrame]`; Touch erases only `[touchStart, releaseFrame]` and
  keeps later old points; Latch erases `[touchStart, stopFrame]` and holds the
  released value to the stop frame; Read / no recorded points return the old
  lane unchanged.
- **`src/model/Project.h`** — `Track::autoMode = AutoMode::Read` (the default is
  the pre-62 path).
- **`src/model/Commands.h/.cpp`** — `SetAutoModeCommand` (undoable, marks the
  project dirty; `SetAutoLaneCommand` / `SetFxAutoLaneCommand` still carry the
  whole lane and their Undo restores the old lane, unchanged).
- **`src/model/ProjectIO.cpp`** — optional `trackauto <id> <0|1|2|3>` line,
  written only when the mode is not Read, parsed by id and applied after the
  tracks are read, clamped by `ClampAutoMode`; a truncated line is skipped and
  an unknown id ignored. A project that never arms a track writes no line.
- **`src/engine/Engine.h/.cpp`** — `Graph::Bus` gains an atomic `writeMask`
  (bit 0 gain, bit 1 pan) and `fxWriteSlot` (index into `fxAuto`, -1 none);
  `statGain`/`statPan` became atomics, kept live by `UpdateMix`, and are the
  values a masked parameter is driven by. `SetAutoWriteMask(track, mask,
  liveGain, livePan, fxLane)` stores them from the UI thread. `RenderSegment`
  does one relaxed mask load per block: a set bit skips that parameter's
  `ValueAt` override (the live/latch value drives the node) and `fxWriteSlot`
  skips that one fxAuto lane's `SetParam`. Rebuild and the node's move reset the
  mask/slot to clear. No allocation, no lock, no file I/O on the RT path.
- **`src/engine/Exporter.cpp`** — comment at the `automated` test spelling out
  that write/touch/latch is inert in a bounce: the snapshot is taken after
  `StopPlayback` has committed and cleared the session, and the renderer never
  reads `autoMode`; the committed lanes are the authority.
- **`src/ui/UiMetrics.h`** — `kMsgAutoTouch` (track, target, fx, slot, down,
  value — the shared payload builder/helpers), `kMsgSetAutoMode` (track, mode),
  and the target constants mirroring `AutoWriteTarget::Kind`.
- **`src/ui/MainWindow.h/.cpp`** — the session owner: `StartAutoWritePass` on
  Play (sessions created for armed tracks; Write starts gain/pan sessions at
  the pass start), `SampleAutoWritePass` at the 60 Hz pulse (records the
  control's value, writes the preview lane into the model so the timeline draws
  live, republishes the engine masks), `HandleAutoTouch` (touch-down opens a
  session, touch-up records the final value and closes it; one fx
  whole-chain commit is suppressed after an fx write drag), and
  `CommitAutoSessions` / `FinishAutoWritePass` (restore the pre-pass lanes,
  then execute ONE `MacroCommand("Write Automation")` with the whole-lane
  commands — one undo step per pass; fx panels are re-synced from the model).
  `kMsgSetAutoMode` executes `SetAutoModeCommand` and closes the track's open
  pass first. `kMsgApplyMix` / `kMsgApplyFx` suppress the static edits the
  drags would otherwise also push; `kMsgFxLive` refreshes the sampled fx value.
  `ShowReplacedProject` cancels any open pass.
- **`src/ui/TransportController.cpp`** — Play closes the previous pass at the
  current position and opens a new one at the new start; Stop closes the pass
  at the engine playhead before stopping (this is also the path an export takes
  through `RenderJobs::StartExport`).
- **`src/ui/TimelineView.cpp`** — header fader/pan drags report touch down,
  move values and touch up; the static command is suppressed while
  `AutoWriteActive`.
- **`src/ui/InspectorView.h/.cpp`** — the Automation section gains a mode row
  (current mode, opens a Read/Write/Touch/Latch popup that posts
  `kMsgSetAutoMode`); fader/pan drags report touch and suppress the static
  command while writing.
- **`src/ui/MixerWindow.cpp`** — strip fader/pan drags report touch/values to
  the main window (stamped with the project generation through `SendIntent`).
- **`src/ui/EffectsWindow.h/.cpp`** — knob/parameter-slider drags report touch
  and values; the mouse-up `Apply()` still posts (MainWindow drops the one
  commit while the write session holds the lane and restores the panel at pass
  end).
- **`tests/autowrite_tests.cpp` (new) + `CMakeLists.txt`** — 60 checks:
  Write span erase/keep, Touch held span and the touch-up check (post-release
  samples ignored), Latch hold-to-stop, never-touched records nothing, Read
  inert, `ClampAutoMode` garbage, `SetAutoModeCommand` undo/redo/dirty, and the
  Exporter agreement (armed bounce moves no point; a committed Write lane
  bounces byte-identically to the same lane assigned directly).
- **`tests/projectio_tests.cpp`** — `trackauto` round-trip and exact line,
  absent = Read, byte-safe no-line save (and load/save byte-identical),
  out-of-range mode clamps, truncated/unknown-id lines ignored (+25 checks).
- **`tests/ui_functional_tests.cpp`** — `TestAutomationWrite` drives the real
  inspector fader with posted mouse messages while playing: mode set with the
  transport stopped changes no value; Touch records the held span, keeps the
  old points outside it and restores the static gain; Write replaces the pass
  span and keeps what is past the stop; one undo restores the old lane; the
  track is removed and transport state restored afterwards. Shots
  `auto-touch` / `auto-write`.
- **`docs/ROADMAP.md`, `docs/PLAN_1.0.md`** — the write/touch/latch deferred
  line is gone (Phase B B5 added; PLAN's "Since 1.0" note).

## Key decisions

1. **One undo step per pass.** `CommitAutoSessions` restores every previewed
   lane to its saved pre-pass copy, then executes one `MacroCommand("Write
   Automation")` containing a whole-lane `SetAutoLaneCommand` /
   `SetFxAutoLaneCommand` per touched lane. Undo therefore restores every lane
   exactly, and the Edit menu reads "Undo Write Automation".
2. **Static-value suppression (the spec's recommended option).** While a pass
   is recording, a fader/knob drag restores the model's pre-drag static value
   and pushes no `SetTrackGain/Pan/FxCommand`; the lane is the edit. The mixer
   posts continuous commits, so its handler drops the gain/pan sub-commands
   while the target is being written; the effects panel's one mouse-up chain
   commit is dropped and the panel is re-synced from the model at pass end.
3. **Live preview without committing.** Each pulse writes the session's current
   `Finish()` result into the model lane so the timeline draws the curve live
   (the timeline draws from the model). The saved old lane is kept in the open
   session, so the commit restores it before the command and Undo stays exact.
4. **Engine live value via the existing `statGain`/`statPan`.** Rather than add
   a second pair of override fields, the lane defaults became atomic and
   `UpdateMix` keeps them current from the model (which also makes an automated
   node's *other* parameter follow the fader when only one lane exists).
   `SetAutoWriteMask` overrides them for the masked parameters. A released
   Latch keeps its released value in the mask to the stop frame; a released
   Touch clears the mask so the engine's old lane snapshot resumes.
5. **`fxWriteSlot` is an index into `fxAuto`.** One fx lane can be live-written
   at a time (the single `atomic<int>` the spec asks for); the UI resolves the
   (fxIndex, slot) target to that index every pulse.
6. **Armed + stopped changes nothing** — `SetAutoModeCommand` only sets the
   mode; no pass opens and no lane is touched. Only a rolling Play opens a pass.
7. **Target kinds / message shape.** `kMsgAutoTouch` carries a value so the
   view's local drag value (mixer snapshot, effects chain) reaches the pass
   without the pass reading stale model state; Timeline/Inspector also post the
   previewed model value on every move.

## Deviations from the spec (code followed where the two differed)

- **No timeline header "Auto" box exists.** `TimelineView.cpp:315` is
  `CycleAuto`, the lane-view cycle reached from the Inspector's "Cycle visible
  lane" field and the Mixer strip's Auto button; the track header has no Auto
  control. The write mode therefore lives in the **Inspector's Automation
  section**, beside that lane-cycle field, and in the `kMsgSetAutoMode` message.
- **Inspector mode field is custom-drawn, not a `DawMenuField`.** `InspectorView`
  is entirely custom-drawn (its own rects/hit-testing and a scrollable rack, no
  BControls), so the mode row reuses `InspectorField` + a `BPopUpMenu` picker
  (the same pattern as `PickInput` / `PickOutput`), posting `kMsgSetAutoMode`.
  A child `BMenuField` there would sit on a scrollable custom-drawn rack.
- **Mode change closes the pass on any mode change**, not only to Read: a
  Write→Touch change mid-play commits what the track wrote so far (its own undo
  step) and opens the new mode's pass at the current playhead.
- **Write with no touch writes gain and pan** from the pass start (the static
  fader/pan are the control values until moved). Effect-parameter lanes join a
  Write pass only when a knob is touched, and only into an existing `fxAuto`
  lane (the one the effects editor's right-click automation toggle creates) —
  creating a brand-new lane is not automated by a pass.
- **`fx` targets stay inside the existing lane set.** EQ handles (two params per
  drag), wet/dry mix drags, wheel/keyboard edits and native LV2-editor drags do
  not report touch, so they remain ordinary static edits. Only one fx lane is
  live-skipped at a time (`fxWriteSlot`).
- **`FinishAutoWritePass` republishes the model values with `UpdateMix`** after a
  commit so the atomics the mask overrode are back to the model's values; it
  also posts `kMsgUiRefresh` so the mixer/inspector snap back to the model.

## Verification

```
$ cmake -S . -B build-host && cmake --build build-host -j8 && ctest --test-dir build-host
...
100% tests passed out of 81
Total Test time (real) =  10.55 sec
```

`autowrite_tests`: `60 checks, 0 failures`; `projectio_tests`: `296 checks, 0
failures`. ASan+UBSan host build (`-DDAW_SANITIZE=ON`, out-of-tree in `/tmp`):
`100% tests passed out of 81` in `37.08 sec`.

```
$ sh scripts/haiku_syntax_check.sh
85 OK
FAIL src/engine/FlacSink.cpp
FAIL src/engine/FlacSource.cpp
FAIL src/engine/VorbisSink.cpp
FAIL src/engine/VorbisSource.cpp
```

The four FAILs are the pre-existing codec files (libFLAC/libvorbis headers not
in the cross sysroot); every file touched by this package printed `OK`,
including `tests/ui_functional_tests.cpp`.

**Not run here:** the Haiku VM suites (`sh scripts/vm.sh build` / `test`) and
the `DAW_UI_SHOTS` screenshot pass. The owner should run:

- `sh scripts/vm.sh build` then `sh scripts/vm.sh test` (the VM `ctest`,
  including the new `autowrite_tests` and `ui_functional_tests`).
- The new functional test `TestAutomationWrite` (in `ui_functional_tests`): it
  sets a track to Touch via `kMsgSetAutoMode`, plays, drives an inspector fader
  drag with posted messages, stops, and asserts points inside the held span plus
  the old outside points; repeats with Write and asserts the span was replaced;
  asserts one undo restores the old lane and the static gain stayed put.
- The screenshot pass in System and Dark mode, reviewing the inspector's new
  Automation mode row (`auto-touch` / `auto-write` shots show its label).

## What is undone / known limits

- VM runtime verification (build, `ui_functional_tests`, the `DAW_UI_SHOTS`
  review) — this host cannot run Haiku binaries.
- Audio listening to a written pass on real hardware (the engine path is
  compile-checked, the skip logic is one atomic read per block, and the host
  Exporter agreement test guards the offline half).
- Automation writing while **recording** (only Play opens a pass; record runs
  its own engine path).
- New `fxAuto` lane creation from a pass; EQ-handle two-slot drags, wet/dry,
  wheel and keyboard edits, and native LV2 editor drags are not automation
  written (documented above).
- The mutation checks in the spec ("drop the touch-up check", "drop the
  Read-only write condition", "drop the clamp") are guarded by
  `autowrite_tests` / `projectio_tests` but were not re-run as a mechanical
  mutation pass here.
