// SPDX-License-Identifier: GPL-2.0-or-later

#include "launcher/launcher_controller.hpp"

#include <boost/json.hpp>
#include <gtest/gtest.h>

#include <chrono>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

using namespace std::chrono_literals;
using sentiment::launcher::Clock;
using sentiment::launcher::EngineActivity;
using sentiment::launcher::IconColour;
using sentiment::launcher::LauncherController;
using sentiment::launcher::MenuItem;
using sentiment::launcher::Program;
using sentiment::launcher::ProgramState;

const Clock::time_point kStart{1000s};

// a program that ends when the test says so
class FakeProgram : public Program {
public:
    void start() override
    {
        ++starts;
        code.reset();
    }
    std::optional<std::uint32_t> exit_code() override { return code; }
    bool request_stop() noexcept override
    {
        ++stop_requests;
        return true;
    }
    void terminate() noexcept override { code = 1; }

    int starts = 0;
    int stop_requests = 0;
    std::optional<std::uint32_t> code;
};

class LauncherControllerTest : public ::testing::Test {
protected:
    // the menu line with this label
    MenuItem line(const std::wstring& label)
    {
        for (const MenuItem& item : controller_.menu([] { return kStart; })) {
            if (item.label == label) {
                return item;
            }
        }
        throw std::runtime_error{"no such menu line"};
    }

    // the engine says what is running, as the follower would report it
    void engine_reports(const char* buffer, const char* recording)
    {
        activity_.on_connected(boost::json::object{{"buffer", buffer}, {"recording", recording}});
    }

    // whether the menu has a line with this label
    bool has_line(const std::wstring& label)
    {
        for (const MenuItem& item : controller_.menu([] { return kStart; })) {
            if (item.label == label) {
                return true;
            }
        }
        return false;
    }

    FakeProgram engine_;
    FakeProgram overlay_;
    EngineActivity activity_;
    std::vector<std::string> done_;
    std::vector<std::string> reports_;
    bool at_login_ = false;
    std::vector<sentiment::platform::MonitorInfo> monitors_;
    bool refuse_login_ = false;
    bool border_animation_ = false;
    bool in_recordings_ = false;
    std::string corner_ = "top-left";
    bool quiet_ = false;
    bool settings_changed_ = false;
    bool refuse_corner_ = false;
    bool refuse_clips_ = false;
    std::vector<sentiment::platform::AudioDeviceInfo> speakers_;
    std::vector<sentiment::platform::AudioDeviceInfo> microphones_;
    LauncherController controller_{
        engine_,
        overlay_,
        activity_,
        {.command = [this](const std::string& method) { done_.push_back(method); },
         .open_settings = [this] { done_.push_back("settings"); },
         .open_logs = [this] { done_.push_back("logs"); },
         .open_clips =
             [this] {
                 if (refuse_clips_) {
                     throw std::runtime_error{"no such drive"};
                 }
                 done_.push_back("clips");
             },
         .starts_at_login = [this] { return at_login_; },
         .set_start_at_login =
             [this](bool on) {
                 if (refuse_login_) {
                     throw std::runtime_error{"denied"};
                 }
                 at_login_ = on;
             },
         .monitors = [this] { return monitors_; },
         .select_monitor = [this](const std::string& id) { done_.push_back("select " + id); },
         .audio_devices =
             [this](sentiment::core::AudioKind kind) {
                 return kind == sentiment::core::AudioKind::desktop ? speakers_ : microphones_;
             },
         .select_audio_device =
             [this](sentiment::core::AudioKind kind, const std::string& id) {
                 done_.push_back((kind == sentiment::core::AudioKind::desktop ? "desktop " : "microphone ") + id);
             },
         .border_animation = [this] { return border_animation_; },
         .set_border_animation = [this](bool on) { border_animation_ = on; },
         .overlay_in_recordings = [this] { return in_recordings_; },
         .set_overlay_in_recordings = [this](bool on) { in_recordings_ = on; },
         .overlay_corner = [this] { return corner_; },
         .set_overlay_corner =
             [this](const std::string& name) {
                 corner_ = name;
                 if (refuse_corner_) {
                     throw std::runtime_error{"denied"};
                 }
             },
         .overlay_quiet = [this] { return quiet_; },
         .set_overlay_quiet = [this](bool on) { quiet_ = on; },
         .refresh_overlay_settings = [this] { return std::exchange(settings_changed_, false); }},
        [this](const std::string& message) { reports_.push_back(message); }};
};

} // namespace

