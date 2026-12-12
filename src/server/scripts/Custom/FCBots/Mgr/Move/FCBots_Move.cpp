#include "FCBots_Move.h"

#include <cmath>

#include "Group.h"
#include "MotionMaster.h"
#include "MovementDefines.h"
#include "ObjectAccessor.h"
#include "Player.h"

namespace FCBots::Mgr::Move
{
namespace
{
constexpr float FollowDistanceYards = 3.0f;
constexpr float Pi = 3.14159265f; // behind the leader
}

void FollowGroupLeader(Player* bot)
{
    if (!bot)
        return;

    Group* group = bot->GetGroup();
    if (!group || group->GetLeaderGUID() == bot->GetGUID())
        return;

    Player* leader = ObjectAccessor::FindPlayer(group->GetLeaderGUID());
    if (!leader || !leader->IsInWorld())
        return;

    // Already following: do not restart the movement every tick.
    // A point walk (quest giver, objective, ender) is not replaced by a follow: the two would alternate each tick,
    // and grouped bots ran past NPCs. The walk ends first, then the bot follows again.
    MovementGeneratorType const current = bot->GetMotionMaster()->GetCurrentMovementGeneratorType();
    if (current == FOLLOW_MOTION_TYPE || current == POINT_MOTION_TYPE)
        return;

    // Spread bots behind the leader so they do not stand on the same spot. Offsets are -0.6 to +0.6 radians.
    float const offset = static_cast<float>(bot->GetGUID().GetCounter() % 5u) * 0.3f - 0.6f;
    bot->GetMotionMaster()->MoveFollow(leader, FollowDistanceYards, ChaseAngle(Pi + offset));
}

bool WalkTo(Player* bot, float x, float y, float z, float reachYards)
{
    if (!bot)
        return false;

    float const dx = bot->GetPositionX() - x;
    float const dy = bot->GetPositionY() - y;
    float const dz = bot->GetPositionZ() - z;
    if (std::sqrt(dx * dx + dy * dy + dz * dz) <= reachYards)
        return true;

    // A point move, not a chase: chase did not move the bots in game. Re-issued only when no point move is running.
    if (bot->GetMotionMaster()->GetCurrentMovementGeneratorType() != POINT_MOTION_TYPE)
        bot->GetMotionMaster()->MovePoint(0u, x, y, z);
    return false;
}

bool WalkToward(Player* bot, WorldObject const* target, float reachYards)
{
    if (!bot || !target)
        return false;

    return WalkTo(bot, target->GetPositionX(), target->GetPositionY(), target->GetPositionZ(), reachYards);
}
}
