#ifndef FCBOTS_ENCHANTS_H_
#define FCBOTS_ENCHANTS_H_

class Item;

namespace FCBots::Items::Support
{
// Value of an item's enchants for gear comparison. Not built yet: returns 0 until enchant data is wired in.
float EnchantScore(Item const* item);
}

#endif // FCBOTS_ENCHANTS_H_
