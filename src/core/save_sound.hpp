// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

namespace sentiment::core {

// the sound played when a clip was saved
enum class SaveSound {
    off,
    // two rising notes
    chime,
    // one short low blip
    pop,
    // one note that rings out
    bell,
    // two quick clicks, the second one higher, like a camera
    shutter,
};

} // namespace sentiment::core
