#pragma once

#include <cstdint>

namespace sentiment::platform {

// id the OS gave this process; lets clients check whether the engine in a discovery file is alive
std::uint32_t current_process_id();

} // namespace sentiment::platform
