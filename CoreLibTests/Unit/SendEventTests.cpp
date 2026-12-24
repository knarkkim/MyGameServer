#include <gtest/gtest.h>
#include "IocpEvent.h"
#include "SendBuffer.h"
#include <array>
using namespace ServerCore;
namespace {
    SendBufferRef Buffer(uint size) {
        auto b = std::make_shared<SendBuffer>(size);
        if (!b->Close(size)) std::terminate();
        return b;
    }
}

TEST(SendEventTest, PartialCompletion)
{
    SendEvent event(3);
    auto a=Buffer(100), b=Buffer(200), c=Buffer(300);
    event.AddBuffer(a); event.AddBuffer(b); event.AddBuffer(c);
    std::array<WSABUF,3> ws{}; DWORD count=0;
    ASSERT_TRUE(event.ProcessSend(150));
    ASSERT_TRUE(event.BuildWsabufs(ws.data(), ws.size(), count));
    ASSERT_EQ(count, 2u);
    EXPECT_EQ(ws[0].len, 150u);
    EXPECT_EQ(static_cast<const void*>(ws[0].buf), static_cast<const void*>(b->Data()+50));
    EXPECT_EQ(ws[1].len, 300u);
    ASSERT_TRUE(event.ProcessSend(450));
    EXPECT_TRUE(event.IsBuffersEmpty());
}

TEST(SendEventTest, InvalidCompletionPreservesOffsets)
{
    SendEvent event(1); auto b=Buffer(100); event.AddBuffer(b);
    EXPECT_FALSE(event.ProcessSend(0)); EXPECT_FALSE(event.ProcessSend(-1)); EXPECT_FALSE(event.ProcessSend(101));
    WSABUF ws{}; DWORD count=0;
    EXPECT_FALSE(event.BuildWsabufs(&ws, 0, count));
    ASSERT_TRUE(event.BuildWsabufs(&ws, 1, count));
    EXPECT_EQ(ws.len, 100u);
    EXPECT_EQ(static_cast<const void*>(ws.buf), static_cast<const void*>(b->Data()));
}

TEST(SendEventTest, SharedBufferHasIndependentOffsets)
{
    SendEvent first(1), second(1); auto b=Buffer(100);
    first.AddBuffer(b); second.AddBuffer(b);
    ASSERT_TRUE(first.ProcessSend(40));
    WSABUF ws{}; DWORD count=0;
    ASSERT_TRUE(first.BuildWsabufs(&ws, 1, count)); EXPECT_EQ(ws.len, 60u);
    ASSERT_TRUE(second.BuildWsabufs(&ws, 1, count)); EXPECT_EQ(ws.len, 100u);
    EXPECT_EQ(b->WriteSize(), 100u);
}
