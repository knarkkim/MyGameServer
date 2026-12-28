#include "CoreMacro.h"
#include "FileGameResultRecorder.h"
#include "IocpRuntime.h"
#include "PacketHandler.h"
#include "PacketSerializer.h"
#include "RoomManager.h"
#include "ServerConfig.h"
#include "Service.h"
#include "SpdlogLogger.h"
#include "TimeUtil.h"
#include "TimerResolution.h"
#include "GameSession.h"
#include "MetricsRuntime.h"

#include <charconv>
#include <filesystem>
#include <iostream>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

using namespace ServerCore;

namespace
{
constexpr const char* DEFAULT_CONFIG_PATH = "config/GameServer.json"; // 실행 위치 기준

// NetAddress는 wide 문자열을 받는다. 주소는 IPv4(ASCII)만 허용하므로 그대로 넓힌다
std::wstring ToWide(const std::string& ascii)
{
    return std::wstring(ascii.begin(), ascii.end());
}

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

        // 보낸 패킷 수 / 바이트를 세도록 GameSession을 거쳐 보낸다 (이 핸들러는 GameSession에만 등록된다)
        std::static_pointer_cast<GameServer::GameSession>(session)->SendPacket(buffer);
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
    int Run(const ServerConfig& config, ILoggerRef logger)
    {
        SERVER_LOG_INFOF(logger, "Server config: {}", Describe(config));
        PacketHandlerRef handler = CreatePacketHandler(logger);

        // 게임 틱(GlobalTimer) 정밀도를 위해 타이머 해상도를 1ms로. Run이 끝날 때 자동으로 되돌린다
        TimerResolutionScope timerResolution(1);
        if (timerResolution.IsActive())
            SERVER_LOG_INFOF(logger, "Timer resolution set to {}ms", timerResolution.PeriodMs());
        else
            SERVER_LOG_WARNF(logger, "Timer resolution request failed ({}ms). Tick interval may jitter.", timerResolution.PeriodMs());

        // Metrics / Profiling 엔드포인트. 열지 못해도 서버는 뜨고 측정만 꺼진다
        MetricsLib::MetricsRuntime metrics;
        if (!metrics.Start({.mode = config.metrics.mode,
                .bindAddress = config.metrics.bindAddress,
                .constantLabels = {{"service", "gameserver"}}}))
        {
            SERVER_LOG_WARNF(logger, "Metrics disabled: {}", metrics.LastError());
        }
        else if (metrics.GetMode() != MetricsLib::Mode::Off)
        {
            SERVER_LOG_INFOF(logger, "Metrics endpoint: http://{}/metrics (mode={})", config.metrics.bindAddress,
                MetricsLib::ToString(metrics.GetMode()));
        }

        // 계측 핸들은 시작 시 한 번 만든다 (모드가 아니면 빈 핸들)
        RoomInstruments roomInstruments{
            .update = metrics.Profiler().Section("room_update"),
            .simulateTick = metrics.Profiler().Section("room_simulate_tick"),
            .tickRespawn = metrics.Profiler().Section("room_tick_respawn"),
            .tickMovement = metrics.Profiler().Section("room_tick_movement"),
            .tickRecordPosition = metrics.Profiler().Section("room_tick_record_position"),
            .tickAttack = metrics.Profiler().Section("room_tick_attack"),
            .tickBroadcastSnapshot = metrics.Profiler().Section("room_tick_broadcast_snapshot"),

            // 스텝 수는 시간이 아니라 개수라서 Profiler 구간이 아니라 Metrics 히스토그램이다.
            // 버킷 경계 0, 1, ..., maxCatchUpSteps (le="1"까지가 정상)
            .stepsPerWake = metrics.Metrics().Histogram("gameserver_tick_steps_per_wake",
                "SimulateTick steps per Room::Update wake (0 = early, 1 = on time, >1 = catching up)",
                MetricsLib::LinearBuckets(0.0, 1.0, config.tick.maxCatchUpSteps + 1)),
            // 0.5ms ~ 약 1s (정상은 수 ms 이하, 틱 주기 33ms를 넘으면 밀리는 중)
            .tickLag = metrics.Metrics().Histogram("gameserver_tick_lag_seconds", "Delay from right tick seconds",
                MetricsLib::ExponentialBuckets(0.0005, 2.0, 12)),

            .droppedTicks = metrics.Metrics().Counter("gameserver_tick_dropped_total",
                "Ticks dropped because a Room::Update was behind by more than maxCatchUpSteps"),
            .timerSkipped = metrics.Metrics().Counter("gameserver_tick_timer_skipped_total",
                "Tick timer fires skipped because the previous Room::Update job had not run yet"),
            // 상태별 방 수 (gameserver_rooms{state}). 순서 = GameState
            .roomsByState = {
                metrics.Metrics().Gauge("gameserver_rooms", "Rooms by state", {{"state", ToString(GameState::Ready)}}),
                metrics.Metrics().Gauge("gameserver_rooms", "Rooms by state", {{"state", ToString(GameState::Countdown)}}),
                metrics.Metrics().Gauge("gameserver_rooms", "Rooms by state", {{"state", ToString(GameState::Playing)}}),
                metrics.Metrics().Gauge("gameserver_rooms", "Rooms by state", {{"state", ToString(GameState::Finished)}}),
            },
        };

        // 세션 계측: 보낸 패킷 수 / 바이트 (패킷 종류별), 연결된 세션 수
        const SessionInstruments sessionInstruments{
            .send = std::make_shared<const SendMetrics>(metrics.Metrics()),
            .sessions = metrics.Metrics().Gauge("gameserver_sessions", "Connected sessions"),
			.sendCompletions = metrics.Metrics().Counter("gameserver_send_completions_total", "CompletedWSASend calls"),
        };

        Common::IocpRuntime runtime(logger, config.network.iocpWorkerCount, config.network.jobWorkerCount);

        // Job 대기 시간 (Push -> 실행 시작). Job 워커가 밀리면 커진다. 50us ~ 약 1.6s
        // Start 전에 넘긴다 (워커가 뜬 뒤에는 바꾸지 않는다)
        runtime.Jobs()->SetJobWaitHistogram(metrics.Metrics().Histogram("gameserver_job_wait_seconds",
            "Delay from JobQueue::Push to the job starting to run", MetricsLib::ExponentialBuckets(0.00005, 2.0, 16)));

        // Job 1개 실행 시간. rate(_sum) = 워커가 일한 초/초, rate(_count) = 초당 Job 수. 1us ~ 약 0.5s
        runtime.Jobs()->SetJobExecuteHistogram(metrics.Metrics().Histogram("gameserver_job_execute_seconds",
            "Time spent running one job", MetricsLib::ExponentialBuckets(0.000001, 2.0, 20)));
        // 점유율 = rate(_sum) / 워커 수
        metrics.Metrics().Gauge("gameserver_job_workers", "Job worker threads")->Set(runtime.Jobs()->WorkerCount());

        if (!runtime.Start())
            return 1;

        // 게임 결과 기록 (파일, 전용 스레드). 경로가 비었으면 끄고, 열기에 실패해도 서버는 뜨고 결과만 기록하지 않는다
        std::shared_ptr<FileGameResultRecorder> recorder;
        if (!config.gameResultPath.empty())
        {
            recorder = std::make_shared<FileGameResultRecorder>(config.gameResultPath, logger);
            if (!recorder->Start())
            {
                SERVER_LOG_WARNF(logger, "Game results will not be recorded");
                recorder.reset();
            }
        }
        else
        {
            SERVER_LOG_INFOF(logger, "Game result recording is off (gameResultPath is empty)");
        }

        // 방은 RoomManager가 필요할 때 만든다 (자동 배정 시 빈자리가 없으면 새 방)
        auto roomManager = std::make_shared<RoomManager>(runtime.Jobs(), runtime.Timer(), config.game, config.tick,
            recorder, roomInstruments, logger);
        auto loginManager = std::make_shared<LoginManager>(config.network.maxUsers);

        auto service = std::make_shared<ServerService>(
            NetAddress(ToWide(config.network.bindAddress), config.network.port), runtime.Core(),
            [logger, handler, roomManager, loginManager, sessionInstruments] {
                return std::make_shared<GameSession>(logger, handler, roomManager, loginManager, sessionInstruments);
            },
            ServerServiceOptions{.AcceptCount = config.network.acceptCount}, logger);

        if (service->Start())
        {
            SERVER_LOG_INFOF(logger, "listening on {}:{} (Enter to quit)", config.network.bindAddress, config.network.port);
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
        if (recorder)
            recorder->Stop(); // Room Job이 더 돌지 않으니 남은 기록을 다 쓰고 멈춘다

        metrics.Stop(); // 엔드포인트를 닫는다 (남은 핸들은 계속 써도 안전)

        logger->Shutdown();
        return 0;
    }
}

namespace
{
constexpr const char* USAGE =
    "usage: GameServer [--config=<path>] [--min-players=<n>]\n"
    "  --config       설정 파일 (기본: config/GameServer.json, 작업 디렉터리 기준. 없으면 실행하지 않는다)\n"
    "  --min-players  game.minPlayersToStart 덮어쓰기 (봇 몇 개로 테스트할 때)\n";

struct CommandLine
{
    std::string configPath = DEFAULT_CONFIG_PATH;
    std::optional<int> minPlayers;
    bool help = false;
    std::string error;
};

CommandLine ParseCommandLine(int argc, char* argv[])
{
    CommandLine cmd;
    for (int i = 1; i < argc; ++i)
    {
        const std::string_view arg = argv[i];
        if (arg == "--help" || arg == "-h")
        {
            cmd.help = true;
        }
        else if (arg.starts_with("--config="))
        {
            cmd.configPath = std::string(arg.substr(9));
        }
        else if (arg.starts_with("--min-players="))
        {
            const auto text = arg.substr(14);
            int value = 0;
            const auto [ptr, ec] = std::from_chars(text.data(), text.data() + text.size(), value);
            if (ec != std::errc{} || ptr != text.data() + text.size() || value < 1)
                cmd.error = "--min-players는 1 이상의 정수여야 합니다: " + std::string(text);
            else
                cmd.minPlayers = value;
        }
        else
        {
            cmd.error = "알 수 없는 인자: " + std::string(arg);
        }

        if (!cmd.error.empty())
            break;
    }
    return cmd;
}
} // namespace

// 프로그램 진입점은 반드시 전역 네임스페이스의 main이어야 한다
int main(int argc, char* argv[])
{
    const CommandLine cmd = ParseCommandLine(argc, argv);
    if (cmd.help || !cmd.error.empty())
    {
        if (!cmd.error.empty())
            std::cerr << cmd.error << "\n";
        std::cerr << USAGE;
        return cmd.error.empty() ? 0 : 1;
    }

    ILoggerRef logger = std::make_shared<Logging::SpdlogLogger>("GameServer");

	// 설정 파일은 반드시 읽혀야 한다. 없으면 종료한다. 다만 옵션이 없는건 default값을 쓴다.
    std::error_code ec;
    const auto configPath = std::filesystem::absolute(cmd.configPath, ec);
    auto loaded = GameServer::LoadServerConfig(cmd.configPath);
    if (!loaded.config)
    {
        SERVER_LOG_ERRORF(logger, "{} (working directory: {})", loaded.error, std::filesystem::current_path(ec).string());
        logger->Shutdown();
        return 1;
    }
    GameServer::ServerConfig config = *loaded.config;
    SERVER_LOG_INFOF(logger, "Server config loaded: {}", configPath.string());

    if (cmd.minPlayers)
    {
        if (*cmd.minPlayers > config.game.MaxPlayers())
        {
            SERVER_LOG_ERRORF(logger, "--min-players={} exceeds max players {}", *cmd.minPlayers, config.game.MaxPlayers());
            logger->Shutdown();
            return 1;
        }
        config.game.minPlayersToStart = *cmd.minPlayers;
    }

    return GameServer::Run(config, logger);
}
