#pragma once

namespace protocol
{
class NtfGameStart;
class NtfGameEnd;
}

namespace Bot
{
class BotContext;

// 봇이 무엇을 어떤 순서로 하는지 정하는 곳. 모듈은 자기 일이 끝나면 여기에 알리기만 하고,
// 다음에 어떤 모듈을 움직일지는 여기서만 정한다 -> 순서를 바꾸거나 단계를 끼워 넣을 때 이 파일만 고친다.
//
// 지금 흐름: 접속 -> 로그인 -> 방 입장 -> (서버가 게임 시작) 전투 -> 게임 종료 = 성공
// 플랫폼 연동 후 예: 플랫폼 로그인(HTTP) -> 매칭 -> 매칭 결과로 접속 -> 토큰 로그인 -> ...
//
// BotContext의 Job 안에서만 호출된다.
class BotFlow
{
public:
    explicit BotFlow(BotContext& bot) : _bot(bot) {}

    void OnConnected();
    void OnLoggedIn();
    void OnGameStarted(const protocol::NtfGameStart& packet);
    void OnGameEnded(const protocol::NtfGameEnd& packet);

private:
    BotContext& _bot;
};
} // namespace Bot
