#include "ipc/translator.hpp"

#include <gtest/gtest.h>

TEST(Translator, RepliesPongToPing)
{
    sentiment::ipc::Translator translator;
    EXPECT_EQ(translator.handle("ping"), "pong");
}

TEST(Translator, RejectsUnknownCommand)
{
    sentiment::ipc::Translator translator;
    EXPECT_EQ(translator.handle("hello"), "error: unknown command");
}

TEST(Translator, RejectsEmptyMessage)
{
    sentiment::ipc::Translator translator;
    EXPECT_EQ(translator.handle(""), "error: unknown command");
}
