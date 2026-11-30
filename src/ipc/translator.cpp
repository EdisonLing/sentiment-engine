#include "ipc/translator.hpp"

namespace sentiment::ipc {

// registers every command name with its handler
Translator::Translator()
{
    commands_.emplace("ping", [this] { return handle_ping(); });
}

// looks up the command and runs its handler; unknown commands get an error
std::string Translator::handle(std::string_view message)
{
    const auto it = commands_.find(std::string{message});
    if (it == commands_.end()) {
        return "error: unknown command";
    }
    return it->second();
}

// health check, answers without touching the engine
std::string Translator::handle_ping()
{
    return "pong";
}

} // namespace sentiment::ipc
