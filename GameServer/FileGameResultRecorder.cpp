#include "FileGameResultRecorder.h"

#include "CoreMacro.h"

#include <format>
#include <string>
#include <system_error>

using namespace ServerCore;

namespace GameServer
{
    namespace
    {
        // 기록에 들어가는 문자열은 enum 이름뿐이라 이스케이프가 필요 없다
        const char* TeamName(Team team) { return team == Team::None ? "None" : ToString(team); }

        std::string ToJsonLine(const GameRecord& record)
        {
            std::string line = std::format(
                R"({{"game_id":{},"room_id":{},"started_at_ms":{},"ended_at_ms":{},"play_time_ms":{},"winner":"{}","reason":"{}","blue_score":{},"red_score":{},"players":[)",
                record.gameId, record.roomId, record.startedAtUnixMs, record.endedAtUnixMs, record.playTimeMs,
                TeamName(record.result.winner), ToString(record.result.reason), record.result.blueScore,
                record.result.redScore);

            for (std::size_t i = 0; i < record.players.size(); ++i)
            {
                const auto& player = record.players[i];
                line += std::format(
                    R"({}{{"user_id":{},"account_id":{},"team":"{}","kills":{},"deaths":{},"left_early":{}}})",
                    i == 0 ? "" : ",", player.userId, player.accountId, TeamName(player.team), player.kills,
                    player.deaths, player.leftEarly ? "true" : "false");
            }
            line += "]}\n";
            return line;
        }
    }

    FileGameResultRecorder::FileGameResultRecorder(std::filesystem::path path, ILoggerRef logger, std::size_t maxPending)
        : _path(std::move(path)), _log(std::move(logger)), _maxPending(maxPending), _thread(_log)
    {
    }

    FileGameResultRecorder::~FileGameResultRecorder()
    {
        Stop();
    }

    bool FileGameResultRecorder::Start()
    {
        if (_running)
            return true;

        std::error_code ec;
        if (_path.has_parent_path())
            std::filesystem::create_directories(_path.parent_path(), ec);

        _file.open(_path, std::ios::out | std::ios::app | std::ios::binary);
        if (!_file.is_open())
        {
            SERVER_LOG_ERRORF(_log, "Game result file open failed. path={}", _path.string());
            return false;
        }

        {
            std::lock_guard lock(_lock);
            _running = true;
            _stopping = false;
        }

        if (!_thread.Launch(ThreadRole::DbWorker, [this] { Run(); }))
        {
            SERVER_LOG_ERRORF(_log, "Game result recorder thread launch failed");
            {
                std::lock_guard lock(_lock);
                _running = false;
            }
            _file.close();
            return false;
        }

        SERVER_LOG_INFOF(_log, "Game result recorder started. path={}", std::filesystem::absolute(_path, ec).string());
        return true;
    }

    void FileGameResultRecorder::Stop()
    {
        {
            std::lock_guard lock(_lock);
            if (!_running)
                return;
            _stopping = true;
        }
        _cv.notify_one();
        _thread.JoinAll(); // Run이 남은 기록을 다 쓰고 끝난다

        std::uint64_t dropped = 0;
        {
            std::lock_guard lock(_lock);
            _running = false;
            dropped = _dropped;
        }
        _file.close();
        SERVER_LOG_INFOF(_log, "Game result recorder stopped. dropped={}", dropped);
    }

    void FileGameResultRecorder::Record(GameRecord record)
    {
        std::uint64_t droppedTotal = 0;
        const std::uint64_t gameId = record.gameId;
        {
            std::lock_guard lock(_lock);
            if (_running && !_stopping && _pending.size() < _maxPending)
                _pending.push_back(std::move(record));
            else
                droppedTotal = ++_dropped;
        }

        if (droppedTotal > 0)
        {
            // 로그는 lock 밖에서
            SERVER_LOG_WARNF(_log, "Game result dropped (recorder stopped or queue full). game_id={}, dropped_total={}",
                gameId, droppedTotal);
            return;
        }
        _cv.notify_one();
    }

    void FileGameResultRecorder::Run()
    {
        std::deque<GameRecord> batch;
        while (true)
        {
            {
                std::unique_lock lock(_lock);
                _cv.wait(lock, [this] { return _stopping || !_pending.empty(); });
                if (_pending.empty() && _stopping)
                    return; // 남은 기록 없이 종료 요청
                batch.swap(_pending);
            }

            // 파일 I/O는 lock 밖에서
            for (const auto& record : batch)
                Write(record);
            batch.clear();
            _file.flush(); // 서버가 죽어도 쓴 판은 남게 배치마다 flush
        }
    }

    void FileGameResultRecorder::Write(const GameRecord& record)
    {
        _file << ToJsonLine(record);
        if (!_file)
        {
            SERVER_LOG_ERRORF(_log, "Game result write failed. game_id={}, path={}", record.gameId, _path.string());
            _file.clear(); // 다음 기록은 다시 시도
            return;
        }
        SERVER_LOG_DEBUGF(_log, "Game result written. game_id={}, players={}", record.gameId, record.players.size());
    }
}
