#include "BotConfig.h"

#include <charconv>
#include <format>
#include <functional>
#include <limits>
#include <string_view>
#include <vector>

namespace Bot
{
namespace
{
constexpr Seconds RUN_TIMEOUT_MARGIN{10};
constexpr long long MAX_SECONDS = 24 * 60 * 60;

template <typename T>
bool ParseNumber(std::string_view text, T& out, T min, T max)
{
    T value{};
    const auto [end, ec] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (ec != std::errc{} || end != text.data() + text.size() || value < min || value > max)
        return false;
    out = value;
    return true;
}

struct Option
{
    std::string_view name;
    std::string_view help;
    std::function<bool(BotConfig&, std::string_view)> apply;
};

template <typename T, typename Field>
Option NumberOption(std::string_view name, std::string_view help, Field field, T min, T max)
{
    return {name, help, [field, min, max](BotConfig& c, std::string_view v) { return ParseNumber(v, field(c), min, max); }};
}

template <typename Field>
Option SecondsOption(std::string_view name, std::string_view help, Field field, long long min)
{
    return {name, help, [field, min](BotConfig& c, std::string_view v) {
                long long n = 0;
                if (!ParseNumber(v, n, min, MAX_SECONDS))
                    return false;
                field(c) = Seconds(n);
                return true;
            }};
}

// 옵션 표. 새 옵션은 여기에 한 줄 추가한다.
const std::vector<Option>& Options()
{
    static const std::vector<Option> options = {
        NumberOption<int>("bots", "number of bots", [](BotConfig& c) -> int& { return c.botCount; }, 1, 100000),
        {"host", "game server IPv4 address", [](BotConfig& c, std::string_view v) { c.host = v; return !v.empty(); }},
        NumberOption<std::uint16_t>("port", "game server port", [](BotConfig& c) -> std::uint16_t& { return c.port; }, 1, 65535),
        NumberOption<int>("workers", "IOCP worker threads", [](BotConfig& c) -> int& { return c.workerCount; }, 1, 64),
        NumberOption<int>("job-workers", "job worker threads (packet handling, bot logic)",
            [](BotConfig& c) -> int& { return c.jobWorkerCount; }, 1, 16),
        NumberOption<std::uint64_t>("account-base", "account id base (account = base + bot id)",
            [](BotConfig& c) -> std::uint64_t& { return c.accountIdBase; }, 0, std::numeric_limits<std::uint64_t>::max() / 2),
        NumberOption<int>("spawn-rate", "bots started per second (0 = all at once)",
            [](BotConfig& c) -> int& { return c.spawnRate; }, 0, 100000),

        SecondsOption("connect-timeout", "seconds to connect", [](BotConfig& c) -> Seconds& { return c.timeouts.connect; }, 1),
        SecondsOption("login-timeout", "seconds to wait for ResLogIn", [](BotConfig& c) -> Seconds& { return c.timeouts.login; }, 1),
        SecondsOption("enter-room-timeout", "seconds to wait for ResEnterRoom", [](BotConfig& c) -> Seconds& { return c.timeouts.enterRoom; }, 1),
        SecondsOption("game-start-timeout", "seconds in room until NtfGameStart", [](BotConfig& c) -> Seconds& { return c.timeouts.waitGameStart; }, 1),
        SecondsOption("play-timeout", "seconds from game start until NtfGameEnd", [](BotConfig& c) -> Seconds& { return c.timeouts.play; }, 1),
        SecondsOption("run-timeout", "seconds for the whole run (0 = sum of step timeouts + 10)", [](BotConfig& c) -> Seconds& { return c.runTimeout; }, 0),
        SecondsOption("stop-timeout", "seconds to wait for disconnects on stop", [](BotConfig& c) -> Seconds& { return c.stopTimeout; }, 0),
    };
    return options;
}

const Option* FindOption(std::string_view name)
{
    for (const auto& option : Options())
    {
        if (option.name == name)
            return &option;
    }
    return nullptr;
}
} // namespace

Seconds BotConfig::EffectiveRunTimeout() const
{
    return runTimeout.count() > 0 ? runTimeout : timeouts.Total() + RUN_TIMEOUT_MARGIN;
}

BotConfigParseResult ParseBotConfig(int argc, char* argv[])
{
    BotConfig config;

    for (int i = 1; i < argc; ++i)
    {
        const std::string_view arg = argv[i];

        if (arg == "--help" || arg == "-h")
            return {};

        // 예전 사용법 호환: 첫 인자가 숫자면 봇 수
        if (i == 1 && !arg.starts_with("--"))
        {
            if (!ParseNumber(arg, config.botCount, 1, 100000))
                return {std::nullopt, std::format("invalid bot count: {}", arg)};
            continue;
        }

        if (!arg.starts_with("--"))
            return {std::nullopt, std::format("unknown argument: {}", arg)};

        const auto eq = arg.find('=');
        if (eq == std::string_view::npos)
            return {std::nullopt, std::format("missing value: {} (use --name=value)", arg)};

        const auto name = arg.substr(2, eq - 2);
        const auto value = arg.substr(eq + 1);

        const Option* option = FindOption(name);
        if (option == nullptr)
            return {std::nullopt, std::format("unknown option: --{}", name)};
        if (!option->apply(config, value))
            return {std::nullopt, std::format("invalid value: --{}={}", name, value)};
    }

    return {config, {}};
}

std::string BotConfigUsage()
{
    std::string usage = "usage: BotClient [bot count] [--option=value ...]\n";
    for (const auto& option : Options())
        usage += std::format("  --{:<20} {}\n", option.name, option.help);
    return usage;
}
} // namespace Bot
