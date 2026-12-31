// Included after the common GUI helpers, before TestThread. The earlier
// CheckCommercialStockPanel declaration lets TestErrorReports call this at
// its visible Locate file panel.
#pragma once

#include <Bitmap.h>
#include <MenuField.h>
#include <Screen.h>
#include <TextControl.h>

#include <map>

namespace commercial_native_test {

inline rgb_color Pixel(const BBitmap& bitmap, int x, int y) {
    const auto* bits = static_cast<const uint8*>(bitmap.Bits());
    const uint8* p = bits + y * bitmap.BytesPerRow() + x * 4;
    return rgb_color{p[2], p[1], p[0], 255};
}


inline bool Near(rgb_color a, rgb_color b, int tolerance = 3) {
    return std::abs((int)a.red - b.red) <= tolerance
        && std::abs((int)a.green - b.green) <= tolerance
        && std::abs((int)a.blue - b.blue) <= tolerance;
}

inline int ColorDistance(rgb_color a, rgb_color b) {
    const int red = (int)a.red - b.red, green = (int)a.green - b.green;
    const int blue = (int)a.blue - b.blue;
    return red * red + green * green + blue * blue;
}

inline std::unique_ptr<BBitmap> Capture(BWindow* window, BView* view) {
    BRect screenRect;
    if (window->LockWithTimeout(1000000) != B_OK) return nullptr;
    window->UpdateIfNeeded();
    screenRect = view->ConvertToScreen(view->Bounds());
    view->Sync();
    window->Unlock();
    auto bitmap = std::make_unique<BBitmap>(
        BRect(0, 0, screenRect.Width(), screenRect.Height()), B_RGB32);
    if (bitmap->InitCheck() != B_OK) return nullptr;
    BScreen screen;
    if (!screen.IsValid() || screen.ReadBitmap(bitmap.get(), false, &screenRect) != B_OK)
        return nullptr;
    return bitmap;
}

inline int MatchingBackground(const BBitmap& bitmap, rgb_color background) {
    int pixels = 0;
    const BRect bounds = bitmap.Bounds();
    for (int y = 2; y < (int)bounds.bottom - 1; y++)
        for (int x = 3; x < (int)bounds.right - 2; x++)
            if (Near(Pixel(bitmap, x, y), background)) pixels++;
    return pixels;
}

inline int ReadableInk(const BBitmap& bitmap, rgb_color background) {
    int pixels = 0;
    const BRect bounds = bitmap.Bounds();
    // Exclude the border and right-hand popup arrow: the labels themselves
    // must have readable pixels, not just a contrasting outline/icon.
    for (int y = 1; y < (int)bounds.bottom; y++) {
        for (int x = 3; x < (int)bounds.right - 14; x++) {
            const rgb_color c = Pixel(bitmap, x, y);
            if (ContrastRatio(ThemeColor{c.red, c.green, c.blue},
                              ThemeColor{background.red, background.green,
                                         background.blue}) >= 3.0f) pixels++;
        }
    }
    return pixels;
}

inline bool ReadableTitle(const BBitmap& bitmap,
                          rgb_color text = ui_color(B_PANEL_TEXT_COLOR), int firstX = 3) {
    const BRect bounds = bitmap.Bounds();
    int backgroundPixels = 0, inkPixels = 0;
    // The System control look paints a gradient across each title row. Find
    // the dominant rendered background ON THAT ROW, then measure glyph
    // contrast against it. Requiring an exact PANEL_BACKGROUND pixel would
    // reject a readable native gradient; black-on-dark headings still fail
    // this actual contrast check, even when their view's color role is right.
    for (int y = 2; y < (int)bounds.bottom - 1; y++) {
        std::map<uint32, int> histogram;
        for (int x = firstX; x < (int)bounds.right - 14; x++) {
            const rgb_color c = Pixel(bitmap, x, y);
            histogram[((uint32)c.red << 16) | ((uint32)c.green << 8) | c.blue]++;
        }
        uint32 common = 0;
        int count = 0;
        for (const auto& entry : histogram) {
            if (entry.second > count) { common = entry.first; count = entry.second; }
        }
        backgroundPixels += count;
        const ThemeColor rowBackground{(uint8)(common >> 16),
                                        (uint8)(common >> 8), (uint8)common};
        const rgb_color rowColor{rowBackground.r, rowBackground.g, rowBackground.b, 255};
        for (int x = firstX; x < (int)bounds.right - 14; x++) {
            const rgb_color c = Pixel(bitmap, x, y);
            // Native column separators can be bright even while black labels
            // are unreadable on a dark fill. Count only pixels in the native
            // text direction, not contrasting background-colored dividers.
            if (ColorDistance(c, text) < ColorDistance(rowColor, text)
                && ContrastRatio(ThemeColor{c.red, c.green, c.blue}, rowBackground) >= 3.0f)
                inkPixels++;
        }
    }
    return backgroundPixels > 20 && inkPixels > 8;
}

// Tracker exposes column geometry through private classes. Its public view
// and rendered divider provide an honest target without linking private ABI.
inline int FirstColumnEdge(const BBitmap& bitmap) {
    const rgb_color divider = tint_color(ui_color(B_PANEL_BACKGROUND_COLOR),
                                         B_DARKEN_1_TINT);
    const BRect bounds = bitmap.Bounds();
    const int top = 2, bottom = (int)bounds.bottom - 2;
    if (bottom <= top) return -1;
    for (int x = 45; x < (int)bounds.right - 40; x++) {
        int matches = 0;
        for (int y = top; y <= bottom; y++)
            if (Near(Pixel(bitmap, x, y), divider)) matches++;
        if (matches >= bottom - top) return x;
    }
    return -1;
}

} // namespace commercial_native_test

