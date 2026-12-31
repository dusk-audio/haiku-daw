# Record — ripple delete (a range delete that closes the gap)

Branch `feature/ripple-edit`, on top of `4c217d1`. Edit ▸ Delete cleared a time
range and left the hole; Edit ▸ Insert Silence shifted the tail right. This is
the third range command: it clears `[a,b)` the way Delete Range does **and**
pulls everything from `b` onward left by `b-a`, so the timeline closes up.

## What landed

| Piece | Where |
|---|---|
| `RangeRippleDeleteCommand(a,b)` — Name "Ripple Delete". Delete Range's pass over every track (same split geometry, same `TrimFade` rules, same MIDI region-is-a-window rebasing), then Insert Silence's ripple mirrored: every clip that now starts at or after `b` moves left by `b-a`, clamped at 0 | `src/model/Commands.{h,cpp}` |
| `TimelineView::RangeRippleDelete()` — range-only (there is no clip-selection form of a ripple); one `CommandStack::Execute` + `kMsgReloadEngine`, exactly as `RangeInsertSilence` does | `src/ui/TimelineView.{h,cpp}` |
| Edit ▸ Ripple Delete (`MSG_EDIT_RIPPLE = 'erip'`), enabled exactly when Insert Silence is (a time range exists), handler → `RangeRippleDelete()`, `UpdateEditMenu` wiring; no shortcut, for the reason Edit ▸ Delete carries none (Del is the timeline's own key and a non-printable menu shortcut is not worth the portability risk) | `src/ui/MainWindow.{h,cpp}` |
| Host tests for the command | `tests/range_edit_tests.cpp` (+59 checks) |
| Functional test: a fixture of five audio clips and two regions, the range set through the view, `MSG_EDIT_RIPPLE` posted, the model read back, then Undo | `tests/ui_ripple_delete.h`, included from `tests/ui_functional_tests.cpp` |
| Status row for the package, in the shape the earlier records use | `docs/agent-prompts/README.md` |

## Why the command is shaped like this

- **Failure rule is Delete Range's alone.** The clear runs first into scratch
  lists and *then* the ripple is applied, because a range no clip intersects is
  not a command (`Do()` returns false and nothing is pushed). Rippling first
  would have moved the clips after the range on a refused edit — a model
  mutation the stack never recorded. The refusal test uses the range
  `[2000,2500)` on the fixture, which intersects nothing but *would* ripple
  clips 6 and 8 if the guard were missing.
- **One snapshot per changed track.** Both passes work on scratch lists and the
  original lists are snapshotted before they are replaced, so `Undo()` restores
  count, starts, lengths, fades, source offsets and note positions exactly —
  the same rule the two siblings follow. A track with clips after the range but
  none inside it is still saved: the ripple alone changed it.
- **Clips only.** Like Insert Silence, the playhead, the loop, the markers and
  the tempo map stay put.
- **The right half of a straddling clip lands on `a`**, flush against the left
  half, so the range's hole is closed rather than merely emptied; a clip that
  starts inside the range was already trimmed or split by the clear, so nothing
  can go negative (the clamp guards a model whose frames already are).

## Verification

Both commands below were re-run on the finished worktree after the last edit and
came back with the numbers quoted here.

- Host `ctest --test-dir build-host`: **79/79**. `range_edit_tests` is **208
  checks** (was 149: +59 — measured by building master's copy of the file
  against the same library). The new checks cover: a range wholly inside a clip
  (removed), straddling the left edge (trimmed at `a`, fades as Delete Range
  leaves them), straddling the right edge (trimmed at `b`, then pulled onto
  `a`, source offset advanced), a clip after the range moving left by exactly
  `b-a`, a MIDI region after the range shifting with its notes clip-relative,
  the region that covered the range splitting with the right half landing on
  `a`, nothing before `a` moving (the clip well before it *and* the one ending
  exactly on `a`), a delete from frame 0 pulling the tail onto 0 with no clip
  negative, Undo restoring every list exactly (counts, starts, lengths, fades,
  offsets, notes) and Redo re-applying both passes, and the "nothing
  intersects" refusal leaving the model untouched (plus an empty range).
- `sh scripts/haiku_syntax_check.sh`: **84 OK, 4 FAIL** — the four `Flac*/Vorbis*`
  codec files, pre-existing. The files this package touched all print OK:
  `src/model/Commands.cpp`, `src/ui/TimelineView.cpp`, `src/ui/MainWindow.cpp`,
  `tests/ui_functional_tests.cpp`.
- **VM verification is not done.** This package was not synced to the VM (the
  brief forbade touching it), so `ui_functional_tests` has not run with
  `tests/ui_ripple_delete.h` yet, and no screenshot pass was taken. What the
  new functional test does, and what is still unproven:
  - it asserts the menu's two range entries are both off with no range and
    both on once the view has a range (the 2 Hz `UpdateEditMenu` poll), posts
    `MSG_EDIT_RIPPLE`, then reads the model: the clip before the range
    untouched, the one inside it gone, the two straddling halves on the range's
    edges, the clip after it exactly `b-a` earlier, the MIDI region split with
    its right half on `a` and the region after it shifted — and after
    `MSG_EDIT_UNDO` every clip and region back at its original start, length
    and source offset. It takes a `ripple-delete` shot with the range still
    shown.
  - unproven until a run: the item's enable timing under load, and the
    screenshot itself (the Edit menu's open state cannot be shot from the
    suite — the label is checked through `BMenuItem::Label()`, as
    `TestArrangeDepth` checks the other entries).

## Not done here

- **No context-menu entry.** `TimelineView::LaneAreaMenu` offers "Insert
  Silence" for a range; Ripple Delete is only in the Edit menu, because the
  package's scope was the new view method plus the Edit menu. Adding it beside
  Insert Silence is a two-line follow-up.
- **No entry in the Shortcuts window** (it lists Insert Silence's ⇧I): Ripple
  Delete has no shortcut, so there is nothing to list; a shortcut would have to
  be added to both places at once.
- **`docs/USER_GUIDE.md`** still lists the Edit menu as "(Undo, Redo,
  Cut/Copy/Paste/Delete, Select All, Duplicate, Insert Silence)" — outside this
  package's file list.
