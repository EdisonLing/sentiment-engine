// SPDX-License-Identifier: GPL-2.0-or-later

#include "obs/app_audio.hpp"

#include <algorithm>
#include <cstddef>
#include <string_view>
#include <utility>

namespace sentiment::obs {

// the list is kept in the settings meanwhile, so it is there again when the tracks are
std::vector<std::string> app_tracks(const EncoderSettings& settings)
{
    return settings.separate_audio_tracks ? settings.app_audio_tracks : std::vector<std::string>{};
}

// also while nothing of the programs is recorded, as the tracks of a running output keep their names
const char* desktop_track_title(const EncoderSettings& settings)
{
    return app_tracks(settings).empty() ? "Desktop audio" : "Other desktop audio";
}

// the settings only take names that end in it, in any case
std::string app_track_title(const std::string& program)
{
    constexpr std::string_view kExtension = ".exe";
    return program.substr(0, program.size() - std::min(program.size(), kExtension.size()));
}

// a break starts the count anew
bool SteadyPlayers::look(const std::vector<platform::SoundPlayerProcess>& players, Clock::time_point now)
{
    std::map<std::uint32_t, Clock::time_point> since;
    bool added = false;
    for (const platform::SoundPlayerProcess& player : players) {
        // a process is there once for each device or sound of its own
        if (!player.playing || std::find(ids_.begin(), ids_.end(), player.id) != ids_.end()) {
            continue;
        }
        const auto before = since_.find(player.id);
        const Clock::time_point start = before != since_.end() ? before->second : now;
        if (now - start >= kSteady) {
            ids_.push_back(player.id);
            added = true;
        } else {
            since.emplace(player.id, start);
        }
    }
    since_ = std::move(since);
    return added;
}

// the others are forgotten at the next look
void SteadyPlayers::forget_ended(const std::function<bool(std::uint32_t)>& runs)
{
    std::erase_if(ids_, [&runs](std::uint32_t id) { return !runs(id); });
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

namespace {

// Windows's shell, which started most programs, and is never a game
constexpr std::string_view kShell = "explorer.exe";

// whether the list has it
bool contains(const std::vector<std::uint32_t>& ids, std::uint32_t id)
{
    return std::find(ids.begin(), ids.end(), id) != ids.end();
}

// the processes this one started itself
std::vector<std::uint32_t> started_by(const std::vector<platform::ProcessInfo>& processes, std::uint32_t starter)
{
    std::vector<std::uint32_t> started;
    for (const platform::ProcessInfo& process : processes) {
        if (process.parent_id == starter && process.id != starter) {
            started.push_back(process.id);
        }
    }
    return started;
}

// the processes of one track that has everything below its first process
struct Branch {
    std::vector<std::uint32_t> all;
    std::vector<std::uint32_t> captured;
};

// whether the process isn't captured, because the capture would have one of those that tracks begin at
bool is_given_up(const SoundScene& scene, std::uint32_t id, const std::vector<std::uint32_t>& firsts)
{
    const std::vector<std::uint32_t> started = started_by(scene.processes, id);
    if (std::none_of(started.begin(), started.end(), [&firsts](std::uint32_t other) { return contains(firsts, other); })) {
        return false;
    }
    const auto is_shell = [id](const platform::ProcessInfo& process) {
        return process.id == id && platform::same_program_name(process.program, kShell);
    };
    // the engine's sound must be in no track at all
    return !contains(scene.steady, id) || contains(started, scene.own) ||
           std::any_of(scene.processes.begin(), scene.processes.end(), is_shell);
}

// step by step down from the first process, but not into the branches that begin at the others. every
// second step is captured, as a capture has the next one too
Branch follow_branch(const SoundScene& scene, std::uint32_t first, std::vector<std::uint32_t> others)
{
    // it is among them itself, which only matters in a circle
    std::erase(others, first);
    struct Step {
        std::uint32_t id = 0;
        // whether the capture of the one that started it has its sound
        bool covered = false;
    };
    Branch branch;
    // grows while it is read, the nearest first. none is taken twice, as an id can be another
    // process's by now, which could even make a circle
    std::vector<Step> steps{{first}};
    branch.all.push_back(first);
    for (std::size_t i = 0; i < steps.size(); ++i) {
        const Step step = steps[i];
        const std::vector<std::uint32_t> started = started_by(scene.processes, step.id);
        const bool capture = !step.covered && !is_given_up(scene, step.id, others);
        if (capture) {
            branch.captured.push_back(step.id);
        }
        for (const std::uint32_t id : started) {
            if (!contains(branch.all, id) && !contains(others, id)) {
                steps.push_back({id, capture});
                branch.all.push_back(id);
            }
        }
    }
    return branch;
}

} // namespace

// up from each of them, and no process twice, so that few are asked about and a circle ends
void forget_false_starters(SoundScene& scene,
                           const std::function<bool(std::uint32_t, std::uint32_t)>& started_before)
{
    std::vector<std::uint32_t> ids = scene.players;
    ids.push_back(scene.own);
    for (const platform::ProcessInfo& process : scene.processes) {
        if (std::any_of(scene.programs.begin(), scene.programs.end(), [&process](const std::string& program) {
                return platform::same_program_name(process.program, program);
            })) {
            ids.push_back(process.id);
        }
    }
    const auto find = [&scene](std::uint32_t id) {
        return std::find_if(scene.processes.begin(), scene.processes.end(),
                            [id](const platform::ProcessInfo& process) { return process.id == id; });
    };
    std::vector<std::uint32_t> seen;
    // grows while it is read
    for (std::size_t i = 0; i < ids.size(); ++i) {
        const auto process = find(ids[i]);
        if (process == scene.processes.end() || contains(seen, process->id)) {
            continue;
        }
        seen.push_back(process->id);
        if (find(process->parent_id) == scene.processes.end()) {
            continue;
        }
        if (started_before(process->parent_id, process->id)) {
            ids.push_back(process->parent_id);
        } else {
            process->parent_id = 0;
        }
    }
}

// the first processes of all tracks are known before any is followed, so each stops at the others
SoundPlan plan_sound(const SoundScene& scene)
{
    SoundPlan plan;
    std::vector<std::uint32_t> firsts{scene.own};
    for (std::size_t i = 0; i < scene.programs.size(); ++i) {
        const std::optional<std::uint32_t> before = i < scene.found.size() ? scene.found[i] : std::nullopt;
        std::optional<std::uint32_t> first = choose_app_process(scene.processes, scene.programs[i], before);
        const std::vector<std::uint32_t> of_target =
            scene.target != 0 ? started_by(scene.processes, scene.target) : std::vector<std::uint32_t>{};
        if (first && contains(of_target, *first)) {
            first.reset();
        }
        if (first) {
            firsts.push_back(*first);
        }
        plan.found.push_back(first);
    }

    // not what the engine started: nothing of that plays for the engine, so it's a program like any other
    std::vector<std::uint32_t> taken{scene.own};
    for (const std::optional<std::uint32_t>& first : plan.found) {
        const Branch branch = first ? follow_branch(scene, *first, firsts) : Branch{};
        plan.programs.push_back(branch.captured);
        taken.insert(taken.end(), branch.all.begin(), branch.all.end());
    }

    // the rest that plays
    std::vector<platform::ProcessInfo> players;
    for (const platform::ProcessInfo& process : scene.processes) {
        if (contains(scene.players, process.id) && !contains(taken, process.id) && !is_given_up(scene, process.id, firsts)) {
            players.push_back(process);
        }
    }
    // from the top down: one is captured unless the one that started it is. in a circle, which only ids
    // that were used again can make, none is at the top, so all are looked at together
    while (!players.empty()) {
        std::vector<platform::ProcessInfo> below;
        std::vector<std::uint32_t> level;
        for (const platform::ProcessInfo& player : players) {
            const bool waits = std::any_of(players.begin(), players.end(), [&player](const platform::ProcessInfo& other) {
                return other.id == player.parent_id && other.id != player.id;
            });
            if (waits) {
                below.push_back(player);
            } else {
                level.push_back(player.id);
            }
        }
        if (level.empty()) {
            for (const platform::ProcessInfo& player : below) {
                level.push_back(player.id);
            }
            below.clear();
        }
        for (const platform::ProcessInfo& player : players) {
            if (contains(level, player.id) && !contains(plan.desktop, player.parent_id)) {
                plan.desktop.push_back(player.id);
            }
        }
        players = std::move(below);
    }
    return plan;
}

} // namespace sentiment::obs
