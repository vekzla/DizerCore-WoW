#ifndef FCBOTS_MGR_MOVE_FCBOTS_MOVE_H_H
#define FCBOTS_MGR_MOVE_FCBOTS_MOVE_H_H

class Player;
class WorldObject;

namespace FCBots::Mgr::Move
{
// Follows the party leader when the bot is grouped and the leader is another player. Solo bots do nothing.
// Called only when the bot has no attack target. The bot keeps its spot behind the leader.
void FollowGroupLeader(Player* bot);

// Walks the bot toward a target until it is within reachYards. Returns true when it is already in reach.
bool WalkToward(Player* bot, WorldObject const* target, float reachYards);

// Walks the bot toward a fixed point (a quest POI or route node) until it is within reachYards.
// Returns true when it is already in reach. Used by the quest and target modules to set up each walk.
bool WalkTo(Player* bot, float x, float y, float z, float reachYards);
}

#endif // FCBOTS_MGR_MOVE_FCBOTS_MOVE_H_H
