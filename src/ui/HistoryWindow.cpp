#include "HistoryWindow.h"

#include "UiMetrics.h"          // Themed + the shared messages

#include <GroupView.h>
#include <LayoutBuilder.h>
#include <Message.h>
#include <String.h>

#include <algorithm>
#include <cstdio>

namespace daw {

// --- the list ---------------------------------------------------------------

static constexpr float kRowH    = 22.0f;   // design px
static constexpr float kHeaderH = 16.0f;

HistoryView::HistoryView(BRect frame, BMessenger apply)
    : BView(frame, "history", B_FOLLOW_ALL_SIDES,
            B_WILL_DRAW | B_FRAME_EVENTS | B_FULL_UPDATE_ON_RESIZE),
      fApply(apply) {
    ApplyTheme();
}

void HistoryView::ApplyTheme() { SetViewColor(ColHeader()); }

int HistoryView::VisibleRows() const {
    return std::max(1, (int)((Bounds().Height() - Themed(kHeaderH)
                              - Themed(4.0f)) / Themed(kRowH)));
}

void HistoryView::SetHistory(std::vector<std::string> undo,
                             std::vector<std::string> redo) {
    fUndo = std::move(undo);
    fRedo = std::move(redo);
    const int rows = RowCount();
    if (fScroll > rows - VisibleRows())
        fScroll = std::max(0, rows - VisibleRows());
    if (fScroll < 0) fScroll = 0;
    Invalidate();
}

std::string HistoryView::RowText(int row) const {
    const int d = (int)fUndo.size();
    if (row < 0) return std::string();
    if (row < d) return fUndo[(size_t)row];
    if (row < d + (int)fRedo.size()) return fRedo[(size_t)(row - d)];
    return std::string();
}

float HistoryView::RowRectTop(int i) const {
    return Themed(kHeaderH) + Themed(2.0f)
         + (float)(i - fScroll) * Themed(kRowH);
}

BRect HistoryView::RowRect(int i) const {
    const float top = RowRectTop(i);
    return BRect(Themed(2.0f), top, Bounds().right - Themed(2.0f),
                 top + Themed(kRowH) - 1.0f);
}

int HistoryView::RowAt(BPoint where) const {
    if (!Bounds().Contains(where)) return -1;   // only what is on the view
    if (where.y < Themed(kHeaderH)) return -1;
    const int i = fScroll
                + (int)((where.y - Themed(kHeaderH) - Themed(2.0f))
                        / Themed(kRowH));
    if (i < 0 || i >= RowCount()) return -1;
    const float top = RowRectTop(i);
    return (where.y >= top && where.y <= top + Themed(kRowH)) ? i : -1;
}

void HistoryView::FrameResized(float width, float height) {
    BView::FrameResized(width, height);
    // A shorter view can leave the list scrolled past its end, which drew
    // nothing at all (the loop below starts at fScroll).
    const int maxScroll = std::max(0, RowCount() - VisibleRows());
    if (fScroll > maxScroll) fScroll = maxScroll;
    if (fScroll < 0) fScroll = 0;
    Invalidate();
}

void HistoryView::MouseDown(BPoint where) {
    const int row = RowAt(where);
    if (row < 0) return;
    const int d = (int)fUndo.size();
    BMessage jump(kMsgHistoryJump);
    if (row < d) jump.AddInt32("undo", d - 1 - row);      // 0 = the current row
    else         jump.AddInt32("redo", row - d + 1);
    fApply.SendMessage(&jump);
}

void HistoryView::MessageReceived(BMessage* msg) {
    if (msg->what == B_MOUSE_WHEEL_CHANGED) {
        float dy = 0.0f;
        msg->FindFloat("be:wheel_delta_y", &dy);
        const int maxScroll = std::max(0, RowCount() - VisibleRows());
        const int step = dy > 0.0f ? 1 : (dy < 0.0f ? -1 : 0);
        const int next = std::min(maxScroll, std::max(0, fScroll + step));
        if (next != fScroll) {
            fScroll = next;
            Invalidate();
        }
        return;
    }
    BView::MessageReceived(msg);
}

void HistoryView::Draw(BRect update) {
    BRect b = Bounds();
    SetHighColor(ColHeader());
    FillRect(b);

    // Every pane names what it shows, and says how to use it. A list longer
    // than the window says so HERE, in the header: text along the bottom
    // would sit on the last row.
    const int rows = RowCount();
    char hintText[64];
    const char* hint = "click a step to go there";
    if (rows > VisibleRows()) {
        std::snprintf(hintText, sizeof(hintText),
                      "%d steps \xE2\x80\x94 wheel to scroll", rows);
        hint = hintText;
    }
    SetHighColor(ColTextDim());
    DrawString("History", BPoint(Themed(8.0f), Themed(12.0f)));
    {
        const float w = StringWidth(hint);
        DrawString(hint, BPoint(b.right - Themed(8.0f) - w, Themed(12.0f)));
    }
    SetHighColor(ColGrid());
    StrokeLine(BPoint(0, Themed(kHeaderH)), BPoint(b.right, Themed(kHeaderH)));
    if (rows == 0) {
        const char* hint  = "No edits yet";
        const char* hint2 = "Edits you make are listed here";
        SetHighColor(ColText());
        DrawString(hint, BPoint((b.Width() - StringWidth(hint)) * 0.5f,
                                b.Height() * 0.5f - Themed(8.0f)));
        SetHighColor(ColTextDim());
        DrawString(hint2, BPoint((b.Width() - StringWidth(hint2)) * 0.5f,
                                 b.Height() * 0.5f + Themed(10.0f)));
        return;
    }

    const int d = (int)fUndo.size();
    const int last = std::min(rows, fScroll + VisibleRows());
    for (int i = fScroll; i < last; i++) {
        const BRect row = RowRect(i);
        if (row.bottom < update.top || row.top > update.bottom) continue;
        const bool current = (i == d - 1);         // the state the app is in
        const bool future  = (i >= d);             // undone: redo from here
        if (current) {
            SetHighColor(ColHeaderHi());
            FillRect(row);
            SetHighColor(ColAccent());
            FillRect(BRect(row.left, row.top, row.left + Themed(3.0f),
                           row.bottom));
        }
        BString label(RowText(i).c_str());
        SetHighColor(current ? ColText() : ColTextDim());
        const float tw = row.Width() - Themed(14.0f);
        if (tw > 0.0f) TruncateString(&label, B_TRUNCATE_END, tw);
        DrawString(label.String(),
                   BPoint(row.left + Themed(9.0f), row.top + Themed(15.0f)));
        if (future && i == d) {
            // The redo half of the list is set apart by a quiet divider.
            SetHighColor(ColGrid());
            StrokeLine(BPoint(Themed(4.0f), row.top - Themed(1.0f)),
                       BPoint(b.right - Themed(4.0f), row.top - Themed(1.0f)));
        }
        SetHighColor(ColGrid());
        StrokeLine(BPoint(Themed(2.0f), row.bottom),
                   BPoint(b.right - Themed(2.0f), row.bottom));
    }
}

// --- the window -------------------------------------------------------------

HistoryWindow::HistoryWindow(BRect frame, BMessenger apply)
    : BWindow(frame, "Undo History", B_TITLED_WINDOW_LOOK,
              B_FLOATING_APP_WINDOW_FEEL,
              B_NOT_MINIMIZABLE | B_NOT_ZOOMABLE | B_ASYNCHRONOUS_CONTROLS),
      fApply(apply) {
    fView = new HistoryView(BRect(0, 0, 300, 240), fApply);
    fView->SetExplicitMinSize(BSize(Themed(220.0f), Themed(120.0f)));

    ThemedGroupView* root = new ThemedGroupView("history-root", B_VERTICAL,
                                                Themed(0.0f));
    BLayoutBuilder::Group<>(root)
        .SetInsets(Themed(4.0f), Themed(4.0f), Themed(4.0f), Themed(4.0f))
        .Add(fView, 1.0f)
        .End();

    BLayoutBuilder::Group<>(this, B_VERTICAL).Add(root);
    SetSizeLimits(Themed(240.0f), 32767.0f, Themed(160.0f), 32767.0f);
    ThemeStockTopView(this);
}

void HistoryWindow::MessageReceived(BMessage* msg) {
    switch (msg->what) {
        case kMsgHistoryList: {
            // The pushed snapshot, unpacked here (a message sent to the window
            // is not delivered to its child views -- the mixer's shape).
            std::vector<std::string> undo, redo;
            const char* name = nullptr;
            for (int32 i = 0; msg->FindString("undo", i, &name) == B_OK; i++)
                undo.push_back(name ? name : "");
            for (int32 i = 0; msg->FindString("redo", i, &name) == B_OK; i++)
                redo.push_back(name ? name : "");
            if (fView) fView->SetHistory(std::move(undo), std::move(redo));
            break;
        }
        case kMsgHistoryActivate:
            Activate(true);
            SetWorkspaces(B_CURRENT_WORKSPACE);
            break;
        default:
            BWindow::MessageReceived(msg);
    }
}

void HistoryWindow::DispatchMessage(BMessage* msg, BHandler* handler) {
    // Space and Cmd-Z mean the same here as in every child window.
    if (ForwardSpaceToTransport(msg, fApply)) return;
    if (ForwardUndoRedo(msg, fApply)) return;
    BWindow::DispatchMessage(msg, handler);
}

} // namespace daw
