// SPDX-License-Identifier: GPL-2.0-or-later

#include "ipc/json_rpc.hpp"

#include <boost/json.hpp>
#include <gtest/gtest.h>

#include <atomic>
#include <cstddef>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace json = boost::json;
using sentiment::ipc::CommandError;
using sentiment::ipc::JsonRpcDispatcher;
using sentiment::ipc::Responder;

namespace {

// dispatcher with commands that cover every way a handler can finish, sync and async
class JsonRpcTest : public ::testing::Test {
protected:
    // registers echo (returns its params), fail (CommandError), crash (any other exception),
    // later (keeps its Responder in pending_ to answer later), drop (discards its Responder) and
    // throw_async (an async command that throws before replying)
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
        dispatcher_.add_async("test.later", [this](const json::value&, Responder responder) {
            pending_.emplace(std::move(responder));
        });
        dispatcher_.add_async("test.drop", [](const json::value&, Responder) {});
        dispatcher_.add_async("test.throw_async", [](const json::value&, Responder) {
            throw CommandError{11004, "a clip save is already running"};
        });
    }

    // handles message and returns the replies sent while handling it
    std::vector<std::string> replies_to(std::string_view message)
    {
        const std::size_t before = replies().size();
        dispatcher_.handle(message, [this](std::string reply) {
            const std::scoped_lock lock{mutex_};
            replies_.push_back(std::move(reply));
        });
        const auto all = replies();
        return {all.begin() + static_cast<std::ptrdiff_t>(before), all.end()};
    }

    // handles message and parses its reply; fails the test unless exactly one reply was sent
    json::value reply_to(std::string_view message)
    {
        const auto sent = replies_to(message);
        if (sent.size() != 1) {
            ADD_FAILURE() << "expected one reply to " << message << ", got " << sent.size();
            return nullptr;
        }
        return json::parse(sent.front());
    }

    // every reply sent so far, including late ones
    std::vector<std::string> replies()
    {
        const std::scoped_lock lock{mutex_};
        return replies_;
    }

    // error code from a reply
    static json::value error_code(const json::value& reply)
    {
        return reply.at("error").at("code");
    }

    JsonRpcDispatcher dispatcher_;
    int calls_ = 0;
    std::mutex mutex_;
    std::vector<std::string> replies_;
    // last, so it is destroyed first: an unanswered one still sends into replies_
    std::optional<Responder> pending_;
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
    EXPECT_TRUE(replies_to(R"({"jsonrpc": "2.0", "method": "test.echo"})").empty());
    EXPECT_EQ(calls_, 1);
}

// guards against: notifications producing error replies the client never asked for
// expected: no reply even when the method is unknown or the command throws
// how: send notifications for a missing method, a failing command and a crashing command
TEST_F(JsonRpcTest, NeverRepliesToFailedNotification)
{
    EXPECT_TRUE(replies_to(R"({"jsonrpc": "2.0", "method": "test.missing"})").empty());
    EXPECT_TRUE(replies_to(R"({"jsonrpc": "2.0", "method": "test.fail"})").empty());
    EXPECT_TRUE(replies_to(R"({"jsonrpc": "2.0", "method": "test.crash"})").empty());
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
    const auto sent = replies_to(R"({"jsonrpc": "2.0", "id": 1, "method": "test.crash"})");
    ASSERT_EQ(sent.size(), 1u);
    EXPECT_EQ(error_code(json::parse(sent.front())), sentiment::ipc::kInternalError);
    EXPECT_EQ(sent.front().find("secret"), std::string::npos) << sent.front();
}

TEST_F(JsonRpcTest, RefusesDuplicateMethod)
{
    EXPECT_THROW(dispatcher_.add("test.echo", [](const json::value& params) { return params; }),
                 std::logic_error);
}

// guards against: an async reply being lost, or sent before the command has its result
// expected: nothing is sent when the command returns; its later result arrives with the right id
// how: keep the Responder, check no reply yet, then answer through it
TEST_F(JsonRpcTest, AsyncCommandRepliesAfterReturning)
{
    EXPECT_TRUE(replies_to(R"({"jsonrpc": "2.0", "id": 7, "method": "test.later"})").empty());
    ASSERT_TRUE(pending_);
    pending_->result("done");
    const auto sent = replies();
    ASSERT_EQ(sent.size(), 1u);
    EXPECT_EQ(json::parse(sent.front()), json::parse(R"({"jsonrpc": "2.0", "id": 7, "result": "done"})"));
}

