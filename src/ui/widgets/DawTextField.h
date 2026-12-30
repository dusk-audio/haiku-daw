// DawTextField — the kit's single-line entry (M1.3).
//
// A BTextControl with the theme's colours on both halves: the label draws in
// the control's colours, and the inner BTextView is the recessed LCD well with
// bright text and a visible caret. Everything else (the message, the divider,
// the label) stays stock, so converting a window is swapping the class.
#pragma once

#include "DawControl.h"   // AdoptPanelColors + the look's flag helpers

#include <TextControl.h>
#include <TextView.h>

#include <algorithm>

namespace daw {

class DawTextField : public BTextControl, public ThemeAware {
public:
    // The label half sits on the panel (a cached colour), the text half is the
    // recessed well — both re-taken on a theme change.
    void ApplyTheme() override { TakeThemeColors(); }

    DawTextField(BRect frame, const char* name, const char* label,
                 const char* text, BMessage* message,
                 uint32 resizeMask = B_FOLLOW_LEFT_TOP,
                 uint32 flags = B_WILL_DRAW | B_NAVIGABLE)
        : BTextControl(frame, name, label, text, message, resizeMask, flags) {}

    DawTextField(const char* name, const char* label, const char* text,
                 BMessage* message,
                 uint32 flags = B_WILL_DRAW | B_NAVIGABLE)
        : BTextControl(name, label, text, message, flags) {}

    void AttachedToWindow() override {
        BTextControl::AttachedToWindow();
        TakeThemeColors();
    }

    void SetEnabled(bool enabled) override {
        BTextControl::SetEnabled(enabled);
        // The kit restores its system document colours when enabling or
        // disabling the field, including the stored text style.
        TakeThemeColors();
    }

    void MessageReceived(BMessage* message) override {
        BTextControl::MessageReceived(message);
        if (message->what == B_COLORS_UPDATED) TakeThemeColors();
    }

private:
    // The panel behind the label is the parent's, like every other kit control
    // (a fixed lane colour was a light slab in a dark panel the moment the two
    // modes existed). The text half is the recessed well: ColLcd is the
    // document colour in System mode and the dark well in Dark mode. The kit
    // inverts that well for its caret and selection, preserving their native
    // behaviour and contrast without changing the system colour table.
    void TakeThemeColors() {
        AdoptPanelColors(this);
        const BFont font = ThemeFont();
        SetFont(&font);
        const rgb_color text = IsEnabled() ? ColLcdText() : ColTextDim();
        const rgb_color well = IsEnabled() ? ColLcd()
            : MixColor(ColLcd(), PanelColorOf(this), 0.5f);
        SetHighColor(IsEnabled() ? ColText() : ColTextDim());
        if (BTextView* view = TextView()) {
            view->SetViewColor(well);
            view->SetLowColor(well);
            view->SetHighColor(text);
            view->SetFont(&font);
            // BTextView draws from its style buffer, not HighColor(). Apply
            // the whole single-line style, including its insertion style,
            // so existing text and newly typed text use the same colours.
            view->SetFontAndColor(0, view->TextLength(), &font, B_FONT_ALL,
                                  &text);
            view->Invalidate();
        }
    }

public:

    void GetPreferredSize(float* width, float* height) override {
        float nativeWidth = 0.0f, nativeHeight = 0.0f;
        BTextControl::GetPreferredSize(&nativeWidth, &nativeHeight);
        if (width)  *width  = std::max(nativeWidth, Themed(120.0f));
        if (height) *height = std::max(nativeHeight, Themed(20.0f));
    }
};

} // namespace daw
