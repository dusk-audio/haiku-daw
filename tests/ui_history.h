// The undo history window (post-1.0). Included by ui_functional_tests.cpp
// after the common helpers, before TestThread. Every gesture is posted to the
// real view; the edits go through the real CommandStack.
#pragma once

#include "../src/ui/HistoryWindow.h"

// The window lists the stack's own entries (oldest first, current state last),
// a click walks the stack to that state in one go, and the list follows.
static void TestUndoHistory(MainWindow* win, Project& project,
                            CommandStack& stack) {
    std::printf("undo history ...\n");
    HideOtherWindows(win);
    const size_t tracksBefore = project.Tracks().size();

    // Three real undoable edits (three, so the list has a row BEFORE the two
    // the test walks back whether or not the stack already held entries).
    if (win->LockWithTimeout(1000000) != B_OK) { CHECK(false); return; }
    const size_t entriesBefore = stack.UndoDepth();
    stack.Execute(std::make_unique<AddTrackCommand>(TrackType::Audio, "hist-a"),
                  project);
    stack.Execute(std::make_unique<AddTrackCommand>(TrackType::Audio, "hist-b"),
                  project);
    stack.Execute(std::make_unique<AddTrackCommand>(TrackType::Audio, "hist-c"),
                  project);
    const size_t depthAfterEdits = stack.UndoDepth();
    win->Unlock();
    win->PostMessage(kMsgUiRefresh);

    win->PostMessage(MSG_UNDO_HISTORY);
    BWindow* hw = nullptr;
    CHECK(WaitFor([&] { hw = FindVisibleWindow("Undo History");
                        return hw != nullptr; }));
    if (hw == nullptr) return;
    HistoryWindow* history = dynamic_cast<HistoryWindow*>(hw);
    CHECK(history != nullptr);
    if (history == nullptr) return;

    // The window's list IS the stack's: same count, our two edits as its last
    // two undo rows, and the state after them is the last row (the current
    // one).
    HistoryView* view = nullptr;
    CHECK(WaitFor([&] {
        if (history->LockWithTimeout(1000000) != B_OK) return false;
        view = history->ViewForTest();
        const int n = view ? view->RowCount() : -1;
        history->Unlock();
        return view != nullptr && n >= (int)depthAfterEdits;
    }));
    int namesOk = -1, rowsOk = -1;
    if (history->LockWithTimeout(1000000) == B_OK) {
        const int d = (int)depthAfterEdits;
        namesOk = (view->RowText(d - 1) == "Add Track"
                   && view->RowText(d - 2) == "Add Track") ? 1 : 0;
        rowsOk = (view->RowCount() == d) ? 1 : 0;
    }
    history->Unlock();
    CHECK(namesOk == 1);
    CHECK(rowsOk == 1);
    Shot("undo-history");

    // Click the row for the state two steps back: one gesture, not two Undo
    // presses.
    BPoint at, screen;
    if (history->LockWithTimeout(1000000) == B_OK) {
        const BRect r = view->RowRectForTest((int)depthAfterEdits - 3);
        at = BPoint((r.left + r.right) * 0.5f, (r.top + r.bottom) * 0.5f);
        screen = view->ConvertToScreen(at);
        history->Unlock();
    }
    {
        BMessage m(B_MOUSE_DOWN);
        m.AddInt32("buttons", 1);
        m.AddInt32("clicks", 1);
        m.AddInt32("modifiers", 0);
        m.AddPoint("where", at);
        m.AddPoint("screen_where", screen);
        CHECK(BMessenger(view).SendMessage(&m) == B_OK);
    }
    CHECK(WaitFor([&] {
        if (win->LockWithTimeout(1000000) != B_OK) return false;
        const bool ok = project.Tracks().size() == tracksBefore + 1
            && stack.UndoDepth() == depthAfterEdits - 2
            && stack.RedoDepth() == 2;
        win->Unlock();
        return ok;
    }));
    // ... and the list moved with it: the two undone steps are on the redo
    // side now, so the row count is unchanged but the undo depth shrank.
    CHECK(WaitFor([&] {
        if (win->LockWithTimeout(1000000) != B_OK) return false;
        const size_t undo = stack.UndoDepth(), redo = stack.RedoDepth();
        win->Unlock();
        if (history->LockWithTimeout(1000000) != B_OK) return false;
        const int n = view->RowCount();
        const bool firstRedo = (view->RowText((int)undo) == "Add Track");
        history->Unlock();
        return n == (int)(undo + redo) && firstRedo;
    }));

    // The window is single-instance: asking again does not make a second one.
    win->PostMessage(MSG_UNDO_HISTORY);
    snooze(200000);
    int copies = 0;
    for (int32 i = 0; i < be_app->CountWindows(); i++) {
        BWindow* w = be_app->WindowAt(i);
        if (w != nullptr && std::strcmp(WindowTitle(w), "Undo History") == 0)
            copies++;
    }
    CHECK(copies == 1);

    // A NEW edit while the window is open shows up on its own: an edit is
    // executed on the stack from a dozen places, so the window follows the
    // stack's signature on the pulse and not the undo/redo paths alone.
    if (win->LockWithTimeout(1000000) != B_OK) { CHECK(false); return; }
    stack.Execute(std::make_unique<AddTrackCommand>(TrackType::Audio, "hist-d"),
                  project);
    const size_t depthAfterNewEdit = stack.UndoDepth();
    win->Unlock();
    CHECK(WaitFor([&] {
        if (history->LockWithTimeout(1000000) != B_OK) return false;
        const int n = view->RowCount();
        const bool last = (n > 0 && view->RowText(n - 1) == "Add Track");
        history->Unlock();
        return n == (int)depthAfterNewEdit && last;
    }));

    // Put the history back the way the rest of the suite expects: undo the
    // edits this test made (the new edit cleared the redo list, so a redo
    // cannot take them back).
    if (win->LockWithTimeout(1000000) != B_OK) { CHECK(false); return; }
    while (stack.CanUndo() && stack.UndoDepth() > entriesBefore)
        stack.Undo(project);
    win->Unlock();
    win->PostMessage(kMsgUiRefresh);

    HideOtherWindows(win);
    CHECK(WaitQuiet());
}
