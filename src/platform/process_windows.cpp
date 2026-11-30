#include "platform/process.hpp"

#include <windows.h>

#include <cstdint>

namespace sentiment::platform {

// asks Windows for this process's id
std::uint32_t current_process_id()
{
    return static_cast<std::uint32_t>(::GetCurrentProcessId());
}

} // namespace sentiment::platform
