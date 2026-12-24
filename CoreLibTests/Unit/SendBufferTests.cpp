#include <gtest/gtest.h>
#include "SendBuffer.h"
#include <cstring>

using namespace ServerCore;

TEST(SendBufferTest, CopyAndClose) {
    SendBuffer buffer(8);
    EXPECT_EQ(buffer.Capacity(), 8u);
    EXPECT_EQ(buffer.WriteSize(), 0u);
    ASSERT_TRUE(buffer.CopyData("abc", 3));
    ASSERT_TRUE(buffer.CopyData("de", 2));
    EXPECT_EQ(buffer.FreeSize(), 3u);
    ASSERT_TRUE(buffer.Close(5));
    EXPECT_TRUE(buffer.IsClosed());
    EXPECT_EQ(std::memcmp(buffer.Data(), "abcde", 5), 0);
    EXPECT_EQ(buffer.WritePos(), nullptr);
    EXPECT_FALSE(buffer.CopyData("x", 1));
    EXPECT_FALSE(buffer.Close(5));
}

TEST(SendBufferTest, InvalidOperationsPreserveState) {
    SendBuffer buffer(4);
    EXPECT_FALSE(buffer.CopyData(nullptr, 1));
    EXPECT_FALSE(buffer.CopyData("", 0));
    EXPECT_FALSE(buffer.CopyData("abcde", 5));
    EXPECT_FALSE(buffer.Close(0));
    ASSERT_TRUE(buffer.CopyData("ab", 2));
    EXPECT_FALSE(buffer.Close(1));
    EXPECT_FALSE(buffer.Close(5));
    EXPECT_EQ(buffer.WriteSize(), 2u);
    EXPECT_FALSE(buffer.IsClosed());
}

TEST(SendBufferTest, DirectWrite) {
    SendBuffer buffer(4);
    ASSERT_NE(buffer.WritePos(), nullptr);
    std::memcpy(buffer.WritePos(), "abcd", 4);
    ASSERT_TRUE(buffer.Close(4));
    EXPECT_EQ(std::memcmp(buffer.Data(), "abcd", 4), 0);
}
