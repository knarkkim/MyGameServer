#pragma once

#include <cstdint>

// 클라이언트 입력을 Room Job으로 넘길 때 쓰는 값 타입 (패킷에서 필요한 값만 복사)
namespace GameServer
{
    struct MoveInput
    {
        std::uint32_t seq = 0;
        std::uint32_t clientTick = 0;
        // 바라보는 방향(yaw) 기준 로컬 입력. 월드 방향은 서버가 yaw로 회전시켜 계산한다
        float forward = 0.0f; // 앞(+) / 뒤(-)
        float right = 0.0f;   // 오른쪽(+) / 왼쪽(-)
        float yaw = 0.0f;     // 도
    };

    struct AttackInput
    {
        std::uint32_t seq = 0;
        std::uint32_t clientTick = 0;
        std::uint32_t viewTick = 0; // 쏜 순간 클라 화면의 스냅샷 틱 (랙 보상 기준)
        float yaw = 0.0f;           // 도
    };
}
