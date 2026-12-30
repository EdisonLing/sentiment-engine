// SPDX-License-Identifier: GPL-2.0-or-later

#include "obs/app_audio.hpp"

#include <algorithm>
#include <string_view>
#include <utility>

namespace sentiment::obs {

// the list is kept in the settings meanwhile, so it is there again when the tracks are
std::vector<std::string> app_tracks(const EncoderSettings& settings)
{
    return settings.separate_audio_tracks ? settings.app_audio_tracks : std::vector<std::string>{};
}

// the settings only take names that end in it, in any case
std::string app_track_title(const std::string& program)
{
    constexpr std::string_view kExtension = ".exe";
    return program.substr(0, program.size() - std::min(program.size(), kExtension.size()));
}

// a process can outlive the one that started it, and then counts as started by none
std::optional<std::uint32_t> choose_app_process(const std::vector<platform::ProcessInfo>& processes,
                                                const std::string& program, std::optional<std::uint32_t> current)
{
    std::vector<platform::ProcessInfo> named;
    for (const platform::ProcessInfo& process : processes) {
        if (platform::same_program_name(process.program, program)) {
            named.push_back(process);
        }
    }
    std::optional<std::uint32_t> first;
    for (const platform::ProcessInfo& process : named) {
        const bool started_by_another = std::any_of(named.begin(), named.end(), [&](const platform::ProcessInfo& other) {
            return other.id == process.parent_id && other.id != process.id;
        });
        if (started_by_another) {
            continue;
        }
        if (process.id == current) {
            return current;
        }
        if (!first) {
            first = process.id;
        }
    }
    return first;
}

// step by step from the first process. none is taken twice, as an id can be another process's by now,
// which could even make a circle
std::vector<std::uint32_t> choose_app_processes(const std::vector<platform::ProcessInfo>& processes,
                                                const std::string& program, const std::vector<std::uint32_t>& current)
{
    const std::optional<std::uint32_t> first =
        choose_app_process(processes, program, current.empty() ? std::nullopt : std::optional{current.front()});
    std::vector<std::uint32_t> chosen;
    std::vector<std::uint32_t> step;
    if (first) {
        step.push_back(*first);
    }
    std::vector<std::uint32_t> seen = step;
    for (bool captured = true; !step.empty(); captured = !captured) {
        if (captured) {
            chosen.insert(chosen.end(), step.begin(), step.end());
        }
        std::vector<std::uint32_t> next;
        for (const platform::ProcessInfo& process : processes) {
            if (std::find(step.begin(), step.end(), process.parent_id) != step.end() &&
                std::find(seen.begin(), seen.end(), process.id) == seen.end()) {
                next.push_back(process.id);
                seen.push_back(process.id);
            }
        }
        step = std::move(next);
    }
    return chosen;
}

} // namespace sentiment::obs
