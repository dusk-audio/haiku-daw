# Task: MIDI learn of parameters

`docs/PLAN_1.0.md:242` lists "control surfaces and MIDI learn" as out, and `docs/ROADMAP.md:376`
still names MIDI learn as a gap.

## Goal

The user right-clicks a control — a track's gain or pan, the master fader, or any effect parameter
in the effects window — picks **MIDI Learn**, and the control asks for input ("Move a
controller…"). They nudge a knob, wheel or pedal on their MIDI keyboard: the CC number appears on
the control as a small badge (`CC 7`), and from then on every move of that controller on the chosen
channel changes that parameter, live, undoable, and saved with the project. A second menu item
forgets the binding; a binding whose track or insert is deleted disappears with it.

## Codebase orientation (read these first)

- `src/model/MidiControl.h` — the kit-free CC evaluators (`CcValueAt`, `MidiChannelGain`, `CcDefault`, `CcVoiceEffect`): the house style for a small kit-free model header with its own host test.
- `src/engine/Engine.cpp` — the live CC path: `Graph::DrainLiveInput` (`:598-620`) stores every incoming controller into `fLiveCc[data1 & 0x7f]` (`:614`) and pitch bend into `fLiveBendRatio` (`:620`); `Graph::UpdateLiveVoices` (`:526`) drains the input once per block on the audio thread. The values live **inside the graph**, so the UI needs a snapshot.
- `src/model/Commands.h:929` `SetFxCommand` (replaces the whole chain), `:977` `SetFxParamCommand` ("narrow on purpose" — one slot of one insert), `:83` `SetTrackGainCommand`, `:99` `SetTrackPanCommand`, `:822` `SetMasterGainCommand` — the commands the faders/knobs execute today.
- `src/ui/EffectsWindow.cpp` — the parameter UI: the generic parameter list (`:59`, `:299`), `HostParamsFor` (`:145-200`), the `d.params` growth rule (`:212-226`), the message it posts back with `ec`/`ep` (`:353-402`).
- `src/ui/InspectorView.cpp` — the track gain/pan fields, `SetTrackGainCommand` at `:840`; `src/ui/MixerWindow.cpp` for the strip fader the same commands serve.
- `src/model/ProjectIO.cpp` — append-only optional lines: the `clipstretch` line at `:289-291` and its parse at `:681-695` is the pattern (written only when non-default, absent = today's behaviour).
- `src/ui/MainWindow.cpp:2091-2098` — where `fxAuto` lanes are pruned when an insert is removed; the same place must prune bindings.

## Design

**Model (kit-free, `src/model/MidiLearn.h`).** A binding names a target — track gain, track pan, master gain, or (track, fxIndex, paramSlot) — and a selector: `channel` (`-1` = any, else 0..15), `cc` (0..127), and an optional `min`/`max` in the parameter's own units (default = full range; stored now so a later "limited range" item does not touch the format). `Project` gains `std::vector<MidiBinding> midiLearn;` empty by default.

Two bindings on the same (target, channel) are rejected (latest CC wins for a target, as hardware surfaces do); one CC may drive several targets. `ApplyCc(binding, ccValue, lo, hi)` maps 0..127 linearly into `[lo, hi]` and is the only place that mapping lives. A kit-free `LearnSession` holds the armed target and answers `Offer(cc, channel, value) -> bool` (the first CC after arming binds).

**Serialization (append-only).** One line per binding, written only when the list is non-empty: `midilearn trackgain <track-id> <channel> <cc>`, `midilearn trackpan <track-id> <channel> <cc>`, `midilearn mastergain <channel> <cc>`, `midilearn fx <track-id> <fxIndex> <slot> <channel> <cc>`. Unknown keywords are skipped by the loader; a missing line = no binding; out-of-range channel, cc or index is **dropped**, never clamped into a real binding.

**Commands.** `SetMidiLearnCommand` — insert/replace/remove one binding (the old list is captured; Undo restores it), undoable and marks the project dirty. Applying a learned CC to its target creates **no** new command type: it executes `SetTrackGainCommand` / `SetTrackPanCommand` / `SetMasterGainCommand` / `SetFxParamCommand`, coalesced per (target, CC) so one turn of a knob is one undo step, as a mouse drag already coalesces.

**Engine (RT-safe).** The audio thread never knows about bindings. `DrainLiveInput` already receives the events; beside `fLiveCc` add a published snapshot: 128 relaxed `std::atomic<uint8_t>` values plus a monotonic `std::atomic<uint32_t>` change counter, written where `:614` writes today (one relaxed load/store per CC event — no lock, no allocation, no new call into UI-owned state). Nothing else in the engine changes.

**UI / consumer.** The 60 Hz UI pulse (the one that already polls meters and the recorder) reads the snapshot; when the counter moved it walks the changed CCs against `Project::midiLearn`, executing the coalesced command per hit and updating the control's display. Learn arming: a context-menu item on the effects-window parameter rows, the Inspector gain/pan fields and the mixer strip fader posts `kMsgMidiLearnArm` (target descriptor) to `MainWindow`, which holds the `LearnSession`; the first CC seen while armed becomes the binding via `SetMidiLearnCommand`, then the armed state clears. A second item `kMsgMidiLearnForget` removes it. Bindings are pruned in `MainWindow` where inserts are removed (`:2091-2098`) and on track removal. The `CC n` badge is drawn on the learned control.

## Work items

1. `src/model/MidiLearn.h` — `MidiBinding`, list helpers (match, upsert, remove, prune), `ApplyCc`, `LearnSession`, limits; plus `tests/midilearn_tests.cpp` (host).
2. `Project.h` — the `midiLearn` vector; `ProjectIO` write/parse (optional, append-only, drop-on-invalid) + round-trip test.
3. `Commands.h/.cpp` — `SetMidiLearnCommand` (whole-list swap with old capture).
4. `Engine.h/.cpp` — the per-CC snapshot in `DrainLiveInput` (`:598-620`) and its accessor for the UI; confirm no allocation in the block.
5. `MainWindow` — the pulse consumer, the armed `LearnSession`, the `kMsgMidiLearnArm` / `kMsgMidiLearnForget` handlers, pruning on insert and track removal, coalesced command execution.
6. UI: context-menu items on `EffectsWindow` parameter rows, the Inspector gain/pan fields, the mixer strip fader; the `CC n` badge and the armed highlight; `kMsg…` ids in the window headers as the other windows do.

## Tests

- **Host ctest** — `tests/midilearn_tests.cpp`: `ApplyCc` endpoints and midpoint; match by channel and any-channel; same-target replacement; a CC with no binding touches nothing; `LearnSession` binds the first CC and only the first; `SetMidiLearnCommand` undo restores the exact list. `tests/projectio_tests.cpp`: `midilearn` lines round-trip for all four targets, absent = empty, invalid channel/cc dropped, and a project with no bindings serializes byte-identically to the pre-change file.
  **Mutations guarded:** drop the channel filter → a binding listens on all channels; drop the non-empty guard → old files gain lines; drop the parse check → cc 999 binds.
- **`ui_functional_tests` (VM, posted messages)** — arm learn on a track gain via `kMsgMidiLearnArm`, feed the engine's test MIDI input with a CC, assert a binding appears and the gain moved by `ApplyCc`; send the same CC again and assert the gain follows; undo once and assert the whole turn is one step. Force the bug (snapshot counter never bumped) and assert the gain does not move.
- **Engine** — a `midicontrol_tests`-style check that a CC arriving with no binding changes no project state and allocates nothing on the block.

## Definition of done

Right-click → Learn → move a knob binds in one gesture on the VM with real hardware; moving it later
drives the parameter live, undoable and saved; forget removes it; deleting the track or insert drops
the stale binding; a project with no bindings is byte-identical; host ctest + `ui_functional_tests`
green, ASan+UBSan host clean; `ROADMAP.md`/`PLAN_1.0.md` lose the MIDI-learn line with the record.

## Risks / open questions for the owner

- **Consumption point.** CCs are applied on the UI pulse (~60 Hz), so a fast knob sweep is sampled, not sample-accurate, and the audio thread stays binding-free. Resolving bindings on the audio thread is faster but needs an RT-owned binding table and per-param stores; recommended against for v1. Confirm.
- **Learn scope**: only the four targets above, or also sends, tempo, metronome and transport buttons? Transport triggers want a `>= 64` threshold rule, not a linear map.
- **Feedback**: nothing is sent back out (no LEDs, no motor fader, no MIDI-out CC on parameter change). Say if a later item needs it.
- **14-bit and NRPN** controllers, pitch-bend-as-a-source and relative encoders are out of scope; the format carries only `channel` and `cc`, so adding them later is a new line, not a migration.
