// SPDX-License-Identifier: GPL-2.0-or-later

#include "platform/instance_lock.hpp"

#include <gtest/gtest.h>

#include <windows.h>

#include <string>
#include <thread>

using sentiment::platform::InstanceLock;

namespace {

// lock name unique to this test and process, so tests never collide with each other or a running engine
std::string unique_lock_name()
{
    const auto* test = ::testing::UnitTest::GetInstance()->current_test_info();
    return std::string{"Sentiment.Test."} + test->name() + "." +
           std::to_string(::GetCurrentProcessId());
}

// tries the lock from a separate thread; Windows mutexes are recursive per thread, so a
// second attempt from the same thread would always succeed
bool acquired_from_other_thread(const std::string& name)
{
    bool acquired = false;
    std::jthread{[&] { acquired = InstanceLock{name}.acquired(); }}.join();
    return acquired;
}

} // namespace

TEST(InstanceLock, AcquiresFreeLock)
{
    const InstanceLock lock{unique_lock_name()};
    EXPECT_TRUE(lock.acquired());
}

// guards against: two engines running at once (both would write the discovery file)
// expected: while one owner holds the lock, nobody else gets it
// how: hold the lock here, try it from another thread (same-thread retries always succeed)
TEST(InstanceLock, RefusesLockHeldByAnotherOwner)
{
    const auto name = unique_lock_name();
    const InstanceLock holder{name};
    ASSERT_TRUE(holder.acquired());
    EXPECT_FALSE(acquired_from_other_thread(name));
}

TEST(InstanceLock, AcquiresAfterHolderReleases)
{
    const auto name = unique_lock_name();
    {
        const InstanceLock holder{name};
        ASSERT_TRUE(holder.acquired());
    }
    EXPECT_TRUE(acquired_from_other_thread(name));
}

// guards against: a crashed engine blocking every future start until reboot
// expected: a lock whose holder died without releasing it can be taken (WAIT_ABANDONED)
// how: a thread owns the raw mutex and exits without releasing, then we try the lock
TEST(InstanceLock, AcquiresLockAbandonedByCrashedHolder)
{
    const auto name = unique_lock_name();
    const std::wstring wide_name{L"Local\\" + std::wstring(name.begin(), name.end())};

    // simulate a crash: a thread takes the mutex and exits without releasing it
    HANDLE handle = nullptr;
    std::jthread{[&] {
        handle = ::CreateMutexW(nullptr, TRUE, wide_name.c_str());
    }}.join();
    ASSERT_NE(handle, nullptr);

    const InstanceLock lock{name};
    EXPECT_TRUE(lock.acquired());
    ::CloseHandle(handle);
}
