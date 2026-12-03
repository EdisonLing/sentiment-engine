// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "core/engine.hpp"
#include "core/engine_listener.hpp"

namespace sentiment::core {

// gives an engine a listener for as long as this lives, then hands it another one, so a listener
// that is about to be destroyed (also by an exception) is never left with the engine. declare it
// after the listener it sets
class ScopedListener {
public:
    // sets listener now; afterwards is set on destruction and must outlive this
    ScopedListener(Engine& engine, EngineListener& listener, EngineListener* afterwards)
        : engine_{engine}
        , afterwards_{afterwards}
    {
        engine_.set_listener(&listener);
    }

    // waits, as set_listener does, until no callback to the old listener is running
    ~ScopedListener() { engine_.set_listener(afterwards_); }

    ScopedListener(const ScopedListener&) = delete;
    ScopedListener& operator=(const ScopedListener&) = delete;

private:
    Engine& engine_;
    EngineListener* afterwards_;
};

} // namespace sentiment::core
