#ifndef FCBOTS_STATS_H_
#define FCBOTS_STATS_H_

#include <cstdint>

class Item;
class Player;

namespace FCBots::Items::Support
{
// Score of an item's primary and secondary stats for this bot's class. Enchants and gems are added by their own files.
float StatScore(Player const* bot, Item const* item);
}

#endif // FCBOTS_STATS_H_
