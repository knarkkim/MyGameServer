#include "BotModules.h"

#include "BotPacketRouter.h"
#include "Modules/CombatModule.h"
#include "Modules/GameModule.h"
#include "Modules/LoginModule.h"
#include "Modules/PingModule.h"
#include "Modules/RoomModule.h"

namespace Bot
{
namespace
{
template <typename TModule>
BotModuleType ModuleType()
{
    return BotModuleType{
        std::type_index(typeid(TModule)),
        &TModule::RegisterPackets,
        [](BotContext& bot) -> std::unique_ptr<BotModule> { return std::make_unique<TModule>(bot); },
    };
}
} // namespace

const std::vector<BotModuleType>& AllBotModules()
{
    // 새 기능 모듈은 여기에 한 줄 추가한다. 연결 / 끊김 알림은 이 순서대로 간다.
    static const std::vector<BotModuleType> modules = {
        ModuleType<PingModule>(),
        ModuleType<LoginModule>(),
        ModuleType<RoomModule>(),
        ModuleType<GameModule>(),
        ModuleType<CombatModule>(),
    };
    return modules;
}

BotPacketRouterRef CreateBotPacketRouter()
{
    auto router = std::make_shared<BotPacketRouter>();
    for (const auto& module : AllBotModules())
        module.registerPackets(*router);
    return router;
}
} // namespace Bot
