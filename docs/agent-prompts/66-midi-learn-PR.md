# Record — MIDI learn of parameters (spec 63)

Branch `feature/midi-learn`, on top of `215d58c`. A control — a track's gain or
pan, the master fader, or an effect parameter — can be armed from its context
menu, takes the first controller move as its binding, and follows every later
move of that controller through the ordinary undoable parameter command.

## What landed

| Piece | Where |
|---|---|
| `MidiBinding`, the four targets, list rules (`Upsert`/`Remove`/`RemoveForTrack`), `ApplyCc`, gain/pan ranges, `MidiLearnCoalesceKey`, `LearnSession`, `CcSnapshotTracker`, and the model-aware `ValidMidiLearnTarget` / `PruneMidiBindings` / `ReconcileFxMidiBindings` | `src/model/MidiLearn.{h,cpp}` |
| `Project::midiLearn` + append-only `midilearn …` lines (written only when non-empty, invalid lines dropped) | `src/model/Project.h`, `src/model/ProjectIO.cpp` |
| `SetMidiLearnCommand` (whole-list swap, old list restored on Undo); `SetTrackGainCommand`, `SetTrackPanCommand`, `SetMasterGainCommand` and `SetFxParamCommand` gained an optional coalesce key, so successive pulses of one learned controller fold into one undo step; `RemoveTrackCommand`, `SetFxCommand`, `ClearEffectsCommand` and `FreezeTrackCommand` carry/remap/drop bindings undoably | `src/model/Commands.{h,cpp}` |
| Per-CC published snapshot: 128 relaxed atomic values, 128 `channel + 1` bytes and a release-bumped counter, written in `Graph::DrainLiveInput` with no lock, allocation or UI state | `src/engine/Engine.{h,cpp}` |
| Wire helpers + menu (`Encode/DecodeMidiTarget`, `Encode/DecodeMidiLearnState`, `SendMidiLearnArm/Forget`, `ShowMidiLearnMenu`), badges and armed highlight in the inspector, mixer strips, docked mixer and effects window; `kMsgMidiLearnArm` (`mlar`), `kMsgMidiLearnForget` (`mlfg`), `kMsgMidiLearnState` (`mlst`) | `src/ui/MidiLearnUi.h`, `src/ui/UiMetrics.h`, `src/ui/Widgets.h`, `src/ui/InspectorView.*`, `src/ui/MixerWindow.*`, `src/ui/EffectsWindow.*` |
| `MainWindow`: `PollMidiLearn` (called from the 60 Hz `MSG_PULSE`), `ApplyMidiLearnCc`, `CommitMidiLearnBinding`, `PushMidiLearnState`, the arm/forget handlers, defensive one-step pruning on removal, state pushes after binding changes, removals, project load, undo and window openings; the pulse stays alive while a control is armed | `src/ui/MainWindow.{h,cpp}` |
| `MixerWindow` forwards `kMsgMidiLearnState` to its `MixerStripsView` (the docked view already receives it directly) | `src/ui/MixerWindow.cpp` |
| Host tests for the model, mapping, session, snapshot gate, command undo and removal/reconciliation | `tests/midilearn_tests.cpp`, `tests/projectio_tests.cpp` |
| Functional test: arm a track gain, feed CC 7 through the engine's published snapshot (a fake `IMidiInput` attached with `SetLiveMidi`), assert the binding and the gain move, send CC 127 and assert the gain follows, then Undo once and assert the whole turn collapsed to one step while the learning step remains | `tests/ui_midi_learn.h`, included and called from `tests/ui_functional_tests.cpp` |
| Spec 63's status row | `docs/agent-prompts/README.md` |

## Why the consumer is shaped like this

- **The audio thread never knows about bindings.** `DrainLiveInput` publishes
  only the latest value/channel per controller plus a counter; `PollMidiLearn`
  reads the counter-gated snapshot on the UI pulse. A counter that does not move
  means no values are even consulted (`CcSnapshotTracker`), which is the gate
  the host test's mutation check guards.
