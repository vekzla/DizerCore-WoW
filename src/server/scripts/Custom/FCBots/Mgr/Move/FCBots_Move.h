#ifndef FCBOTS_MGR_MOVE_FCBOTS_MOVE_H_H
#define FCBOTS_MGR_MOVE_FCBOTS_MOVE_H_H

class Player;

namespace FCBots::Mgr::Move
{
// Follows the party leader when the bot is grouped and the leader is another player. Solo bots do nothing.
// Called only when the bot has no attack target. The bot keeps its spot behind the leader.
void FollowGroupLeader(Player* bot);
}

#endif // FCBOTS_MGR_MOVE_FCBOTS_MOVE_H_H
