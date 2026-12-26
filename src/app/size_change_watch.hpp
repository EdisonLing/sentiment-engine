// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "core/picture_size.hpp"

#include <chrono>
#include <optional>

namespace sentiment::app {

// decides from regular looks at a monitor's size when a changed size is there to stay. a game in
// exclusive full screen changes the size and changes it back whenever it loses the focus, and using
// every one of those sizes would drop the footage each time. pure logic, no threads
class SizeChangeWatch {
public:
    using Clock = std::chrono::steady_clock;

    // a size counts once it was seen for this long
    explicit SizeChangeWatch(std::chrono::milliseconds settle_time);

    // whether to go from the size in use to the one seen at this time
    bool look(const core::PictureSize& seen, const core::PictureSize& in_use, Clock::time_point now);

private:
    std::chrono::milliseconds settle_time_;
    // the size that isn't in use, and since when it has been seen; empty while the one in use is seen
    std::optional<core::PictureSize> changed_;
    Clock::time_point changed_since_;
};

} // namespace sentiment::app
