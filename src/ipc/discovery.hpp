// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <cstdint>
#include <filesystem>
#include <string>

namespace sentiment::ipc {

// what a client needs to find and authenticate with a running engine
struct DiscoveryInfo {
    std::uint16_t port = 0;
    std::string token;
    std::uint32_t pid = 0;
    int protocol = 0;

    bool operator==(const DiscoveryInfo&) const = default;
};

// where this build's engine publishes its discovery file: %LOCALAPPDATA%\Sentiment\engine-dev.json
// for dev builds, engine.json otherwise; the engine and sentiment-ctl both use it
std::filesystem::path default_discovery_path();

// reads a discovery file; throws a std::exception if it is missing, malformed or out of range
DiscoveryInfo read_discovery_file(const std::filesystem::path& path);

// publishes DiscoveryInfo at a path for as long as this object lives
class DiscoveryFile {
public:
    // writes info to path atomically, creating missing folders and replacing a stale file
    DiscoveryFile(std::filesystem::path path, const DiscoveryInfo& info);

    // deletes the file so clients stop finding an engine that is gone; never throws
    ~DiscoveryFile();

    DiscoveryFile(const DiscoveryFile&) = delete;
    DiscoveryFile& operator=(const DiscoveryFile&) = delete;

    // where the file was written
    const std::filesystem::path& path() const;

private:
    std::filesystem::path path_;
};

} // namespace sentiment::ipc
