// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "platform/instance_lock.hpp"

#include <deque>
#include <string>
#include <vector>

namespace sentiment::platform {

// the locks a running engine holds: the installed one, and one of a development build, which can run
// beside it
inline constexpr const char* kEngineLockName = "Sentiment.Engine";
inline constexpr const char* kDevEngineLockName = "Sentiment.Engine.Dev";

// for a program that mustn't run while an engine does: takes the locks of every kind of engine, so
// none is running if it gets them, and none can start while it has them
class EngineLocks {
public:
    // tries to take them all without waiting; check acquired() afterwards. the names are for tests
    explicit EngineLocks(const std::vector<std::string>& names = {kEngineLockName, kDevEngineLockName})
    {
        for (const std::string& name : names) {
            locks_.emplace_back(name);
        }
    }

    // whether no engine is running
    bool acquired() const
    {
        for (const InstanceLock& lock : locks_) {
            if (!lock.acquired()) {
                return false;
            }
        }
        return true;
    }

private:
    // locks can't be moved, and a deque never does
    std::deque<InstanceLock> locks_;
};

} // namespace sentiment::platform
