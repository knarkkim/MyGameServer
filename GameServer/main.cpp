#include "CoreMacro.h"
#include "FileGameResultRecorder.h"
#include "IocpRuntime.h"
#include "PacketHandler.h"
#include "PacketSerializer.h"
#include "RoomManager.h"
#include "Service.h"
#include "SpdlogLogger.h"
#include "TimeUtil.h"
#include "TimerResolution.h"
#include "GameSession.h"

#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <string>

using namespace ServerCore;

namespace
{
constexpr ushort PORT = 7777;
constexpr int WORKER_COUNT = 2;
constexpr std::size_t MAX_USERS = 10000; // 동시 로그인 상한. TODO : ServerConfig로 이동
constexpr const char* GAME_RESULT_PATH = "results/game_results.jsonl"; // 실행 위치 기준. TODO : ServerConfig로 이동

using PacketHandlerRef = std::shared_ptr<const protocol::PacketHandler>;

// 서버가 처리할 패킷 등록. Service Start 전에 한 번만 호출된다.
PacketHandlerRef CreatePacketHandler(ILoggerRef logger)
{
    auto handler = std::make_shared<protocol::PacketHandler>();

    handler->Register<protocol::Ping>(protocol::PING, [logger](const SessionRef& session, const protocol::Ping& ping) {
        SERVER_LOG_INFOF(logger, "Ping  session={}, request_id={}", session->GetSessionId(), ping.request_id());

        protocol::Pong pong;
        pong.set_request_id(ping.request_id());
        pong.set_client_time_ms(ping.client_time_ms()); // 클라이언트가 보낸 시각을 그대로 돌려준다
        pong.set_server_time_ms(NowUnixMs());           // 클라이언트가 서버 시계와의 차이를 계산하는 데 쓴다

        auto buffer = protocol::PacketSerializer::Serialize(protocol::PONG, pong);
        if (buffer == nullptr)
            return false;

        session->Send(buffer);
        return true;
    });

    handler->Register<protocol::ReqLogIn>(protocol::REQ_LOG_IN, [](const SessionRef& session, const protocol::ReqLogIn& login) {
        // 이 핸들러는 GameSession에만 등록된다.
        std::static_pointer_cast<GameServer::GameSession>(session)->HandleReqLogIn(login);
        return true;
    });

    handler->Register<protocol::ReqPlayerMove>(protocol::REQ_PLAYER_MOVE, [](const SessionRef& session, const protocol::ReqPlayerMove& move) {
        std::static_pointer_cast<GameServer::GameSession>(session)->HandleReqPlayerMove(move);
        return true;
    });

    handler->Register<protocol::ReqPlayerAttack>(protocol::REQ_PLAYER_ATTACK, [](const SessionRef& session, const protocol::ReqPlayerAttack& attack) {
        std::static_pointer_cast<GameServer::GameSession>(session)->HandleReqPlayerAttack(attack);
        return true;
    });

    handler->Register<protocol::ReqEnterRoom>(protocol::REQ_ENTER_ROOM, [](const SessionRef& session, const protocol::ReqEnterRoom& enterRoom) {
        // 이 핸들러는 GameSession에만 등록된다.
        std::static_pointer_cast<GameServer::GameSession>(session)->HandleReqEnterRoom(enterRoom);
        return true;
    });

    return handler;
}
} // namespace

namespace GameServer {
    int Run(int minPlayersToStart)
    {
        ILoggerRef logger = std::make_shared<Logging::SpdlogLogger>("GameServer");
        PacketHandlerRef handler = CreatePacketHandler(logger);

        // 게임 틱(GlobalTimer) 정밀도를 위해 타이머 해상도를 1ms로. Run이 끝날 때 자동으로 되돌린다
        TimerResolutionScope timerResolution(1);
        if (timerResolution.IsActive())
            SERVER_LOG_INFOF(logger, "Timer resolution set to {}ms", timerResolution.PeriodMs());
        else
            SERVER_LOG_WARNF(logger, "Timer resolution request failed ({}ms). Tick interval may jitter.", timerResolution.PeriodMs());

        Common::IocpRuntime runtime(logger, WORKER_COUNT);
        if (!runtime.Start())
            return 1;

        // 게임 결과 기록 (파일, 전용 스레드). 실패해도 서버는 뜨고 결과만 기록하지 않는다
        auto recorder = std::make_shared<FileGameResultRecorder>(GAME_RESULT_PATH, logger);
        if (!recorder->Start())
            SERVER_LOG_WARNF(logger, "Game results will not be recorded");

        // 방은 RoomManager가 필요할 때 만든다 (자동 배정 시 빈자리가 없으면 새 방)
        GameRuleConfig ruleConfig;              // 기본: 6:6, 3분, 목표 50킬
        ruleConfig.minPlayersToStart = minPlayersToStart;
        auto roomManager = std::make_shared<RoomManager>(runtime.Jobs(), runtime.Timer(), ruleConfig, recorder, logger);
        auto loginManager = std::make_shared<LoginManager>(MAX_USERS);

        auto service = std::make_shared<ServerService>(
            NetAddress(L"127.0.0.1", PORT), runtime.Core(),
            [logger, handler, roomManager, loginManager] {
                return std::make_shared<GameSession>(logger, handler, roomManager, loginManager);
            },
            ServerServiceOptions{.AcceptCount = 16}, logger);

        if (service->Start())
        {
            SERVER_LOG_INFOF(logger, "listening on 127.0.0.1:{} (Enter to quit)", PORT);
            std::string line;
            std::getline(std::cin, line);
        }
        else
        {
            SERVER_LOG_ERRORF(logger, "service start failed");
        }

        // 종료 순서: Service 닫기 -> 런타임(워커, Winsock) 정리 -> 결과 기록기(남은 기록 쓰기)
        service->CloseService();
        service.reset();
        runtime.Stop(); // Job 워커가 멈춘 뒤라 RoomManager / Room에 남은 Job은 실행되지 않는다
        roomManager.reset();
        recorder->Stop(); // Room Job이 더 돌지 않으니 남은 기록을 다 쓰고 멈춘다

        logger->Shutdown();
        return 0;
    }
}

// 프로그램 진입점은 반드시 전역 네임스페이스의 main이어야 한다
// 사용법: GameServer [시작 최소 인원]   (기본 12. 봇 몇 개로 테스트할 때만 낮춘다)
int main(int argc, char* argv[])
{
    int minPlayersToStart = GameServer::GameRuleConfig{}.minPlayersToStart;
    if (argc > 1)
        minPlayersToStart = (std::max)(1, std::atoi(argv[1]));

    return GameServer::Run(minPlayersToStart);
}
