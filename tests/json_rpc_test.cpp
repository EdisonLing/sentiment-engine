#include "ipc/json_rpc.hpp"

#include <boost/json.hpp>
#include <gtest/gtest.h>

#include <stdexcept>
#include <string>
#include <string_view>

namespace json = boost::json;
using sentiment::ipc::CommandError;
using sentiment::ipc::JsonRpcDispatcher;

namespace {

// dispatcher with commands that cover every way a handler can finish
class JsonRpcTest : public ::testing::Test {
protected:
    // registers echo (returns its params), fail (CommandError) and crash (any other exception)
    void SetUp() override
    {
        dispatcher_.add("test.echo", [this](const json::value& params) {
            ++calls_;
            return params;
        });
        dispatcher_.add("test.fail", [](const json::value&) -> json::value {
            throw CommandError{10001, "engine is busy"};
        });
        dispatcher_.add("test.crash", [this](const json::value&) -> json::value {
            ++calls_;
            throw std::runtime_error{"secret internal detail"};
        });
    }

    // handles message and parses the reply; fails the test if there is no reply
    json::value reply_to(std::string_view message)
    {
        const auto reply = dispatcher_.handle(message);
        if (!reply) {
            ADD_FAILURE() << "expected a reply to " << message;
            return nullptr;
        }
        return json::parse(*reply);
    }

    // error code from a reply
    static json::value error_code(const json::value& reply)
    {
        return reply.at("error").at("code");
    }

    JsonRpcDispatcher dispatcher_;
    int calls_ = 0;
};

} // namespace

TEST_F(JsonRpcTest, ReturnsResultForRequest)
{
    EXPECT_EQ(reply_to(R"({"jsonrpc": "2.0", "id": 1, "method": "test.echo", "params": {"a": 1}})"),
              json::parse(R"({"jsonrpc": "2.0", "id": 1, "result": {"a": 1}})"));
}

TEST_F(JsonRpcTest, AcceptsArrayParams)
{
    EXPECT_EQ(reply_to(R"({"jsonrpc": "2.0", "id": 1, "method": "test.echo", "params": [1, 2]})")
                  .at("result"),
              json::parse("[1, 2]"));
}

TEST_F(JsonRpcTest, PassesNullWhenParamsAbsent)
{
    EXPECT_TRUE(reply_to(R"({"jsonrpc": "2.0", "id": 1, "method": "test.echo"})").at("result").is_null());
}

// guards against: replies the client can't match to its request because the id changed type or value
// expected: the id comes back exactly as sent, for every allowed kind of id
// how: send string, negative, huge unsigned and fractional ids and compare each echoed id
TEST_F(JsonRpcTest, EchoesIdExactly)
{
    for (const std::string id : {R"("abc")", "7", "-3", "18446744073709551615", "1.5"}) {
        const auto reply = reply_to(R"({"jsonrpc": "2.0", "method": "test.echo", "id": )" + id + "}");
        EXPECT_EQ(reply.at("id"), json::parse(id)) << id;
    }
}

// guards against: treating "id": null like a missing id, which would silently drop the reply
// expected: a request with id null is a normal request and gets a reply with id null
// how: send id null and check a result comes back
TEST_F(JsonRpcTest, RepliesToNullId)
{
    const auto reply = reply_to(R"({"jsonrpc": "2.0", "id": null, "method": "test.echo"})");
    EXPECT_TRUE(reply.at("id").is_null());
    EXPECT_TRUE(reply.as_object().contains("result"));
}

// guards against: replying to notifications, which clients don't expect and can't match
// expected: a valid request without an id runs but gets no reply
// how: send one without an id and check the command ran and nothing came back
TEST_F(JsonRpcTest, RunsNotificationWithoutReplying)
{
    EXPECT_FALSE(dispatcher_.handle(R"({"jsonrpc": "2.0", "method": "test.echo"})"));
    EXPECT_EQ(calls_, 1);
}

// guards against: notifications producing error replies the client never asked for
// expected: no reply even when the method is unknown or the command throws
// how: send notifications for a missing method, a failing command and a crashing command
TEST_F(JsonRpcTest, NeverRepliesToFailedNotification)
{
    EXPECT_FALSE(dispatcher_.handle(R"({"jsonrpc": "2.0", "method": "test.missing"})"));
    EXPECT_FALSE(dispatcher_.handle(R"({"jsonrpc": "2.0", "method": "test.fail"})"));
    EXPECT_FALSE(dispatcher_.handle(R"({"jsonrpc": "2.0", "method": "test.crash"})"));
}

TEST_F(JsonRpcTest, ReturnsParseErrorForInvalidJson)
{
    const auto reply = reply_to(R"({"jsonrpc": "2.0", "method")");
    EXPECT_EQ(error_code(reply), sentiment::ipc::kParseError);
    EXPECT_TRUE(reply.at("id").is_null());
}