- **The first move both binds and drives.** `LearnSession::Offer` consumes the
  first valid CC and disarms; `CommitMidiLearnBinding` upserts it as one
  `SetMidiLearnCommand`, then `ApplyMidiLearnCc` runs the target's own narrow
  command so the gesture that taught the control already shows the result.
- **One knob turn is one undo step.** Every learned update carries
  `MidiLearnCoalesceKey(binding)`; the command's `CoalesceInto` folds only into
  the same binding's previous pulse (and never into a mouse drag, whose key is
  0). The learning step itself is separate, as `SetMidiLearnCommand` is a
  different command type.
- **Pruning is anchored to the commands that remove things.** `RemoveTrackCommand`
  and `SetFxCommand`/`ClearEffectsCommand`/`FreezeTrackCommand` already
  capture and restore the old binding list; `PruneMidiLearnBindings` is the
  MainWindow safety net for a path outside those commands, and turns a stale
  list into one undoable `SetMidiLearnCommand` rather than a silent write.
- **State reaches every view that already existed.** `PushMidiLearnState` sets
  the inspector's armed target directly and encodes one `kMsgMidiLearnState`
  for the effects window, the floating mixer and the docked mixer. Windows
  opened later get the state on `kMsgFxWinOpen`, `MSG_MIXER`, the dock page
  switch and the retarget path.

## Verification

- Host `ctest --test-dir build-host`: **81/81**. `midilearn_tests` is **101
  checks**, `projectio_tests` **306 checks**; the suite includes the snapshot
  counter-never-bumped mutation guard, invalid selector refusal, byte-identical
  no-binding serialization and Undo exactness for bind/remove/insert-removal.
- `sh scripts/haiku_syntax_check.sh`: **86 OK, 4 FAIL** — the four
  `Flac*/Vorbis*` codec files, pre-existing. The files this package touched all
  report OK, including `src/ui/MainWindow.cpp`, `src/ui/MixerWindow.cpp`,
  `tests/ui_functional_tests.cpp`, `src/model/MidiLearn.cpp`,
  `src/model/Commands.cpp` and `src/model/ProjectIO.cpp`.
- **VM verification is not done.** This worktree was not synced to the VM (the
  brief forbade touching it), so `ui_functional_tests` has not yet run with
  `tests/ui_midi_learn.h`, and no screenshot pass was taken. What the new test
  does: it creates the engine with Play/Stop, attaches a monitor-only graph to a
  fake `IMidiInput` through `SetLiveMidi`, arms the probe track's gain with
  `kMsgMidiLearnArm`, seeds the snapshot gate with one pulse, feeds `CC 7 = 64`,
  pumps the pulse and checks the binding (`cc 7`, channel 0) and the gain equal
  to `ApplyCc(binding, 64, 0, FaderFracToGain(1))`; feeds `CC 7 = 127` and
  checks the gain follows; checks the stack depth grew by two (binding + one
  coalesced gain step); then posts `MSG_EDIT_UNDO` and checks the gain is back
  at the original 1.0, the depth dropped by one and the binding remains.
  Unproven until that run: the engine callback timing under the VM's audio
  device, and the real-hardware arm → move gesture.

## Not done here / open items

- **No hardware click test.** The Definition of done's right-click → Learn →
  move a real knob pass on the VM (with a MIDI keyboard) is for Marc.
- **Plugin parameter ranges.** Built-in parameters map with `FxParamRange`;
  add-on/LV2 parameters have no host metadata in the model, so an un-ranged
  binding maps 0..127 onto the normalised 0..1 span. A per-binding `min`/`max`
  from the editor (the format already carries it) would be the follow-up.
- **Live CC needs an active live input.** The engine publishes CCs only while a
  `IMidiInput` is attached (`SetLiveMidi`, i.e. recording or an armed/monitoring
  MIDI track); a stopped session with no MIDI monitoring has no live source for
  the pulse to poll.
- **No MIDI-out feedback / 14-bit / NRPN / relative encoders**, as the spec's
  risks section already recorded.
