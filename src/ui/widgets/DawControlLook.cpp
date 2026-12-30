// DawControlLook — see the header. Every drawing here ignores the `base`
// colour the caller passes and paints the theme's instead. Tracker controls
// that fetch their own system text colours keep matching native surfaces.
#include "DawControlLook.h"

#include "../Theme.h"

#include <Control.h>
#include <MenuBar.h>
#include <MenuField.h>
#include <View.h>

#include <cmath>

namespace daw {

// --- helpers -------------------------------------------------------------

void DawControlLook::FillRounded(BView* view, const BRect& rect, float radius,
                                 const rgb_color& color) {
    if (!rect.IsValid()) return;
    view->SetHighColor(color);
    if (radius > 0.0f) view->FillRoundRect(rect, radius, radius);
    else               view->FillRect(rect);
}

void DawControlLook::StrokeRounded(BView* view, const BRect& rect, float radius,
                                   const rgb_color& color) {
    if (!rect.IsValid()) return;
    view->SetHighColor(color);
    const float pen = Themed(1.0f);
    view->SetPenSize(pen);
    BRect r = rect;
    r.InsetBy(pen * 0.5f, pen * 0.5f);
    if (radius > 0.0f) view->StrokeRoundRect(r, radius, radius);
    else               view->StrokeRect(r);
    view->SetPenSize(1.0f);
}

void DawControlLook::DrawFrame(BView* view, BRect& rect, float radius,
                               const rgb_color& background, uint32 flags,
                               const rgb_color& borderColor) {
    rgb_color fill = background;
    if ((flags & B_DISABLED) != 0)      fill = ColGrid();
    else if ((flags & B_CLICKED) != 0)  fill = ColHeaderHi();
    // Hover: the kit's controls hand the look every state they know, so the
    // look is where the state has to show (a control that no longer paints
    // itself cannot paint its own hover either).
    else if ((flags & B_HOVER) != 0)    fill = TintColor(fill, 1.3f);

    FillRounded(view, rect, radius, fill);

    rgb_color border = borderColor;
    if ((flags & B_DEFAULT_BUTTON) != 0)  border = ColAccent();
    if ((flags & B_FOCUSED) != 0)         border = ColAccent();
    if ((flags & B_DISABLED) != 0)        border = ColGrid();
    StrokeRounded(view, rect, radius, border);
    if ((flags & B_FOCUSED) != 0) {
        BRect inner = rect;
        inner.InsetBy(Themed(3.0f), Themed(3.0f));
        StrokeRounded(view, inner, Themed(2.0f), ColAccent());
    }
}

void DawControlLook::DrawArrow(BView* view, const BRect& rect, uint32 direction,
                               const rgb_color& color) {
    if (!rect.IsValid()) return;
    const float cx = (rect.left + rect.right) * 0.5f;
    const float cy = (rect.top + rect.bottom) * 0.5f;
    const float s = std::min(rect.Width(), rect.Height()) * 0.28f;
    BPoint p[3];
    switch (direction) {
        case B_LEFT_ARROW:
            p[0] = BPoint(cx + s * 0.6f, cy - s); p[1] = BPoint(cx + s * 0.6f, cy + s);
            p[2] = BPoint(cx - s * 0.6f, cy); break;
        case B_RIGHT_ARROW:
            p[0] = BPoint(cx - s * 0.6f, cy - s); p[1] = BPoint(cx - s * 0.6f, cy + s);
            p[2] = BPoint(cx + s * 0.6f, cy); break;
        case B_UP_ARROW:
            p[0] = BPoint(cx - s, cy + s * 0.6f); p[1] = BPoint(cx + s, cy + s * 0.6f);
            p[2] = BPoint(cx, cy - s * 0.6f); break;
        default:   // B_DOWN_ARROW and the corner arrows fall back to it
            p[0] = BPoint(cx - s, cy - s * 0.6f); p[1] = BPoint(cx + s, cy - s * 0.6f);
            p[2] = BPoint(cx, cy + s * 0.6f); break;
    }
    view->SetHighColor(color);
    view->FillPolygon(p, 3);
}

void DawControlLook::DrawPopupIndicator(BView* view, const BRect& rect, bool on) {
    if (!on) return;
    BRect box(rect.right - Themed(14.0f), rect.top,
              rect.right - Themed(2.0f), rect.bottom);
    DrawArrow(view, box, B_DOWN_ARROW, ColAccent());
}

// --- metrics -------------------------------------------------------------

DawControlLook::DawControlLook() {}
DawControlLook::~DawControlLook() {}

BAlignment DawControlLook::DefaultLabelAlignment() const {
    return BAlignment(B_ALIGN_LEFT, B_ALIGN_VERTICAL_CENTER);
}

float DawControlLook::DefaultLabelSpacing() const { return Themed(4.0f); }
float DawControlLook::DefaultItemSpacing() const  { return Themed(8.0f); }

uint32 DawControlLook::Flags(BControl* control) const {
    uint32 flags = 0;
    if (control != nullptr && !control->IsEnabled()) flags |= B_DISABLED;
    return flags;
}

void DawControlLook::GetFrameInsets(frame_type, uint32, float& left, float& top,
                                    float& right, float& bottom) {
    left = top = right = bottom = Themed(2.0f);
}

void DawControlLook::GetBackgroundInsets(background_type, uint32, float& left,
                                         float& top, float& right,
                                         float& bottom) {
    left = top = right = bottom = Themed(1.0f);
}

// --- buttons -------------------------------------------------------------

void DawControlLook::DrawButtonFrame(BView* view, BRect& rect,
        const BRect&, const rgb_color&, const rgb_color& background,
        uint32 flags, uint32) {
    DrawFrame(view, rect, Themed(3.0f), background, flags, ColBtnBorder());
}

void DawControlLook::DrawButtonFrame(BView* view, BRect& rect, const BRect&,
        float radius, const rgb_color&, const rgb_color& background,
        uint32 flags, uint32) {
    DrawFrame(view, rect, radius, background, flags, ColBtnBorder());
}

void DawControlLook::DrawButtonFrame(BView* view, BRect& rect, const BRect&,
        float, float, float, float, const rgb_color&,
        const rgb_color& background, uint32 flags, uint32) {
    // The corner-radius variants only matter for segmented bars, which the app
    // does not use: one radius for all four corners is the honest answer.
    DrawFrame(view, rect, Themed(3.0f), background, flags, ColBtnBorder());
}

void DawControlLook::DrawButtonBackground(BView* view, BRect& rect,
        const BRect&, const rgb_color&, uint32 flags, uint32,
        orientation) {
    // BTitleView/BColumnTitle use PANEL_TEXT directly after this backdrop.
    // Their offscreen view has another name but retains the PANEL_BACKGROUND
    // high-colour binding BTitleView sets immediately before this call.
    if (detail::StockViewNamed(view, "TitleView")
        || view->HighUIColor() == B_PANEL_BACKGROUND_COLOR) {
        FillRounded(view, rect, 0.0f, ui_color(B_PANEL_BACKGROUND_COLOR));
        StrokeRounded(view, rect, 0.0f,
                      tint_color(ui_color(B_PANEL_BACKGROUND_COLOR), B_DARKEN_1_TINT));
        return;
    }
    DrawFrame(view, rect, Themed(3.0f), ColBtnOff(), flags, ColBtnBorder());
}

void DawControlLook::DrawButtonBackground(BView* view, BRect& rect,
        const BRect&, float radius, const rgb_color&, uint32 flags, uint32,
        orientation) {
    DrawFrame(view, rect, radius, ColBtnOff(), flags, ColBtnBorder());
}

void DawControlLook::DrawButtonBackground(BView* view, BRect& rect,
        const BRect&, float, float, float, float, const rgb_color&,
        uint32 flags, uint32, orientation) {
    DrawFrame(view, rect, Themed(3.0f), ColBtnOff(), flags, ColBtnBorder());
}

void DawControlLook::DrawButtonWithPopUpBackground(BView* view, BRect& rect,
        const BRect& updateRect, const rgb_color& base, uint32 flags,
        uint32 borders, orientation orientation) {
    DrawButtonBackground(view, rect, updateRect, base, flags, borders,
                         orientation);
}

void DawControlLook::DrawButtonWithPopUpBackground(BView* view, BRect& rect,
        const BRect& updateRect, float radius, const rgb_color& base,
        uint32 flags, uint32 borders, orientation orientation) {
    DrawButtonBackground(view, rect, updateRect, radius, base, flags, borders,
                         orientation);
}

void DawControlLook::DrawButtonWithPopUpBackground(BView* view, BRect& rect,
        const BRect& updateRect, float lt, float rt, float lb, float rb,
        const rgb_color& base, uint32 flags, uint32 borders,
        orientation orientation) {
    DrawButtonBackground(view, rect, updateRect, lt, rt, lb, rb, base, flags,
                         borders, orientation);
}

// --- menus ---------------------------------------------------------------

// BMenuField's inner _BMCMenuBar_ paints through these field hooks, not the
// ordinary menu-bar hook. Tracker's ModelMenuItem draws the directory label
// with system menu ink, so that field must retain a matching native well.
static bool DrawNativeMenuField(BView* view, const BRect& rect, float radius,
                                uint32 flags, bool popupIndicator = false) {
    BMenu* menu = dynamic_cast<BMenu*>(view);
    if (auto* field = dynamic_cast<BMenuField*>(view)) {
        // The app's themed field paints its own label/value over a hidden
        // stock menu bar. Keep that field on the DAW palette.
        if (dynamic_cast<ThemeAware*>(field) != nullptr) return false;
        menu = field->MenuBar();
    }
    if (!detail::MenuNeedsNativeColors(menu)) return false;
    const rgb_color background = ui_color(B_MENU_BACKGROUND_COLOR);
    const rgb_color border = (flags & BControlLook::B_FOCUSED) != 0
        ? ui_color(B_KEYBOARD_NAVIGATION_COLOR) : tint_color(background, B_DARKEN_1_TINT);
    view->PushState();
    view->SetHighColor(background);
    view->FillRoundRect(rect, radius, radius);
    view->SetHighColor(border);
    view->SetPenSize(Themed(1.0f));
    view->StrokeRoundRect(rect.InsetByCopy(Themed(0.5f), Themed(0.5f)), radius, radius);
    if (popupIndicator) {
        const BRect box(rect.right - Themed(14.0f), rect.top,
                        rect.right - Themed(2.0f), rect.bottom);
        const BPoint center((box.left + box.right) * 0.5f,
                             (box.top + box.bottom) * 0.5f);
        const float half = std::min(box.Width(), box.Height()) * 0.28f;
        const BPoint points[3] = { center + BPoint(-half, -half * 0.6f),
                                  center + BPoint(half, -half * 0.6f),
                                  center + BPoint(0, half * 0.6f) };
        view->SetHighColor(ui_color(B_MENU_ITEM_TEXT_COLOR));
        view->FillPolygon(points, 3);
    }
    view->PopState();
    return true;
}

void DawControlLook::DrawMenuBarBackground(BView* view, BRect& rect,
        const BRect&, const rgb_color& base, uint32 flags, uint32) {
    if (detail::MenuNeedsNativeColors(dynamic_cast<BMenu*>(view))) {
        FillRounded(view, rect, 0.0f, ui_color(B_MENU_BACKGROUND_COLOR));
        return;
    }
    if (detail::StockViewNamed(view, "CountVw")) {
        // BCountView passes document colour during type-ahead, panel colour
        // otherwise; its own ink switches to the matching system token.
        FillRounded(view, rect, 0.0f, base);
        return;
    }
    FillRounded(view, rect, 0.0f, (flags & B_DISABLED) ? ColGrid() : ColChrome());
}

void DawControlLook::DrawMenuBackground(BView* view, BRect& rect, const BRect&,
        const rgb_color&, uint32 flags, uint32) {
    if (detail::MenuNeedsNativeColors(dynamic_cast<BMenu*>(view))) {
        const rgb_color native = ui_color(B_MENU_BACKGROUND_COLOR);
        FillRounded(view, rect, 0.0f, native);
        StrokeRounded(view, rect, 0.0f, tint_color(native, B_DARKEN_1_TINT));
        return;
    }
    FillRounded(view, rect, 0.0f,
                (flags & B_DISABLED) ? ColGrid() : ColHeader());
    StrokeRounded(view, rect, 0.0f, ColBtnBorder());
}

void DawControlLook::DrawMenuItemBackground(BView* view, BRect& rect,
        const BRect&, const rgb_color&, uint32 flags, uint32) {
    if (detail::MenuNeedsNativeColors(dynamic_cast<BMenu*>(view))) {
        FillRounded(view, rect, 0.0f, ui_color((flags & B_ACTIVATED) != 0
            ? B_MENU_SELECTED_BACKGROUND_COLOR : B_MENU_BACKGROUND_COLOR));
        return;
    }
    if ((flags & B_ACTIVATED) != 0) {
        FillRounded(view, rect, Themed(2.0f), ColAccent());
        return;
    }
    // Unselected items leave the menu's own background: painting each row
    // would band the panel.
    if ((flags & B_DISABLED) == 0) return;
    FillRounded(view, rect, Themed(2.0f), ColHeader());
}

void DawControlLook::DrawMenuFieldFrame(BView* view, BRect& rect, const BRect&,
        const rgb_color&, const rgb_color&, uint32 flags, uint32) {
    if (DrawNativeMenuField(view, rect, Themed(2.0f), flags)) return;
    DrawFrame(view, rect, Themed(2.0f), ColLcd(), flags, ColBtnBorder());
}

void DawControlLook::DrawMenuFieldFrame(BView* view, BRect& rect, const BRect&,
        float radius, const rgb_color&, const rgb_color&, uint32 flags,
        uint32) {
    if (DrawNativeMenuField(view, rect, radius, flags)) return;
    DrawFrame(view, rect, radius, ColLcd(), flags, ColBtnBorder());
}

void DawControlLook::DrawMenuFieldFrame(BView* view, BRect& rect, const BRect&,
        float, float, float, float, const rgb_color&, const rgb_color&,
        uint32 flags, uint32) {
    if (DrawNativeMenuField(view, rect, Themed(2.0f), flags)) return;
    DrawFrame(view, rect, Themed(2.0f), ColLcd(), flags, ColBtnBorder());
}

void DawControlLook::DrawMenuFieldBackground(BView* view, BRect& rect,
        const BRect&, const rgb_color&, bool popupIndicator, uint32 flags) {
    if (DrawNativeMenuField(view, rect, Themed(2.0f), flags, popupIndicator)) return;
    DrawFrame(view, rect, Themed(2.0f), ColLcd(), flags, ColBtnBorder());
    DrawPopupIndicator(view, rect, popupIndicator);
}

void DawControlLook::DrawMenuFieldBackground(BView* view, BRect& rect,
        const BRect&, float radius, const rgb_color&, bool popupIndicator,
        uint32 flags) {
    if (DrawNativeMenuField(view, rect, radius, flags, popupIndicator)) return;
    DrawFrame(view, rect, radius, ColLcd(), flags, ColBtnBorder());
    DrawPopupIndicator(view, rect, popupIndicator);
}

void DawControlLook::DrawMenuFieldBackground(BView* view, BRect& rect,
        const BRect&, float, float, float, float, const rgb_color&,
        bool popupIndicator, uint32 flags) {
    if (DrawNativeMenuField(view, rect, Themed(2.0f), flags, popupIndicator)) return;
    DrawFrame(view, rect, Themed(2.0f), ColLcd(), flags, ColBtnBorder());
    DrawPopupIndicator(view, rect, popupIndicator);
}

void DawControlLook::DrawMenuFieldBackground(BView* view, BRect& rect,
        const BRect&, const rgb_color&, uint32 flags, uint32) {
    if (DrawNativeMenuField(view, rect, Themed(2.0f), flags)) return;
    FillRounded(view, rect, Themed(2.0f),
                (flags & B_DISABLED) ? ColGrid() : ColLcd());
}

// --- status bar, checks, radios -----------------------------------------

void DawControlLook::DrawStatusBar(BView* view, BRect& rect, const BRect&,
        const rgb_color&, const rgb_color&, float progressPosition) {
    FillRounded(view, rect, Themed(3.0f), ColLcd());
    // BStatusBar passes an absolute view x coordinate: 1 at zero and the
    // outer frame's right edge at 100%. Match the native one-pixel frame
    // inset and last filled pixel; scaling this coordinate as a fraction
    // made even an empty native status bar appear completely filled.
    BRect fill = rect.InsetByCopy(1.0f, 1.0f);
    fill.right = std::min(fill.right, progressPosition - 1.0f);
    if (fill.IsValid()) {
        FillRounded(view, fill, Themed(3.0f), ColAccent());
    }
    StrokeRounded(view, rect, Themed(3.0f), ColBtnBorder());
}

void DawControlLook::DrawCheckBox(BView* view, BRect& rect, const BRect&,
        const rgb_color&, uint32 flags) {
    const bool on = (flags & B_ACTIVATED) != 0;
    FillRounded(view, rect, Themed(2.0f),
                on ? ColAccent() : ((flags & B_DISABLED) != 0 ? ColGrid()
                                                              : ColLcd()));
    StrokeRounded(view, rect, Themed(2.0f),
                  on ? ColAccent() : ColBtnBorder());
    if (on) {
        view->SetHighColor(Rgb(255, 255, 255));
        view->SetPenSize(Themed(1.5f));
        const float w = rect.Width(), h = rect.Height();
        view->StrokeLine(BPoint(rect.left + w * 0.24f, rect.top + h * 0.52f),
                         BPoint(rect.left + w * 0.44f, rect.top + h * 0.72f));
        view->StrokeLine(BPoint(rect.left + w * 0.44f, rect.top + h * 0.72f),
                         BPoint(rect.left + w * 0.78f, rect.top + h * 0.30f));
        view->SetPenSize(1.0f);
    }
}

void DawControlLook::DrawRadioButton(BView* view, BRect& rect, const BRect&,
        const rgb_color&, uint32 flags) {
    const bool on = (flags & B_ACTIVATED) != 0;
    const BPoint c((rect.left + rect.right) * 0.5f,
                   (rect.top + rect.bottom) * 0.5f);
    const float r = std::min(rect.Width(), rect.Height()) * 0.5f;
    view->SetHighColor(on ? ColAccent()
                          : ((flags & B_DISABLED) != 0 ? ColGrid() : ColLcd()));
    view->FillEllipse(c, r, r);
    view->SetHighColor(on ? ColAccent() : ColBtnBorder());
    view->StrokeEllipse(c, r, r);
    if (on) {
        view->SetHighColor(Rgb(255, 255, 255));
        view->FillEllipse(c, r * 0.42f, r * 0.42f);
    }
}

// --- scrollbars ----------------------------------------------------------

void DawControlLook::DrawScrollBarBackground(BView* view, BRect& rect1,
        BRect& rect2, const BRect&, const rgb_color&, uint32, orientation) {
    FillRounded(view, rect1, 0.0f, ColGrid());
    FillRounded(view, rect2, 0.0f, ColGrid());
}

void DawControlLook::DrawScrollBarBackground(BView* view, BRect& rect,
        const BRect&, const rgb_color&, uint32, orientation) {
    FillRounded(view, rect, 0.0f, ColGrid());
}

void DawControlLook::DrawScrollBarBorder(BView* view, BRect rect, const BRect&,
        const rgb_color&, uint32, orientation) {
    // BScrollBar reserves exactly one device pixel, then draws its buttons,
    // track and thumb inside Bounds().InsetBy(1, 1). Paint that actual outer
    // pixel: the scaled, half-inset rounded stroke left stale edge pixels on
    // the transparent native view after its parent content changed.
    view->PushState();
    view->SetHighColor(ColGrid());
    view->SetPenSize(1.0f);
    view->StrokeRect(rect);
    view->PopState();
}

void DawControlLook::DrawScrollBarButton(BView* view, BRect rect,
        const BRect& updateRect, const rgb_color& base, const rgb_color& text,
        uint32 flags, int32 direction, orientation orientation,
        bool pressed) {
    (void)text; (void)orientation;
    FillRounded(view, rect, 0.0f, pressed ? ColHeaderHi() : ColHeader());
    DrawArrow(view, rect, (uint32)direction,
              (flags & B_DISABLED) != 0 ? ColTextDim() : ColText());
    (void)updateRect; (void)base;
}

void DawControlLook::DrawScrollBarThumb(BView* view, BRect& rect,
        const BRect&, const rgb_color&, uint32 flags, orientation,
        uint32 knobStyle) {
    (void)knobStyle;   // only one thumb style in this theme
    // The native scrollbar paints the track only outside this rectangle.
    // Clear the rounded thumb's corners too when the transparent view redraws.
    FillRounded(view, rect, 0.0f, ColGrid());
    const rgb_color c = (flags & B_DISABLED) != 0 ? ColGrid() : ColHeaderHi();
    FillRounded(view, rect, Themed(2.0f), c);
}

void DawControlLook::DrawScrollViewFrame(BView* view, BRect& rect, const BRect&,
        BRect, BRect, const rgb_color&, border_style, uint32, uint32) {
    StrokeRounded(view, rect, 0.0f, ColGrid());
}

void DawControlLook::DrawArrowShape(BView* view, BRect& rect, const BRect&,
        const rgb_color& base, uint32 direction, uint32 flags, float tint) {
    if (detail::StockViewNamed(view, "CountVw")) {
        DrawArrow(view, rect, direction, tint_color(base, tint));
        return;
    }
    DrawArrow(view, rect, direction,
              (flags & B_DISABLED) != 0 ? ColTextDim() : ColText());
}

float DawControlLook::GetScrollBarWidth(orientation) {
    return Themed(14.0f);
}

// --- sliders -------------------------------------------------------------

rgb_color DawControlLook::SliderBarColor(const rgb_color&) { return ColLcd(); }

void DawControlLook::DrawSliderBar(BView* view, BRect rect, const BRect&,
        const rgb_color&, rgb_color leftFillColor, rgb_color rightFillColor,
        float sliderScale, uint32 flags, orientation orientation) {
    (void)leftFillColor; (void)rightFillColor; (void)sliderScale;
    DrawSliderBar(view, rect, BRect(), ColLcd(), ColLcd(), flags, orientation);
    (void)view;
}

void DawControlLook::DrawSliderBar(BView* view, BRect rect, const BRect&,
        const rgb_color&, rgb_color, uint32 flags, orientation orientation) {
    const float r = Themed(2.0f);
    FillRounded(view, rect, r, (flags & B_DISABLED) != 0 ? ColGrid() : ColLcd());
    (void)orientation;
}

void DawControlLook::DrawSliderThumb(BView* view, BRect& rect, const BRect&,
        const rgb_color&, uint32 flags, orientation) {
    FillRounded(view, rect, Themed(2.0f),
                (flags & B_DISABLED) != 0 ? ColGrid() : ColHeaderHi());
    StrokeRounded(view, rect, Themed(2.0f), ColBtnBorder());
}

void DawControlLook::DrawSliderTriangle(BView* view, BRect& rect, const BRect&,
        const rgb_color&, uint32 flags, orientation) {
    DrawSliderThumb(view, rect, rect, ColHeaderHi(), flags, B_HORIZONTAL);
}

void DawControlLook::DrawSliderTriangle(BView* view, BRect& rect, const BRect&,
        const rgb_color&, const rgb_color&, uint32 flags, orientation) {
    DrawSliderThumb(view, rect, rect, ColHeaderHi(), flags, B_HORIZONTAL);
}

void DawControlLook::DrawSliderHashMarks(BView* view, BRect& rect,
        const BRect&, const rgb_color&, int32 count, hash_mark_location,
        uint32, orientation orientation) {
    if (count < 2) return;
    view->SetHighColor(ColTextDim());
    for (int32 i = 0; i < count; i++) {
        const float t = (float)i / (float)(count - 1);
        if (orientation == B_HORIZONTAL) {
            const float x = rect.left + t * rect.Width();
            view->StrokeLine(BPoint(x, rect.top), BPoint(x, rect.bottom));
        } else {
            const float y = rect.bottom - t * rect.Height();
            view->StrokeLine(BPoint(rect.left, y), BPoint(rect.right, y));
        }
    }
}

// --- tabs, splitters, borders, group frames ------------------------------

void DawControlLook::DrawActiveTab(BView* view, BRect& rect, const BRect&,
        const rgb_color&, uint32 flags, uint32, uint32, int32, int32, int32,
        int32) {
    DrawFrame(view, rect, Themed(3.0f), ColHeader(), flags, ColBtnBorder());
}

void DawControlLook::DrawInactiveTab(BView* view, BRect& rect, const BRect&,
        const rgb_color&, uint32 flags, uint32, uint32, int32, int32, int32,
        int32) {
    DrawFrame(view, rect, Themed(3.0f), ColBackground(), flags, ColGrid());
}

void DawControlLook::DrawTabFrame(BView* view, BRect& rect, const BRect&,
        const rgb_color&, uint32, uint32, border_style, uint32) {
    StrokeRounded(view, rect, 0.0f, ColGrid());
}

void DawControlLook::DrawSplitter(BView* view, BRect& rect, const BRect&,
        const rgb_color&, orientation orientation, uint32 flags, uint32) {
    // The whole grab area is painted (the split view's own colour showed
    // through it otherwise), with a hairline down the middle; the line turns
    // the accent while it is being dragged. `orientation` is the SPLIT's, not
    // the bar's: a horizontal split lays its items side by side, so its bar
    // runs vertically.
    FillRounded(view, rect, 0.0f, ColGrid());
    const bool active = (flags & B_ACTIVATED) != 0;
    const float t = active ? Themed(2.0f) : Themed(1.0f);
    BRect line = rect;
    if (orientation == B_VERTICAL) {
        const float cy = floorf((rect.top + rect.bottom) * 0.5f);
        line.top = cy;
        line.bottom = cy + t - 1.0f;
    } else {
        const float cx = floorf((rect.left + rect.right) * 0.5f);
        line.left = cx;
        line.right = cx + t - 1.0f;
    }
    FillRounded(view, line, 0.0f, active ? ColAccent() : Rgb(52, 52, 60));
}

void DawControlLook::DrawBorder(BView* view, BRect& rect, const BRect&,
        const rgb_color&, border_style, uint32, uint32) {
    StrokeRounded(view, rect, 0.0f, ColBtnBorder());
}

void DawControlLook::DrawRaisedBorder(BView* view, BRect& rect, const BRect&,
        const rgb_color&, uint32, uint32) {
    StrokeRounded(view, rect, 0.0f, ColHeaderHi());
}

void DawControlLook::DrawGroupFrame(BView* view, BRect& rect, const BRect&,
        const rgb_color&, uint32) {
    StrokeRounded(view, rect, Themed(3.0f), ColGrid());
}

void DawControlLook::DrawTextControlBorder(BView* view, BRect& rect,
        const BRect&, const rgb_color&, uint32 flags, uint32) {
    FillRounded(view, rect, Themed(2.0f), ColLcd());
    StrokeRounded(view, rect, Themed(2.0f),
                  (flags & B_FOCUSED) != 0 ? ColAccent() : ColBtnBorder());
}

// --- labels --------------------------------------------------------------

// Where a label goes in `rect`, honouring the caller's alignment: a stock
// BButton asks for centred, a check box or a menu field for left. Vertical
// placement uses the view's real font metrics, so the text sits in the middle
// of the box whatever the font size.
static BPoint LabelOrigin(BView* view, const char* label, const BRect& rect,
                          const BAlignment& align) {
    font_height fh;
    view->GetFontHeight(&fh);
    const float w = view->StringWidth(label);
    const float textH = ceilf(fh.ascent) + ceilf(fh.descent);
    float x = rect.left;
    if (align.horizontal == B_ALIGN_CENTER)
        x = floorf(rect.left + (rect.Width() - w) * 0.5f);
    else if (align.horizontal == B_ALIGN_RIGHT)
        x = rect.right - w;
    float y;
    if (align.vertical == B_ALIGN_TOP)
        y = rect.top + ceilf(fh.ascent);
    else if (align.vertical == B_ALIGN_BOTTOM)
        y = rect.bottom - ceilf(fh.descent);
    else
        y = floorf(rect.top + (rect.Height() - textH) * 0.5f + ceilf(fh.ascent));
    return BPoint(x, y);
}

void DawControlLook::DrawLabel(BView* view, const char* label, BRect rect,
        const BRect& updateRect, const rgb_color& base, uint32 flags,
        const rgb_color* textColor) {
    DrawLabel(view, label, rect, updateRect, base, flags,
              DefaultLabelAlignment(), textColor);
}

void DawControlLook::DrawLabel(BView* view, const char* label, BRect rect,
        const BRect&, const rgb_color&, uint32 flags,
        const BAlignment& alignment, const rgb_color*) {
    if (label == nullptr) return;
    view->SetHighColor((flags & B_DISABLED) != 0 ? ColTextDim() : ColText());
    view->DrawString(label, LabelOrigin(view, label, rect, alignment));
}

void DawControlLook::DrawLabel(BView* view, const char* label,
        const rgb_color&, uint32 flags, const BPoint& where,
        const rgb_color*) {
    if (label == nullptr) return;
    view->SetHighColor((flags & B_DISABLED) != 0 ? ColTextDim() : ColText());
    view->DrawString(label, where);
}

void DawControlLook::DrawLabel(BView* view, const char* label, const BBitmap*,
        BRect rect, const BRect& updateRect, const rgb_color& base,
        uint32 flags, const BAlignment& alignment, const rgb_color* textColor) {
    DrawLabel(view, label, rect, updateRect, base, flags, alignment, textColor);
}

} // namespace daw
