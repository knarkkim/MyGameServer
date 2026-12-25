#pragma once

#include "GameRecord.h"
#include "ThreadManager.h"
#include "Types.h"

#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <fstream>
#include <mutex>

// 게임 결과를 파일에 한 판당 JSON 한 줄(JSON Lines)로 남긴다.
//
//   Room Job --Record()--> [큐] --DbWorker 스레드--> results/game_results.jsonl
//
// - Record는 큐에 넣기만 하고 바로 돌아간다 (Room Job / Job 워커를 파일 I/O로 막지 않는다).
// - 큐에는 상한이 있다. 가득 차면 버리고 경고 + 누적 수를 남긴다 (숨기지 않는다).
// - Stop은 남은 기록을 모두 쓴 뒤 스레드를 멈춘다. Room이 더 이상 Record하지 않는 시점(런타임 Stop 이후)에 부른다.
namespace GameServer
{
    class FileGameResultRecorder final : public IGameResultRecorder
    {
    public:
        static constexpr std::size_t DEFAULT_MAX_PENDING = 1024;

        FileGameResultRecorder(std::filesystem::path path, ServerCore::ILoggerRef logger,
            std::size_t maxPending = DEFAULT_MAX_PENDING);
        ~FileGameResultRecorder() override;

        FileGameResultRecorder(const FileGameResultRecorder&) = delete;
        FileGameResultRecorder& operator=(const FileGameResultRecorder&) = delete;

        // 생성한 스레드에서만 Start / Stop을 부른다 (ThreadManager 규칙)
        bool Start();
        void Stop(); // 여러 번 호출해도 안전하다

        void Record(GameRecord record) override;

    private:
        void Run();
        void Write(const GameRecord& record);

        const std::filesystem::path _path;
        const ServerCore::ILoggerRef _log;
        const std::size_t _maxPending;

        ServerCore::ThreadManager _thread;
        std::ofstream _file; // 기록 스레드에서만 쓴다 (Start 전 / Stop 후에는 호출 스레드)

        std::mutex _lock;
        std::condition_variable _cv;
        std::deque<GameRecord> _pending;
        bool _running = false;
        bool _stopping = false;
        std::uint64_t _dropped = 0;
    };
}
