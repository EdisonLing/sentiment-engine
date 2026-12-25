// SPDX-License-Identifier: GPL-2.0-or-later

#include "platform/sound_player.hpp"

#include <windows.h>

#include <mmsystem.h>

#include <utility>

namespace sentiment::platform {

SoundPlayer::SoundPlayer(std::vector<std::byte> wav)
    : wav_{std::move(wav)}
{
}

// Windows reads the sound from our memory while it plays, so it must stop first
SoundPlayer::~SoundPlayer()
{
    ::PlaySoundW(nullptr, nullptr, 0);
}

// without SND_NODEFAULT Windows would play its own alert for a sound it can't play
void SoundPlayer::play()
{
    ::PlaySoundW(reinterpret_cast<const wchar_t*>(wav_.data()), nullptr, SND_MEMORY | SND_ASYNC | SND_NODEFAULT);
}

} // namespace sentiment::platform
