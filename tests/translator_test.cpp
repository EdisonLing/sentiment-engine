#include "ipc/json_rpc.hpp"
#include "ipc/translator.hpp"

#include <boost/json.hpp>
#include <gtest/gtest.h>

namespace json = boost::json;

TEST(Translator, RepliesPongToPing)
{
    const sentiment::ipc::Translator translator;
    const auto reply = translator.handle(R"({"jsonrpc": "2.0", "id": 1, "method": "engine.ping"})");
    ASSERT_TRUE(reply);
    EXPECT_EQ(json::parse(*reply), json::parse(R"({"jsonrpc": "2.0", "id": 1, "result": "pong"})"));
}

TEST(Translator, RejectsUnknownMethod)
{
    const sentiment::ipc::Translator translator;
    const auto reply = translator.handle(R"({"jsonrpc": "2.0", "id": 1, "method": "engine.missing"})");
    ASSERT_TRUE(reply);
    EXPECT_EQ(json::parse(*reply).at("error").at("code"), sentiment::ipc::kMethodNotFound);
}
