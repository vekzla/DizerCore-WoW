#ifndef FCBOTS_BOT_QUEST_FCBOTS_QUEST_H_H
#define FCBOTS_BOT_QUEST_FCBOTS_QUEST_H_H

class Player;

namespace FCBots::QuestLogic
{
// One quest step per call, for a solo or grouped bot with no attack target:
//  - Turns in a finished quest at its quest giver.
//  - Otherwise accepts a quest from a nearby quest giver that the bot can take.
// Walks to the giver first when it is out of reach. Does not walk to quest objectives (not built).
void Tick(Player* bot);

// True while the bot is in the pause after a pick-up or hand-in. A held bot stands still and does not follow or walk.
bool HoldForPause(Player* bot);
}

#endif // FCBOTS_BOT_QUEST_FCBOTS_QUEST_H_H
