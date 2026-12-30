// DawSlider — the kit's linear slider (M1.3).
//
// A BSlider subclass, not a from-scratch control: dragging, the keyboard, the
// hash marks, the focus model and the message protocol all stay stock, and the
// kit only restyles what is drawn. That is what keeps a converted window
// behaving exactly like the one it replaces.
#pragma once

#include "DawControl.h"   // AdoptPanelColors

#include "../Theme.h"
#include "../UiMetrics.h"   // EventModifiers for fine adjustment

#include <Slider.h>
#include <Window.h>

#include <cmath>
#include <functional>
#include <string>

namespace daw {

class DawSlider : public BSlider, public ThemeAware {
public:
    // The trough and the thumb come from the control look, the filled part
    // from the theme accent, so a slider reads as a slider in both modes.
    void ApplyTheme() override {
        AdoptPanelColors(this);
        SetHighColor(ColText());
        const BFont font = ThemeFont();
        SetFont(&font);
        SetBarThickness(Themed(6.0f));
        RefreshDrawingColors();
    }

    DawSlider(BRect frame, const char* name, const char* label,
              BMessage* message, int32 minValue, int32 maxValue,
              orientation posture = B_HORIZONTAL,
              thumb_style thumbType = B_BLOCK_THUMB,
              uint32 resizingMode = B_FOLLOW_LEFT_TOP,
              uint32 flags = B_NAVIGABLE | B_WILL_DRAW | B_FRAME_EVENTS)
        : BSlider(frame, name, label, message, minValue, maxValue, posture,
                  thumbType, resizingMode, flags) {}

    DawSlider(const char* name, const char* label, BMessage* message,
              int32 minValue, int32 maxValue,
              orientation posture = B_HORIZONTAL,
              thumb_style thumbType = B_BLOCK_THUMB,
              uint32 flags = B_NAVIGABLE | B_WILL_DRAW | B_FRAME_EVENTS)
        : BSlider(name, label, message, minValue, maxValue, posture, thumbType,
                  flags) {}

    void AttachedToWindow() override {
        BSlider::AttachedToWindow();
        if (Target() == nullptr && Window() != nullptr) SetTarget(Window());
        ApplyTheme();
        if (Label() != nullptr && Label()[0] != '\0' && ToolTip() == nullptr)
            SetToolTip(Label());
    }

    // The value a double-click returns to (the minimum until one is set).
    void SetDefaultValue(int32 value) { fDefaultValue = value; }

    // An optional value readout: a formatter turns the slider's own integer
    // value into the text drawn above the bar. Without one there is NO text --
    // which is what every slider in this app had, so no control anywhere said
    // what it was set to (package 52). A slider whose value is a plain number
    // (a level in dB, a time in ms) sets one; one whose value is only
    // meaningful through its label leaves it unset.
    using ValueText = std::function<std::string(int32)>;
    void SetValueText(ValueText f) {
        fValueText = std::move(f);
        UpdateTextChanged();
        InvalidateLayout();
        Invalidate();
    }

    void Draw(BRect updateRect) override {
        // BSlider clears and draws into its bitmap, then copies that over
        // this view. Its cached background must match the current theme
        // before the clear as well as before the individual drawing hooks.
        RefreshDrawingColors();
        BSlider::Draw(updateRect);
    }

    void MouseDown(BPoint where) override {
        if (!IsEnabled()) return;
        MakeFocus(true);
        int32 clicks = 1;
        if (Window() != nullptr && Window()->CurrentMessage() != nullptr)
            Window()->CurrentMessage()->FindInt32("clicks", &clicks);
        if (clicks > 1) {
            BSlider::SetValue(fDefaultValue);
            Invoke();
            return;
        }
        if (!ThumbFrame().Contains(where)) {
            const int32 jumped = ValueForPoint(where);
            if (jumped != Value()) {
                BSlider::SetValue(jumped);
                Invoke();
            }
        }
        fDragging  = true;
        fGrabPoint = where;
        fGrabValue = Value();
        SetMouseEventMask(B_POINTER_EVENTS, B_LOCK_WINDOW_FOCUS);
    }

    void MouseMoved(BPoint where, uint32 transit, const BMessage* drag) override {
        if (!fDragging) {
            BSlider::MouseMoved(where, transit, drag);
            return;
        }
        const BRect bar = BarFrame();
        if (bar.Width() <= 0.0f || bar.Height() <= 0.0f) return;
        int32 vMin, vMax;
        GetLimits(&vMin, &vMax);
        const bool horizontal = Orientation() == B_HORIZONTAL;
        const float span = horizontal ? bar.Width() : bar.Height();
        float d = horizontal ? (where.x - fGrabPoint.x) / span
                             : (fGrabPoint.y - where.y) / span;
        const BMessage* event = Window() != nullptr
            ? Window()->CurrentMessage() : nullptr;
        if ((EventModifiers(event) & B_SHIFT_KEY) != 0) d /= 10.0f;
        int32 v = fGrabValue + (int32)std::lround(d * (vMax - vMin));
        if (v < vMin) v = vMin;
        if (v > vMax) v = vMax;
        if (v != Value()) {
            BSlider::SetValue(v);
            if (ModificationMessage() != nullptr)
                Invoke(ModificationMessage());
        }
    }

