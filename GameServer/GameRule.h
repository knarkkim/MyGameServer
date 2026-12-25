#pragma once

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <unordered_map>

namespace GameServer
{
    enum class Team : std::uint8_t
    {
        None,  // 미배정
        Blue,
        Red
    };
    const char* ToString(Team team);

    struct GameRuleConfig
    {
        int teamSize = 6;                      // 팀당 인원 (6:6)
        int minPlayersToStart = 12;            // 시작 최소 인원. 봇 몇 개로 테스트할 때만 낮춘다
        std::chrono::seconds countdownTime{3}; // 인원이 찬 뒤 시작까지
        std::chrono::seconds matchTime{180};   // 경기 시간 3분
        int targetKills = 50;                  // 한 팀이 먼저 도달하면 즉시 승리
        std::chrono::seconds respawnDelay{3};  // 부활 대기 (부활 구현 시 사용)

        int MaxPlayers() const { return teamSize * 2; }
    };

    enum class EndReason : std::uint8_t
    {
        TargetKills,    // 목표 킬 도달
        TimeUp,         // 경기 시간 종료
        Surrender,      // 한 팀 전원 이탈 -> 남은 팀 승리
        Invalidated     // 무효 경기
    };
    const char* ToString(EndReason reason);

    struct GameResult
    {
        Team winner = Team::None; // None이면 무승부
        EndReason reason = EndReason::TimeUp;
        int blueScore = 0;
        int redScore = 0;
    };

    // 6:6 팀 데스매치 규칙.
    //   - 부활 있음, 다른 팀을 처치하면 소속 팀 +1점
    //   - 목표 킬에 먼저 도달한 팀 즉시 승리
    //   - 경기 시간이 끝나면 점수가 높은 팀 승리, 같으면 무승부
    //   - 경기 중 한 팀이 전원 이탈하면 남은 팀 승리
    //
    // 네트워크와 스레드를 모르는 순수 로직이다. Room Job 안에서만 호출한다.
    class GameRule
    {
    public:
        explicit GameRule(GameRuleConfig config);

        const GameRuleConfig& Config() const { return _config; }

        // ---- 팀 배정 ----
        // 인원이 적은 팀에 배정 (같으면 Blue). 정원이 찼거나 이미 배정된 플레이어면 Team::None
        Team AddPlayer(std::uint64_t playerId);
        void RemovePlayer(std::uint64_t playerId);
        Team GetTeam(std::uint64_t playerId) const;

        int PlayerCount() const { return static_cast<int>(_teams.size()); }
        int TeamPlayerCount(Team team) const;
        bool CanStart() const { return PlayerCount() >= _config.minPlayersToStart; }

        // ---- 경기 진행 ----
        void ResetScore(); // 경기 시작 시 호출
        int Score(Team team) const;

        // 킬 기록. 다른 팀을 처치했을 때만 득점한다. 목표 킬에 도달하면 결과를 반환
        std::optional<GameResult> OnKill(std::uint64_t killerId, std::uint64_t victimId);
        // 경기 중 이탈 뒤 호출. 한 팀이 비었으면 결과를 반환
        std::optional<GameResult> CheckForfeit() const;
        // 경기 시간 종료
        GameResult OnTimeUp() const;

    private:
        static std::size_t Index(Team team) { return team == Team::Blue ? 0 : 1; }
        GameResult MakeOutcome(Team winner, EndReason reason) const;

        GameRuleConfig _config;
        std::unordered_map<std::uint64_t, Team> _teams; // playerId -> team
        std::array<int, 2> _teamPlayerCounts{};
        std::array<int, 2> _scores{};
    };
} // namespace GameServer
