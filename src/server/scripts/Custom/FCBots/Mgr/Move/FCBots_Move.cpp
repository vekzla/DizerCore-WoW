#include "FCBots_Move.h"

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
    if (bot->GetMotionMaster()->GetCurrentMovementGeneratorType() == FOLLOW_MOTION_TYPE)
        return;

    // Spread bots behind the leader so they do not stand on the same spot. Offsets are -0.6 to +0.6 radians.
    float const offset = static_cast<float>(bot->GetGUID().GetCounter() % 5u) * 0.3f - 0.6f;
    bot->GetMotionMaster()->MoveFollow(leader, FollowDistanceYards, ChaseAngle(Pi + offset));
}
}
