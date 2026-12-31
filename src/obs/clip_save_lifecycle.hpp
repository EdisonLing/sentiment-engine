// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "core/engine_types.hpp"
#include "obs/output_lifecycle.hpp"

#include <optional>

namespace sentiment::obs {

// what ends a clip save
struct SaveOutcome {
    // empty when the clip was written
    std::optional<core::SaveFailure> failure;
};

// the rules for one clip save at a time, with no libobs calls and no clock of its own (see
// OutputLifecycle). not thread-safe; the engine guards it with its mutex.
// guarantees: an accepted save ends in exactly one outcome, and a save that never finishes is
// abandoned at its deadline. libobs's saved signal carries no data and saves can't be told apart,
// so a signal that arrives after the abandon is taken for the next save's; the engine keeps that
// window small by not accepting a save while the replay buffer is stopping
class ClipSaveLifecycle {
public:
    // accepts a save that the watchdog abandons at deadline. false while an earlier save hasn't
    // finished
    bool begin_save(Clock::time_point deadline);

    // moves the deadline of the save in progress, if there is one
    void set_deadline(Clock::time_point deadline);

    // libobs reported the clip written. returns the outcome to report, once: empty when no save
    // is in progress
    std::optional<SaveOutcome> on_saved();

    // the save failed for a known reason (e.g. the replay buffer stopped under it). returns the
    // outcome to report, once: empty when no save is in progress
    std::optional<SaveOutcome> on_failed(core::SaveFailure failure);

    // the watchdog: when the save is still not done at its deadline, abandons it and returns the
    // timed_out outcome; empty otherwise
    std::optional<SaveOutcome> expire(Clock::time_point now);

    // when the watchdog must run next, if a save is in progress
    std::optional<Clock::time_point> deadline() const;

    // whether a save was accepted and hasn't ended
    bool saving() const;

private:
    // ends the save with the outcome
    SaveOutcome finish(std::optional<core::SaveFailure> failure);

    std::optional<Clock::time_point> deadline_;
};

} // namespace sentiment::obs
