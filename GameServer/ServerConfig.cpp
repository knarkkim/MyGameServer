#include "ServerConfig.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <format>
#include <fstream>
#include <initializer_list>
#include <limits>
#include <string_view>

namespace GameServer
{
    namespace
    {
        using Json = nlohmann::json;

        // JSON 경로(예: network.port)를 붙여 오류를 만든다. 첫 오류에서 멈춘다
        class Reader
        {
        public:
            const std::string& Error() const { return _error; }
            bool Failed() const { return !_error.empty(); }

            // 객체인지, 모르는 키가 없는지 확인
            bool Object(const Json& value, std::string_view path, std::initializer_list<std::string_view> keys)
            {
                if (Failed())
                    return false;
                if (!value.is_object())
                    return Fail(path, "객체여야 합니다");

                for (const auto& item : value.items())
                {
                    const std::string& key = item.key();
                    if (std::find(keys.begin(), keys.end(), key) == keys.end())
                        return Fail(Join(path, key), "알 수 없는 키입니다");
                }
                return true;
            }

            // 섹션이 있으면 그 객체를, 없으면 nullptr
            const Json* Section(const Json& parent, std::string_view key)
            {
                const auto it = parent.find(std::string(key));
                return it == parent.end() ? nullptr : &*it;
            }

            template <typename T>
            void Integer(const Json& parent, std::string_view path, std::string_view key, T& out, long long min,
                long long max)
            {
                const auto it = parent.find(std::string(key));
                if (Failed() || it == parent.end())
                    return;
                if (!it->is_number_integer())
                {
                    Fail(Join(path, key), "정수여야 합니다");
                    return;
                }
                const long long value = it->is_number_unsigned()
                    ? static_cast<long long>((std::min)(it->get<unsigned long long>(),
                          static_cast<unsigned long long>((std::numeric_limits<long long>::max)())))
                    : it->get<long long>();
                if (value < min || value > max)
                {
                    Fail(Join(path, key), std::format("{} ~ {} 범위여야 합니다 (값: {})", min, max, value));
                    return;
                }
                out = static_cast<T>(value);
            }

            void Seconds(const Json& parent, std::string_view path, std::string_view key, std::chrono::seconds& out,
                long long min, long long max)
            {
                long long value = out.count();
                Integer(parent, path, key, value, min, max);
                out = std::chrono::seconds(value);
            }

            void String(const Json& parent, std::string_view path, std::string_view key, std::string& out)
            {
                const auto it = parent.find(std::string(key));
                if (Failed() || it == parent.end())
                    return;
                if (!it->is_string())
                {
                    Fail(Join(path, key), "문자열이어야 합니다");
                    return;
                }
                out = it->get<std::string>();
            }

            bool Fail(std::string_view path, std::string_view message)
            {
                if (!Failed())
                    _error = std::format("{}: {}", path.empty() ? "(root)" : path, message);
                return false;
            }

        private:
            static std::string Join(std::string_view path, std::string_view key)
            {
                return path.empty() ? std::string(key) : std::format("{}.{}", path, key);
            }

            std::string _error;
        };

        bool IsIpv4(const std::string& text)
        {
            int parts = 0;
            std::size_t pos = 0;
            while (pos <= text.size())
            {
                const std::size_t dot = text.find('.', pos);
                const std::string part = text.substr(pos, dot == std::string::npos ? std::string::npos : dot - pos);
                if (part.empty() || part.size() > 3 || !std::all_of(part.begin(), part.end(), [](unsigned char c) { return std::isdigit(c) != 0; }) || std::stoi(part) > 255)
                    return false;
                ++parts;
                if (dot == std::string::npos)
                    break;
                pos = dot + 1;
            }
            return parts == 4;
        }

        void ReadNetwork(Reader& reader, const Json& root, NetworkConfig& out)
        {
            const Json* section = reader.Section(root, "network");
            if (section == nullptr ||
                !reader.Object(*section, "network", {"bindAddress", "port", "iocpWorkerCount", "jobWorkerCount", "acceptCount", "maxUsers"}))
                return;

            reader.String(*section, "network", "bindAddress", out.bindAddress);
            if (!reader.Failed() && !IsIpv4(out.bindAddress))
                reader.Fail("network.bindAddress", std::format("IPv4 주소여야 합니다 (값: {})", out.bindAddress));
            reader.Integer(*section, "network", "port", out.port, 1, 65535);
            reader.Integer(*section, "network", "iocpWorkerCount", out.iocpWorkerCount, 1, 256);
            reader.Integer(*section, "network", "jobWorkerCount", out.jobWorkerCount, 1, 256);
            reader.Integer(*section, "network", "acceptCount", out.acceptCount, 1, 65535);
            reader.Integer(*section, "network", "maxUsers", out.maxUsers, 1, 1'000'000);
        }

