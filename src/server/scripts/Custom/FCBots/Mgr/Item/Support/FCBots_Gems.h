#ifndef FCBOTS_GEMS_H_
#define FCBOTS_GEMS_H_

class Item;

namespace FCBots::Items::Support
{
// Value of an item's gem sockets for gear comparison. Not built yet: returns 0 until gem data is wired in.
float GemScore(Item const* item);
}

#endif // FCBOTS_GEMS_H_
