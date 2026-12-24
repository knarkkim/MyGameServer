#include "Common/TestServer.h"
namespace CoreTests
{
    TEST_F(TestServer, FragmentedPacketEcho) {
        TcpClient client;
        ASSERT_TRUE(client.Connect(port));

        auto packet=Packet("fragmented payload");

        ASSERT_TRUE(client.SendAll(packet.data(), 2));
        ASSERT_TRUE(client.SendAll(packet.data()+2, static_cast<int>(packet.size()-2)));
        std::vector<char> received(packet.size());
        ASSERT_TRUE(client.ReadAll(received.data(), static_cast<int>(received.size())));
        EXPECT_EQ(received, packet);
    }

    TEST_F(TestServer, MultiplePacketsEcho) {
        TcpClient client;
        ASSERT_TRUE(client.Connect(port));

        auto packet=Packet("first"), second=Packet("second");
        packet.insert(packet.end(), second.begin(), second.end());

        ASSERT_TRUE(client.SendAll(packet.data(), static_cast<int>(packet.size())));
        std::vector<char> received(packet.size());
        ASSERT_TRUE(client.ReadAll(received.data(), static_cast<int>(received.size())));
        EXPECT_EQ(received, packet);
        ASSERT_TRUE(observations->Wait([&]{return observations->packets==2;}));
    }

    TEST_F(TestServer, InvalidHeaderDisconnects) {
        TcpClient client; ASSERT_TRUE(client.Connect(port));
        CoreLib::PacketHeader header{1,1};

        ASSERT_TRUE(client.SendAll(reinterpret_cast<const char*>(&header), sizeof(header)));
        ASSERT_TRUE(observations->Wait([&]{return observations->disconnected>=1;}));
    }
}