        void ReadTick(Reader& reader, const Json& root, TickConfig& out)
        {
            const Json* section = reader.Section(root, "tick");
            if (section == nullptr || !reader.Object(*section, "tick", {"tickRate", "maxCatchUpSteps"}))
                return;

            reader.Integer(*section, "tick", "tickRate", out.tickRate, 1, 1000);
            reader.Integer(*section, "tick", "maxCatchUpSteps", out.maxCatchUpSteps, 1, 1000);
        }

        void ReadGame(Reader& reader, const Json& root, GameRuleConfig& out)
        {
            const Json* section = reader.Section(root, "game");
            if (section == nullptr ||
                !reader.Object(*section, "game",
                    {"teamSize", "minPlayersToStart", "countdownSeconds", "matchSeconds", "targetKills", "respawnSeconds"}))
                return;

            reader.Integer(*section, "game", "teamSize", out.teamSize, 1, 64);
            reader.Integer(*section, "game", "minPlayersToStart", out.minPlayersToStart, 1, 128);
            reader.Seconds(*section, "game", "countdownSeconds", out.countdownTime, 0, 3600);
            reader.Seconds(*section, "game", "matchSeconds", out.matchTime, 1, 24 * 3600);
            reader.Integer(*section, "game", "targetKills", out.targetKills, 1, 100000);
            reader.Seconds(*section, "game", "respawnSeconds", out.respawnDelay, 0, 3600);
        }

        void ReadMetrics(Reader& reader, const Json& root, MetricsSettings& out)
        {
            const Json* section = reader.Section(root, "metrics");
            if (section == nullptr || !reader.Object(*section, "metrics", {"mode", "bindAddress"}))
                return;

            std::string mode = MetricsLib::ToString(out.mode);
            reader.String(*section, "metrics", "mode", mode);
            if (!reader.Failed() && !MetricsLib::TryParseMode(mode, out.mode))
                reader.Fail("metrics.mode", std::format("off / metrics / profiling 중 하나여야 합니다 (값: {})", mode));

            reader.String(*section, "metrics", "bindAddress", out.bindAddress);
            if (!reader.Failed() && out.bindAddress.find(':') == std::string::npos)
                reader.Fail("metrics.bindAddress", std::format("host:port 형식이어야 합니다 (값: {})", out.bindAddress));
        }

        // 섹션끼리 얽힌 조건
        void Validate(Reader& reader, const ServerConfig& config)
        {
            if (config.game.minPlayersToStart > config.game.MaxPlayers())
            {
                reader.Fail("game.minPlayersToStart",
                    std::format("최대 인원(teamSize * 2 = {})보다 클 수 없습니다 (값: {})", config.game.MaxPlayers(),
                        config.game.minPlayersToStart));
            }
        }
    }

    ServerConfigLoadResult LoadServerConfig(const std::filesystem::path& path)
    {
        std::ifstream file(path, std::ios::binary);
        if (!file.is_open())
            return {std::nullopt, std::format("설정 파일을 열 수 없습니다: {}", path.string())};

        Json root;
        try
        {
            // 세 번째 인자 true = // 주석 허용
            root = Json::parse(file, nullptr, true, true);
        }
        catch (const Json::parse_error& e)
        {
            return {std::nullopt, std::format("JSON 형식 오류 ({}): {}", path.string(), e.what())};
        }

        ServerConfig config;
        Reader reader;
        if (reader.Object(root, "", {"network", "tick", "game", "metrics", "gameResultPath"}))
        {
            ReadNetwork(reader, root, config.network);
            ReadTick(reader, root, config.tick);
            ReadGame(reader, root, config.game);
            ReadMetrics(reader, root, config.metrics);
            reader.String(root, "", "gameResultPath", config.gameResultPath);
            if (!reader.Failed())
                Validate(reader, config);
        }

        if (reader.Failed())
            return {std::nullopt, std::format("설정 오류 ({}): {}", path.string(), reader.Error())};
        return {config, {}};
    }

    std::string Describe(const ServerConfig& config)
    {
        return std::format(
            "network(bind={}:{}, iocpWorkers={}, jobWorkers={}, accepts={}, maxUsers={}) tick({}Hz, catchUp={}) "
            "game(team={}, minPlayers={}, countdown={}s, match={}s, targetKills={}, respawn={}s) metrics({}, {}) results={}",
            config.network.bindAddress, config.network.port, config.network.iocpWorkerCount, config.network.jobWorkerCount,
            config.network.acceptCount,
            config.network.maxUsers, config.tick.tickRate, config.tick.maxCatchUpSteps, config.game.teamSize,
            config.game.minPlayersToStart, config.game.countdownTime.count(), config.game.matchTime.count(),
            config.game.targetKills, config.game.respawnDelay.count(), MetricsLib::ToString(config.metrics.mode),
            config.metrics.bindAddress, config.gameResultPath.empty() ? "(off)" : config.gameResultPath);
    }
}