// guards against: a menu line wired to the wrong action
// expected: each line does what its label says
// how: choose every line that doesn't restart or quit and record what was asked
TEST_F(LauncherControllerTest, EachMenuLineDoesWhatItSays)
{
    for (const wchar_t* label :
         {L"Save clip", L"Start recording", L"Stop recording", L"Open clips folder", L"Open settings file",
          L"Open logs folder"}) {
        line(label).chosen();
    }
    EXPECT_EQ(done_, (std::vector<std::string>{"buffer.save", "recording.start", "recording.stop", "clips", "settings",
                                               "logs"}));
}

TEST_F(LauncherControllerTest, SaysWhyTheClipsFolderCantBeOpened)
{
    refuse_clips_ = true;
    EXPECT_NO_THROW(line(L"Open clips folder").chosen());
    ASSERT_EQ(reports_.size(), 1u);
    EXPECT_NE(reports_[0].find("no such drive"), std::string::npos);
}

TEST_F(LauncherControllerTest, TogglesStartAtLoginAndShowsItsState)
{
    EXPECT_FALSE(line(L"Start at login").checked);
    line(L"Start at login").chosen();
    EXPECT_TRUE(at_login_);
    EXPECT_TRUE(line(L"Start at login").checked);
    line(L"Start at login").chosen();
    EXPECT_FALSE(at_login_);

    refuse_login_ = true;
    EXPECT_NO_THROW(line(L"Start at login").chosen());
    ASSERT_EQ(reports_.size(), 1u);
}

// guards against: Restart engine leaving the engine off, or starting a second one before the first
// has gone
// expected: the engine is asked to stop and started once, only after it has ended
// how: choose the line and end the fake engine later
TEST_F(LauncherControllerTest, RestartsTheEngineOnlyOnceTheOldOneHasGone)
{
    controller_.start(kStart);
    line(L"Restart engine").chosen();
    controller_.update(kStart + 1s);
    EXPECT_EQ(engine_.stop_requests, 1);
    EXPECT_EQ(engine_.starts, 1);

    engine_.code = 0;
    controller_.update(kStart + 2s);
    controller_.update(kStart + 3s);
    EXPECT_EQ(engine_.starts, 2);
    EXPECT_EQ(overlay_.starts, 1);
    EXPECT_EQ(controller_.engine_state(), ProgramState::running);
}

// guards against: the launcher closing while the engine is still finishing a file, and a restart
// under way bringing the engine back after Exit
// expected: not finished until both programs have ended, and nothing starts again
// how: exit during a restart and end the programs one at a time
TEST_F(LauncherControllerTest, FinishesOnlyWhenBothProgramsHaveGone)
{
    controller_.start(kStart);
    EXPECT_FALSE(controller_.finished());
    line(L"Restart engine").chosen();
    line(L"Exit").chosen();
    overlay_.code = 1;
    controller_.update(kStart + 1s);
    EXPECT_FALSE(controller_.finished());

    engine_.code = 0;
    controller_.update(kStart + 2s);
    controller_.update(kStart + 3s);
    EXPECT_TRUE(controller_.finished());
    EXPECT_EQ(engine_.starts, 1);
    line(L"Restart engine").chosen();
    controller_.update(kStart + 4s);
    EXPECT_EQ(engine_.starts, 1);
}

