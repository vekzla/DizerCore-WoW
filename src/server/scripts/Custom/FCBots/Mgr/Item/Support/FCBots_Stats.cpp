#include "FCBots_Stats.h"

#include "Item.h"
#include "ItemTemplate.h"
#include "Player.h"
#include "SharedDefines.h"

namespace FCBots::Items::Support
{
namespace
{
// Weight per stat for each class. Warrior is Strength and Stamina for now. Tuning values, UNVERIFIED in game.
float WeightFor(uint8 classId, ItemModType mod)
{
    if (classId == CLASS_WARRIOR)
    {
        switch (mod)
        {
            case ITEM_MOD_STRENGTH: return 1.0f;
            case ITEM_MOD_STAMINA:  return 0.5f;
            default:                return 0.0f;
        }
    }
    return 0.0f;
}
}

float StatScore(Player const* bot, Item const* item)
{
    if (!bot || !item)
        return 0.0f;

    float score = 0.0f;
    for (uint32 i = 0; i < MAX_ITEM_PROTO_STATS; ++i)
    {
        float const weight = WeightFor(bot->GetClass(), static_cast<ItemModType>(item->GetItemStatType(i)));
        if (weight > 0.0f)
            score += weight * item->GetItemStatValue(i, bot);
    }
    return score;
}
}
