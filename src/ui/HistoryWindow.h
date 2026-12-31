// HistoryWindow — the undo history list (post-1.0).
//
// Like the markers list it runs on its OWN looper and holds NO model access:
// the main window pushes the command stack's own names (kMsgHistoryList)
// whenever the history changes, and a click travels back as one intent
// (kMsgHistoryJump) saying how many steps to walk. Nothing here touches
// Project or CommandStack.
//
// Rows are the states the history passes through: the undone-by-an-Undo
// entries oldest-first with the CURRENT state as the last of them (marked),
// then the entries an Undo put aside, next-to-redo first, dimmed. Clicking a
// row walks the stack there.
#pragma once

#include "Theme.h"   // ThemeAware + the tokens

#include <Messenger.h>
#include <View.h>
#include <Window.h>

#include <string>
#include <vector>

namespace daw {

// MainWindow -> window: the whole list. int32 "undoDepth" and "redoDepth";
// string "undo" (oldest first, 0..undoDepth-1) and "redo" (next-to-redo
// first, 0..redoDepth-1).
constexpr uint32 kMsgHistoryList     = 'hili';
constexpr uint32 kMsgHistoryActivate = 'hlac';
// window -> MainWindow: walk the stack. int32 "undo" steps back, then int32
// "redo" steps forward (both >= 0; 0/0 is the current state).
constexpr uint32 kMsgHistoryJump     = 'hljp';

class HistoryView : public BView, public ThemeAware {
public:
    void ApplyTheme() override;

    HistoryView(BRect frame, BMessenger apply);

    void Draw(BRect update) override;
    void MouseDown(BPoint where) override;
    void FrameResized(float width, float height) override;
    void MessageReceived(BMessage* msg) override;   // wheel scrolls the list

    // Replace the list from a push (the main window owns the truth).
    void SetHistory(std::vector<std::string> undo, std::vector<std::string> redo);

    // For the functional test: what the list shows and where a row is.
    int RowCount() const { return (int)(fUndo.size() + fRedo.size()); }
    std::string RowText(int row) const;
    BRect RowRectForTest(int row) const { return RowRect(row); }

private:
    float RowRectTop(int i) const;
    BRect RowRect(int i) const;
    int   RowAt(BPoint where) const;
    int   VisibleRows() const;

    std::vector<std::string> fUndo, fRedo;
    int        fScroll = 0;      // first visible row
    BMessenger fApply;
};

class HistoryWindow : public BWindow {
public:
    HistoryWindow(BRect frame, BMessenger apply);

    void MessageReceived(BMessage* msg) override;
    void DispatchMessage(BMessage* msg, BHandler* handler) override;

    HistoryView* ViewForTest() const { return fView; }

private:
    HistoryView* fView = nullptr;
    BMessenger   fApply;
};

} // namespace daw