// guards against: Windows ending the launcher, and with it the wait, while the engine still writes
// expected: end_session returns only after the engine has gone, and the overlay is ended at once
// instead of being left to play its exit animation
// how: count the pauses and let the fake engine end on the third
TEST_F(LauncherControllerTest, WaitsForTheEngineWhenTheSessionEnds)
{
    controller_.start(kStart);
    int pauses = 0;
    controller_.end_session([] { return kStart; }, [this, &pauses] {
        if (++pauses == 3) {
            engine_.code = 0;
        }
    });
    EXPECT_EQ(pauses, 3);
    EXPECT_EQ(engine_.stop_requests, 1);
    // ended by force, which the fake reports as code 1
    EXPECT_EQ(overlay_.code, 1u);
}

TEST_F(LauncherControllerTest, ColoursTheIconByWhatTheEngineIsDoing)
{
    controller_.start(kStart);
    EXPECT_EQ(controller_.icon_colour(kStart), IconColour::dark_grey);

    engine_reports("active", "stopped");
    EXPECT_EQ(controller_.icon_colour(kStart), IconColour::red);
    EXPECT_EQ(controller_.icon_colour(kStart + 500ms), IconColour::red);

    engine_reports("stopped", "stopped");
    EXPECT_EQ(controller_.icon_colour(kStart), IconColour::grey);

    engine_reports("stopped", "active");
    EXPECT_EQ(controller_.icon_colour(kStart), IconColour::red);
    EXPECT_EQ(controller_.icon_colour(kStart + 500ms), IconColour::dim_red);

    engine_.code = 1;
    controller_.update(kStart + 1s);
    EXPECT_EQ(controller_.icon_colour(kStart + 1s), IconColour::dark_grey);
}

// guards against: the icon staying red through a restart, as if clips were still being buffered
// expected: dark grey from the moment Restart is chosen until the new engine has reported
// how: restart without the follower noticing that the old engine went, and check after each step
TEST_F(LauncherControllerTest, DimsTheIconFromARestartUntilTheNewEngineReports)
{
    controller_.start(kStart);
    engine_reports("active", "stopped");
    line(L"Restart engine").chosen();
    EXPECT_EQ(controller_.icon_colour(kStart), IconColour::dark_grey);

    engine_.code = 0;
    controller_.update(kStart + 1s);
    controller_.update(kStart + 2s);
    ASSERT_EQ(engine_.starts, 2);
    EXPECT_EQ(controller_.icon_colour(kStart + 2s), IconColour::dark_grey);

    engine_reports("active", "stopped");
    EXPECT_EQ(controller_.icon_colour(kStart + 3s), IconColour::red);
}

TEST_F(LauncherControllerTest, OffersToPauseOrResumeOnlyWithAnEngineThere)
{
    controller_.start(kStart);
    EXPECT_FALSE(has_line(L"Pause clipping"));
    EXPECT_FALSE(has_line(L"Resume clipping"));

    engine_reports("active", "stopped");
    EXPECT_FALSE(has_line(L"Resume clipping"));
    line(L"Pause clipping").chosen();
    engine_reports("stopped", "stopped");
    EXPECT_FALSE(has_line(L"Pause clipping"));
    line(L"Resume clipping").chosen();
    EXPECT_EQ(done_, (std::vector<std::string>{"buffer.disarm", "buffer.arm"}));
}

// guards against: the tick on the wrong monitor, or a line that selects another than it names
// expected: a numbered line per monitor with the captured one marked, each selecting its own id;
// no submenu while the engine names no monitor
// how: report a captured monitor, choose the other line, and then report none
TEST_F(LauncherControllerTest, OffersTheMonitorsAndMarksTheCapturedOne)
{
    monitors_ = {{.id = "a", .name = "Left", .bounds = {-1920, 0, 1920, 1080}},
                 {.id = "b", .bounds = {0, 0, 3840, 2160}, .primary = true}};
    controller_.start(kStart);
    engine_reports("active", "stopped");
    EXPECT_FALSE(has_line(L"Display"));

    activity_.on_connected(boost::json::object{{"buffer", "active"}, {"monitor", "a"}});
    const MenuItem display = line(L"Display");
    ASSERT_EQ(display.children.size(), 2u);
    EXPECT_EQ(display.children[0].label, L"1: Left (1920x1080)");
    EXPECT_EQ(display.children[1].label, L"2: Monitor (3840x2160, primary)");
    EXPECT_TRUE(display.children[0].checked);
    EXPECT_FALSE(display.children[1].checked);
    display.children[1].chosen();
    EXPECT_EQ(done_, std::vector<std::string>{"select b"});
}

