#include <gtest/gtest.h>
#include "Session.h"
#include "SocketUtils.h"
#include <stdexcept>

using namespace ServerCore;

class SessionPoolTest : public ::testing::Test
{
protected:
    bool initialized=false;
    void SetUp() override { initialized=SocketUtils::Init(); ASSERT_TRUE(initialized); }
    void TearDown() override { if(initialized) EXPECT_TRUE(SocketUtils::Clear()); }
};

TEST_F(SessionPoolTest, FactoryCreatesInactiveSession)
{
    SessionPool pool;
    auto result=pool.Acquire([] { return std::make_shared<Session>(); });

    ASSERT_NE(result.session, nullptr);
    EXPECT_TRUE(result.isNew);
    EXPECT_EQ(result.session->GetSessionState(), SessionState::Inactive);
    EXPECT_EQ(pool.Size(), 0u);
    EXPECT_TRUE(pool.Shutdown().empty());
}

TEST_F(SessionPoolTest, NullAndThrowingFactory)
{
    SessionPool pool;

    EXPECT_EQ(pool.Acquire({}).session, nullptr);
    EXPECT_EQ(pool.Acquire([] { return SessionRef{}; }).session, nullptr);
    EXPECT_THROW(pool.Acquire([]() -> SessionRef { throw std::runtime_error("factory"); }), std::runtime_error);
    EXPECT_FALSE(pool.Return(nullptr));
    EXPECT_TRUE(pool.Shutdown().empty());
}

TEST_F(SessionPoolTest, ShutdownRejectsAcquire)
{
    SessionPool pool; pool.Shutdown();
    bool called=false;

    EXPECT_EQ(pool.Acquire([&] { called=true; return std::make_shared<Session>(); }).session, nullptr);
    EXPECT_FALSE(called); EXPECT_TRUE(pool.IsClosed()); EXPECT_TRUE(pool.Shutdown().empty());
}
