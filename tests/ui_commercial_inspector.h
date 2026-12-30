// Isolated Inspector regression coverage. Included by ui_functional_tests.cpp
// after CHECK, WaitFor and Shot, immediately before TestThread. Every gesture
// is posted to a real native view; this fixture never edits the main session.
#pragma once

#include "../src/ui/InspectorView.h"
#include "../src/ui/UiMetrics.h"

#include <ControlLook.h>
#include <ScrollBar.h>

namespace {

constexpr uint32 kCommercialInspectorBarrier = 'ciba';
constexpr uint32 kCommercialInspectorRetarget = 'cirt';
constexpr uint32 kCommercialInspectorUndo = 'ciun';

class CommercialInspectorWindow final : public BWindow {
public:
    explicit CommercialInspectorWindow(float scale)
        : BWindow(BRect(35.0f, 85.0f, 35.0f + 200.0f * scale,
                        85.0f + 264.0f * scale),
                  "Inspector / compact workspace", B_TITLED_WINDOW,
                  B_NOT_ZOOMABLE | B_NOT_RESIZABLE | B_ASYNCHRONOUS_CONTROLS) {
        Track first;
        first.id = project.NextTrackId();
        firstId = first.id;
        first.type = TrackType::Midi;
        first.name = "A very long instrument track name / layered keys";
        first.gain = 0.5f;
        first.pan = -0.35f;
        for (int i = 0; i < 8; ++i) {
            EffectDesc fx;
            fx.type = i % 2 ? EffectType::Delay : EffectType::Eq;
            fx.bypassed = i == 2;
            first.fx.push_back(fx);
        }
        Track second;
        second.id = project.NextTrackId();
        secondId = second.id;
        second.type = TrackType::Bus;
        second.name = "A very long destination bus / keyboard group";
        second.gain = 0.75f;
        first.output = second.id;
        addedTracks = project.AddTrack(first) && project.AddTrack(second);
        inspector = new InspectorView(Bounds(), &project, &stack);
        AddChild(inspector);
        inspector->SetTrack(firstId);
        stack.MarkSaved();
    }

    void MessageReceived(BMessage* message) override {
        if (message->what == kCommercialInspectorBarrier) {
            message->SendReply(B_REPLY);
            return;
        }
        if (message->what == kCommercialInspectorRetarget) {
            int64 track = 0;
            if (message->FindInt64("track", &track) == B_OK)
                inspector->SetTrack((TrackId)track);
            message->SendReply(B_REPLY);
            return;
        }
        if (message->what == kCommercialInspectorUndo) {
            stack.Undo(project);
            inspector->Invalidate();
            message->SendReply(B_REPLY);
            return;
        }
        // Inspector refresh intents are fixture-local: no engine, settings,
        // editor windows or running main-session model are involved.
        if (message->what == kMsgUiRefresh || message->what == kMsgMonitorRefresh)
            return;
        BWindow::MessageReceived(message);
    }

