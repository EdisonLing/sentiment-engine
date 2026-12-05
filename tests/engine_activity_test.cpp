// SPDX-License-Identifier: GPL-2.0-or-later

#include "launcher/engine_activity.hpp"

#include <boost/json.hpp>
#include <gtest/gtest.h>

namespace json = boost::json;

namespace {

using sentiment::launcher::Activity;
using sentiment::launcher::EngineActivity;

// a notification with this method
json::value event(const char* method)
{
    return json::object{{"jsonrpc", "2.0"}, {"method", method}};
}

} // namespace

TEST(EngineActivityTest, StartsFromWhatTheStatusSays)
{
    EngineActivity activity;
    EXPECT_EQ(activity.current(), Activity{});

    activity.on_connected(json::object{{"buffer", "active"}, {"recording", "stopped"}});
    EXPECT_EQ(activity.current(), (Activity{true, true, false}));

    activity.on_connected(json::object{{"buffer", "stopping"}, {"recording", "active"}});
    EXPECT_EQ(activity.current(), (Activity{true, false, true}));
}

// guards against: a tray icon that disagrees with the engine, showing clipping while it is paused
// expected: each start and stop event moves its own flag, and others change nothing
// how: feed the events in turn to a connected, idle engine
TEST(EngineActivityTest, FollowsTheStartAndStopEvents)
{
    EngineActivity activity;
    activity.on_connected(json::object{{"buffer", "stopped"}, {"recording", "stopped"}});

    activity.on_event(event("buffer.armed"));
    activity.on_event(event("recording.started"));
    activity.on_event(event("clip.saved"));
    activity.on_event(json::value{"not an object"});
    EXPECT_EQ(activity.current(), (Activity{true, true, true}));

    activity.on_event(event("buffer.stopped"));
    EXPECT_EQ(activity.current(), (Activity{true, false, true}));
    activity.on_event(event("recording.stopped"));
    EXPECT_EQ(activity.current(), (Activity{true, false, false}));
}

TEST(EngineActivityTest, KnowsNothingOnceTheEngineIsGone)
{
    EngineActivity activity;
    activity.on_connected(json::object{{"buffer", "active"}, {"recording", "active"}});
    activity.on_disconnected();
    activity.on_event(event("buffer.armed"));
    EXPECT_EQ(activity.current(), Activity{});
}

TEST(EngineActivityTest, FollowsTheCapturedMonitor)
{
    EngineActivity activity;
    activity.on_connected(json::object{{"monitor", "a"}});
    EXPECT_EQ(activity.current().monitor, "a");
    activity.on_event(json::object{{"method", "monitor.changed"}, {"params", json::object{{"id", "b"}}}});
    EXPECT_EQ(activity.current().monitor, "b");
}

TEST(EngineActivityTest, KnowsWhenAnotherMonitorStandsInForTheChosenOne)
{
    EngineActivity activity;
    activity.on_connected(json::object{{"monitor", "a"}, {"monitor_stand_in", true}});
    EXPECT_TRUE(activity.current().monitor_stand_in);
    activity.on_event(json::object{{"method", "monitor.changed"}, {"params", json::object{{"id", "b"}}}});
    EXPECT_FALSE(activity.current().monitor_stand_in);
}

// guards against: "Off" (an empty id) being taken for an engine that says nothing, which would
// remove the menu that turns the sound back on
// expected: an empty id is kept as a choice, a missing one is unknown, and a change ends a stand-in
// how: connect with and without the fields, then change one kind
TEST(EngineActivityTest, FollowsTheCapturedAudioDevices)
{
    EngineActivity activity;
    activity.on_connected(json::object{});
    EXPECT_FALSE(activity.current().desktop_audio);

    activity.on_connected(json::object{{"desktop_audio", "default"},
                                       {"microphone", ""},
                                       {"desktop_audio_stand_in", true},
                                       {"microphone_stand_in", true}});
    EXPECT_EQ(activity.current().microphone, "");
    EXPECT_TRUE(activity.current().desktop_audio_stand_in);

    activity.on_event(json::object{{"method", "audio.changed"},
                                   {"params", json::object{{"kind", "microphone"}, {"id", "m"}}}});
    EXPECT_EQ(activity.current().microphone, "m");
    EXPECT_FALSE(activity.current().microphone_stand_in);
    EXPECT_EQ(activity.current().desktop_audio, "default");
    EXPECT_TRUE(activity.current().desktop_audio_stand_in);
}
