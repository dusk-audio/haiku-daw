# Record — the undo history window (post-1.0, `feature/commercial-ui`)

Post-1.0 item named in `docs/PLAN_1.0.md` ("an undo history panel"), commits
`3ca249d` (the feature), `20b31e4` (the shot), `3e58bc2` (the test fix).

## What landed

| Piece | Where |
|---|---|
| Kit-free read side of the stack: `UndoDepth`, `UndoNameAt(i)` (oldest first), `RedoNameAt(i)` (next-to-redo first), and `MoveTo(p, undoSteps, redoSteps)` — ordinary `Undo()`/`Redo()` steps, clamped, returning the steps taken | `src/model/Command.h` |
| `HistoryWindow` + `HistoryView` on their own looper: the main window pushes the names (`kMsgHistoryList`), the view draws the undo rows oldest-first with the current state marked (accent bar, `ColText`) and the undone rows dimmed below a divider; a click posts `kMsgHistoryJump` (`undo`/`redo` steps) | `src/ui/HistoryWindow.{h,cpp}` (new) |
| Edit ▸ Undo History… (`MSG_UNDO_HISTORY`), single-instance `ShowHistoryWindow`, `PushHistoryList` after every history change (undo, redo, jump, load, new) | `src/ui/MainWindow.{h,cpp}` |
| `AfterHistoryChange()` — the refresh Undo/Redo used to duplicate inline (validate the fx watch, reload the engine, publish params, push the fx chain, invalidate, menus, title, rolls) now shared with the jump, plus the history push | `src/ui/MainWindow.cpp` |

The window knows no model (the markers list's rule): names in, step counts out.

## Verification

- Host `ctest --test-dir build-host`: **79/79**; `commandstack_tests` grew by
  17 checks to **64** (`test_history_list_and_jump`: depths, names both ways,
  past-the-end reads, `MoveTo` clamped at both ends, and the serials following
  the walk — dirty away from the saved state, clean when walked back).
- `sh scripts/haiku_syntax_check.sh`: **83 OK, 4 FAIL** (pre-existing codec
  files).
- VM `ui_functional_tests`: **2348 checks, 0 failures** (10 new in
  `tests/ui_history.h`): the window lists the stack's own entries (count and
  names), a click on the row two steps back walks the stack there in one
  gesture (tracks, undo depth and redo depth all move), the list moves with it
  (the undone steps are on the redo side), and asking again makes no second
  window.
- Screenshot pass (`DAW_UI_SHOTS`, System mode): **132 shots**, the new
  `undo-history` shot reviewed — header "History / click a step to go there",
  three "Add Track" rows, the last one marked with the accent bar. (The pass's
  two failures are the pre-existing keyboard-focus timing checks at
  `ui_functional_tests.cpp:1946`/`:2030`, which the suite has shown under
  screenshot load before.)

## A trap this hit (for the next one)

`sh scripts/vm.sh build` syncs **commits** — a working tree edited after the
last commit is not on the VM. The first four diagnostic runs executed the
committed binary and "proved" that a posted mouse message never reached the
window. The HANDOFF's throwaway-ref recipe (`git commit-tree` + `VM_REF=`) is
the way to run an uncommitted tree.

## What the test first got wrong

The stack is **empty** when the test runs (the suite's earlier load/open
cleared it), so two edits left two rows and the state "two steps back" had no
row to click: `RowRectForTest(-1)` put the click above the header and `RowAt`
returned -1. Three edits leave a row before the two the test walks back from.
