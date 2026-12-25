#pragma once

#include "BotModule.h"

#include <memory>
#include <typeindex>
#include <vector>

namespace Bot
{
// 모듈 종류 하나: 패킷 등록(프로세스에서 한 번)과 봇마다의 생성.
struct BotModuleType
{
    std::type_index type;
    void (*registerPackets)(BotPacketRouter& router);
    std::unique_ptr<BotModule> (*create)(BotContext& bot);
};

// 봇이 가진 모든 모듈. 목록은 BotModules.cpp에 있다.
const std::vector<BotModuleType>& AllBotModules();
} // namespace Bot
