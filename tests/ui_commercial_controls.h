// Included by ui_functional_tests.cpp after its CHECK/WaitFor/Shot helpers.
// These checks use the real Interface Kit controls and their rendered pixels;
// the original slider bug survived value/message tests because its drawing
// went onto the view that BSlider subsequently covered with its bitmap.
#pragma once

#include "../src/ui/widgets/DawTextField.h"

#include <Bitmap.h>
#include <Screen.h>
#include <ScrollBar.h>
#include <StatusBar.h>

#include <algorithm>

namespace commercial_controls_test {

constexpr uint32 kHorizontalChanged = 'cslh';
constexpr uint32 kVerticalChanged = 'cslv';

class ProbeWindow : public BWindow, public ThemeAware {
public:
    ProbeWindow()
        : BWindow(BRect(80, 80, 800, 460), "Commercial controls",
                  B_TITLED_WINDOW_LOOK, B_NORMAL_WINDOW_FEEL,
                  B_NOT_RESIZABLE | B_NOT_ZOOMABLE | B_ASYNCHRONOUS_CONTROLS) {}

    void ApplyTheme() override {
        if (BView* root = ChildAt(0)) {
            root->SetViewColor(ColHeader());
            root->SetLowColor(ColHeader());
        }
    }

    void MessageReceived(BMessage* message) override {
        if (message->what == kHorizontalChanged
            || message->what == kVerticalChanged) {
            int32 value = -1;
            message->FindInt32("be:value", &value);
            if (message->what == kHorizontalChanged) horizontalValue = value;
            else verticalValue = value;
            return;
        }
        BWindow::MessageReceived(message);
    }

