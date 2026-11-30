#pragma once

#include <boost/asio/ip/tcp.hpp>

#include <string>
#include <string_view>

namespace sentiment::ipc {

// reply for one incoming message: "ping" -> "pong"
std::string handle_message(std::string_view message);

// handles one connected client until it disconnects
void run_session(boost::asio::ip::tcp::socket socket);

} // namespace sentiment::ipc
