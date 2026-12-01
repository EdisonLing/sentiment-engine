// SPDX-License-Identifier: GPL-2.0-or-later

#include "ipc/json_rpc.hpp"
#include "ipc/translator.hpp"

#include <boost/json.hpp>
#include <gtest/gtest.h>

#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace json = boost::json;

namespace {

// translator whose shutdown requests are counted instead of acted on
class TranslatorTest : public ::testing::Test {
protected:
    // handles message and returns its reply, or nullopt if none was sent while handling it; the
    // translator's commands all answer at once
    std::optional<std::string> reply_to(std::string_view message) const
    {
        std::optional<std::string> reply;
        translator_.handle(message, [&reply](std::string sent) { reply = std::move(sent); });
        return reply;
    }

    int shutdown_requests_ = 0;
    const sentiment::ipc::Translator translator_{[this] { ++shutdown_requests_; }};
};

} // namespace

TEST_F(TranslatorTest, RepliesPongToPing)
{
    const auto reply = reply_to(R"({"jsonrpc": "2.0", "id": 1, "method": "engine.ping"})");
    ASSERT_TRUE(reply);
    EXPECT_EQ(json::parse(*reply), json::parse(R"({"jsonrpc": "2.0", "id": 1, "result": "pong"})"));
    EXPECT_EQ(shutdown_requests_, 0);
}

TEST_F(TranslatorTest, RejectsUnknownMethod)
{
    const auto reply = reply_to(R"({"jsonrpc": "2.0", "id": 1, "method": "engine.missing"})");
    ASSERT_TRUE(reply);
    EXPECT_EQ(json::parse(*reply).at("error").at("code"), sentiment::ipc::kMethodNotFound);
}

// guards against: shutdown being acknowledged without actually starting
// expected: engine.shutdown replies with a null result and requests the shutdown exactly once
// how: send the command and count calls to the injected shutdown callback
TEST_F(TranslatorTest, ShutdownRepliesAndRequestsShutdown)
{
    const auto reply = reply_to(R"({"jsonrpc": "2.0", "id": 1, "method": "engine.shutdown"})");
    ASSERT_TRUE(reply);
    EXPECT_EQ(json::parse(*reply), json::parse(R"({"jsonrpc": "2.0", "id": 1, "result": null})"));
    EXPECT_EQ(shutdown_requests_, 1);
}