    int32 horizontalValue = -1;
    int32 verticalValue = -1;
};

class RestoreTheme {
public:
    RestoreTheme()
        : fMode(ActiveThemeMode()), fScale(ThemeScaleOverride()),
          fLook(be_control_look) {}
    ~RestoreTheme() {
        SetActiveThemeMode(fMode);
        SetThemeScaleOverride(fScale);
        be_control_look = fLook;
        ApplyThemeToAllWindows();
    }
private:
    ThemeMode fMode;
    float fScale;
    BControlLook* fLook;
};

inline bool SameColor(rgb_color a, rgb_color b) {
    return a.red == b.red && a.green == b.green && a.blue == b.blue;
}

inline rgb_color PixelColor(const BBitmap& bitmap, BPoint point) {
    const auto* bits = static_cast<const uint8*>(bitmap.Bits());
    const uint8* pixel = bits + (int)point.y * bitmap.BytesPerRow() + (int)point.x * 4;
    return rgb_color{pixel[2], pixel[1], pixel[0], 255};
}

// B_RGB32 is BGRA on the target. Capture into that fixed format instead of
// assuming the display's own colour depth or the bitmap's row stride.
inline int InkPixels(const BBitmap& bitmap, BRect area, rgb_color background) {
    area = area & bitmap.Bounds();
    if (!area.IsValid()) return 0;
    const auto* bits = static_cast<const uint8*>(bitmap.Bits());
    int ink = 0;
    for (int y = (int)std::ceil(area.top); y <= (int)std::floor(area.bottom); y++) {
        for (int x = (int)std::ceil(area.left); x <= (int)std::floor(area.right); x++) {
            const uint8* pixel = bits + y * bitmap.BytesPerRow() + x * 4;
            if (std::abs((int)pixel[2] - background.red) > 12
                || std::abs((int)pixel[1] - background.green) > 12
                || std::abs((int)pixel[0] - background.blue) > 12) ink++;
        }
    }
    return ink;
}

inline std::unique_ptr<BBitmap> CaptureSlider(ProbeWindow* window,
                                             DawSlider* slider) {
    BRect screenRect;
    if (window->LockWithTimeout(1000000) != B_OK) return nullptr;
    window->UpdateIfNeeded();
    screenRect = slider->ConvertToScreen(slider->Bounds());
    slider->Sync();
    window->Unlock();
    auto bitmap = std::make_unique<BBitmap>(
        BRect(0, 0, screenRect.Width(), screenRect.Height()), B_RGB32);
    if (bitmap->InitCheck() != B_OK) return nullptr;
    BScreen screen;
    if (!screen.IsValid() || screen.ReadBitmap(bitmap.get(), false, &screenRect) != B_OK)
        return nullptr;
    return bitmap;
}

inline int ColorDistance(rgb_color a, rgb_color b) {
    const int red = (int)a.red - b.red, green = (int)a.green - b.green;
    const int blue = (int)a.blue - b.blue;
    return red * red + green * green + blue * blue;
}

inline void CheckNativeStatusProgress() {
    RestoreTheme restore;
    for (ThemeMode mode : { ThemeMode::System, ThemeMode::Dark }) {
        SetActiveThemeMode(mode);
        InstallControlLookForMode(mode);
        for (float scale : { 1.0f, 1.5f }) {
            SetThemeScaleOverride(scale);
            ApplyThemeToAllWindows();
            BBitmap bitmap(BRect(0, 0, Themed(250.0f), Themed(80.0f)),
                           B_RGB32, true);
            CHECK(bitmap.InitCheck() == B_OK);
            if (bitmap.InitCheck() != B_OK) continue;
            const bool locked = bitmap.Lock();
            CHECK(locked);
            if (!locked) continue;
            auto* root = new BView(bitmap.Bounds(), "status-root", 0, B_WILL_DRAW);
            bitmap.AddChild(root);
            root->SetViewColor(ColHeader());
            root->SetLowColor(ColHeader());
            auto* bar = new BStatusBar(BRect(Themed(8.0f), Themed(8.0f),
                                            Themed(240.0f), Themed(70.0f)),
                                       "status-native", "Rendering mix");
            root->AddChild(bar);
            const BFont font = ThemeFont();
            bar->SetFont(&font);
            bar->SetBarHeight(Themed(20.0f));
            bar->SetMaxValue(100.0f);
            bar->SetBarColor(ColAccent());

            // Invoke the real BStatusBar Draw, not DrawStatusBar directly:
            // its private conversion of 0/50/100 to x coordinates is exactly
            // the contract the dark look formerly misread. Sync completes
            // native bitmap drawing before examining the pixels.
            std::vector<rgb_color> rows[3];
            const int first = 4, last = (int)bar->Bounds().right - 4;
            const float middleY = bar->Bounds().bottom - bar->BarHeight() * 0.5f;
            CHECK(last > first + 100);
            for (int i = 0; i < 3; i++) {
                root->SetHighColor(ColHeader());
                root->FillRect(root->Bounds());
                bar->SetTo((float)i * 50.0f);
                bar->Draw(bar->Bounds());
                bar->Sync();
                for (int x = first; x <= last; x++) {
                    rows[i].push_back(PixelColor(bitmap,
                        bar->Frame().LeftTop() + BPoint(x, middleY)));
                }
            }
            if (!rows[0].empty()) {
                int distinguishable = 0, halfFilled = 0;
                for (size_t x = 0; x < rows[0].size(); x++) {
                    if (ColorDistance(rows[0][x], rows[2][x]) > 1000)
                        distinguishable++;
                    if (ColorDistance(rows[1][x], rows[2][x])
                        < ColorDistance(rows[1][x], rows[0][x])) halfFilled++;
                }
                // The empty well and full fill must differ across nearly the
                // entire interior. This also rejects the old full-at-zero
                // bug. Comparing rendered endpoints accommodates the native
                // System gradient without assuming an exact palette pixel.
                CHECK(distinguishable > (int)rows[0].size() * 0.9f);
                CHECK(halfFilled > (int)rows[0].size() * 0.45f
                    && halfFilled < (int)rows[0].size() * 0.55f);
                const size_t left = rows[0].size() / 4;
                const size_t right = rows[0].size() * 3 / 4;
                CHECK(ColorDistance(rows[1][left], rows[2][left])
                    < ColorDistance(rows[1][left], rows[0][left]));
                CHECK(ColorDistance(rows[1][right], rows[0][right])
                    < ColorDistance(rows[1][right], rows[2][right]));
            }
            bitmap.Unlock();
        }
    }
}

inline void CheckNativeScrollBarRepaint() {
    RestoreTheme restore;
    for (ThemeMode mode : { ThemeMode::System, ThemeMode::Dark }) {
        SetActiveThemeMode(mode);
        InstallControlLookForMode(mode);
        for (float scale : { 1.0f, 1.5f }) {
            SetThemeScaleOverride(scale);
            ApplyThemeToAllWindows();
            for (orientation direction : { B_HORIZONTAL, B_VERTICAL }) {
                BBitmap bitmap(BRect(0, 0, Themed(260.0f), Themed(260.0f)),
                               B_RGB32, true);
                CHECK(bitmap.InitCheck() == B_OK);
                if (bitmap.InitCheck() != B_OK) continue;
                const bool locked = bitmap.Lock();
                CHECK(locked);
                if (!locked) continue;
                auto* root = new BView(bitmap.Bounds(), "scroll-root", 0, B_WILL_DRAW);
                bitmap.AddChild(root);
                root->SetViewColor(ColHeader());
                root->SetLowColor(ColHeader());
                const BRect frame = direction == B_HORIZONTAL
                    ? BRect(Themed(8.0f), Themed(8.0f), Themed(248.0f), Themed(22.0f))
                    : BRect(Themed(8.0f), Themed(8.0f), Themed(22.0f), Themed(248.0f));
                auto* bar = new BScrollBar(frame, "scroll-native", nullptr,
                                           0.0f, 100.0f, direction);
                root->AddChild(bar);
                bar->SetProportion(0.2f);
                bar->SetValue(40.0f);
                CHECK(SameColor(bar->ViewColor(), B_TRANSPARENT_COLOR));
                CHECK(bitmap.Bounds().Contains(bar->Frame()));

                const BRect bounds = bar->Bounds();
                std::vector<BPoint> pixels;
                for (int y = 0; y <= (int)bounds.bottom; y++)
                    for (int x = 0; x <= (int)bounds.right; x++)
                        pixels.emplace_back(x, y);
                std::vector<rgb_color> first;
                for (rgb_color seed : { rgb_color{255, 0, 127, 255},
                                        rgb_color{0, 255, 127, 255} }) {
                    // A transparent scrollbar cannot rely on the app_server
                    // clearing these pixels. Seed changed parent content,
                    // then invoke its real native Draw sequence. Every pixel,
                    // including border and rounded thumb corners, must be
                    // painted independently of that seed.
                    root->SetHighColor(seed);
                    root->FillRect(root->Bounds());
                    bar->Draw(bounds);
                    bar->Sync();
                    int stale = 0, changed = 0;
                    std::vector<rgb_color> drawn;
                    for (size_t i = 0; i < pixels.size(); i++) {
                        const rgb_color color = PixelColor(bitmap,
                            bar->Frame().LeftTop() + pixels[i]);
                        drawn.push_back(color);
                        if (SameColor(color, seed)) stale++;
                        if (!first.empty() && !SameColor(color, first[i])) changed++;
                    }
                    CHECK(stale == 0);
                    CHECK(changed == 0);
                    first = std::move(drawn);
                }
                bitmap.Unlock();
            }
        }
    }
}

} // namespace commercial_controls_test

