# Task: Clip pitch-shift (semitones)

The stretch half of M7.2 is in (`docs/ROADMAP.md:460-461`: WSOLA on the disk thread and in the
exporter); `docs/PLAN_1.0.md:242` lists pitch-shift as out. `Clip::pitchSemis` already exists **and
is already serialized**, so this package is the policy, the DSP composition and the UI — not a
format change.

## Goal

The user picks a clip, sets its pitch in semitones (‑12 … +12, default 0) from the clip's edit UI,
and the clip plays transposed by that many semitones **at the same timeline length**: position,
trim and stretch ratio are untouched, and a bounce sounds identical to playback. A small `+3 st`
badge sits next to the existing stretch badge so the reason the waveform no longer matches its
source is visible. At 0 semitones the audio path, the saved bytes and the waveform are exactly what
they are today.

## Codebase orientation (read these first)

- `src/model/Project.h:45-53` — the pinned `Clip` convention: `lengthFrames` is the **timeline** length, `stretchRatio` the output-duration multiplier (source frames consumed = `lengthFrames / stretchRatio`, pitch unchanged), and `pitchSemis` already a field, default 0, commented "modeled-only".
- `src/model/ClipStretch.h` — the model-side policy and the one source the engine, exporter, drawing and serializer key their stretch path off: `ClampStretchRatio`, `ClipStretchRatio`, `ClipIsStretched`, `ClipSourceSpanFrames`, `StretchRatioForDrag`, `kStretchEpsilon`.
- `src/model/Commands.h:1271-1276` — `SetClipStretchCommand` already takes `pitchSemis` as its last argument; `Commands.cpp:1576-1591` already saves `fOldPitch` and restores it in Undo. It is the wrong tool for a pitch-only edit (it also swaps the ratio).
- `src/model/ProjectIO.cpp:289-291` — `clipstretch <id> <ratio> <semis>` is written when `ClipIsStretched(c) || c.pitchSemis != 0`, read at `:681-695` with the semis optional. **Verified: serialization exists.**
- `src/dsp/Stretch.h` — the WSOLA `Stretcher`: push-model, `Prepare(rate, ch, ratio)`, `Process`, `Reset(sourcePos)`, `Flush`, `WarmupFrames`. Its ratio is output duration per source frame; pitch is the source's own.
- `src/engine/Engine.cpp:121-127` (stream constructor takes `stretchRatio`; `:168-177` builds the `Stretcher` **off the audio thread** in stream setup; `:246-247` `FillStretched`; `:372-395` the seek/`Reset` path), and `TrackStream::Mix` in the same region; the stream's file-rate → output-rate resample factor is the rate to compose with.
- `src/engine/Exporter.cpp:109-143` — the offline stretch path ("the SAME `Stretcher` the live engine runs on its disk thread"), gated by `ClipIsStretched(c)` at `:118`.
- `src/ui/TimelineView.cpp` — `:3050-3054` the Cmd/Alt right-edge stretch drag (`Drag::ClipStretch`, `fDragRatioOrig`), `:3705-3735` `StretchRatioForDrag`, `:4094-4105` the commit through `SetClipStretchCommand(..., c->pitchSemis)`, `:5390-5397` the stretch badge, `:5587-5593` the waveform's source walk (`/ ClipStretchRatio(c)`), which must **not** change for pitch.

## Design

