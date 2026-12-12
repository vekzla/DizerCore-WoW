#ifndef FCBOTS_ITEMS_H_
#define FCBOTS_ITEMS_H_

#include "ObjectGuid.h"

class Player;

namespace FCBots::Items
{
// Gives a bot the starter kit (mounts and bags) once: if no kit bag is equipped yet, the old bags are emptied and
// removed, the kit is added, the mounts are learned and the kit bags are equipped. Safe to call every tick.
void EnsureStarterKit(Player* bot);

// Loots the creature a bot just killed. Takes the money, quest items, and weapons or armour that are an upgrade.
// Returns true when this corpse needs no more work: looted, out of range or gone. Returns false while it is still alive.
bool LootCorpse(Player* bot, ObjectGuid const& corpseGuid);

// True while the bot is kneeling to loot or waiting out the pause after looting. A busy bot does not move on.
bool IsLootBusy(Player const* bot);

// Drops any loot in progress for this bot and stands it up, so looting restarts from the top after the fight.
void CancelLoot(Player* bot);

// Mounts the bot with a starter-kit mount spell once it is level 10 or higher, out of combat. Returns true when mounted.
bool TryMount(Player* bot);
// Dismounts the bot before a fight.
void DismountForFight(Player* bot);
}

#endif // FCBOTS_ITEMS_H_
