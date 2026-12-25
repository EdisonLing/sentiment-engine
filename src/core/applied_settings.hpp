// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <string>
#include <vector>

namespace sentiment::core {

// a setting that changed and couldn't be used
struct SettingProblem {
    // its key in the settings file; empty for a problem of the replay buffer as a whole
    std::string key;
    // what is wrong, safe to show the user
    std::string problem;

    bool operator==(const SettingProblem&) const = default;
};

// what became of the settings that changed, by their keys in the settings file
struct AppliedSettings {
    // in use now
    std::vector<std::string> applied;
    // in use once the recording that is running has ended
    std::vector<std::string> waiting;
    // read only when the engine starts
    std::vector<std::string> needs_restart;
    // not in use, or in use with something wrong
    std::vector<SettingProblem> problems;
    // the replay buffer started over for them, so the footage it had is gone
    bool buffer_restarted = false;

    // whether nothing changed
    bool empty() const { return applied.empty() && waiting.empty() && needs_restart.empty() && problems.empty(); }

    bool operator==(const AppliedSettings&) const = default;
};

} // namespace sentiment::core
