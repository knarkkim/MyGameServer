#pragma once

#include <cstdint>
#include <mutex>
#include <string>
#include <unordered_map>

namespace Bot
{
// 패킷 종류(key)마다 "가장 최근에 받은 패킷 하나"만 보관하는 칸. 봇마다 하나씩 가진다.
//
// 받는 쪽(IOCP 워커)은 칸에 덮어쓰기만 하고, 처리 Job이 대기 중이 아닐 때만 Job을 하나 넣는다.
// Job은 실행되는 시점의 최신 패킷을 가져간다.
// -> 봇이 제때 처리하면 지금처럼 하나씩 처리되고, 밀릴 때만 중간 패킷이 처리(파싱)되지 않고 최신 것으로 대체된다.
// NtfWorldSnapshot처럼 새 패킷이 이전 패킷을 완전히 대체하는 경우에만 쓴다.
class LatestPacketSlots
{
public:
    // 칸에 덮어쓴다. 처리 Job을 새로 넣어야 하면(대기 중인 Job이 없으면) true
    bool Store(int key, std::uint64_t connectionId, const char* data, int size)
    {
        std::lock_guard guard(_lock);
        Slot& slot = _slots[key];
        slot.connectionId = connectionId;
        slot.bytes.assign(data, static_cast<std::size_t>(size));
        if (slot.pending)
            return false; // 대기 중인 Job이 이 최신 패킷을 가져간다
        slot.pending = true;
        return true;
    }

    // 처리 Job이 칸의 패킷을 가져간다. 이후의 Store는 Job을 새로 넣는다
    bool Take(int key, std::uint64_t& connectionId, std::string& out)
    {
        std::lock_guard guard(_lock);
        const auto it = _slots.find(key);
        if (it == _slots.end() || !it->second.pending)
            return false;

        Slot& slot = it->second;
        slot.pending = false;
        connectionId = slot.connectionId;
        out.swap(slot.bytes);
        return true;
    }

private:
    struct Slot
    {
        std::uint64_t connectionId = 0;
        std::string bytes; // payload (헤더 제외)
        bool pending = false; // 처리 Job이 큐에 있다
    };

    std::mutex _lock;
    std::unordered_map<int, Slot> _slots;
};
} // namespace Bot
