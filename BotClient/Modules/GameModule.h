#pragma once

#include "BotModule.h"
#include "game_protocol.pb.h"

#include <cstdint>

namespace Bot
{
// 게임 한 판의 시작과 종료. 종료 결과를 받으면 BotFlow::OnGameEnded.
// 게임 중 행동(이동, 공격 ...)은 별도 모듈로 추가하고, BotFlow에서 게임 시작/종료에 맞춰 켜고 끈다.
class GameModule : public BotModule
{
public:
    using BotModule::BotModule;

    static void RegisterPackets(BotPacketRouter& router);

    void OnDisconnected() override;

    void OnNtfGameStart(const protocol::NtfGameStart& packet);
    void OnNtfGameEnd(const protocol::NtfGameEnd& packet);

    std::uint64_t GetGameId() const { return _game.gameId; }

private:
    // 이번 연결에서 진행 중인 게임. 연결이 끊기면 통째로 초기화한다
    struct GameProgress
    {
        std::uint64_t gameId = 0;
    };

    GameProgress _game;
};
} // namespace Bot
