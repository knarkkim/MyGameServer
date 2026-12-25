#pragma once

namespace Bot
{
class BotContext;
class BotPacketRouter;

// 봇의 기능 하나 (로그인, 방, 게임, 이동 ...). 그 기능의 패킷 처리와 상태를 함께 가진다.
//
// - 모든 함수는 그 봇의 Job 안에서만 실행된다 -> lock 없이 상태를 다룬다.
// - 다른 모듈의 상태는 읽기만 하고(Bot().Get<T>()), 다음에 무엇을 할지는 BotFlow에 알린다.
//
// 새 기능을 추가할 때:
//   1. BotModule을 상속한 클래스를 만들고, static void RegisterPackets(BotPacketRouter&)에서 받을 패킷을 등록한다.
//   2. BotModules.cpp의 목록에 한 줄 추가한다.
class BotModule
{
public:
    explicit BotModule(BotContext& bot) : _bot(bot) {}
    virtual ~BotModule() = default;

    BotModule(const BotModule&) = delete;
    BotModule& operator=(const BotModule&) = delete;

    // 게임 서버 연결이 맺어짐 / 끊김. 끊길 때는 그 연결에 묶인 상태를 지운다.
    virtual void OnConnected() {}
    virtual void OnDisconnected() {}

protected:
    BotContext& Bot() { return _bot; }
    const BotContext& Bot() const { return _bot; }

private:
    BotContext& _bot; // 모듈은 BotContext가 소유하므로 항상 유효하다
};
} // namespace Bot
