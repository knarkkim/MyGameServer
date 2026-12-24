#include "Common/TestServer.h"
namespace CoreTests
{
    TEST_F(TestServer, ShutdownWithPendingAccept) {
        StopServer();
        EXPECT_TRUE(workers.empty());
    }

    TEST_F(TestServer, ShutdownWithConnectedClient) {
        TcpClient client;
        ASSERT_TRUE(client.Connect(port));

        ASSERT_TRUE(observations->Wait([&]{return observations->connections.size()==1;}));
        StopServer();
        EXPECT_TRUE(workers.empty());

        {
            std::lock_guard lock(observations->mutex);
            EXPECT_GE(observations->disconnected,1u);
            EXPECT_EQ(observations->connections.front().session->GetSessionState(),SessionState::Closed);
        }
    }

    TEST_F(TestServer, ShutdownWhileDisconnectPending)
    {
        TcpClient client;

        ASSERT_TRUE(client.Connect(port));

        ASSERT_TRUE(observations->Wait([&] {
            return observations->connections.size() == 1;
            }));

        SessionRef session;
        UINT64 connectionId = 0;

        {
            std::lock_guard lock(observations->mutex);

            const auto& connection = observations->connections.front();

            session = connection.session;
            connectionId = connection.id;
        }

        // Recycle 정책으로 연결 종료 요청.
        ASSERT_TRUE(session->TryDisconnect(connectionId, "Shutdown regression test."));

        // Client 연결을 유지한 상태에서 Service 종료.
        StopServer();

        EXPECT_TRUE(workers.empty());

        EXPECT_EQ(session->GetSessionState(), SessionState::Closed);

        {
            std::lock_guard lock(observations->mutex);

            EXPECT_EQ(observations->disconnected, 1u);
        }
    }
}