TEST_F(JsonRpcTest, AsyncCommandErrorReachesClient)
{
    replies_to(R"({"jsonrpc": "2.0", "id": 7, "method": "test.later"})");
    ASSERT_TRUE(pending_);
    pending_->error(11004, "a clip save is already running");
    const auto sent = replies();
    ASSERT_EQ(sent.size(), 1u);
    EXPECT_EQ(json::parse(sent.front()).at("error"),
              json::parse(R"({"code": 11004, "message": "a clip save is already running"})"));
}

// guards against: a client waiting forever on a command that lost its request (an early return,
// a worker that dropped the job)
// expected: once every copy of an unanswered Responder is gone, an internal error is sent
// how: run commands that discard the Responder at once and after keeping it for a while
TEST_F(JsonRpcTest, DroppedResponderRepliesInternalError)
{
    EXPECT_EQ(error_code(reply_to(R"({"jsonrpc": "2.0", "id": 1, "method": "test.drop"})")),
              sentiment::ipc::kInternalError);

    EXPECT_TRUE(replies_to(R"({"jsonrpc": "2.0", "id": 2, "method": "test.later"})").empty());
    pending_.reset();
    const auto sent = replies();
    ASSERT_EQ(sent.size(), 2u);
    EXPECT_EQ(error_code(json::parse(sent.back())), sentiment::ipc::kInternalError);
    EXPECT_EQ(json::parse(sent.back()).at("id"), 2);
}

// guards against: a client getting two replies for one request, which breaks id matching
// expected: only the first reply is sent; later ones and dropping the Responder send nothing
// how: answer twice, then error, then destroy the Responder, and count the replies
TEST_F(JsonRpcTest, SecondReplyIsIgnored)
{
    replies_to(R"({"jsonrpc": "2.0", "id": 1, "method": "test.later"})");
    ASSERT_TRUE(pending_);
    pending_->result(1);
    pending_->result(2);
    pending_->error(10001, "late");
    pending_.reset();
    const auto sent = replies();
    ASSERT_EQ(sent.size(), 1u);
    EXPECT_EQ(json::parse(sent.front()).at("result"), 1);
}

// guards against: two threads both sending a reply, since the first-reply check and the send
// could race
// expected: exactly one reply even when many copies answer at the same moment
// how: start threads that each reply through their own copy, released together; a check-then-set
// race fails it reliably once the gap spans a thread switch, a narrower one may slip through
TEST_F(JsonRpcTest, ConcurrentRepliesSendExactlyOne)
{
    replies_to(R"({"jsonrpc": "2.0", "id": 1, "method": "test.later"})");
    ASSERT_TRUE(pending_);
    std::atomic<bool> go = false;
    {
        std::vector<std::jthread> threads;
        for (int i = 0; i < 8; ++i) {
            threads.emplace_back([&go, copy = *pending_, i] {
                while (!go) {
                    std::this_thread::yield();
                }
                copy.result(i);
            });
        }
        go = true;
    }
    EXPECT_EQ(replies().size(), 1u);
}

// guards against: async commands replying to notifications, which clients can't match
// expected: no reply for a notification, whether the command answers or drops its Responder
// how: send notifications to a command that answers later and to one that drops the Responder
TEST_F(JsonRpcTest, AsyncNotificationNeverReplies)
{
    EXPECT_TRUE(replies_to(R"({"jsonrpc": "2.0", "method": "test.later"})").empty());
    ASSERT_TRUE(pending_);
    pending_->result(1);
    pending_.reset();
    EXPECT_TRUE(replies_to(R"({"jsonrpc": "2.0", "method": "test.drop"})").empty());
    EXPECT_TRUE(replies().empty());
}

TEST_F(JsonRpcTest, ThrowingAsyncCommandRepliesError)
{
    EXPECT_EQ(reply_to(R"({"jsonrpc": "2.0", "id": 1, "method": "test.throw_async"})").at("error"),
              json::parse(R"({"code": 11004, "message": "a clip save is already running"})"));
}

TEST_F(JsonRpcTest, AddAsyncRejectsDuplicateMethod)
{
    EXPECT_THROW(dispatcher_.add_async("test.echo", [](const json::value&, Responder) {}),
                 std::logic_error);
    EXPECT_THROW(dispatcher_.add("test.later", [](const json::value& params) { return params; }),
                 std::logic_error);
}
