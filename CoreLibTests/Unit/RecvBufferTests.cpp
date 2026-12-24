#include <gtest/gtest.h>

#include "RecvBuffer.h"

using namespace ServerCore;

TEST(RecvBufferTest, InitialState)
{
    constexpr int BufferSize = 1024;

    RecvBuffer buffer(BufferSize);

    EXPECT_EQ(buffer.DataSize(), 0);
    EXPECT_EQ(buffer.FreeSize(), BufferSize);
    EXPECT_EQ(buffer.Capacity(), BufferSize);
}

TEST(RecvBufferTest, WriteAndRead)
{
    RecvBuffer buffer(1024);

    ASSERT_TRUE(buffer.OnWrite(100));

    EXPECT_EQ(buffer.DataSize(), 100);
    EXPECT_EQ(buffer.FreeSize(), 924);

    ASSERT_TRUE(buffer.OnRead(40));

    EXPECT_EQ(buffer.DataSize(), 60);
}

TEST(RecvBufferTest, Reset)
{
    RecvBuffer buffer(1024);

    ASSERT_TRUE(buffer.OnWrite(100));
    ASSERT_TRUE(buffer.OnRead(40));

    buffer.Reset();

    EXPECT_EQ(buffer.DataSize(), 0);
    EXPECT_EQ(buffer.FreeSize(), 1024);
}