#include "ipc/translator.hpp"

namespace sentiment::ipc {

// registers every engine command with the dispatcher
Translator::Translator()
{
    dispatcher_.add("engine.ping", [this](const boost::json::value& params) {
        return handle_ping(params);
    });
}

// the dispatcher handles parsing, validation and errors
std::optional<std::string> Translator::handle(std::string_view message) const
{
    return dispatcher_.handle(message);
}

// health check, answers without touching the engine; takes no params
boost::json::value Translator::handle_ping(const boost::json::value& /*params*/)
{
    return "pong";
}

} // namespace sentiment::ipc
