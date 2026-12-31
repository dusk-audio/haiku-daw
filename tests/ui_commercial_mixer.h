// Included after the suite's CHECK/WaitFor/Shot helpers. This fixture hosts the
// actual channel view on its own looper and records its editor/model intents;
// it never touches the main suite's Project or MainWindow.
#pragma once

#include <Screen.h>

class CommercialMixerFixture : public BWindow {
public:
    explicit CommercialMixerFixture(BRect frame)
        : BWindow(frame, "Mixer — Commercial layout", B_TITLED_WINDOW,
                  B_NOT_ZOOMABLE | B_ASYNCHRONOUS_CONTROLS) {
        rack = new MixerStripsView(Bounds(), {}, 1.0f, BMessenger(this));
        AddChild(rack);
    }

    void MessageReceived(BMessage* message) override {
        switch (message->what) {
            case kMsgApplyMix: case kMsgApplyMaster: case kMsgMixSend:
            case kMsgMixArm: case kMsgMixMon: case kMsgMixSelect:
            case kMsgMixFx: case kMsgMixFxAdd: case kMsgMixFxBypass:
            case kMsgMixFxMove: case kMsgMixSends: case kMsgMixInst:
            case kMsgMixInput: case kMsgMixOutput: case kMsgMixAuto:
                intents.push_back(*message);
                return;
            default: BWindow::MessageReceived(message); return;
        }
    }

    MixerStripsView* rack = nullptr;
    std::vector<BMessage> intents;     // read only while this window is locked
};

