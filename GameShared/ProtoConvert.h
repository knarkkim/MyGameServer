#pragma once

#include "GameTypes.h"
#include "game_protocol.pb.h"

// 자체 타입 <-> protobuf 메시지 변환. 패킷을 만들거나 읽는 곳에서만 include한다.

inline void ToProto(const Transform& from, protocol::PosInfo& to)
{
    to.set_x(from.position.x);
    to.set_y(from.position.y);
    to.set_yaw(from.yaw);
}

inline Transform FromProto(const protocol::PosInfo& from)
{
    return Transform{Vec2{from.x(), from.y()}, NormalizeYaw(from.yaw())};
}

inline void ToProto(const Stat& from, protocol::StatInfo& to)
{
    to.set_hp(from.hp);
    to.set_max_hp(from.maxHp);
    to.set_speed(from.speed);
}

inline Stat FromProto(const protocol::StatInfo& from)
{
    return Stat{from.hp(), from.max_hp(), from.speed()};
}
