// SPDX-License-Identifier: GPL-2.0-or-later

#include "ipc/translator.hpp"

#include <utility>

namespace sentiment::ipc {

// registers every engine command with the dispatcher
Translator::Translator(std::function<void()> request_shutdown)
    : request_shutdown_{std::move(request_shutdown)}
{
    dispatcher_.add("engine.ping", [this](const boost::json::value& params) {
        return handle_ping(params);
    });
    dispatcher_.add("engine.shutdown", [this](const boost::json::value& params) {
        return handle_shutdown(params);
    });
}

// the dispatcher handles parsing, validation and errors
void Translator::handle(std::string_view message, std::function<void(std::string)> reply) const
{
    dispatcher_.handle(message, std::move(reply));
}

// health check, answers without touching the engine; takes no params
boost::json::value Translator::handle_ping(const boost::json::value& /*params*/)
{
    return "pong";
}

// the shutdown only starts here; the reply is queued before any client is closed, so it arrives
boost::json::value Translator::handle_shutdown(const boost::json::value& /*params*/)
{
    request_shutdown_();
    return nullptr;
}

} // namespace sentiment::ipc
