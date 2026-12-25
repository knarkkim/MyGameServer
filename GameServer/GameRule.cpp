#include "GameRule.h"

namespace GameServer
{
    const char* ToString(Team team)
    {
        switch (team)
        {
        case Team::Blue: return "Blue";
        case Team::Red: return "Red";
        default:          return "None";
        }
    }

    const char* ToString(EndReason reason)
    {
        switch (reason)
        {
        case EndReason::TargetKills:    return "TargetKills";
        case EndReason::TimeUp:         return "TimeUp";
        case EndReason::Surrender:      return "Surrender";
        case EndReason::Invalidated:    return "Invalidated";
        default:                        return "Unknown";
        }
    }

    GameRule::GameRule(GameRuleConfig config) : _config(config) {}

    Team GameRule::AddPlayer(std::uint64_t playerId)
    {
        if (_teams.contains(playerId) || PlayerCount() >= _config.MaxPlayers())
            return Team::None;

        const Team team =
            TeamPlayerCount(Team::Blue) <= TeamPlayerCount(Team::Red) ? Team::Blue : Team::Red;

        _teams.emplace(playerId, team);
        ++_teamPlayerCounts[Index(team)];
        return team;
    }

    void GameRule::RemovePlayer(std::uint64_t playerId)
    {
        const auto it = _teams.find(playerId);
        if (it == _teams.end())
            return;

        --_teamPlayerCounts[Index(it->second)];
        _teams.erase(it);
    }

    Team GameRule::GetTeam(std::uint64_t playerId) const
    {
        const auto it = _teams.find(playerId);
        return it == _teams.end() ? Team::None : it->second;
    }

    int GameRule::TeamPlayerCount(Team team) const
    {
        return team == Team::None ? 0 : _teamPlayerCounts[Index(team)];
    }

    void GameRule::ResetScore()
    {
        _scores = {};
    }

    int GameRule::Score(Team team) const
    {
        return team == Team::None ? 0 : _scores[Index(team)];
    }

    std::optional<GameResult> GameRule::OnKill(std::uint64_t killerId, std::uint64_t victimId)
    {
        const Team killerTeam = GetTeam(killerId);
        const Team victimTeam = GetTeam(victimId);

        // 같은 팀 처치(팀킬), 자살, 미배정 플레이어는 득점 없음
        if (killerTeam == Team::None || victimTeam == Team::None || killerTeam == victimTeam)
            return std::nullopt;

        const int score = ++_scores[Index(killerTeam)];
        if (score >= _config.targetKills)
            return MakeOutcome(killerTeam, EndReason::TargetKills);

        return std::nullopt;
    }

    std::optional<GameResult> GameRule::CheckForfeit() const
    {
        const int blue = TeamPlayerCount(Team::Blue);
        const int red = TeamPlayerCount(Team::Red);

        if (blue == 0 && red == 0)
            return MakeOutcome(Team::None, EndReason::Invalidated);
        if (blue == 0)
            return MakeOutcome(Team::Red, EndReason::Surrender);
        if (red == 0)
            return MakeOutcome(Team::Blue, EndReason::Surrender);

        return std::nullopt;
    }

    GameResult GameRule::OnTimeUp() const
    {
        const int blue = Score(Team::Blue);
        const int red = Score(Team::Red);

        if (blue > red)
            return MakeOutcome(Team::Blue, EndReason::TimeUp);
        if (red > blue)
            return MakeOutcome(Team::Red, EndReason::TimeUp);

        return MakeOutcome(Team::None, EndReason::TimeUp); // 무승부
    }

    GameResult GameRule::MakeOutcome(Team winner, EndReason reason) const
    {
        return GameResult{winner, reason, Score(Team::Blue), Score(Team::Red)};
    }
} // namespace GameServer
