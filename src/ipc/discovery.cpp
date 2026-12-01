// SPDX-License-Identifier: GPL-2.0-or-later

#include "ipc/discovery.hpp"

#include "platform/filesystem.hpp"

#include <boost/json.hpp>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <system_error>
#include <utility>

namespace json = boost::json;

namespace sentiment::ipc {

// converts DiscoveryInfo to json; boost::json::value_from finds it through argument lookup
static void tag_invoke(json::value_from_tag, json::value& value, const DiscoveryInfo& info)
{
    value = {
        {"port", info.port},
        {"token", info.token},
        {"pid", info.pid},
        {"protocol", info.protocol},
    };
}

// converts json to DiscoveryInfo; throws on missing keys, wrong types or out-of-range numbers
static DiscoveryInfo tag_invoke(json::value_to_tag<DiscoveryInfo>, const json::value& value)
{
    const json::object& object = value.as_object();
    return DiscoveryInfo{
        .port = json::value_to<std::uint16_t>(object.at("port")),
        .token = json::value_to<std::string>(object.at("token")),
        .pid = json::value_to<std::uint32_t>(object.at("pid")),
        .protocol = json::value_to<int>(object.at("protocol")),
    };
}

namespace {

// writes text to a new file, throwing if any byte fails to reach it
void write_text(const std::filesystem::path& path, const std::string& text)
{
    std::ofstream file{path, std::ios::binary | std::ios::trunc};
    file.write(text.data(), static_cast<std::streamsize>(text.size()));
    file.close();
    if (!file) {
        throw std::filesystem::filesystem_error{"cannot write file", path,
                                                std::make_error_code(std::errc::io_error)};
    }
}

} // namespace

// dev and release engines use separate files, so a dev engine never hides an installed one
std::filesystem::path default_discovery_path()
{
#ifdef SENTIMENT_DEV_BUILD
    constexpr const char* kFileName = "engine-dev.json";
#else
    constexpr const char* kFileName = "engine.json";
#endif
    return platform::local_app_data_dir() / "Sentiment" / kFileName;
}

// parses the whole file as json, then maps it onto DiscoveryInfo
DiscoveryInfo read_discovery_file(const std::filesystem::path& path)
{
    std::ifstream file{path, std::ios::binary};
    if (!file) {
        throw std::filesystem::filesystem_error{
            "cannot open discovery file", path,
            std::make_error_code(std::errc::no_such_file_or_directory)};
    }
    const std::string text{std::istreambuf_iterator<char>{file}, {}};
    return json::value_to<DiscoveryInfo>(json::parse(text));
}

// writes a temp file beside the target, then swaps it in so readers never see a partial file
DiscoveryFile::DiscoveryFile(std::filesystem::path path, const DiscoveryInfo& info)
    : path_{std::move(path)}
{
    std::filesystem::create_directories(path_.parent_path());

    // the same folder keeps the swap atomic; the pid keeps temp names unique per process
    std::filesystem::path temp = path_;
    temp += "." + std::to_string(info.pid) + ".tmp";
    try {
        write_text(temp, json::serialize(json::value_from(info)));
        platform::replace_file(temp, path_);
    } catch (...) {
        std::error_code ignored;
        std::filesystem::remove(temp, ignored);
        throw;
    }
}

// a failed removal (e.g. already deleted) leaves nothing useful to do, so errors are ignored
DiscoveryFile::~DiscoveryFile()
{
    std::error_code ignored;
    std::filesystem::remove(path_, ignored);
}

// where the file was written
const std::filesystem::path& DiscoveryFile::path() const
{
    return path_;
}

} // namespace sentiment::ipc
