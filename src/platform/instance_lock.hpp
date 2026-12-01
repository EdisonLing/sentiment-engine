// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <string>

namespace sentiment::platform {

// named lock only one process can hold at a time; the OS releases it when the holder
// is destroyed or its process exits, even on a crash, so it can never go stale
class InstanceLock {
public:
    // tries to take the lock called name without waiting; check acquired() afterwards
    explicit InstanceLock(const std::string& name);

    // releases the lock if held; must run on the thread that constructed it
    ~InstanceLock();

    InstanceLock(const InstanceLock&) = delete;
    InstanceLock& operator=(const InstanceLock&) = delete;

    // true if this object holds the lock
    bool acquired() const;

private:
    // opaque OS handle, so this header doesn't need <windows.h>
    void* handle_ = nullptr;
    bool acquired_ = false;
};

} // namespace sentiment::platform