**Math (pin it in `ClipStretch.h`).** `PitchFactor(semis) = 2^(semis/12)`. Pitch-shift without a length change is the **composition of the resampler and the stretcher that already exist**: read the source `P` times faster (multiply the stream's file-rate → output-rate resample factor by `P`) and hand the `Stretcher` the ratio `ClipStretchRatio(c) * P`.

Check: the clip still consumes `lengthFrames / stretchRatio` source frames; read `P×` faster that stream is `P×` shorter, and stretching it by `r * P` restores the timeline length exactly while the pitch is `P` higher. No new DSP class.

**Model / policy.** Add to `ClipStretch.h`: `kMinPitchSemis = -12`, `kMaxPitchSemis = 12`, `ClampPitchSemis(int)`, `ClipPitchFactor(c)`, and **`ClipStretchStage(const Clip&) -> { bool needed; double ratio; double rateFactor; }`** with `needed = ClipIsStretched(c) || semis != 0`, `ratio = r * P`, `rateFactor = P`. Engine, exporter and drawing call this one function, so they cannot disagree about when the stage runs or what it is given — the same "one source" rule `ClipIsStretched` already states.

**Engine (RT-safe).** The stream already constructs its `Stretcher` in its setup (`Engine.cpp:168-177`), off the audio thread. Two changes there, no new allocation on the audio thread: (a) gate the stretcher on `needed` instead of `ClipIsStretched`; (b) feed it `ratio` and multiply the stream's resample factor by `rateFactor`. The `Reset`/seek path (`:372-395`) and `WarmupFrames` are unchanged because they read the same configured stretcher. `TrackStream::Mix` needs no change beyond those fields.

**Exporter must agree.** Replace its `ClipIsStretched(c)` gate (`Exporter.cpp:118`) with `ClipStretchStage` and apply the same `rateFactor` and `ratio` — one helper call, so a bounce is identical to playback by construction. 0 semitones gives `needed == false`, leaving today's byte-exact fast path.

**Commands.** Add a **narrow** `SetClipPitchCommand(TrackId, ClipId, int semis)` (the `SetFxParamCommand` "narrow on purpose" pattern) so a pitch edit touches only the pitch, the undo label reads "Pitch Shift Clip", and the argument is clamped by `ClampPitchSemis` in the constructor. Keep `SetClipStretchCommand`'s `pitchSemis` argument for the stretch drag (`:4105`).

**Serialization.** No new line: `clipstretch` already carries `semis` (`ProjectIO.cpp:289-291`); the load at `:695` must clamp with `ClampPitchSemis(semis)` so a hand-edited `99` cannot reach the DSP. Confirm the written ratio is the clamped `ClipStretchRatio(c)`, not raw `stretchRatio`. `ProjectTimebase` must **not** scale `pitchSemis` with the tempo map.

**UI.** A pitch field (`-12 … +12`, wheel notch = 1 semitone, Shift = fine) beside the clip's existing gain/fade/stretch edits in `TimelineView`, executed through `SetClipPitchCommand` there (`TimelineView.cpp:4094-4105` is the commit site the stretch drag uses); a new `kMsgSetClipPitch` (track id, clip id, semis) only if the control lives in the Inspector, which `MainWindow` then executes. Extend the clip badge row (`:5390-5397`) with `+3 st` / `-2 st` when `ClampPitchSemis(pitchSemis) != 0`. Waveform walk and clip geometry unchanged.

## Work items

1. `ClipStretch.h` — `kMinPitchSemis`/`kMaxPitchSemis`, `ClampPitchSemis`, `ClipPitchFactor`, `ClipStretchStage` (with the composition comment).
2. `Commands.h/.cpp` — `SetClipPitchCommand` (narrow, clamped, undoable).
3. `Engine.h/.cpp` — `TrackStream` takes the stage (`needed`, `ratio`, `rateFactor`), gate the stretcher on `needed`, scale the resample factor; verify the seek/`Reset` path and `WarmupFrames` still line up.
4. `Exporter.cpp` — the same `ClipStretchStage` call in the offline path.
5. `ProjectIO.cpp` — clamp `semis` on load; confirm the clipstretch write is byte-identical for a 0-semis, unstretched clip.
6. UI — the pitch field, the command wiring, the `±n st` badge, a tooltip that says pitch and length are independent.
7. Docs — the `pitchSemis` comment in `Project.h` (drop "modeled-only"), `ROADMAP.md:460-461`, `PLAN_1.0.md:242`, `CHANGELOG.md:26`.

## Tests

- **Host ctest** — `tests/stretch_tests.cpp`: `ClampPitchSemis` endpoints and garbage; `ClipPitchFactor(12) == 2.0`, `(-12) == 0.5`, `(0) == 1.0`; `ClipStretchStage` on the four combinations (ratio 1/stretched × semis 0/non-zero) — `needed` false only for 1.0/0, `ratio == r * P`. `tests/projectio_tests.cpp:851-867` already covers the round-trip; add out-of-range semis clamped on load and 0-semis/unstretched byte identity.
  **Mutations guarded:** drop the `semis != 0` term → a pitched clip plays unshifted; drop the clamp → 99 semitones reaches the stretcher.
- **Exporter** — `tests/exporter_stretch_tests.cpp`: a 440 Hz sine clip at `+12` bounces to ~880 Hz (zero-crossing count) with the **same output frame count** as the unshifted clip, and a 0-semis bounce is bit-identical to the pre-change golden. **Mutation:** the exporter keeps `ClipIsStretched` → bounce and playback diverge.
- **`ui_functional_tests` (VM, posted messages)** — set the pitch field on a clip, assert `SetClipPitchCommand` executed, the model holds the clamped value, the badge draws, one undo restores 0.

## Definition of done

Setting −12 … +12 semitones on any clip transposes it, keeps timeline length and position, and a
bounce matches playback; 0 semitones is bit-identical in output and saved bytes; the badge shows
the shift; host ctest + `exporter_stretch_tests` + `ui_functional_tests` green (ASan+UBSan host
clean); `ROADMAP.md`/`PLAN_1.0.md` lose the pitch-shift line with the record.

## Risks / open questions for the owner

- **Quality.** Resample-then-WSOLA, not a phase vocoder or Rubber Band. Transients survive WSOLA well; a large shift on a decaying harmonic signal (piano, voice) will show smearing, worse downwards. ±12 is the pinned range; say if ±7 is wanted, or a "Transpose (resample only)" variant that also changes length (trivial: ratio stays `r` — a different command, not this).
- **Stretch × pitch.** With both non-zero the single stretcher does `r * P`; near `r = 4, P = 2` the effective ratio is 8, well outside what WSOLA was tuned for. Option: reject the combination or warn in the tooltip. Confirm.
- **Extra CPU**: a pitched, unstretched clip now pays for the stretcher path it skipped before; it runs on the disk thread (and offline in the exporter), so it should be inaudible, but the cost is real.
- **Clip vs take**: this shifts the clip, not the file; a second clip from the same source is unaffected — the intended non-destructive behaviour. Confirm.