// guards against: a mark on the wrong line, or a line that changes the other kind or another device
// expected: Windows default, each device and Off, with the chosen one marked, each selecting its own
// id for its own kind; no submenu while the engine doesn't say what it captures
// how: report a device for one kind and none for the other, then choose lines of both
TEST_F(LauncherControllerTest, OffersTheAudioDevicesOfEachKind)
{
    speakers_ = {{.id = "s1", .name = "Speakers"}, {.id = "s2"}};
    microphones_ = {{.id = "m1", .name = "Headset"}};
    controller_.start(kStart);
    engine_reports("active", "stopped");
    EXPECT_FALSE(has_line(L"Desktop audio"));
    EXPECT_FALSE(has_line(L"Microphone"));

    activity_.on_connected(boost::json::object{{"buffer", "active"}, {"desktop_audio", "s1"}, {"microphone", ""}});
    const MenuItem desktop = line(L"Desktop audio");
    ASSERT_EQ(desktop.children.size(), 4u);
    EXPECT_EQ(desktop.children[0].label, L"Windows default");
    EXPECT_EQ(desktop.children[1].label, L"Speakers");
    EXPECT_EQ(desktop.children[2].label, L"Audio device");
    EXPECT_EQ(desktop.children[3].label, L"Off");
    EXPECT_TRUE(desktop.children[1].checked);
    EXPECT_FALSE(desktop.children[0].checked);

    const MenuItem microphone = line(L"Microphone");
    ASSERT_EQ(microphone.children.size(), 3u);
    EXPECT_TRUE(microphone.children[2].checked);

    desktop.children[3].chosen();
    microphone.children[1].chosen();
    EXPECT_EQ(done_, (std::vector<std::string>{"desktop ", "microphone m1"}));
}

// guards against: a choice that only applies at the next launch, or a restart that leaves the
// overlay gone
// expected: the marked line follows the setting; choosing stores it and starts the overlay again
// once the old one has ended
// how: choose Border lines, let the old overlay exit and update
TEST_F(LauncherControllerTest, RestartsTheOverlayForAnotherStartAnimation)
{
    controller_.start(kStart);
    const MenuItem menu = line(L"Start animation");
    ASSERT_EQ(menu.children.size(), 2u);
    EXPECT_TRUE(menu.children[0].checked);
    EXPECT_FALSE(menu.children[1].checked);

    menu.children[1].chosen();
    EXPECT_TRUE(border_animation_);
    EXPECT_EQ(overlay_.stop_requests, 1);
    EXPECT_EQ(overlay_.starts, 1);
    overlay_.code = 1;
    controller_.update(kStart);
    controller_.update(kStart);
    EXPECT_EQ(overlay_.starts, 2);
    EXPECT_EQ(engine_.starts, 1);
    EXPECT_TRUE(line(L"Start animation").children[1].checked);
}

// guards against: a tick on the wrong state, or a choice that waits for the next launch
// expected: the line is ticked while the overlay is in recordings; choosing flips it, stores it and
// restarts the overlay
// how: choose the line twice and let the old overlay exit each time
TEST_F(LauncherControllerTest, TogglesTheOverlayInRecordingsAndRestartsTheOverlay)
{
    controller_.start(kStart);
    EXPECT_FALSE(line(L"Show overlay in recordings").checked);

    line(L"Show overlay in recordings").chosen();
    EXPECT_TRUE(in_recordings_);
    overlay_.code = 1;
    controller_.update(kStart);
    controller_.update(kStart);
    EXPECT_EQ(overlay_.starts, 2);
    EXPECT_TRUE(line(L"Show overlay in recordings").checked);

    line(L"Show overlay in recordings").chosen();
    EXPECT_FALSE(in_recordings_);
}

