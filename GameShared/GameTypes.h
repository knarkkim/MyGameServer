#pragma once

#include <cmath>
#include <cstdint>

// 게임 로직에서 쓰는 자체 타입. protobuf(Protocol)에 의존하지 않는다.
// 패킷으로 주고받을 때만 ProtoConvert.h에서 변환한다.

struct Vec2
{
    float x = 0.0f;
    float y = 0.0f;
};

// 위치/방향 (2D 탑뷰)
//   position : 월드 좌표 (1.0 = 1m)
//   yaw      : 바라보는 방향, 도 단위 [0, 360). 0 = +x(오른쪽), 반시계 방향으로 증가
struct Transform
{
    Vec2 position;
    float yaw = 0.0f;
};

// 능력치
//   speed : 초당 이동 거리 (월드 단위/초)
struct Stat
{
    std::int32_t hp = 0;
    std::int32_t maxHp = 0;
    float speed = 0.0f;
};

// 임의의 각도를 [0, 360) 범위로 맞춘다 (-90 -> 270, 450 -> 90)
inline float NormalizeYaw(float degrees)
{
    float result = std::fmod(degrees, 360.0f);
    if (result < 0.0f)
        result += 360.0f;
    return result;
}
