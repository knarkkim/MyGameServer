#include "Common/TestServer.h"
namespace CoreTests
{
    TEST_F(TestServer, ReusedSessionRejectsOldConnectionId)
    {
        Observations::Connection old{};
        bool reused=false;

        for (size_t i=0; i<20 && !reused; ++i) {
            TcpClient client; ASSERT_TRUE(client.Connect(port));
            ASSERT_TRUE(observations->Wait([&]{return observations->connections.size()>i;}));

            EXPECT_EQ(service->GetCurrentConnectionCount(), 1u);
            Observations::Connection current;
            {
                std::lock_guard lock(observations->mutex);
                current=observations->connections[i];
                for(size_t j=0;j<i;++j) if(observations->connections[j].session==current.session) {
                    old=observations->connections[j]; reused=true; break;
                }
            }

            if(reused) {
                EXPECT_NE(old.id,current.id);
                auto bytes=Packet("stale"); auto buffer=std::make_shared<SendBuffer>(static_cast<uint>(bytes.size()));
                ASSERT_TRUE(buffer->CopyData(bytes.data(),static_cast<uint>(bytes.size())));
                ASSERT_TRUE(buffer->Close(static_cast<uint>(bytes.size())));
                EXPECT_FALSE(current.session->TrySendImmediately(old.id,buffer));
                EXPECT_FALSE(current.session->TryDisconnect(old.id,"stale"));
                EXPECT_EQ(current.session->GetConnectState(),ConnectState::Connected);
            }

            client.Close();

            ASSERT_TRUE(observations->Wait([&]{return observations->disconnected>i;}));

            ASSERT_TRUE(WaitForConnectionCount(0));

            // OnDisconnected precedes pool publication; wait for the state transition.
            const auto deadline=std::chrono::steady_clock::now()+5s;
            while (current.session->GetSessionState() == SessionState::Finalizing && std::chrono::steady_clock::now() < deadline) {
                std::this_thread::sleep_for(1ms);
            }
        }

        EXPECT_TRUE(reused) << "No session reuse observed";
    }
}
