#pragma once

#include "TestSession.h"
#include "TestLogger.h"
#include "SocketUtils.h"
#include "PacketHeader.h"

#include <gtest/gtest.h>
#include <array>
#include <cstring>
#include <thread>
#include <stdexcept>

namespace CoreTests
{
    class TcpClient
    {
    public:
        TcpClient() = default;
        ~TcpClient() { Close(); }

        TcpClient(const TcpClient&) = delete;
        TcpClient& operator=(const TcpClient&) = delete;

        bool Connect(ushort port) {
            socket_ = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
            if (socket_ == INVALID_SOCKET) return false;
            DWORD timeout = 5000;
            if (::setsockopt(socket_, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&timeout), sizeof(timeout)) ||
                ::setsockopt(socket_, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char*>(&timeout), sizeof(timeout))) return false;
            NetAddress address(L"127.0.0.1", port);
            return ::connect(socket_, reinterpret_cast<sockaddr*>(&address.GetSockAddr()), sizeof(sockaddr_in)) == 0;
        }

        void Close() { if (socket_ != INVALID_SOCKET) { ::closesocket(socket_); socket_ = INVALID_SOCKET; } }

        bool SendAll(const char* data, int size) {
            while (size > 0) { int n = ::send(socket_, data, size, 0); if (n <= 0) return false; data += n; size -= n; } return true;
        }

        bool ReadAll(char* data, int size) {
            while (size > 0) { int n = ::recv(socket_, data, size, 0); if (n <= 0) return false; data += n; size -= n; } return true;
        }

        bool WaitForPeerClose() {
            char data = 0;
            const int received = ::recv(socket_, &data, 1, 0);
            if (received == 0)
                return true;
            if (received != SOCKET_ERROR)
                return false;
            const int error = WSAGetLastError();
            return error == WSAECONNRESET || error == WSAECONNABORTED;
        }

    private:
        SOCKET socket_ = INVALID_SOCKET;
    };

    inline std::vector<char> Packet(std::string_view payload) {
        CoreLib::PacketHeader header{static_cast<uint16_t>(sizeof(CoreLib::PacketHeader) + payload.size()), 1};
        std::vector<char> result(header._size);
        std::memcpy(result.data(), &header, sizeof(header));
        std::memcpy(result.data()+sizeof(header), payload.data(), payload.size());
        return result;
    }

    class TestServer : public ::testing::Test
    {
    protected:
        void SetUp() override {
            ASSERT_TRUE(SocketUtils::Init()); initialized = true;
            auto logger = std::make_shared<TestLogger>();
            
            core = std::make_shared<IocpCore>(logger);
            ASSERT_TRUE(core->IsValid());

            for (int i = 0; i < 2; ++i) {
                workers.emplace_back([c = core] {
                    for (;;) {
                        auto result = c->Dispatch(INFINITE);
                        if (result == DispatchResult::Shutdown) return;
                        if (result == DispatchResult::Error) std::terminate();
                    }
                });
            }
            service = std::make_shared<ServerService>(NetAddress(L"127.0.0.1", port), core,
                [o = observations] { return std::make_shared<TestSession>(o); }, GetServerOptions(), logger);
            ASSERT_TRUE(service->Start());
        }

        virtual ServerServiceOptions GetServerOptions() const {
            return {.AcceptCount = 1};
        }

        bool WaitForConnectionCount(std::size_t count) {
            const auto deadline = std::chrono::steady_clock::now() + 5s;
            do {
                if (service->GetCurrentConnectionCount() == count)
                    return true;
                std::this_thread::sleep_for(1ms);
            } while (std::chrono::steady_clock::now() < deadline);
            return false;
        }

        void StopServer() {
            if (service) {
                service->CloseService(); service.reset();
            }

            if (!workers.empty()) {
                auto result = core->PostShutdownPackets(static_cast<DWORD>(workers.size()));
                if (!result.IsSuccess() || result.postedCount != workers.size()) std::terminate();
                for (auto& worker : workers) worker.join();
                workers.clear();
            }
        }

        void TearDown() override
        {
            StopServer();
            { 
                std::lock_guard lock(observations->mutex);
                observations->connections.clear();
            }

            core.reset();
            if (initialized) {
                EXPECT_TRUE(SocketUtils::Clear());
            }
        }

    protected:
        // Fixed test port: run integration tests serially.
        static constexpr ushort port = 39091;
        std::shared_ptr<Observations> observations = std::make_shared<Observations>();

        IocpCoreRef core;
        ServerServiceRef service;
        std::vector<std::thread> workers;

    protected:
        bool initialized = false;
    };
}
