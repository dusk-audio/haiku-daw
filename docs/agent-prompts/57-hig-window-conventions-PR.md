# Record — HIG window conventions, first batch (T15-lite, `feature/commercial-ui`)

Commit `8fe8860`, on top of the undo-history work. Three of the items the
conformance audit (`docs/HAIKU_CONFORMANCE.md`, T15) routed to this pass:

| Item | What |
|---|---|
| J-7 (worklist 16) | `B_NOT_MINIMIZABLE` on every utility window: mixer, effects, sample and plugin browser, the popped-out piano roll, instrument, sends, export, export-progress, quantize, rename, Preferences, Project Settings, New Project, Shortcuts, the LV2 editor, markers and the history window. The main window keeps its minimise button. |
| Worklist 19 | The crash-recovery alert defaults to **Recover**; **Discard** is its escape shortcut (`SetShortcut(1, B_ESCAPE)`). It used to default to Discard — the one choice that throws the recovered work away, on a dialog raised to save it. The functional test answers it on the second button. |
| L-5 (worklist 25) | The sample browser sorts its rows by name (case-insensitive); a `BQuery` hands files back in filesystem order. |

Worklist 12 (the inspector's literal 13 pt font) was already gone: the
commercial-workspace pass moved every font in `InspectorView` to `ThemeFont*`.

## Verification

- Host `ctest --test-dir build-host`: **79/79**; `sh scripts/haiku_syntax_check.sh`:
  **83 OK, 4 FAIL** (the pre-existing codec files).
- VM `ctest --test-dir build`: **82/82**. The suite's `Recover?` answer is the
  Discard button (index 1 now) — a wrong swap would have made it load the
  recovery file and fail the fixtures, so the green run is the check.
- Screenshot pass before the flags changed (`DAW_UI_SHOTS`, System mode): the
  undo-history shot reviewed again after its header change (the overflow hint
  moved into the header). The pass's two failures are the pre-existing
  keyboard-focus timing checks at `ui_functional_tests.cpp:1946`/`:2030`.

## Still open in T15

Items 14 (centre/clamped window placement), 15 (minimum size = initial size),
17 (file panel ref filters), 20 (the export failure alert's advice) and 29
(the busy cursor at `SoundfontCache::Load`) — each a window-placement or
dialog change that wants its own screenshot pass.