static void CheckCommercialStockPanel(BWindow* window) {
    using namespace commercial_native_test;
    std::printf("commercial native file panel ...\n");
    CHECK(window != nullptr);
    if (window == nullptr) return;
    const ThemeMode savedMode = ActiveThemeMode();
    const float savedScale = ThemeScaleOverride();
    BControlLook* const savedLook = be_control_look;
    BRect savedFrame;
    BView* title = nullptr;
    BView* count = nullptr;
    BView* pose = nullptr;
    BView* actualPose = nullptr;
    BMenu* menu = nullptr;
    BMenu* directoryBar = nullptr;
    auto locked = [&](const std::function<void()>& operation) {
        if (window->LockWithTimeout(1000000) != B_OK) return false;
        operation();
        window->Unlock();
        return true;
    };
    CHECK(locked([&] {
        savedFrame = window->Frame();
        title = window->FindView("TitleView");
        count = window->FindView("CountVw");
        pose = window->FindView("PoseView");
        actualPose = window->FindView("ActualPoseView");
        menu = dynamic_cast<BMenu*>(window->FindView("MenuBar"));
        if (auto* field = dynamic_cast<BMenuField*>(window->FindView("DirMenuField")))
            directoryBar = field->MenuBar();
        window->Activate(true);
    }));
    CHECK(title != nullptr && count != nullptr && pose != nullptr && menu != nullptr);
    CHECK(directoryBar != nullptr);
    if (title == nullptr || count == nullptr || pose == nullptr || menu == nullptr) return;

    CHECK(locked([&] {
        ThemeStockWindow(window);
        CHECK(menu->ViewUIColor() == B_MENU_BACKGROUND_COLOR);
        CHECK(menu->LowUIColor() == B_MENU_BACKGROUND_COLOR);
        CHECK(title->ViewUIColor() == B_PANEL_BACKGROUND_COLOR);
        CHECK(count->ViewUIColor() == B_PANEL_BACKGROUND_COLOR);
        CHECK(title->LowUIColor() == B_PANEL_BACKGROUND_COLOR);
        CHECK(count->LowUIColor() == B_PANEL_BACKGROUND_COLOR);
    }));
    const auto readable = [&](BView* view, rgb_color background) {
        return WaitFor([&] {
            auto bitmap = Capture(window, view);
            if (view == title) return bitmap && ReadableTitle(*bitmap);
            return bitmap && MatchingBackground(*bitmap, background) > 20
                && ReadableInk(*bitmap, background) > 8;
        }, 2000000);
    };
    CHECK(readable(menu, ui_color(B_MENU_BACKGROUND_COLOR)));
    CHECK(readable(title, ui_color(B_PANEL_BACKGROUND_COLOR)));
    CHECK(readable(count, ui_color(B_PANEL_BACKGROUND_COLOR)));
    if (directoryBar != nullptr) {
        CHECK(WaitFor([&] {
            auto bitmap = Capture(window, directoryBar);
            // Skip Tracker's folder icon and the popup arrow. Their bright
            // pixels cannot stand in for the actual current-directory label.
            return bitmap && ReadableTitle(*bitmap, ui_color(B_MENU_ITEM_TEXT_COLOR), 24);
        }, 2000000));
    }

    // A real column resize exercises Tracker's offscreen title painter, where
    // a name-only background fallback would miss the column headings.
    auto initial = Capture(window, title);
    const int edge = initial ? FirstColumnEdge(*initial) : -1;
    if (edge >= 0) {
        BRect bounds;
        CHECK(locked([&] { bounds = title->Bounds(); }));
        const float delta = std::min(24.0f, (bounds.Width() - edge) * 0.25f);
        auto resize = [&](int targetEdge, float amount) {
            BPoint anchor, at, downScreen, moveScreen;
            if (!locked([&] {
                // BTitleView::MouseDown fetches the real pointer before it
                // constructs ColumnResizeState. Match that anchor so a posted
                // gesture changes the width by amount, wherever the VM's
                // idle pointer happens to be. The down still hits the actual
                // column edge, discovered above from the native drawing.
                uint32 buttons = 0;
                title->GetMouse(&anchor, &buttons, false);
                at.Set(bounds.left + targetEdge, bounds.top + bounds.Height() * 0.5f);
                downScreen = title->ConvertToScreen(at);
                moveScreen = title->ConvertToScreen(anchor + BPoint(amount, 0));
            })) return false;
            for (uint32 what : { B_MOUSE_DOWN, B_MOUSE_MOVED, B_MOUSE_UP }) {
                BMessage message(what);
                message.AddInt32("buttons", what == B_MOUSE_UP ? 0 : 1);
                message.AddInt32("clicks", 1);
                message.AddInt32("modifiers", 0);
                message.AddPoint("where", what == B_MOUSE_DOWN
                    ? at : anchor + BPoint(amount, 0));
                message.AddPoint("screen_where", what == B_MOUSE_DOWN
                    ? downScreen : moveScreen);
                if (BMessenger(title).SendMessage(&message, (BHandler*)nullptr,
                                                   1000000) != B_OK) return false;
            }
            return true;
        };
        CHECK(delta >= 8.0f);
        CHECK(resize(edge, delta));
        int movedEdge = -1;
        const bool changed = WaitFor([&] {
            auto bitmap = Capture(window, title);
            movedEdge = bitmap ? FirstColumnEdge(*bitmap) : -1;
            return movedEdge >= 0 && std::fabs((float)(movedEdge - edge) - delta) <= 2.0f;
        }, 2000000);
        CHECK(changed);
        CHECK(readable(title, ui_color(B_PANEL_BACKGROUND_COLOR)));
        Shot("stock-panel-resized");
        // Restore only a successfully measured change. A missing divider is
        // a test failure, not a reason to target an arbitrary header pixel.
        if (changed) {
            CHECK(resize(movedEdge, (float)(edge - movedEdge)));
            CHECK(WaitFor([&] {
                auto bitmap = Capture(window, title);
                const int restored = bitmap ? FirstColumnEdge(*bitmap) : -1;
                return restored >= 0 && std::abs(restored - edge) <= 2;
            }, 2000000));
        }
    } else {
        std::printf("  no unambiguous native column divider; resize gesture skipped\n");
    }

    // System restoration must keep Tracker's file list a document. PoseView
    // is its container name on current Haiku; ActualPoseView is the BPoseView
    // that draws file names. Older panels keep the original PoseView name.
    SetActiveThemeMode(ThemeMode::System);
    InstallControlLookForMode(ThemeMode::System);
    CHECK(locked([&] {
        ThemeStockWindow(window);
        CHECK(pose->ViewUIColor() == B_DOCUMENT_BACKGROUND_COLOR);
        CHECK(pose->LowUIColor() == B_DOCUMENT_BACKGROUND_COLOR);
        CHECK(pose->HighUIColor() == B_DOCUMENT_TEXT_COLOR);
        if (actualPose != nullptr) {
            CHECK(actualPose->ViewUIColor() == B_DOCUMENT_BACKGROUND_COLOR);
            CHECK(actualPose->LowUIColor() == B_DOCUMENT_BACKGROUND_COLOR);
            CHECK(actualPose->HighUIColor() == B_DOCUMENT_TEXT_COLOR);
        }
    }));

    SetActiveThemeMode(savedMode);
    SetThemeScaleOverride(savedScale);
    be_control_look = savedLook;
    ApplyThemeToAllWindows();
    CHECK(locked([&] {
        window->MoveTo(savedFrame.LeftTop());
        window->ResizeTo(savedFrame.Width(), savedFrame.Height());
    }));
}

