// SPDX-License-Identifier: GPL-2.0-or-later

#include "obs/clip_save_lifecycle.hpp"

namespace sentiment::obs {

// idle -> saving
bool ClipSaveLifecycle::begin_save(Clock::time_point deadline)
{
    if (deadline_) {
        return false;
    }
    deadline_ = deadline;
    return true;
}

// nothing to move when idle
void ClipSaveLifecycle::set_deadline(Clock::time_point deadline)
{
    if (deadline_) {
        deadline_ = deadline;
    }
}

// saving -> idle, with a clip
std::optional<SaveOutcome> ClipSaveLifecycle::on_saved()
{
    if (!deadline_) {
        return std::nullopt;
    }
    return finish(std::nullopt);
}

// saving -> idle, without a clip
std::optional<SaveOutcome> ClipSaveLifecycle::on_failed(core::SaveFailure failure)
{
    if (!deadline_) {
        return std::nullopt;
    }
    return finish(failure);
}

// saving -> idle once the deadline has passed
std::optional<SaveOutcome> ClipSaveLifecycle::expire(Clock::time_point now)
{
    if (!deadline_ || now < *deadline_) {
        return std::nullopt;
    }
    return finish(core::SaveFailure::timed_out);
}

// when the watchdog runs next
std::optional<Clock::time_point> ClipSaveLifecycle::deadline() const
{
    return deadline_;
}

// whether a save is in progress
bool ClipSaveLifecycle::saving() const
{
    return deadline_.has_value();
}

// back to idle
SaveOutcome ClipSaveLifecycle::finish(std::optional<core::SaveFailure> failure)
{
    deadline_.reset();
    return SaveOutcome{failure};
}

} // namespace sentiment::obs