static void TestCommercialMixer() {
    std::printf("test_commercial_mixer\n");
    const float savedScale = ThemeScaleOverride();
    const ThemeMode savedMode = ActiveThemeMode();
    BControlLook* const savedLook = be_control_look;
    SetThemeScaleOverride(1.0f);

    const BRect display = BScreen().Frame();
    const float width = std::min(Themed(920), display.Width() - Themed(48));
    auto* fixture = new CommercialMixerFixture(BRect(24, 48, 24 + width,
                                                     48 + Themed(300)));
    MixerStripsView* const rack = fixture->rack;
    fixture->Show();
    auto finish = [&] {
        const status_t locked = fixture->LockWithTimeout(2000000);
        CHECK(locked == B_OK);
        if (locked == B_OK) fixture->Quit();
        SetThemeScaleOverride(savedScale);
        CHECK(ActiveThemeMode() == savedMode);
        CHECK(be_control_look == savedLook);
    };

    auto read = [&](const auto& predicate) {
        if (fixture->LockWithTimeout(1000000) != B_OK) return false;
        const bool result = predicate();
        fixture->Unlock();
        return result;
    };
    auto rect = [&](int strip, MixerStripsView::Control control, int slot = 0) {
        BRect result(0, 0, -1, -1);
        CHECK(read([&] { result = rack->ControlRect(strip, control, slot); return true; }));
        return result;
    };
    auto center = [](BRect r) { return BPoint((r.left + r.right) * .5f,
                                              (r.top + r.bottom) * .5f); };
    auto mouse = [&](uint32 what, BPoint point, int clicks = 1) {
        BPoint screen = point;
        CHECK(read([&] { screen = rack->ConvertToScreen(point); return true; }));
        BMessage event(what);
        event.AddPoint("where", point);
        event.AddPoint("screen_where", screen);
        event.AddInt32("buttons", what == B_MOUSE_UP ? 0 : 1);
        event.AddInt32("clicks", clicks);
        event.AddInt32("modifiers", 0);
        CHECK(BMessenger(rack).SendMessage(&event) == B_OK);
    };
    auto click = [&](int strip, MixerStripsView::Control control,
                     int slot = 0, int clicks = 1) {
        const BRect r = rect(strip, control, slot);
        CHECK(r.IsValid());
        if (!r.IsValid()) return;
        mouse(B_MOUSE_DOWN, center(r), clicks);
        mouse(B_MOUSE_UP, center(r), clicks);
    };
    auto count = [&](uint32 what) {
        int result = -1;
        read([&] {
            result = 0;
            for (const BMessage& message : fixture->intents)
                if (message.what == what) result++;
            return true;
        });
        return result;
    };
    auto intent = [&](uint32 what, int64 track) {
        return read([&] {
            for (auto it = fixture->intents.rbegin(); it != fixture->intents.rend(); ++it) {
                if (it->what != what) continue;
                int64 id = 0, generation = 0;
                return it->FindInt64("track", &id) == B_OK && id == track
                    && it->FindInt64("ui_project", &generation) == B_OK
                    && generation == rack->ProjectGeneration();
            }
            return false;
        });
    };

    // Independent literals exercise the flattened insert/send wire shape,
    // including the boundary between two tracks' lists and optional fields.
    auto snapshot = [](int trackCount, bool extras) {
        BMessage packet(kMsgMixStrips);
        packet.AddFloat("mg", .75f);
        for (int i = 0; i < trackCount; i++) {
            packet.AddInt64("tid", 501 + i);
            packet.AddString("nm", i == 0 ? "Lead vocal with a long channel name"
                                   : i == 1 ? "Grand piano" : "Stereo effects bus");
            packet.AddFloat("g", i == 0 ? .8f : .6f);
            packet.AddFloat("p", i == 0 ? -.35f : .25f);
            packet.AddBool("mu", false);
            packet.AddBool("so", i == 0);
            packet.AddBool("ar", i == 0);
            packet.AddInt32("ty", i == 1 ? 1 : i == 0 ? 0 : 2);
            packet.AddInt32("ci", i % kTrackColorCount);
            const int fxCount = i == 0 ? 4 : i == 1 ? 1 : 0;
            packet.AddInt32("fx", fxCount);
            for (int j = 0; j < fxCount; j++) {
                packet.AddString("fxn", i == 1 ? "Piano reverb"
                                            : j == 0 ? "Vocal compressor"
                                            : j == 1 ? "Four-band equalizer"
                                            : j == 2 ? "Tempo delay" : "Peak limiter");
                packet.AddBool("fxb", i == 0 && j == 2);
            }
            const int sends = i == 0 ? 2 : i == 1 ? 1 : 0;
            packet.AddInt32("sn", sends);
            for (int j = 0; j < sends; j++) {
                packet.AddString("sdn", i == 1 ? "Piano room"
                                             : j == 0 ? "Long vocal reverb" : "Parallel delay");
                packet.AddFloat("slv", i == 1 ? .75f : j == 0 ? .25f : .5f);
            }
            packet.AddString("ol", i == 0 ? "Vocal bus with a long routing name" : "Mst");
            if (extras) {
                packet.AddFloat("tr", i == 0 ? .5f : 1.0f);
                packet.AddBool("mo", i == 0);
                packet.AddBool("ph", i == 0);
                packet.AddBool("hi", i == 0);
                packet.AddInt32("sg", i == 0 ? 2 : 0);
                packet.AddInt32("am", i == 0 ? 1 : 0);
                packet.AddString("il", i == 0 ? "Input channels 1 + 2" : "None");
            }
        }
        return packet;
    };
    CHECK(read([&] { return rack->ProjectGeneration() == 0; }));  // legacy ctor
    const BPoint legacyGrab = center(rect(0, MixerStripsView::Control::Fader));
    mouse(B_MOUSE_DOWN, legacyGrab);
    mouse(B_MOUSE_MOVED, legacyGrab + BPoint(0, Themed(8)));
    mouse(B_MOUSE_UP, legacyGrab + BPoint(0, Themed(8)));
    CHECK(WaitFor([&] { return count(kMsgApplyMaster) > 0; }));
    CHECK(read([&] {
        for (const BMessage& message : fixture->intents)
            if (message.what == kMsgApplyMaster && message.HasInt64("ui_project")) return false;
        return true;
    }));
    BMessage state = snapshot(8, true);
    state.AddInt64("ui_project", 41);
    CHECK(BMessenger(rack).SendMessage(&state) == B_OK);
    const bool populated = WaitFor([&] {
        return read([&] {
            if (rack->Strips().size() != 8) return false;
            const MixerStripInfo& first = rack->Strips()[0];
            const MixerStripInfo& second = rack->Strips()[1];
            return first.trackId == 501 && first.gain == .8f && first.pan == -.35f
                && first.inputMonitor && first.phaseInvert && first.hasInput
                && first.inputLabel == "Input channels 1 + 2"
                && first.fx.size() == 4 && first.fx[2].bypassed
                && first.sends.size() == 2 && first.sends[1].level == .5f
                && second.fx.size() == 1 && second.fx[0].name == "Piano reverb"
                && second.sends.size() == 1 && second.sends[0].label == "Piano room"
                && second.sends[0].level == .75f && rack->MasterGain() == .75f
                && rack->ProjectGeneration() == 41;
        });
    });
    CHECK(populated);
    if (!populated) { finish(); return; }
    CHECK(read([&] { return rack->CompactLayout(); }));

    BMessage peaks(kMsgMixPeaks);
    peaks.AddInt64("tid", 501); peaks.AddFloat("pl", 1.2f); peaks.AddFloat("pr", .4f);
    peaks.AddInt64("tid", 502); peaks.AddFloat("pl", .2f); peaks.AddFloat("pr", .65f);
    peaks.AddFloat("mpl", .7f); peaks.AddFloat("mpr", 1.1f);
    peaks.AddFloat("mrl", .4f); peaks.AddFloat("mrr", .5f);
    CHECK(BMessenger(rack).SendMessage(&peaks) == B_OK);
    CHECK(WaitFor([&] {
        return read([&] {
            return rack->PeakFor(501) == std::make_pair(1.2f, .4f)
                && rack->PeakFor(502) == std::make_pair(.2f, .65f)
                && rack->MasterPeaks() == std::make_pair(.7f, 1.1f)
                && rack->MasterRms() == std::make_pair(.4f, .5f)
                && rack->ClipLatched(0) && rack->ClipLatched(8);
        });
    }));

    // Compact section buttons name the exact existing editor intents, and the
    // same scaled geometry is used to aim the user events at those buttons.
    const std::pair<MixerStripsView::Control, uint32> sections[] = {
        {MixerStripsView::Control::Input, kMsgMixInput},
        {MixerStripsView::Control::Output, kMsgMixOutput},
        {MixerStripsView::Control::Inserts, kMsgMixFx},
        {MixerStripsView::Control::Sends, kMsgMixSends},
        {MixerStripsView::Control::Automation, kMsgMixAuto},
        {MixerStripsView::Control::Monitor, kMsgMixMon},
        {MixerStripsView::Control::Arm, kMsgMixArm},
    };
    for (const auto& section : sections) {
        const int before = count(section.second);
        click(0, section.first);
        CHECK(WaitFor([&] { return count(section.second) == before + 1; }));
        CHECK(intent(section.second, 501));
    }
    click(1, MixerStripsView::Control::Instrument);
    CHECK(WaitFor([&] { return intent(kMsgMixInst, 502); }));
    click(0, MixerStripsView::Control::Clip);
    click(8, MixerStripsView::Control::Clip);
    CHECK(WaitFor([&] { return read([&] { return !rack->ClipLatched(0) && !rack->ClipLatched(8); }); }));
    click(0, MixerStripsView::Control::Pan, 0, 2);
    click(0, MixerStripsView::Control::Trim, 0, 2);
    click(0, MixerStripsView::Control::Mute);
    CHECK(WaitFor([&] {
        return read([&] { return rack->Strips()[0].pan == 0.0f
                              && rack->Strips()[0].trim == 1.0f
                              && rack->Strips()[0].muted; });
    }));
    CHECK(intent(kMsgApplyMix, 501));
    const BRect fader = rect(0, MixerStripsView::Control::Fader);
    const BPoint grab = center(fader), raised(grab.x, grab.y - Themed(16));
    mouse(B_MOUSE_DOWN, grab); mouse(B_MOUSE_MOVED, raised); mouse(B_MOUSE_UP, raised);
    CHECK(WaitFor([&] { return read([&] { return rack->Strips()[0].gain > .8f; }); }));
    CHECK(WaitFor([&] {
        return read([&] {
            for (auto it = fixture->intents.rbegin(); it != fixture->intents.rend(); ++it) {
                if (it->what != kMsgApplyMix) continue;
                float gain = 0; int64 generation = 0;
                return it->FindFloat("gain", &gain) == B_OK && gain > .8f
                    && it->FindInt64("ui_project", &generation) == B_OK && generation == 41;
            }
            return false;
        });
    }));
    const BRect master = rect(8, MixerStripsView::Control::Name);
    CHECK(read([&] { rack->SetScrollX(rack->MaxScroll()); return true; }));
    CHECK(rect(8, MixerStripsView::Control::Name) == master);
    CHECK(read([&] { return rack->ScrollX() == rack->MaxScroll()
                            && rack->ControlRect(7, MixerStripsView::Control::Fader).right < master.left; }));
    CHECK(read([&] { rack->SetScrollX(0); fixture->Activate(true); return true; }));
    Shot("commercial-mixer-docked");

    // Full console lists retain the same insert bypass/reorder and send level
    // editing path, rather than duplicating a second console implementation.
    CHECK(read([&] {
        fixture->ResizeTo(width, std::min(Themed(540), display.Height() - Themed(80)));
        return true;
    }));
    CHECK(WaitFor([&] { return read([&] { return !rack->CompactLayout(); }); }));
    click(0, MixerStripsView::Control::InsertBypass, 0);
    CHECK(WaitFor([&] { return intent(kMsgMixFxBypass, 501); }));
    CHECK(read([&] { return rack->Strips()[0].fx[0].bypassed; }));
    const BRect slot0 = rect(0, MixerStripsView::Control::InsertSlot, 0);
    const BRect slot1 = rect(0, MixerStripsView::Control::InsertSlot, 1);
    mouse(B_MOUSE_DOWN, center(slot0));
    mouse(B_MOUSE_MOVED, center(slot1));
    mouse(B_MOUSE_UP, center(slot1));
    CHECK(WaitFor([&] { return intent(kMsgMixFxMove, 501); }));
    CHECK(read([&] {
        for (auto it = fixture->intents.rbegin(); it != fixture->intents.rend(); ++it) {
            if (it->what != kMsgMixFxMove) continue;
            int32 from = -1, to = -1;
            it->FindInt32("from", &from); it->FindInt32("to", &to);
            return from == 0 && to == 1;
        }
        return false;
    }));
    click(0, MixerStripsView::Control::SendKnob, 0, 2);
    CHECK(WaitFor([&] { return intent(kMsgMixSend, 501); }));
    CHECK(read([&] { return rack->Strips()[0].sends[0].level == 1.0f; }));
    CHECK(read([&] {
        for (auto it = fixture->intents.rbegin(); it != fixture->intents.rend(); ++it) {
            if (it->what != kMsgMixSend) continue;
            int32 index = -1; float level = -1;
            return it->FindInt32("index", &index) == B_OK && index == 0
                && it->FindFloat("level", &level) == B_OK && level == 1.0f;
        }
        return false;
    }));
    Shot("commercial-mixer-expanded");

    // The floating console receives the same 60 Hz meter feed as MainWindow's
    // audio poll. Forty tracks must not turn each tick into repeated static
    // text measurements or keep the console's looper locked indefinitely.
    std::vector<MixerStripInfo> busyStrips;
    for (int i = 0; i < 40; i++) {
        MixerStripInfo strip{};
        strip.trackId = 801 + i;
        strip.name = "Meter stress channel " + std::to_string(i + 1);
        strip.gain = 1.0f;
        strip.pan = 0.0f;
        strip.colorIndex = i % kTrackColorCount;
        busyStrips.push_back(std::move(strip));
    }
    auto* busy = new MixerWindow(BRect(40, 70, 40 + width, 610),
                                 std::move(busyStrips), 1.0f, BMessenger(fixture), 99);
    MixerStripsView* busyRack = nullptr;
    if (busy->LockWithTimeout(1000000) == B_OK) {
        busyRack = dynamic_cast<MixerStripsView*>(busy->FindView("strips"));
        busy->Unlock();
    }
    busy->Show();
    CHECK(busyRack != nullptr);
    if (busyRack != nullptr) {
        auto busyRead = [&](const auto& predicate) {
            if (busy->LockWithTimeout(100000) != B_OK) return false;
            const bool result = predicate();
            busy->Unlock();
            return result;
        };
        CHECK(WaitFor([&] { return busyRead([&] { return busyRack->FullPaintCount() > 0; }); }));
        snooze(150000);  // let the initial activation/exposure paint settle
        uint64 fullBefore = 0, meterBefore = 0;
        CHECK(busyRead([&] {
            fullBefore = busyRack->FullPaintCount();
            meterBefore = busyRack->MeterPaintCount();
            return busyRack->ProjectGeneration() == 99;
        }));
        for (int tick = 0; tick < 120; tick++) {
            BMessage pulse(kMsgMixPeaks);
            const float level = .1f + .01f * (tick % 20);
            for (int i = 0; i < 40; i++) {
                pulse.AddInt64("tid", 801 + i);
                pulse.AddFloat("pl", level);
                pulse.AddFloat("pr", .6f - level);
            }
            pulse.AddFloat("mpl", level);
            pulse.AddFloat("mpr", .6f - level);
            pulse.AddFloat("mrl", .08f);
            pulse.AddFloat("mrr", .15f);
            CHECK(BMessenger(busy).SendMessage(&pulse) == B_OK);
            CHECK(busyRead([&] { return busyRack->Strips().size() == 40; }));
            snooze(16667);
        }
        CHECK(WaitFor([&] { return busyRead([&] { return busyRack->MeterPaintCount() > meterBefore; }); }));
        // A meter tick repaints the meters only. One stray full paint is
        // tolerated (the floating console being activated while the ticks
        // run); a per-tick repaint would show up as ~120 of them.
        uint64 fullAfterTicks = 0;
        CHECK(busyRead([&] {
            fullAfterTicks = busyRack->FullPaintCount();
            return fullAfterTicks <= fullBefore + 1;
        }));
        std::printf("  floating 40-track 60 Hz: static paints held at %llu, meter-only paints live\n",
                    (unsigned long long)fullBefore);
        // Unchanged zero polls after reset must not schedule any paint. This
        // is the stopped/hidden-monitor case that formerly redrew every label.
        CHECK(busyRead([&] {
            const auto channels = busyRack->Strips();
            busyRack->ResetSession();
            busyRack->SetStrips(channels, 1.0f);
            return true;
        }));
        CHECK(WaitFor([&] { return busyRead([&] { return busyRack->FullPaintCount() > fullAfterTicks; }); }));
        snooze(150000);
        uint64 quietFull = 0, quietMeters = 0;
        CHECK(busyRead([&] {
            quietFull = busyRack->FullPaintCount();
            quietMeters = busyRack->MeterPaintCount();
            return true;
        }));
        BMessage quiet(kMsgMixPeaks);
        for (int i = 0; i < 40; i++) {
            quiet.AddInt64("tid", 801 + i);
            quiet.AddFloat("pl", 0.0f); quiet.AddFloat("pr", 0.0f);
        }
        for (int tick = 0; tick < 30; tick++) {
            CHECK(BMessenger(busy).SendMessage(&quiet) == B_OK);
            snooze(16667);
        }
        CHECK(busyRead([&] { return busyRack->FullPaintCount() == quietFull
                                && busyRack->MeterPaintCount() == quietMeters; }));
        // A live mode change can still repaint the static controls and leaves
        // both console loopers responsive. No system Appearance is changed.
        const ThemeMode alternate = savedMode == ThemeMode::Dark ? ThemeMode::System : ThemeMode::Dark;
        SetActiveThemeMode(alternate);
        InstallControlLookForMode(alternate);
        ApplyThemeToAllWindows();
        CHECK(busyRead([&] { return busyRack->Strips().size() == 40; }));
        SetActiveThemeMode(savedMode);
        InstallControlLookForMode(savedMode);
        ApplyThemeToAllWindows();
        CHECK(busyRead([&] { return busyRack->Strips().size() == 40; }));
    }
    const status_t busyLocked = busy->LockWithTimeout(1000000);
    CHECK(busyLocked == B_OK);
    if (busyLocked == B_OK) busy->Quit();
    CHECK(read([&] { fixture->Activate(true); return true; }));

    // Refresh must discard fields absent in an older snapshot instead of
    // inheriting whichever optional boolean was decoded before them.
    BMessage older = snapshot(3, false);
    CHECK(BMessenger(rack).SendMessage(&older) == B_OK);
    CHECK(WaitFor([&] {
        return read([&] {
            return rack->Strips().size() == 3 && rack->Strips()[0].gain == .8f
                && !rack->Strips()[0].inputMonitor && !rack->Strips()[0].phaseInvert
                && !rack->Strips()[0].hasInput && rack->Strips()[0].trim == 1.0f;
        });
    }));
    BMessage partial(kMsgMixPeaks);
    partial.AddInt64("tid", 501); partial.AddFloat("pl", .1f); partial.AddFloat("pr", .2f);
    partial.AddInt64("tid", 502); partial.AddFloat("pl", .3f);  // missing right => silence
    CHECK(BMessenger(rack).SendMessage(&partial) == B_OK);
    CHECK(WaitFor([&] {
        return read([&] { return rack->PeakFor(502) == std::make_pair(.3f, 0.0f)
                              && rack->MasterPeaks() == std::make_pair(0.0f, 0.0f)
                              && rack->MasterRms() == std::make_pair(-1.0f, -1.0f); });
    }));

    // A Console survives New/Open. Reset must abandon the old drag and typed
    // field before a replacement snapshot reuses its track ids, and discard
    // the old session's peaks, holds, clip lamps and horizontal scroll.
    CHECK(BMessenger(rack).SendMessage(&state) == B_OK);
    CHECK(BMessenger(rack).SendMessage(&peaks) == B_OK);
    CHECK(WaitFor([&] {
        return read([&] { return rack->Strips().size() == 8 && rack->ClipLatched(0)
                               && rack->HeldPeakFor(501).first > 0; });
    }));
    const BPoint oldGrab = center(rect(0, MixerStripsView::Control::Fader));
    mouse(B_MOUSE_DOWN, oldGrab);
    CHECK(WaitFor([&] { return read([&] { return rack->GestureActive(); }); }));
    int oldIntentCount = -1;
    CHECK(read([&] {
        rack->SetScrollX(rack->MaxScroll());
        oldIntentCount = (int)fixture->intents.size();
        rack->ResetSession();
        return rack->Strips().empty() && !rack->GestureActive() && rack->ScrollX() == 0.0f
            && rack->ProjectGeneration() == 41
            && rack->MasterGain() == 1.0f && rack->MasterPeaks() == std::make_pair(0.0f, 0.0f)
            && rack->MasterRms() == std::make_pair(-1.0f, -1.0f)
            && rack->PeakFor(501) == std::make_pair(0.0f, 0.0f)
            && rack->HeldPeakFor(501) == std::make_pair(0.0f, 0.0f)
            && !rack->ClipLatched(0);
    }));
    BMessage replacement(kMsgMixStrips);
    replacement.AddInt64("tid", 501);             // deliberately reused id
    replacement.AddString("nm", "Replacement channel");
    replacement.AddFloat("g", .25f);
    replacement.AddInt64("ui_project", 42);
    CHECK(BMessenger(rack).SendMessage(&replacement) == B_OK);
    CHECK(WaitFor([&] { return read([&] { return rack->Strips().size() == 1
                                               && rack->Strips()[0].gain == .25f
                                               && rack->ProjectGeneration() == 42; }); }));
    mouse(B_MOUSE_MOVED, oldGrab - BPoint(0, Themed(20)));
    mouse(B_MOUSE_UP, oldGrab - BPoint(0, Themed(20)));
    CHECK(read([&] { return rack->Strips()[0].gain == .25f
                            && (int)fixture->intents.size() == oldIntentCount
                            && rack->HeldPeakFor(501) == std::make_pair(0.0f, 0.0f)
                            && !rack->ClipLatched(0); }));
    click(0, MixerStripsView::Control::Level, 0, 2);
    CHECK(WaitFor([&] {
        return read([&] {
            auto* field = dynamic_cast<BTextControl*>(rack->FindView("mixlevel"));
            if (field == nullptr || field->IsHidden()) return false;
            field->SetText("+9");
            return true;
        });
    }));
    CHECK(read([&] { rack->ResetSession(); return true; }));
    BMessage staleCommit(kMsgMixLevelCommit);
    CHECK(BMessenger(rack).SendMessage(&staleCommit) == B_OK);
    CHECK(BMessenger(rack).SendMessage(&replacement) == B_OK);
    CHECK(WaitFor([&] {
        return read([&] {
            BView* field = rack->FindView("mixlevel");
            return rack->Strips().size() == 1 && rack->Strips()[0].gain == .25f
                && field != nullptr && field->IsHidden()
                && (int)fixture->intents.size() == oldIntentCount;
        });
    }));

    // Haiku's FindFloat clears its out argument when a field is missing. The
    // decoder must explicitly preserve unity for optional legacy levels.
    BMessage defaults(kMsgMixStrips);
    defaults.AddInt64("tid", 701);
    defaults.AddString("nm", "Legacy channel");
    defaults.AddInt32("sn", 1);
    defaults.AddString("sdn", "Legacy send");
    CHECK(BMessenger(rack).SendMessage(&defaults) == B_OK);
    CHECK(WaitFor([&] {
        return read([&] {
            return rack->Strips().size() == 1 && rack->Strips()[0].gain == 1.0f
                && rack->Strips()[0].trim == 1.0f && rack->Strips()[0].sends.size() == 1
                && rack->Strips()[0].sends[0].level == 1.0f && rack->MasterGain() == 1.0f;
        });
    }));

    // Refill the bank before the scaled pass so there is real scroll travel
    // at 150%, and the last strip cannot be mistaken for the pinned master.
    CHECK(BMessenger(rack).SendMessage(&state) == B_OK);
    CHECK(BMessenger(rack).SendMessage(&peaks) == B_OK);
    CHECK(WaitFor([&] { return read([&] { return rack->Strips().size() == 8; }); }));

    CHECK(read([&] {
        rack->SetExplicitPreferredSize(BSize(B_SIZE_UNSET, Themed(300)));
        CHECK(rack->PreferredSize().Height() == Themed(300));
        rack->SetExplicitMinSize(BSize(Themed(200), B_SIZE_UNSET));
        CHECK(rack->MinSize().Width() == Themed(200));
        rack->SetExplicitMaxSize(BSize(B_SIZE_UNSET, Themed(600)));
        CHECK(rack->MaxSize().Height() == Themed(600));
        rack->SetExplicitMinSize(BSize(B_SIZE_UNSET, B_SIZE_UNSET));
        rack->SetExplicitMaxSize(BSize(B_SIZE_UNSET, B_SIZE_UNSET));
        SetThemeScaleOverride(1.5f);
        rack->ApplyTheme();
        fixture->ResizeTo(std::min(Themed(720), display.Width() - Themed(32)), Themed(300));
        rack->SetScrollX(0);
        return true;
    }));
    CHECK(WaitFor([&] { return read([&] { return rack->CompactLayout()
                                              && rack->Bounds().Height() >= Themed(299); }); }));
    const MixerStripsView::Control controls[] = {
        MixerStripsView::Control::Name, MixerStripsView::Control::Input,
        MixerStripsView::Control::Output, MixerStripsView::Control::Inserts,
        MixerStripsView::Control::Sends, MixerStripsView::Control::Trim,
        MixerStripsView::Control::Pan, MixerStripsView::Control::Phase,
        MixerStripsView::Control::Automation, MixerStripsView::Control::Fader,
        MixerStripsView::Control::Level, MixerStripsView::Control::Clip,
        MixerStripsView::Control::Monitor, MixerStripsView::Control::Arm,
        MixerStripsView::Control::Mute, MixerStripsView::Control::Solo,
        MixerStripsView::Control::SoloGroup,
    };
    for (const auto control : controls) {
        const BRect r = rect(0, control);
        CHECK(read([&] { return r.IsValid() && rack->Bounds().Contains(r); }));
    }
    CHECK(read([&] { return rack->ControlRect(0, MixerStripsView::Control::Fader).bottom + Themed(6)
                             < rack->ControlRect(0, MixerStripsView::Control::Level).top; }));
    const BRect scaledMaster = rect(8, MixerStripsView::Control::Fader);
    CHECK(read([&] { rack->SetScrollX(rack->MaxScroll()); return rack->MaxScroll() > 0; }));
    CHECK(rect(8, MixerStripsView::Control::Fader) == scaledMaster);
    CHECK(read([&] { rack->SetScrollX(0); return true; }));
    click(0, MixerStripsView::Control::SoloGroup);
    click(0, MixerStripsView::Control::Phase);
    click(0, MixerStripsView::Control::Mute);
    CHECK(WaitFor([&] { return read([&] { return rack->Strips()[0].soloGroup == 3
                                              && !rack->Strips()[0].phaseInvert
                                              && rack->Strips()[0].muted; }); }));
    CHECK(read([&] { fixture->Activate(true); return true; }));
    Shot("commercial-mixer-150");

    // Quit destroys this window while it is locked; never Unlock it afterward.
    finish();
}