    void MouseUp(BPoint where) override {
        if (!fDragging) { BSlider::MouseUp(where); return; }
        fDragging = false;
        Invoke();
    }

protected:
    void DrawBar() override {
        BView* view = OffscreenView();
        if (view == nullptr) return;
        const BRect bar = BarFrame();
        if (!bar.IsValid()) return;
        const float r = Themed(2.0f);

        // The recessed trough is the look's (stock in System mode, the dark
        // well in Dark mode) ...
        be_control_look->DrawSliderBar(view, bar, Bounds(), PanelColorOf(this),
                                       ColLcd(),
                                       LookFlagsOf(IsEnabled(), false, IsFocus(),
                                                   false),
                                       Orientation());
        // ... and the filled part is the theme accent, in both modes: which
        // end of the range the handle is at is the slider's whole job.

        const BRect thumb = ThumbFrame();
        BRect fill = bar.InsetByCopy(Themed(1.0f), Themed(1.0f));
        if (Orientation() == B_HORIZONTAL) {
            fill.right = thumb.left + thumb.Width() * 0.5f;
            if (fill.right > bar.right - Themed(1.0f))
                fill.right = bar.right - Themed(1.0f);
        } else {
            fill.top = thumb.top + thumb.Height() * 0.5f;
            if (fill.top < bar.top + Themed(1.0f))
                fill.top = bar.top + Themed(1.0f);
        }
        if (fill.IsValid() && fill.Width() >= 0 && fill.Height() >= 0) {
            view->SetHighColor(IsEnabled() ? ColAccent() : ColTextDim());
            view->FillRoundRect(fill, r, r);
        }
    }

    void DrawThumb() override {
        BView* view = OffscreenView();
        if (view == nullptr) return;
        BRect thumb = ThumbFrame();
        const uint32 flags = LookFlagsOf(IsEnabled(), false, IsFocus(), fDragging);
        if (Style() == B_TRIANGLE_THUMB) {
            be_control_look->DrawSliderTriangle(view, thumb, Bounds(),
                                                PanelColorOf(this), flags,
                                                Orientation());
            return;
        }
        be_control_look->DrawSliderThumb(view, thumb, Bounds(), PanelColorOf(this),
                                         flags, Orientation());
        // A centre line, so the handle reads as a grip whatever the look drew.
        thumb = ThumbFrame();
        view->SetHighColor(IsEnabled() ? ColText() : ColTextDim());
        const BPoint c((thumb.left + thumb.right) * 0.5f,
                       (thumb.top + thumb.bottom) * 0.5f);
        if (Orientation() == B_HORIZONTAL)
            view->StrokeLine(BPoint(c.x, thumb.top + Themed(3.0f)),
                             BPoint(c.x, thumb.bottom - Themed(3.0f)));
        else
            view->StrokeLine(BPoint(thumb.left + Themed(3.0f), c.y),
                             BPoint(thumb.right - Themed(3.0f), c.y));
    }

    void DrawHashMarks() override {
        BSlider::DrawHashMarks();
    }

    // The value text BSlider asks for. With a formatter set this is the value
    // the user is setting, drawn in the theme's colours in the space the bar
    // leaves above it; with none, native null update text means no value row --
    // not a "0" invented for a control whose value is only meaningful through
    // its label.
    const char* UpdateText() const override {
        if (!fValueText) return nullptr;
        fTextCache = fValueText(Value());
        return fTextCache.c_str();
    }

    // The kit lays out the label, formatted value and limit labels and uses
    // the bitmap target. Setting its text colour here also avoids inheriting
    // the grip/focus colour from the preceding drawing hooks.
    void DrawText() override {
        BView* view = OffscreenView();
        if (view == nullptr) return;
        view->SetHighColor(ColText());
        BSlider::DrawText();
    }

    int32 fDefaultValue = 0;
    bool  fDragging     = false;
    BPoint fGrabPoint;
    int32 fGrabValue    = 0;
    ValueText fValueText;
    mutable std::string fTextCache;

    void DrawFocusMark() override {
        if (!IsFocus()) return;
        BView* view = OffscreenView();
        if (view == nullptr) return;
        view->PushState();
        view->SetHighColor(ColAccent());
        view->SetPenSize(Themed(1.0f));
        const BRect thumb = ThumbFrame();
        if (Style() == B_BLOCK_THUMB)
            view->StrokeRect(thumb.InsetByCopy(Themed(2.0f), Themed(2.0f)));
        else if (Orientation() == B_HORIZONTAL)
            view->StrokeLine(BPoint(thumb.left, thumb.bottom + Themed(2.0f)),
                             BPoint(thumb.right, thumb.bottom + Themed(2.0f)));
        else
            view->StrokeLine(BPoint(thumb.left - Themed(2.0f), thumb.top),
                             BPoint(thumb.left - Themed(2.0f), thumb.bottom));
        view->PopState();
    }

private:
    void RefreshDrawingColors() {
        BView* view = OffscreenView();
        if (view == nullptr) return;
        const bool separate = view != this;
        if (separate && !view->LockLooper()) return;
        view->SetViewColor(ViewColor());
        view->SetLowColor(LowColor());
        view->SetHighColor(ColText());
        if (separate) view->UnlockLooper();
    }
};

} // namespace daw
