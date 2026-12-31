// SPDX-License-Identifier: GPL-2.0-or-later

#include "app/console_listener.hpp"

#include <chrono>
#include <cstdio>
#include <filesystem>
#include <ostream>
#include <string>

namespace sentiment::app {

namespace {

// the path as UTF-8 text, whatever the console's code page is
std::string path_text(const std::filesystem::path& path)
{
    const std::u8string text = path.u8string();
    return std::string{reinterpret_cast<const char*>(text.data()), text.size()};
}

// a length as seconds with one decimal, e.g. "30.0 s"
std::string seconds_text(std::chrono::milliseconds length)
{
    char text[32];
    std::snprintf(text, sizeof(text), "%.1f s", static_cast<double>(length.count()) / 1000.0);
    return text;
}

// what a stop reason means to the person at the terminal
std::string reason_text(core::StopReason reason)
{
    switch (reason) {
    case core::StopReason::requested:
        return "stopped as asked";
    case core::StopReason::bad_path:
        return "the output folder is missing or can't be written to";
    case core::StopReason::disk_full:
        return "the disk is full";
    case core::StopReason::encoder_failed:
        return "the encoder failed";
    case core::StopReason::unsupported:
        return "the format or encoder isn't supported on this PC";
    case core::StopReason::timed_out:
        return "the stop took too long, so the file may be incomplete";
    case core::StopReason::unknown:
        return "for an unknown reason";
    }
    return "for an unknown reason";
}

// what a failed save means to them
std::string failure_text(core::SaveFailure failure)
{
    switch (failure) {
    case core::SaveFailure::write_failed:
        return "the clip couldn't be written";
    case core::SaveFailure::timed_out:
        return "the save took too long";
    case core::SaveFailure::encoder_behind:
        return "the encoder is too slow for this size and frame rate";
    case core::SaveFailure::pc_busy:
        return "this PC was too busy for the encoder to keep up";
    }
    return "the clip couldn't be written";
}

} // namespace

// keeps a reference to the stream
ConsoleEngineListener::ConsoleEngineListener(std::ostream& out) : out_{out}
{
}

// the id, which is what the settings file holds
void ConsoleEngineListener::on_monitor_changed(const std::string& id)
{
    print("capturing monitor " + id);
}

// only standby is told, so any other target is its end
void ConsoleEngineListener::on_capture_target_changed(const std::optional<core::CaptureTarget>& target)
{
    const bool standby = target && target->kind == core::CaptureTarget::Kind::standby;
    print(standby ? "in standby: waiting for something to capture" : "standby ended");
}

// none is said as such, since its id is empty
void ConsoleEngineListener::on_audio_device_changed(core::AudioKind kind, const std::string& id)
{
    const std::string what = kind == core::AudioKind::desktop ? "desktop audio" : "microphone";
    print(id.empty() ? what + " off" : "capturing " + what + " from " + id);
}

// says what may go wrong meanwhile
void ConsoleEngineListener::on_encoder_behind_changed(std::optional<core::EncoderBehindCause> cause)
{
    if (!cause) {
        print("the encoder keeps up again");
    } else if (*cause == core::EncoderBehindCause::pc_busy) {
        print("this PC is too busy for the encoder to keep up, so clips may take longer to save");
    } else {
        print("the encoder is too slow for this size and frame rate, so clips may not be saved");
    }
}

// the path and the length of the clip
void ConsoleEngineListener::on_clip_saved(const core::ClipInfo& clip)
{
    print("clip saved: " + path_text(clip.path) + " (" + seconds_text(clip.duration) + ")");
}

// says what went wrong in words
void ConsoleEngineListener::on_clip_save_failed(core::SaveFailure failure)
{
    print("clip not saved: " + failure_text(failure));
}

// says why in words
void ConsoleEngineListener::on_buffer_stopped(core::StopReason reason)
{
    print("replay buffer stopped: " + reason_text(reason));
}

// the path and length, then why in words
void ConsoleEngineListener::on_recording_stopped(const core::RecordingInfo& recording, core::StopReason reason)
{
    print("recording stopped: " + path_text(recording.path) + " (" + seconds_text(recording.duration) + "), " +
          reason_text(reason));
}

// one write per line, so the lines of two threads never interleave
void ConsoleEngineListener::print(const std::string& line)
{
    const std::lock_guard lock{mutex_};
    out_ << line << std::endl;
}

} // namespace sentiment::app