    Project project;
    CommandStack stack;
    InspectorView* inspector = nullptr;
    TrackId firstId = kInvalidTrackId, secondId = kInvalidTrackId;
    bool addedTracks = false;
};

class CommercialInspectorThemeRestore final {
public:
    CommercialInspectorThemeRestore()
        : fScale(ThemeScaleOverride()), fTheme(ThemeState()),
          fLook(be_control_look) {}
    ~CommercialInspectorThemeRestore() {
        SetThemeScaleOverride(fScale);
        ThemeState() = fTheme;
        be_control_look = fLook;
    }
private:
    float fScale;
    ActiveTheme fTheme;
    BControlLook* fLook;
};

static void TestCommercialInspector() {
    std::printf("commercial inspector / compact routing and gestures ...\n");
    const float previousScale = ThemeScaleOverride();
    const ThemeMode previousMode = ActiveThemeMode();
    BControlLook* const previousLook = be_control_look;
    float baseFontSize = 0.0f, baseFaderHeight = 0.0f;
    {
        CommercialInspectorThemeRestore themeRestore;
        for (float scale : { 1.0f, 1.5f }) {
            SetThemeScaleOverride(scale);
            auto* fixture = new CommercialInspectorWindow(scale);
            InspectorView* inspector = fixture->inspector;
            const BMessenger windowMessenger(fixture);
            const BMessenger viewMessenger(inspector);
            fixture->Show();

            // No unbounded locks or reply waits. A barrier acknowledges that
            // all preceding pointer messages on this same looper were handled.
            auto lock = [&](const std::function<void()>& operation) {
                if (fixture->LockWithTimeout(1000000) != B_OK) return false;
                operation();
                fixture->Unlock();
                return true;
            };
            auto acknowledge = [&](uint32 what = kCommercialInspectorBarrier,
                                   TrackId target = kInvalidTrackId) {
                BMessage message(what), reply;
                if (target != kInvalidTrackId)
                    message.AddInt64("track", (int64)target);
                return windowMessenger.SendMessage(&message, &reply,
                    1000000, 1000000) == B_OK && reply.what == B_REPLY;
            };
            auto pointer = [&](uint32 what, BPoint at) {
                BPoint screen;
                if (!lock([&] { screen = inspector->ConvertToScreen(at); })) return false;
                BMessage message(what);
                message.AddPoint("where", at);
                message.AddPoint("screen_where", screen);
                message.AddInt32("buttons", what == B_MOUSE_UP ? 0 : B_PRIMARY_MOUSE_BUTTON);
                message.AddInt32("clicks", 1);
                message.AddInt32("modifiers", 0);
                return viewMessenger.SendMessage(&message, (BHandler*)nullptr,
                                                  1000000) == B_OK;
            };
            auto gain = [&](TrackId id) {
                float value = -1.0f;
                lock([&] {
                    if (const Track* track = fixture->project.FindTrack(id))
                        value = track->gain;
                });
                return value;
            };
            auto undoable = [&] {
                bool value = false;
                lock([&] { value = fixture->stack.CanUndo(); });
                return value;
            };
            auto center = [](BRect rect) {
                return BPoint((rect.left + rect.right) * 0.5f,
                              (rect.top + rect.bottom) * 0.5f);
            };

            CHECK(acknowledge());
            BRect bounds, fader, pan, meter, record, mute, viewport;
            float scrollMax = 0.0f, fontSize = 0.0f;
            BScrollBar* bar = nullptr;
            CHECK(lock([&] {
                CHECK(fixture->addedTracks);
                bounds = inspector->Bounds();
                fader = inspector->FaderRect();
                pan = inspector->PanRect();
                meter = inspector->MeterRect();
                record = inspector->RecordRect();
                mute = inspector->MuteRect();
                viewport = inspector->SignalViewport();
                bar = dynamic_cast<BScrollBar*>(inspector->FindView("inspector-signal-scroll"));
                float minimum = -1.0f;
                if (bar) bar->GetRange(&minimum, &scrollMax);
                CHECK(bar && minimum == 0.0f && !bar->IsHidden());
                BFont font;
                inspector->GetFont(&font);
                fontSize = font.Size();
            }));
            CHECK(bounds.Contains(fader));
            CHECK(bounds.Contains(pan));
            CHECK(bounds.Contains(meter));
            CHECK(bounds.Contains(record));
            CHECK(bounds.Contains(mute));
            CHECK(viewport.IsValid() && viewport.Height() >= Themed(41.0f));
            CHECK(fader.Height() >= Themed(40.0f));
            CHECK(viewport.bottom < fader.top);
            CHECK(fader.bottom + Themed(6.0f) < record.top);
            CHECK(record.bottom < mute.top);
            CHECK(scrollMax > Themed(200.0f));
            CHECK(std::fabs(fontSize - ThemeFont().Size()) < 0.01f);
            if (scale == 1.0f) {
                baseFontSize = fontSize;
                baseFaderHeight = fader.Height();
            } else {
                CHECK(std::fabs(fontSize - baseFontSize * 1.5f) < 0.01f);
                CHECK(std::fabs(fader.Height() - baseFaderHeight * 1.5f) < 1.0f);
            }

            // The long insert rack scrolls without moving the channel controls.
            BMessage wheel(B_MOUSE_WHEEL_CHANGED);
            wheel.AddFloat("be:wheel_delta_y", 10000.0f);
            CHECK(viewMessenger.SendMessage(&wheel, (BHandler*)nullptr, 1000000) == B_OK);
            CHECK(acknowledge());
            CHECK(lock([&] {
                CHECK(std::fabs(inspector->SignalScrollOffset() - scrollMax) < 0.5f);
                CHECK(inspector->FaderRect() == fader);
                CHECK(inspector->RecordRect() == record);
                CHECK(inspector->MuteRect() == mute);
            }));
            CHECK(pointer(B_MOUSE_DOWN, center(record)));
            CHECK(pointer(B_MOUSE_UP, center(record)));
            CHECK(acknowledge());
            CHECK(lock([&] {
                const Track* first = fixture->project.FindTrack(fixture->firstId);
                CHECK(first && first->armed && first->fx.size() == 8);
                CHECK(!fixture->stack.CanUndo());
            }));

            // A stationary pointer event must preserve the exact gain and the
            // stack serial, including the gain->dB->gain rounding boundary.
            const BPoint grab = center(fader);
            const float original = gain(fixture->firstId);
            CommandStack::Serial before = 0;
            CHECK(lock([&] { before = fixture->stack.CurrentSerial(); }));
            CHECK(pointer(B_MOUSE_DOWN, grab));
            CHECK(pointer(B_MOUSE_MOVED, grab));
            CHECK(pointer(B_MOUSE_UP, grab));
            CHECK(acknowledge());
            CHECK(gain(fixture->firstId) == original);
            CHECK(lock([&] {
                CHECK(fixture->stack.CurrentSerial() == before);
                CHECK(!fixture->stack.CanUndo() && !fixture->stack.IsDirty());
            }));

            // Preview several events, then release: exactly one undo restores
            // the original level, and the shared commercial range reaches +12.
            const BPoint raised(grab.x, grab.y - fader.Height());
            CHECK(pointer(B_MOUSE_DOWN, grab));
            CHECK(pointer(B_MOUSE_MOVED, BPoint(grab.x, grab.y - fader.Height() * 0.2f)));
            CHECK(pointer(B_MOUSE_MOVED, raised));
            CHECK(acknowledge());
            CHECK(std::fabs(gain(fixture->firstId) - GainFromDb(kFaderMaxDb)) < 0.0001f);
            CHECK(!undoable());
            CHECK(pointer(B_MOUSE_UP, raised));
            CHECK(acknowledge());
            CHECK(undoable());
            CHECK(acknowledge(kCommercialInspectorUndo));
            CHECK(gain(fixture->firstId) == original && !undoable());

            const BPoint lowered(grab.x, grab.y + fader.Height());
            CHECK(pointer(B_MOUSE_DOWN, grab));
            CHECK(pointer(B_MOUSE_MOVED, lowered));
            CHECK(pointer(B_MOUSE_UP, lowered));
            CHECK(acknowledge());
            CHECK(gain(fixture->firstId) == 0.0f && undoable());
            CHECK(acknowledge(kCommercialInspectorUndo));
            CHECK(gain(fixture->firstId) == original && !undoable());

            // A retarget during a drag commits against the original track,
            // without previewing or undoing the new destination bus's gain.
            const float secondGain = gain(fixture->secondId);
            const BPoint midway(grab.x, grab.y - fader.Height() * 0.08f);
            CHECK(pointer(B_MOUSE_DOWN, grab));
            CHECK(pointer(B_MOUSE_MOVED, midway));
            CHECK(acknowledge());
            const float preview = gain(fixture->firstId);
            CHECK(preview > original && !undoable());
            CHECK(acknowledge(kCommercialInspectorRetarget, fixture->secondId));
            CHECK(pointer(B_MOUSE_UP, midway));
            CHECK(acknowledge());
            CHECK(gain(fixture->firstId) == preview);
            CHECK(gain(fixture->secondId) == secondGain && undoable());
            CHECK(acknowledge(kCommercialInspectorUndo));
            CHECK(gain(fixture->firstId) == original);
            CHECK(gain(fixture->secondId) == secondGain && !undoable());

            CHECK(acknowledge(kCommercialInspectorRetarget, fixture->firstId));
            CHECK(lock([&] {
                inspector->SetMeter(1.05f, 0.7f);
                fixture->Activate(true);
                inspector->Invalidate();
            }));
            Shot(scale == 1.0f ? "commercial-inspector" : "commercial-inspector-150");

            // Models live inside the window: even a failed bounded close cannot
            // leave a looper reading stack objects that have left this scope.
            const bool closed = fixture->LockWithTimeout(2000000) == B_OK;
            CHECK(closed);
            if (closed) {
                fixture->Quit();
                CHECK(WaitFor([&] { return !windowMessenger.IsValid(); }, 2000000));
            }
        }
    }
    CHECK(ThemeScaleOverride() == previousScale);
    CHECK(ActiveThemeMode() == previousMode);
    CHECK(be_control_look == previousLook);
}

} // namespace