TEST_F(JsonRpcTest, RejectsBatchRequests)
{
    for (const std::string_view batch : {"[]", R"([{"jsonrpc": "2.0", "id": 1, "method": "test.echo"}])"}) {
        const auto reply = reply_to(batch);
        EXPECT_EQ(error_code(reply), sentiment::ipc::kInvalidRequest) << batch;
        EXPECT_TRUE(reply.at("id").is_null()) << batch;
    }
}

TEST_F(JsonRpcTest, RejectsNonObjectMessage)
{
    EXPECT_EQ(error_code(reply_to("5")), sentiment::ipc::kInvalidRequest);
    EXPECT_EQ(error_code(reply_to(R"("engine.ping")")), sentiment::ipc::kInvalidRequest);
}

// guards against: an invalid message without an id being mistaken for a notification and ignored
// expected: invalid requests always get an error reply, with id null when they had no id
// how: send objects missing the required members and no id
TEST_F(JsonRpcTest, RepliesToInvalidRequestWithoutId)
{
    for (const std::string_view message : {R"({"jsonrpc": "2.0"})", R"({"foo": "boo"})"}) {
        const auto reply = reply_to(message);
        EXPECT_EQ(error_code(reply), sentiment::ipc::kInvalidRequest) << message;
        EXPECT_TRUE(reply.at("id").is_null()) << message;
    }
}

TEST_F(JsonRpcTest, RejectsWrongProtocolVersion)
{
    for (const std::string_view message : {R"({"jsonrpc": "1.0", "id": 4, "method": "test.echo"})",
                                           R"({"jsonrpc": 2.0, "id": 4, "method": "test.echo"})",
                                           R"({"id": 4, "method": "test.echo"})"}) {
        const auto reply = reply_to(message);
        EXPECT_EQ(error_code(reply), sentiment::ipc::kInvalidRequest) << message;
        EXPECT_EQ(reply.at("id"), 4) << message;
    }
}

TEST_F(JsonRpcTest, RejectsNonStringMethod)
{
    const auto reply = reply_to(R"({"jsonrpc": "2.0", "id": 4, "method": 5})");
    EXPECT_EQ(error_code(reply), sentiment::ipc::kInvalidRequest);
    EXPECT_EQ(reply.at("id"), 4);
}

TEST_F(JsonRpcTest, RejectsScalarParams)
{
    const auto reply = reply_to(R"({"jsonrpc": "2.0", "id": 4, "method": "test.echo", "params": 5})");
    EXPECT_EQ(error_code(reply), sentiment::ipc::kInvalidRequest);
    EXPECT_EQ(calls_, 0);
}

// guards against: echoing back an id the spec forbids, or crashing on one
// expected: object, array and boolean ids are invalid requests answered with id null
// how: send each forbidden id type
TEST_F(JsonRpcTest, RejectsInvalidIdType)
{
    for (const std::string id : {"{}", "[1]", "true"}) {
        const auto reply = reply_to(R"({"jsonrpc": "2.0", "method": "test.echo", "id": )" + id + "}");
        EXPECT_EQ(error_code(reply), sentiment::ipc::kInvalidRequest) << id;
        EXPECT_TRUE(reply.at("id").is_null()) << id;
    }
    EXPECT_EQ(calls_, 0);
}

TEST_F(JsonRpcTest, ReturnsMethodNotFound)
{
    const auto reply = reply_to(R"({"jsonrpc": "2.0", "id": "x", "method": "test.missing"})");
    EXPECT_EQ(error_code(reply), sentiment::ipc::kMethodNotFound);
    EXPECT_EQ(reply.at("id"), "x");
}

TEST_F(JsonRpcTest, ReturnsCommandErrorCodeAndMessage)
{
    const auto reply = reply_to(R"({"jsonrpc": "2.0", "id": 1, "method": "test.fail"})");
    EXPECT_EQ(reply.at("error"), json::parse(R"({"code": 10001, "message": "engine is busy"})"));
}

// guards against: exception text (paths, internals) leaking to the client
// expected: an unexpected exception becomes a generic internal error
// how: run a command that throws std::runtime_error and check its text is not in the reply
TEST_F(JsonRpcTest, HidesUnexpectedExceptionDetails)
{
    const auto reply = dispatcher_.handle(R"({"jsonrpc": "2.0", "id": 1, "method": "test.crash"})");
    ASSERT_TRUE(reply);
    EXPECT_EQ(error_code(json::parse(*reply)), sentiment::ipc::kInternalError);
    EXPECT_EQ(reply->find("secret"), std::string::npos) << *reply;
}

TEST_F(JsonRpcTest, RefusesDuplicateMethod)
{
    EXPECT_THROW(dispatcher_.add("test.echo", [](const json::value& params) { return params; }),
                 std::logic_error);
}
