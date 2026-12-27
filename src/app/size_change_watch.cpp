// SPDX-License-Identifier: GPL-2.0-or-later

#include "app/size_change_watch.hpp"

namespace sentiment::app {

// no other size was seen yet
SizeChangeWatch::SizeChangeWatch(std::chrono::milliseconds settle_time)
    : settle_time_{settle_time}
{
}

// the time starts over with every other size, and is forgotten when the one in use is back
bool SizeChangeWatch::look(const core::PictureSize& seen, const core::PictureSize& in_use, Clock::time_point now)
{
    if (seen == in_use) {
        changed_.reset();
        return false;
    }
    if (changed_ != seen) {
        changed_ = seen;
        changed_since_ = now;
    }
    return now - changed_since_ >= settle_time_;
}

} // namespace sentiment::app
