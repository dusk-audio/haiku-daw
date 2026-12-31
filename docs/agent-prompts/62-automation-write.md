# Task: Automation write / touch / latch

`docs/PLAN_1.0.md:242` lists "automation write/touch/latch" as still out; the read side (lanes,
block-rate drive, per-sample bounce) is already in and tested.

## Goal

A track's automation currently only *reads*. After this package the user arms a track to **Write**,
**Touch** or **Latch** (default **Read** — today's behaviour, unchanged), presses Play and moves the
fader, the pan knob or an effect knob: the move is recorded into that parameter's lane as a curve on
the timeline. **Touch** stops writing on release and the lane's old points resume after the release
frame; **Latch** keeps writing the last value until the transport stops; **Write** overwrites the old
points across the whole pass span. On stop the pass lands as **one** undoable step, the lane is
redrawn with the new points, and a bounce renders exactly what playback played.

## Codebase orientation (read these first)

- `src/model/Automation.h` — `AutoLaneKind { Gain, Pan }`, `AutoPoint`, `AutomationLane` (`AddPoint` overwrites a duplicate frame, `RemovePoint`, `ValueAt(frame, default)` holds first/last, empty = default).
- `src/model/Project.h:234-236` — `Track::gainAuto`, `panAuto`, `fxAuto`; `FxAutoLane` at `:156-161` (`fxIndex`, `slot`, `lane`). All lanes are **empty by default** and that must stay the "no automation" path.
- `src/model/Commands.h:1164` `SetAutoLaneCommand`, `:1184` `SetFxAutoLaneCommand` — both carry the **whole lane**, so a pass is one undo step for free; Do/Undo at `src/model/Commands.cpp:1234-1264`.
- `src/engine/Engine.cpp:953-970` — the per-block drive in `RenderSegment`: when `b.hasAuto`, gain/pan come from `gainAuto`/`panAuto.ValueAt(blockStart, …)` and reach the bus gains, `midiGain*` or `s->SetGainPan`; `:1056-1062` drives each `FxAutoLane` via `SetParam(slot, ValueAt(blockStart, 0.0f))`; `:2338-2341` copies the lanes into the graph node.
- `src/engine/Exporter.cpp:724-755` — the **per-sample** envelope (the bounce's authority) and `applyFx(..., fxAuto, ...)` at `:754`.
- `src/ui/TimelineView.cpp:315` (the Auto box cycles `0..2+fxAuto.size()`), `:5127-5128` (mode → lane), `:3823-3879` (lane editing); `src/ui/InspectorView.cpp:607-608` (`kMsgCycleAuto`), `:840` (`SetTrackGainCommand`).
- `src/model/ProjectIO.cpp:350-353` (lane write), `:817` (fxAuto read), `:878` (lane read) — the serializer shape to append to.
- `src/model/ProjectTimebase.cpp:94-96` — `ScaleLane` already rescales every lane on a tempo change, so recorded points time-stretch like drawn ones.

## Design

**Model.** New kit-free `src/model/AutoWrite.h` (STL only, host-testable): `enum class AutoMode { Read = 0, Write = 1, Touch = 2, Latch = 3 };` and `Track::autoMode = AutoMode::Read` (per track: the mode is a property of the pass, not of one lane), plus a transient `WriteSession` (not serialized) keyed by target with a touched flag.

Write: from the pass start frame, erase existing points in the pass span and record the control's value each pulse. Touch: record only while the control is held; on release keep the points up to the release frame and leave the old points after it (merge), so playback hands back to the drawn lane. Latch: like Touch, but on release keep writing the held value until stop, erasing old points after the release inside the span.

Recording happens **only while the transport is rolling**; with it stopped a drag is the ordinary `SetTrackGain*` edit. Points are written at the UI pulse (not per sample) and the session commits on stop or mode change to Read as one `SetAutoLaneCommand` / `SetFxAutoLaneCommand` per touched lane — never one command per tick.

**Serialization (append-only).** One optional line per track, written only when the mode is not Read so an untouched project saves **byte-identically**: `trackauto <track-id> <0|1|2|3>`. Unknown lines are already skipped by the loader; no line keeps `Read`; the mode is clamped 0..3 on load, as `ClampStretchRatio` does for the ratio.

**Commands.** `SetAutoModeCommand(TrackId, AutoMode)` (undoable, marks dirty); `SetAutoLaneCommand` / `SetFxAutoLaneCommand` stay the commit commands.

**Engine (RT-safe).** One addition only: an `std::atomic<uint32_t>` write mask on the graph node (bit 0 = gain, bit 1 = pan) and an `std::atomic<int>` fx write slot (‑1 = none), set from the UI thread on the same live-mix path the faders already use. In `RenderSegment`, when a mask bit is set, skip the `ValueAt` override for that parameter so the live control value the user is dragging drives the node; everything else is unchanged. One relaxed atomic load per block, no allocation, no lock on the audio thread — the session itself (append/merge/erase) is **UI-thread only**.

**Exporter.** Must agree with playback: it reads the committed lanes exactly as today (per-sample envelope, `Exporter.cpp:745-746`). Write modes are inert during a bounce (the session is cleared before the render starts and the renderer never reads `autoMode`); say so in a comment at the exporter's `automated` test so the two cannot drift.

**UI.** (a) The track header's Auto box (`TimelineView.cpp:315`) gains a mode item (Read/Write/Touch/Latch) beside the lane cycle; (b) the Inspector's Automation section (`InspectorView.cpp:607-608`) gets a `DawMenuField` for the mode and posts a new `kMsgSetAutoMode` (track id + mode) to `MainWindow`, which executes `SetAutoModeCommand`; (c) the fader/knob drag reports touch-down/up so Touch and Latch know what is held; (d) the lane is invalidated each pulse while a session is open so the curve draws live. Armed with the transport stopped shows the mode without changing any value.

## Work items

1. `src/model/AutoWrite.h` — `AutoMode`, `ClampAutoMode`, `WriteSession` (target key, mode, pass start frame, touched, `RecordPoint`, `OnTouchDown/Up`, `Finish(stopFrame, oldLane)` → new lane).
2. `Project.h` — `Track::autoMode`; `ProjectIO` write line + parse (optional, clamp, unknown = Read) + a `projectio_tests` fixture.
3. `Commands.h/.cpp` — `SetAutoModeCommand`; confirm the two lane commands carry whole lanes and their Undo restores the old lane.
4. `Engine.h/.cpp` — the write mask/fx slot on the node, the skip in `RenderSegment`'s gain/pan and fxAuto loops, the setter used by the live-mix path; keep the mask cleared in the node's copy/move.
5. `MainWindow` — the session owner: start on Play with any track armed, sample the touched controls per pulse, close and commit on Stop / mode change.
6. UI: Auto box mode item, Inspector mode field + `kMsgSetAutoMode`, touch notifications from the fader/knob, live lane redraw.
7. Save/load round-trip and an untouched-project byte-identity check.

## Tests

- **Host ctest** — extend `tests/automation_tests.cpp` (or a new `autowrite_tests.cpp`) for `WriteSession`: Write erases the span and keeps points outside it; Touch records only the held span and keeps later old points; Latch holds the release value to stop; touch with no pass records nothing; `ClampAutoMode` on garbage. `tests/projectio_tests.cpp`: `trackauto` round-trips, absent = Read, unknown mode clamps, and a project with no armed track serializes byte-identically to the pre-change file.
  **Mutations guarded:** drop the touch-up check → Touch keeps writing to stop; drop the Read-only write condition → untouched files gain a line; drop the clamp → mode 9 reaches the enum.
- **`ui_functional_tests` (VM, posted messages)** — set a track to Touch via `kMsgSetAutoMode`, start playback, drive a fader drag with a posted message, stop; assert the lane has points inside the held span and the old outside points survive; then Write and assert the span was replaced. Force the skip-path bug (never skip the lane override) and assert the recorded value does not follow the drag.
- **Exporter** — a bounce of a committed pass equals the lane's per-sample envelope; a render started with a track armed must not move any point.

## Definition of done

All three modes behave as above on the VM with real mouse and transport; a recorded pass is one undo
step and undoes cleanly; a project that never arms a track saves byte-identically; the engine audio
path has no lock/allocation and `RenderSegment` grew one atomic read; host ctest and
`ui_functional_tests` green (ASan+UBSan clean host run); `docs/ROADMAP.md` and `docs/PLAN_1.0.md`
lose the write/touch/latch line with the record.

## Risks / open questions for the owner

- **Commit granularity.** One command per pass per lane is simple and undoable, but a 10-minute pass is a large undo payload and the lane does not redraw until stop. Option B: flush the staging lane into the graph every pulse through the existing graph swap (cheap copy, no command) and commit only at stop — recommended if live drawing matters.
- **The fader drag already coalesces a `SetTrackGainCommand`**; while a session is open we should suppress it and record points instead, or the undo stack gets both. Confirm the owner wants suppression rather than "write mode also moves the static value".
- **Latch on stop**: hold-until-stop vs hold-until-next-touch (some DAWs). This spec takes hold-until-stop; switching is one line in `WriteSession`.
- **Armed + stopped**: recording requires a rolling transport here; if the owner expects "arm + move at standstill writes a point", that is a separate single-point edit and should reuse `SetAutoLaneCommand`.