static void TestCommercialSharedWidgets() {
    using namespace commercial_controls_test;
    std::printf("commercial shared controls ...\n");
    RestoreTheme restore;
    SetThemeScaleOverride(1.0f);
    CheckNativeStatusProgress();
    CheckNativeScrollBarRepaint();

    ProbeWindow* probe = new ProbeWindow();
    BView* root = new BView(probe->Bounds(), "commercial-root",
                            B_FOLLOW_ALL, B_WILL_DRAW);
    root->SetViewColor(ColHeader());
    probe->AddChild(root);
    auto* field = new DawTextField(BRect(20, 30, 560, 65), "commercial-text",
                                   "Project folder:", "/boot/home/Music", nullptr);
    auto* empty = new DawTextField(BRect(20, 80, 560, 115), "commercial-empty",
                                   "Track name:", "", nullptr);
    auto* horizontal = new DawSlider(BRect(20, 140, 560, 205), "commercial-level",
                                     "Level", new BMessage(kHorizontalChanged),
                                     0, 100);
    horizontal->SetValueText([](int32 value) {
        return std::to_string(value) + "%";
    });
    horizontal->SetLimitLabels("Quiet", "Loud");
    horizontal->SetValue(50);
    horizontal->SetModificationMessage(new BMessage(kHorizontalChanged));
    auto* vertical = new DawSlider(BRect(620, 140, 690, 340), "commercial-vertical",
                                   "Vertical", new BMessage(kVerticalChanged),
                                   0, 100, B_VERTICAL);
    vertical->SetValue(50);
    vertical->SetModificationMessage(new BMessage(kVerticalChanged));
    root->AddChild(field);
    root->AddChild(empty);
    root->AddChild(horizontal);
    root->AddChild(vertical);
    probe->Show();

    auto locked = [&](const std::function<void()>& operation) {
        if (probe->LockWithTimeout(1000000) != B_OK) return false;
        operation();
        probe->Unlock();
        return true;
    };
    CHECK(locked([&] { probe->Activate(true); }));

    auto textColor = [&](DawTextField* control, int32 offset = 0) {
        rgb_color color = B_TRANSPARENT_COLOR;
        locked([&] { control->TextView()->GetFontAndColor(offset, nullptr, &color); });
        return color;
    };
    auto type = [&](const char* bytes) {
        BMessage key(B_KEY_DOWN);
        key.AddString("bytes", bytes);
        key.AddInt32("modifiers", 0);
        return BMessenger((const BHandler*)nullptr, probe).SendMessage(
            &key, (BHandler*)nullptr, 1000000) == B_OK;
    };
    auto mouse = [&](DawSlider* slider, uint32 what, BPoint at, uint32 modifiers) {
        BPoint screen;
        if (!locked([&] { screen = slider->ConvertToScreen(at); })) return false;
        BMessage message(what);
        message.AddInt32("buttons", what == B_MOUSE_UP ? 0 : 1);
        message.AddInt32("clicks", 1);
        message.AddInt32("modifiers", modifiers);
        message.AddPoint("where", at);
        message.AddPoint("screen_where", screen);
        return BMessenger(slider).SendMessage(&message, (BHandler*)nullptr,
                                               1000000) == B_OK;
    };

    for (ThemeMode mode : { ThemeMode::System, ThemeMode::Dark }) {
        SetActiveThemeMode(mode);
        InstallControlLookForMode(mode);
        ApplyThemeToAllWindows();
        CHECK(locked([&] {
            probe->SetTitle(mode == ThemeMode::Dark
                ? "Commercial controls - Dark" : "Commercial controls - System");
            field->SetEnabled(true);
            field->SetText("/boot/home/Music");
            empty->SetText("");
            empty->MakeFocus(true);
            empty->TextView()->Select(0, 0);
            horizontal->SetValue(50);
            horizontal->SetValueText([](int32 value) {
                return std::to_string(value) + "%";
            });
        }));
        CHECK(SameColor(textColor(field), ColLcdText()));

        // A real key into an EMPTY field exercises the insertion style, which
        // SetHighColor alone never changes. Check the run the kit actually
        // stores, rather than the view's incidental drawing high colour.
        CHECK(type("q"));
        CHECK(WaitFor([&] {
            bool typed = false;
            locked([&] { typed = std::strcmp(empty->Text(), "q") == 0; });
            return typed;
        }, 2000000));
        CHECK(SameColor(textColor(empty), ColLcdText()));

        rgb_color disabled = B_TRANSPARENT_COLOR;
        CHECK(locked([&] { field->SetEnabled(false); }));
        disabled = textColor(field);
        CHECK(!SameColor(disabled, ColLcdText()));
        CHECK(locked([&] { field->SetEnabled(true); }));
        CHECK(SameColor(textColor(field), ColLcdText()));

        // The native color-update path can rewrite the text's style too.
        BMessage colors(B_COLORS_UPDATED);
        colors.AddColor(ui_color_name(B_DOCUMENT_TEXT_COLOR),
                        ui_color(B_DOCUMENT_TEXT_COLOR));
        CHECK(BMessenger(field).SendMessage(&colors, (BHandler*)nullptr, 1000000) == B_OK);
        CHECK(WaitFor([&] { return SameColor(textColor(field), ColLcdText()); }, 2000000));

        BRect bar, thumb, labelArea, valueArea, minArea, maxArea;
        rgb_color background = B_TRANSPARENT_COLOR;
        CHECK(locked([&] {
            horizontal->MakeFocus(false);
            bar = horizontal->BarFrame();
            thumb = horizontal->ThumbFrame();
            font_height height;
            horizontal->GetFontHeight(&height);
            const float row = std::ceil(height.ascent) + std::ceil(height.descent);
            const BRect bounds = horizontal->Bounds();
            labelArea = BRect(0, 0, horizontal->StringWidth("Level") + 2, row);
            valueArea = BRect(bounds.right - horizontal->StringWidth("LEVEL 50 %") - 2,
                              0, bounds.right, row);
            minArea = BRect(0, bounds.bottom - row - 2,
                            horizontal->StringWidth("Quiet") + 2, bounds.bottom);
            maxArea = BRect(bounds.right - horizontal->StringWidth("Loud") - 2,
                            bounds.bottom - row - 2, bounds.right, bounds.bottom);
            background = horizontal->LowColor();
        }));
        // These disjoint regions prove the bar, thumb, label and both limit
        // labels survived the bitmap blit. A value/message-only test cannot.
        std::unique_ptr<BBitmap> before;
        CHECK(WaitFor([&] {
            before = CaptureSlider(probe, horizontal);
            if (!before) return false;
            const rgb_color drawnBackground = PixelColor(*before,
                BPoint(1, (bar.top + bar.bottom) / 2));
            return InkPixels(*before, bar, drawnBackground) > 50
                && InkPixels(*before, thumb, drawnBackground) > 20;
        }, 2000000));
        if (before) {
            const rgb_color drawnBackground = PixelColor(*before,
                BPoint(1, (bar.top + bar.bottom) / 2));
            CHECK(SameColor(drawnBackground, background));
            background = drawnBackground;
            CHECK(InkPixels(*before, labelArea, background) > 10);
            CHECK(InkPixels(*before, minArea, background) > 10);
            CHECK(InkPixels(*before, maxArea, background) > 10);
            const int oldValueInk = InkPixels(*before, valueArea, background);
            CHECK(oldValueInk > 10);
            CHECK(locked([&] {
                // Keep Value() at 50: the formatter setter must update the
                // kit's cached update text and cause a repaint by itself.
                horizontal->SetValueText([](int32 value) {
                    return std::string("LEVEL ") + std::to_string(value) + " %";
                });
            }));
            CHECK(WaitFor([&] {
                auto after = CaptureSlider(probe, horizontal);
                return after && InkPixels(*after, valueArea, background) > oldValueInk + 15;
            }, 2000000));
        }
        Shot("commercial-controls");
    }

    // Native keyboard increments still reach the window's message target.
    CHECK(locked([&] { horizontal->SetValue(50); horizontal->MakeFocus(true); }));
    const char right[] = { B_RIGHT_ARROW, '\0' };
    CHECK(type(right));
    CHECK(WaitFor([&] {
        bool moved = false;
        locked([&] { moved = horizontal->Value() > 50
                           && probe->horizontalValue == horizontal->Value(); });
        return moved;
    }, 2000000));

    auto drag = [&](DawSlider* slider, bool fine) {
        BPoint from, to;
        CHECK(locked([&] {
            slider->SetValue(50);
            const BRect thumb = slider->ThumbFrame();
            from.Set((thumb.left + thumb.right) / 2, (thumb.top + thumb.bottom) / 2);
            const BRect bar = slider->BarFrame();
            to = slider->Orientation() == B_HORIZONTAL
                ? from + BPoint(bar.Width() * 0.4f, 0)
                : from - BPoint(0, bar.Height() * 0.4f);
        }));
        const uint32 mods = fine ? B_SHIFT_KEY : 0;
        CHECK(mouse(slider, B_MOUSE_DOWN, from, mods));
        CHECK(mouse(slider, B_MOUSE_MOVED, to, mods));
        CHECK(mouse(slider, B_MOUSE_UP, to, mods));
        int32 value = -1;
        CHECK(WaitFor([&] {
            bool arrived = false;
            locked([&] {
                value = slider->Value();
                const int32 delivered = slider == horizontal
                    ? probe->horizontalValue : probe->verticalValue;
                arrived = value > 50 && delivered == value;
            });
            return arrived;
        }, 2000000));
        return value;
    };
    CHECK(drag(horizontal, false) >= 85);
    const int32 fine = drag(horizontal, true);
    CHECK(fine >= 53 && fine <= 55);
    CHECK(drag(vertical, false) >= 85);

    // Match the inner text's actual run font to its label and themed font at
    // 150%. The native preferred height must leave room for that font.
    SetThemeScaleOverride(1.5f);
    ApplyThemeToAllWindows();
    CHECK(locked([&] {
        field->ResizeToPreferred();
        empty->ResizeToPreferred();
        horizontal->ResizeToPreferred();
        vertical->ResizeToPreferred();
        BFont labelFont, runFont;
        field->GetFont(&labelFont);
        field->TextView()->GetFontAndColor(0, &runFont);
        const BFont expected = ThemeFont();
        CHECK(std::fabs(labelFont.Size() - expected.Size()) < 0.01f);
        CHECK(std::fabs(runFont.Size() - expected.Size()) < 0.01f);
        font_height height;
        runFont.GetHeight(&height);
        CHECK(field->Bounds().Height() >= height.ascent + height.descent);
        CHECK(horizontal->Bounds().Contains(horizontal->ThumbFrame()));
    }));
    Shot("commercial-controls-150");

    const bool canQuit = probe->LockWithTimeout(1000000) == B_OK;
    CHECK(canQuit);
    if (canQuit) probe->Quit();
    else probe->PostMessage(B_QUIT_REQUESTED);
    CHECK(WaitFor([&] { return !WindowListed(probe); }, 2000000));
}
