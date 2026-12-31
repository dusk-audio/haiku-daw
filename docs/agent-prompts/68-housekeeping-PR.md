# Record — File-menu housekeeping (functional test and review leftovers)

Branch `feature/housekeeping`, on top of `215d58c`. The File ▸ Cleanup Unused
Media… / File ▸ Archive Project… commands landed with no functional test; the
review also found two leftovers: the archive's own-folder guard compared paths
lexically only, and the cleanup reported its harmless "No unused audio files"
outcome through the error alert.

## What landed

| Piece | Where |
|---|---|
| Functional test for **File ▸ Archive Project…**: a temp project folder with two referenced takes and one unreferenced take, the project opened via `MSG_OPEN_REF`, `MSG_ARCHIVE_REF` posted with the destination's directory ref, then `MSG_ARCHIVE_REF` posted against the project's own folder -- directly and through a symlink -- with nothing copied or truncated | `tests/ui_archive.h` (new), included and called from `tests/ui_functional_tests.cpp` (main `TestThread` and the focused `files` case), `Shot("ux-archive")` after the successful archive |
| **ArchiveProjectTo** refuses the project's own folder by directory identity (`stat(2)` dev+ino) when both folders exist; the lexical compare stays as the cheap pre-filter and the only check for a destination that does not exist yet | `src/ui/MainWindow.cpp` (`ArchiveProjectTo`) |
| **CleanupUnusedMedia**: the benign "No unused audio files in X." outcome goes to the transport status line (`SetTransportStatus`); the alert is kept for the deletion confirmation and actual failures | `src/ui/MainWindow.cpp` (`CleanupUnusedMedia`) |
| Status row | `docs/agent-prompts/README.md` |

No kit-free rule changed (`src/model/MediaCleanup.*` is untouched), so
`tests/media_cleanup_tests.cpp` is unchanged (66 checks, still green). The
cleanup rules remain covered host-side only: `CleanupUnusedMedia` opens a modal
`BAlert` for the deletion list, so posting `MSG_CLEANUP_MEDIA` from the
functional harness would block the window's looper. The empty-list path is now
non-modal, but the harness deliberately does not post the command (per the
package brief).

## Why the guard is identity-based

The old check compared `NormalizePath(destinationDir)` and
`NormalizePath(projectDir)`. A symlink (or another spelling that resolves to the
same directory) passed the lexical test, then `ArchivePlan` produced
`from == to` copies: `BFile` opened the destination with `B_ERASE_FILE`,
truncating the source before it was read, so archiving onto the project's own
folder destroyed the project and its media. When both directories exist,
`stat(2)` dev+ino catches any alias; the lexical compare still covers a
destination that has not been created yet (where `stat` fails), and avoids two
syscalls in the common case.

## Verification

- `cmake -S . -B build-host && cmake --build build-host -j8`: clean.
- `ctest --test-dir build-host`: **80/80** passed, including
  `media_cleanup_tests` (66 checks, 0 failures).
- `sh scripts/haiku_syntax_check.sh`: **85 OK, 4 FAIL** -- the four failures are
  the pre-existing `FlacSink.cpp`, `FlacSource.cpp`, `VorbisSink.cpp`,
  `VorbisSource.cpp`. `src/ui/MainWindow.cpp`, `tests/ui_functional_tests.cpp`
  and `src/model/MediaCleanup.cpp` print OK.
- **VM verification is not done here** (the brief forbade touching the VM), so
  `ui_functional_tests` has not yet run the new `TestArchiveProject` checks or
  taken the `ux-archive` shot. The new test asserts: the project file and both
  referenced media exist under the destination with the source sizes, the
  unreferenced take is absent, the status line reads
  `Archived to haiku_daw_ui_archive_dest`, and two archive attempts targeting
  the project's own folder (one direct, one through a symlink) raise the
  refusal alert and leave every source file's size unchanged.

## Still open

- Run `ui_functional_tests` on the Haiku VM (including the `ux-archive` shot
  review in both theme modes); the new functional checks are unproven until
  then.
- `CleanupUnusedMedia` still has no functional test: the deletion path is modal
  by design. Its empty-list status message is now non-modal and could be
  exercised by a harness that posts `MSG_CLEANUP_MEDIA` when the folder has no
  unused audio.