// Exercise Tracker's real save-name field: a selected template can look
// readable even when replacement text is black on the dark document well.
static void CheckSavePanelTyping(BWindow* panel) {
    using namespace commercial_native_test;
    CHECK(panel != nullptr);
    if (panel == nullptr) return;
    const ThemeMode savedMode = ActiveThemeMode();
    const float savedScale = ThemeScaleOverride();
    BControlLook* const savedLook = be_control_look;
    BTextControl* field = nullptr;
    std::string savedText;
    auto locked = [&](const std::function<void()>& operation) {
        if (panel->LockWithTimeout(1000000) != B_OK) return false;
        operation();
        panel->Unlock();
        return true;
    };
    CHECK(locked([&] {
        field = dynamic_cast<BTextControl*>(panel->FindView("text view"));
        if (field != nullptr) savedText = field->Text();
    }));
    CHECK(field != nullptr && field->TextView() != nullptr);
    if (field == nullptr || field->TextView() == nullptr) return;

    for (float scale : {1.0f, 1.5f}) {
        SetThemeScaleOverride(scale);
        for (ThemeMode mode : {ThemeMode::System, ThemeMode::Dark}) {
            SetActiveThemeMode(mode);
            InstallControlLookForMode(mode);
            ApplyThemeToAllWindows();
            CHECK(locked([&] {
                field->SetText("");
                ThemeStockWindow(panel);
                panel->Activate(true);
                field->MakeFocus(true);
                field->TextView()->Select(0, 0);
            }));
            const char* name = "test-synth.dawproj";
            for (const char* p = name; *p != '\0'; p++) {
                const char bytes[] = {*p, '\0'};
                BMessage key(B_KEY_DOWN);
                key.AddString("bytes", bytes);
                key.AddInt32("modifiers", 0);
                CHECK(BMessenger((const BHandler*)nullptr, panel).SendMessage(
                    &key, (BHandler*)nullptr, 1000000) == B_OK);
            }
            CHECK(WaitFor([&] {
                bool correct = false;
                locked([&] { correct = std::strcmp(field->Text(), name) == 0; });
                return correct;
            }, 2000000));
            // Do not reapply the theme after typing: the inserted runs
            // themselves must already carry the correct ink.
            rgb_color first = B_TRANSPARENT_COLOR, last = B_TRANSPARENT_COLOR;
            rgb_color background = B_TRANSPARENT_COLOR;
            CHECK(locked([&] {
                BTextView* text = field->TextView();
                text->GetFontAndColor(0, nullptr, &first);
                text->GetFontAndColor(std::max(0L, (long)text->TextLength() - 1),
                                      nullptr, &last);
                background = text->ViewColor();
                text->Select(text->TextLength(), text->TextLength());
            }));
            // Tracker's stock field uses document ink in System mode and
            // the shared stock-window ink in Dark mode.
            const rgb_color expectedInk = mode == ThemeMode::Dark
                ? ColText() : ui_color(B_DOCUMENT_TEXT_COLOR);
            CHECK(Near(first, expectedInk));
            CHECK(Near(last, expectedInk));
            CHECK(ContrastRatio(ThemeColor{first.red, first.green, first.blue},
                ThemeColor{background.red, background.green, background.blue}) >= 4.5f);
            CHECK(WaitFor([&] {
                // Capture reads SCREEN pixels: keep the panel in front while
                // it retries, or a window that took the front reads as the
                // wrong colours.
                locked([&] { panel->Activate(true); });
                auto bitmap = Capture(panel, field->TextView());
                return bitmap && MatchingBackground(*bitmap, background) > 20
                    && ReadableInk(*bitmap, background) > 8;
            }, 2000000));
            Shot(mode == ThemeMode::Dark
                ? (scale > 1.0f ? "save-typing-dark-150" : "save-typing-dark")
                : (scale > 1.0f ? "save-typing-system-150" : "save-typing-system"));
        }
    }
    SetActiveThemeMode(savedMode);
    SetThemeScaleOverride(savedScale);
    be_control_look = savedLook;
    CHECK(locked([&] {
        field->SetText(savedText.c_str());
        field->TextView()->SelectAll();
    }));
    ApplyThemeToAllWindows();
}
