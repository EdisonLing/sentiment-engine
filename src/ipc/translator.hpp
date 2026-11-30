#pragma once

#include <functional>
#include <string>
#include <string_view>
#include <unordered_map>

namespace sentiment::ipc {

// turns client messages into engine calls and replies
class Translator {
public:
    // registers every command name with its handler
    Translator();

    // handlers capture this, so copying would leave them pointing at the original
    Translator(const Translator&) = delete;
    Translator& operator=(const Translator&) = delete;

    // reply for one client message
    std::string handle(std::string_view message);

private:
    // health check, answers without touching the engine
    std::string handle_ping();

    std::unordered_map<std::string, std::function<std::string()>> commands_;
};

} // namespace sentiment::ipc
