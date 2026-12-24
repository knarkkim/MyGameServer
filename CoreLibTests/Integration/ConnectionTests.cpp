#include "Common/TestServer.h"

#include <barrier>
#include <future>

namespace CoreTests
{
    TEST_F(TestServer, ConnectAndDisconnect) {
        TcpClient client;
        ASSERT_TRUE(client.Connect(port));
        ASSERT_TRUE(observations->Wait([&]{return observations->connections.size()==1;}));
        client.Close();
        ASSERT_TRUE(observations->Wait([&]{return observations->disconnected>=1;}));
    }

    TEST_F(TestServer, SecondListenerOnSamePortFailsToStart) {
        auto second = std::make_shared<ServerService>(NetAddress(L"127.0.0.1", port), core,
            [o = observations] { return std::make_shared<TestSession>(o); }, ServerServiceOptions{.AcceptCount = 1});
        EXPECT_FALSE(second->Start());
        second->CloseService();

        // 실패한 두 번째 시작이 기존 Listener의 수신에 영향을 주지 않는다.
        TcpClient client;
        ASSERT_TRUE(client.Connect(port));
        ASSERT_TRUE(observations->Wait([&]{return observations->connections.size()==1;}));
    }

    class ConnectionLimitTest : public TestServer
    {
    protected:
        ServerServiceOptions GetServerOptions() const override
        {
            return {.AcceptCount = 4, .MaxSessions = 2};
        }
    };

    TEST_F(ConnectionLimitTest, PendingAcceptsDoNotConsumeSlots)
    {
        EXPECT_EQ(service->GetReservedAcceptCount(), 4);
        EXPECT_EQ(service->GetCurrentSessionCount(), 4u);
        EXPECT_EQ(service->GetCurrentConnectionCount(), 0u);

        TcpClient first;
        TcpClient second;
        ASSERT_TRUE(first.Connect(port));
        ASSERT_TRUE(second.Connect(port));
        ASSERT_TRUE(observations->Wait([&] { return observations->connections.size() == 2; }));
        EXPECT_EQ(service->GetCurrentConnectionCount(), 2u);
    }

    TEST_F(ConnectionLimitTest, RejectsExcessBeforeConnectedCallbackAndAdmitsReplacement)
    {
        TcpClient first;
        TcpClient second;
        TcpClient excess;
        ASSERT_TRUE(first.Connect(port));
        ASSERT_TRUE(second.Connect(port));
        ASSERT_TRUE(observations->Wait([&] { return observations->connections.size() == 2; }));

        ASSERT_TRUE(excess.Connect(port));
        ASSERT_TRUE(excess.WaitForPeerClose());
        ASSERT_TRUE(WaitForConnectionCount(2));
        {
            std::lock_guard lock(observations->mutex);
            EXPECT_EQ(observations->connections.size(), 2u);
            EXPECT_EQ(observations->disconnected, 0u);
        }

        first.Close();
        ASSERT_TRUE(WaitForConnectionCount(1));

        TcpClient replacement;
        ASSERT_TRUE(replacement.Connect(port));
        ASSERT_TRUE(observations->Wait([&] { return observations->connections.size() == 3; }));
        EXPECT_EQ(service->GetCurrentConnectionCount(), 2u);
    }

    TEST_F(ConnectionLimitTest, ConcurrentConnectionsRespectLimit)
    {
        constexpr int clientCount = 6;
        std::array<TcpClient, clientCount> clients;
        std::array<std::future<bool>, clientCount> results;
        std::barrier start(clientCount);
        const auto packet = Packet("admission");

        for (std::size_t index = 0; index < clients.size(); ++index)
        {
            results[index] = std::async(std::launch::async, [&, index]
            {
                auto& client = clients[index];
                start.arrive_and_wait();
                if (!client.Connect(port))
                    throw std::runtime_error("TCP connection failed.");

                std::vector<char> received(packet.size());
                const auto size = static_cast<int>(packet.size());
                if (client.SendAll(packet.data(), size) && client.ReadAll(received.data(), size))
                {
                    if (received != packet)
                        throw std::runtime_error("Incorrect packet echoed.");
                    return true;
                }
                if (!client.WaitForPeerClose())
                    throw std::runtime_error("Excess client was not disconnected.");
                return false;
            });
        }

        std::size_t admitted = 0;
        for (auto& result : results)
        {
            if (result.get())
                ++admitted;
        }
        EXPECT_EQ(admitted, 2u);
        EXPECT_EQ(service->GetCurrentConnectionCount(), 2u);
        std::lock_guard lock(observations->mutex);
        EXPECT_EQ(observations->connections.size(), 2u);
    }

    TEST_F(ConnectionLimitTest, ActivationExceptionReleasesSlot)
    {
        TcpClient first;
        ASSERT_TRUE(first.Connect(port));
        ASSERT_TRUE(observations->Wait([&] { return observations->connections.size() == 1; }));
        {
            std::lock_guard lock(observations->mutex);
            observations->failNextActivation = true;
        }

        TcpClient failed;
        ASSERT_TRUE(failed.Connect(port));
        ASSERT_TRUE(failed.WaitForPeerClose());
        failed.Close();
        ASSERT_TRUE(observations->Wait([&] { return observations->disconnected == 1; }));
        ASSERT_TRUE(WaitForConnectionCount(1));

        TcpClient replacement;
        ASSERT_TRUE(replacement.Connect(port));
        ASSERT_TRUE(observations->Wait([&] { return observations->connections.size() == 2; }));
        EXPECT_EQ(service->GetCurrentConnectionCount(), 2u);
    }

    TEST_F(ConnectionLimitTest, ShutdownDrainsConnectionsAndPendingAccepts)
    {
        TcpClient first;
        TcpClient second;
        ASSERT_TRUE(first.Connect(port));
        ASSERT_TRUE(second.Connect(port));
        ASSERT_TRUE(observations->Wait([&] { return observations->connections.size() == 2; }));
        ASSERT_EQ(service->GetCurrentConnectionCount(), 2u);

        auto stoppedService = service;
        StopServer();
        EXPECT_EQ(stoppedService->GetCurrentConnectionCount(), 0u);
        EXPECT_EQ(stoppedService->GetCurrentSessionCount(), 0u);
        std::lock_guard lock(observations->mutex);
        EXPECT_EQ(observations->disconnected, 2u);
    }
}
