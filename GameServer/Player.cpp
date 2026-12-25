#include "Player.h"

namespace GameServer
{
    Player::Player(UserRef user, Team team) : _user(std::move(user)), _team(team) {}

    bool Player::AcceptMoveInput(const MoveInput& input)
    {
        if (input.seq <= _moveInput.seq)
            return false;
        _moveInput = input;
        return true;
    }

    void Player::Die(std::uint64_t respawnTick)
    {
        _alive = false;
        _respawnTick = respawnTick;
        _moveInput.forward = 0.0f; // 부활 후 이전 입력으로 저절로 움직이지 않게
        _moveInput.right = 0.0f;
    }

    void Player::Revive()
    {
        _alive = true;
        _respawnTick = 0;
    }

    void Player::RecordPosition(std::uint64_t tick)
    {
        _history[tick % HISTORY_SIZE] = PositionSample{tick, _transform.position, _alive};
    }

    const Player::PositionSample* Player::PositionAt(std::uint64_t tick) const
    {
        const auto& sample = _history[tick % HISTORY_SIZE];
        return sample.tick == tick ? &sample : nullptr;
    }
}
