#pragma once
#include "Session.h"
#include "SendBuffer.h"
#include <mutex>
#include <condition_variable>
#include <vector>
#include <chrono>
#include <stdexcept>

namespace CoreTests
{
    using namespace ServerCore;
    using namespace std::chrono_literals;

    struct Observations {
        struct Connection { SessionRef session; UINT64 id; };
        std::mutex mutex;
        std::condition_variable cv;
        std::vector<Connection> connections;
        size_t disconnected = 0;
        size_t packets = 0;
        bool failNextActivation = false;
        template<class Predicate> bool Wait(Predicate predicate) {
            std::unique_lock lock(mutex);
            return cv.wait_for(lock, 5s, predicate);
        }
    };

    class TestSession final : public Session {
    public:
        explicit TestSession(std::shared_ptr<Observations> observations)
            : observations_(observations) {}
    protected:
        void OnConnected() override {
            if (auto o = observations_.lock()) {
                std::lock_guard lock(o->mutex);
                if (o->failNextActivation) {
                    o->failNextActivation = false;
                    throw std::runtime_error("Test activation failure.");
                }
                o->connections.push_back({GetSessionRef(), GetConnectionId()});
                o->cv.notify_all();
            }
        }
        void OnRecv(const char* data, int len) override {
            auto buffer = std::make_shared<ServerCore::SendBuffer>(static_cast<uint>(len));

            if (!buffer->CopyData(data, static_cast<uint>(len)) || !buffer->Close(static_cast<uint>(len)))
                std::terminate();

            SendImmediately(buffer);

            if (auto o = observations_.lock()) {
                std::lock_guard lock(o->mutex);
                ++o->packets;
                o->cv.notify_all();
            }
        }
        void OnDisconnected() override {
            if (auto o = observations_.lock()) {
                std::lock_guard lock(o->mutex);
                ++o->disconnected;
                o->cv.notify_all();
            }
        }
    private:
        std::weak_ptr<Observations> observations_;
    };
}