// guards against: a line that picks another corner than it names, a mark on the wrong one, or a
// choice that can't be saved being dropped without a word
// expected: a line per corner with the chosen one marked; choosing stores its name and restarts the
// overlay, also when saving fails, which is reported
// how: choose each corner, then one that is refused, letting the old overlay exit
TEST_F(LauncherControllerTest, MovesTheOverlayToTheChosenCorner)
{
    controller_.start(kStart);
    const MenuItem menu = line(L"Overlay corner");
    ASSERT_EQ(menu.children.size(), 4u);
    EXPECT_TRUE(menu.children[0].checked);
    const std::vector<std::pair<std::wstring, std::string>> corners{{L"Top left", "top-left"},
                                                                    {L"Top right", "top-right"},
                                                                    {L"Bottom left", "bottom-left"},
                                                                    {L"Bottom right", "bottom-right"}};
    for (std::size_t i = 0; i < corners.size(); ++i) {
        EXPECT_EQ(menu.children[i].label, corners[i].first);
        menu.children[i].chosen();
        EXPECT_EQ(corner_, corners[i].second);
        EXPECT_TRUE(line(L"Overlay corner").children[i].checked);
    }
    EXPECT_FALSE(line(L"Overlay corner").children[0].checked);
    EXPECT_TRUE(reports_.empty());
    overlay_.code = 1;
    controller_.update(kStart);
    controller_.update(kStart);
    EXPECT_EQ(overlay_.starts, 2);
    EXPECT_EQ(engine_.starts, 1);

    refuse_corner_ = true;
    menu.children[1].chosen();
    EXPECT_EQ(reports_.size(), 1u);
    overlay_.code = 1;
    controller_.update(kStart);
    controller_.update(kStart);
    EXPECT_EQ(overlay_.starts, 3);
}

// like the overlay in recordings
TEST_F(LauncherControllerTest, TogglesTheQuietOverlayAndRestartsIt)
{
    controller_.start(kStart);
    EXPECT_FALSE(line(L"Show dot only while recording").checked);

    line(L"Show dot only while recording").chosen();
    EXPECT_TRUE(quiet_);
    overlay_.code = 1;
    controller_.update(kStart);
    controller_.update(kStart);
    EXPECT_EQ(overlay_.starts, 2);
    EXPECT_TRUE(line(L"Show dot only while recording").checked);

    line(L"Show dot only while recording").chosen();
    EXPECT_FALSE(quiet_);
}

// guards against: a change saved by another program not reaching the overlay, or the overlay restarting when
// nothing changed or while quitting
// expected: one restart per change, and none after Exit
// how: report a change between updates and let the old overlay exit, then again after Exit
TEST_F(LauncherControllerTest, RestartsTheOverlayWhenAnotherProgramChangesItsSettings)
{
    controller_.start(kStart);
    controller_.update(kStart);
    EXPECT_EQ(overlay_.stop_requests, 0);

    settings_changed_ = true;
    controller_.update(kStart);
    EXPECT_EQ(overlay_.stop_requests, 1);
    overlay_.code = 1;
    controller_.update(kStart);
    controller_.update(kStart);
    EXPECT_EQ(overlay_.starts, 2);
    EXPECT_EQ(overlay_.stop_requests, 1);
    EXPECT_EQ(engine_.starts, 1);

    line(L"Exit").chosen();
    settings_changed_ = true;
    overlay_.code = 1;
    controller_.update(kStart);
    controller_.update(kStart);
    EXPECT_EQ(overlay_.starts, 2);
}
