// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "core/engine_types.hpp"

#include <cstddef>
#include <filesystem>

namespace sentiment::obs {

// the clips (.mp4 and .m4a files) in the folder itself, newest first: at most limit of them after
// leaving out the first offset, and how many there are in all. only the clips returned are opened,
// to read their length. a folder that isn't there holds none; throws
// std::filesystem::filesystem_error if it can't be read
core::ClipPage list_clips(const std::filesystem::path& folder, std::size_t limit, std::size_t offset);

} // namespace sentiment::obs
