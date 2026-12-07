// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <string>

namespace sentiment::platform {

// the event the launcher sets to ask the overlay to finish, which is how it is asked to stop
#ifdef SENTIMENT_DEV_BUILD
inline constexpr const char* kOverlayStopEventName = "Sentiment.Overlay.Stop.Dev";
#else
inline constexpr const char* kOverlayStopEventName = "Sentiment.Overlay.Stop";
#endif

// a named flag that one process raises and another looks at, for a program with no other way to
// be asked something. it is scoped to this user's logon session and gone with its last holder
class NamedEvent {
public:
    // creates the event called name, or opens it if it exists; not raised. throws
    // std::system_error if Windows refuses
    explicit NamedEvent(const std::string& name);

    // closes this handle
    ~NamedEvent();

    NamedEvent(const NamedEvent&) = delete;
    NamedEvent& operator=(const NamedEvent&) = delete;

    // whether it has been raised, without waiting
    bool raised() const;

    // the Windows handle, to wait on together with other things
    void* native_handle() const { return handle_; }

private:
    // opaque OS handle, so this header doesn't need <windows.h>
    void* handle_ = nullptr;
};

// raises the event called name, if some process has made it; false if none has
bool raise_named_event(const std::string& name);

} // namespace sentiment::platform
