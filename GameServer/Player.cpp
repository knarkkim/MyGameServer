#include "Player.h"

namespace GameServer
{
    Player::Player(UserRef user, Team team) : _user(std::move(user)), _team(team) {}
}
