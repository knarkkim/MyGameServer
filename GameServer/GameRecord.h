#pragma once

#include "GameRule.h"

#include <cstdint>
#include <memory>
#include <vector>

// 게임 한 판의 결과 기록. Room이 Finished에서 만들어 IGameResultRecorder에 넘긴다.
// 값 타입이라 다른 스레드로 넘겨도 안전하다 (Room/Player를 가리키지 않는다).
//
// Metrics(Prometheus)와는 다르다: 이쪽은 "한 판 한 판"의 비즈니스 데이터(전적)라 유실되면 안 되고,
// Metrics는 집계된 시계열이다. game_id / account_id를 Metrics 라벨로 쓰지 않는다.
namespace GameServer
{
    struct PlayerRecord
    {
        std::uint64_t userId = 0;    // 로그인(연결)마다 다른 id
        std::uint64_t accountId = 0; // 계정 id (전적의 주인)
        Team team = Team::None;
        int kills = 0;
        int deaths = 0;
        bool leftEarly = false;
    };

    struct GameRecord
    {
        std::uint64_t gameId = 0;
        std::uint64_t roomId = 0;
        std::int64_t startedAtUnixMs = 0;
        std::int64_t endedAtUnixMs = 0;
        std::int32_t playTimeMs = 0;
        GameResult result;
        std::vector<PlayerRecord> players;
    };

    // 결과를 저장하는 곳. P1은 파일, 이후 플랫폼 서버(HTTP) / DB 구현으로 바꾼다.
    // Record는 어느 스레드에서 불러도 되고, 호출자(Room Job)를 막지 않아야 한다 -> 실제 저장은 구현체의 스레드에서.
    class IGameResultRecorder
    {
    public:
        virtual ~IGameResultRecorder() = default;
        virtual void Record(GameRecord record) = 0;
    };

    using GameResultRecorderRef = std::shared_ptr<IGameResultRecorder>;
}
