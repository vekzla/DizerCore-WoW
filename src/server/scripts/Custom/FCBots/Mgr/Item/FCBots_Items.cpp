#include "FCBots_Items.h"

#include <array>
#include <chrono>
#include <cstdint>
#include <unordered_map>

#include "Bag.h"
#include "Creature.h"
#include "DB2Structure.h"
#include "FCBots_Log.h"
#include "Item.h"
#include "ItemTemplate.h"
#include "Loot.h"
#include "Log.h"
#include "ObjectAccessor.h"
#include "ObjectMgr.h"
#include "Player.h"
#include "SpellDefines.h"
#include "SharedDefines.h"
#include "SpellInfo.h"
#include "SpellMgr.h"
#include "Support/FCBots_Enchants.h"
#include "Support/FCBots_Gems.h"
#include "Support/FCBots_Stats.h"
#include "../../Util/FCBots_Util.h"

namespace FCBots::Items
{
namespace
{
// Starter kit from PlayerStart.StarterKit. Warstalker 187644 is the Alliance copy; 187642 is Horde-only and is left out
// until Horde races come back.
using FCBots::Util::KitMounts;
using FCBots::Util::KitBag;
using FCBots::Util::KitReagentBag;

// Bag equip slots are INVENTORY_SLOT_BAG_START..INVENTORY_SLOT_BAG_END-1 (30..33); the reagent bag has its own slot.
constexpr std::uint8_t BagSlotFirst = INVENTORY_SLOT_BAG_START;
constexpr std::uint8_t BagSlotEnd = INVENTORY_SLOT_BAG_END;
constexpr std::uint8_t ReagentSlot = REAGENT_BAG_SLOT_START;

// Looting takes time, as it does for a player. The bot kneels for LootKneelTime before taking anything,
// then waits LootPauseTime after taking it before it moves on.
constexpr std::chrono::seconds LootKneelTime{ 3 };
constexpr std::chrono::seconds LootPauseTime{ 3 };

struct LootTimer
{
    bool started = false;
    bool looted = false;
    std::chrono::steady_clock::time_point until;
};

// Loot timers per bot, keyed by the bot's guid counter.
std::unordered_map<std::uint64_t, LootTimer> LootTimers;

// Loot is taken from this range. Bots do not walk back to a corpse yet.
constexpr float LootRangeYards = 5.0f;

// Packed position used by Player::SwapItem: (bag << 8) | slot.
constexpr std::uint16_t PosOf(std::uint8_t bag, std::uint8_t slot)
{
    return static_cast<std::uint16_t>((static_cast<std::uint16_t>(bag) << 8) | slot);
}

// First empty backpack slot, or -1 when the backpack is full.
int FindFreeBackpackSlot(Player* bot)
{
    for (std::uint8_t slot = INVENTORY_SLOT_ITEM_START; slot < INVENTORY_SLOT_ITEM_END; ++slot)
    {
        if (!bot->GetItemByPos(INVENTORY_SLOT_BAG_0, slot))
            return slot;
    }
    return -1;
}

// Backpack slot holding an item with this entry, or -1.
int FindInBackpack(Player* bot, std::uint32_t entry)
{
    for (std::uint8_t slot = INVENTORY_SLOT_ITEM_START; slot < INVENTORY_SLOT_ITEM_END; ++slot)
    {
        Item* item = bot->GetItemByPos(INVENTORY_SLOT_BAG_0, slot);
        if (item && item->GetEntry() == entry)
            return slot;
    }
    return -1;
}

// True when a kit bag is already equipped, so the kit was given before.
bool HasKitBagEquipped(Player* bot)
{
    for (std::uint8_t slot = BagSlotFirst; slot <= ReagentSlot; ++slot)
    {
        Item* bag = bot->GetItemByPos(INVENTORY_SLOT_BAG_0, slot);
        if (bag && (bag->GetEntry() == KitBag || bag->GetEntry() == KitReagentBag))
            return true;
    }
    return false;
}

// Empties one equipped bag into free backpack slots, then moves the bag itself to the backpack.
// Returns false when there is not enough free space, leaving the bag in place.
bool RemoveBag(Player* bot, std::uint8_t bagSlot)
{
    Item* bag = bot->GetItemByPos(INVENTORY_SLOT_BAG_0, bagSlot);
    if (!bag)
        return true;

    if (bag->IsBag())
    {
        Bag* container = static_cast<Bag*>(bag);
        for (std::uint8_t slot = 0; slot < container->GetBagSize(); ++slot)
        {
            if (!bot->GetItemByPos(bagSlot, slot))
                continue;

            int const free = FindFreeBackpackSlot(bot);
            if (free < 0)
            {
                TC_LOG_ERROR("scripts", "FCBots items: {} has no free backpack slot to empty bag {}", bot->GetName(), bagSlot);
                return false;
            }
            bot->SwapItem(PosOf(bagSlot, slot), PosOf(INVENTORY_SLOT_BAG_0, static_cast<std::uint8_t>(free)));
        }
    }

    int const free = FindFreeBackpackSlot(bot);
    if (free < 0)
    {
        TC_LOG_ERROR("scripts", "FCBots items: {} has no free backpack slot for old bag {}", bot->GetName(), bagSlot);
        return false;
    }
    bot->SwapItem(PosOf(INVENTORY_SLOT_BAG_0, bagSlot), PosOf(INVENTORY_SLOT_BAG_0, static_cast<std::uint8_t>(free)));
    FCBOTS_DEBUG("FCBots items: {} removed old bag from slot {}", bot->GetName(), bagSlot);
    return true;
}

// Learns every spell that the mount item teaches, then consumes the item.
void LearnMount(Player* bot, std::uint32_t entry)
{
    int const slot = FindInBackpack(bot, entry);
    if (slot < 0)
        return;

    ItemTemplate const* proto = sObjectMgr->GetItemTemplate(entry);
    if (!proto)
        return;

    for (ItemEffectEntry const* effect : proto->Effects)
    {
        if (!effect || effect->SpellID <= 0)
            continue;

        SpellInfo const* spell = sSpellMgr->GetSpellInfo(static_cast<std::uint32_t>(effect->SpellID), DIFFICULTY_NONE);
        if (!spell)
            continue;

        for (SpellEffectInfo const& spellEffect : spell->GetEffects())
        {
            if (spellEffect.IsEffect(SPELL_EFFECT_LEARN_SPELL) && spellEffect.TriggerSpell > 0)
                bot->LearnSpell(static_cast<std::uint32_t>(spellEffect.TriggerSpell), false);
        }
    }

    bot->DestroyItemCount(entry, 1, true);
    FCBOTS_DEBUG("FCBots items: {} learned mount item {}", bot->GetName(), entry);
}

// Equipment slots an item of this inventory type can go into (up to two, such as rings and trinkets).
struct EquipSlots
{
    std::array<std::uint8_t, 2> Slot{};
    std::uint8_t Count = 0;
};

EquipSlots SlotsFor(InventoryType type)
{
    auto one = [](std::uint8_t a) { return EquipSlots{ { a, 0 }, 1 }; };
    auto two = [](std::uint8_t a, std::uint8_t b) { return EquipSlots{ { a, b }, 2 }; };

    switch (type)
    {
        case INVTYPE_HEAD:          return one(EQUIPMENT_SLOT_HEAD);
        case INVTYPE_NECK:          return one(EQUIPMENT_SLOT_NECK);
        case INVTYPE_SHOULDERS:     return one(EQUIPMENT_SLOT_SHOULDERS);
        case INVTYPE_CHEST:
        case INVTYPE_ROBE:          return one(EQUIPMENT_SLOT_CHEST);
        case INVTYPE_WAIST:         return one(EQUIPMENT_SLOT_WAIST);
        case INVTYPE_LEGS:          return one(EQUIPMENT_SLOT_LEGS);
        case INVTYPE_FEET:          return one(EQUIPMENT_SLOT_FEET);
        case INVTYPE_WRISTS:        return one(EQUIPMENT_SLOT_WRISTS);
        case INVTYPE_HANDS:         return one(EQUIPMENT_SLOT_HANDS);
        case INVTYPE_FINGER:        return two(EQUIPMENT_SLOT_FINGER1, EQUIPMENT_SLOT_FINGER2);
        case INVTYPE_TRINKET:       return two(EQUIPMENT_SLOT_TRINKET1, EQUIPMENT_SLOT_TRINKET2);
        case INVTYPE_CLOAK:         return one(EQUIPMENT_SLOT_BACK);
        case INVTYPE_WEAPON:
        case INVTYPE_WEAPONMAINHAND:
        case INVTYPE_2HWEAPON:      return one(EQUIPMENT_SLOT_MAINHAND);
        case INVTYPE_WEAPONOFFHAND:
        case INVTYPE_SHIELD:
        case INVTYPE_HOLDABLE:      return one(EQUIPMENT_SLOT_OFFHAND);
        case INVTYPE_RANGED:
        case INVTYPE_RANGEDRIGHT:   return one(EQUIPMENT_SLOT_RANGED);
        default:                    return EquipSlots{};
    }
}

// Item level and total stat score of an item. Empty slots rate 0 on both.
struct Rating
{
    float Level = 0.0f;
    float Score = 0.0f;
};

Rating RatingOf(Player* bot, Item* item)
{
    if (!item)
        return Rating{};

    Rating rating;
    rating.Level = static_cast<float>(item->GetItemLevel(bot));
    rating.Score = Support::StatScore(bot, item) + Support::EnchantScore(item) + Support::GemScore(item);
    return rating;
}

// Stores an armour or weapon and equips it when it is an upgrade for its slot. Returns true when the item was taken.
// Upgrade means a higher item level with no loss in class stat score, compared against the weakest slot it can fill.
bool TryEquipUpgrade(Player* bot, std::uint32_t itemId, ItemContext context)
{
    ItemTemplate const* proto = sObjectMgr->GetItemTemplate(itemId);
    if (!proto || (!proto->IsArmor() && !proto->IsWeapon()))
        return false;

    if (bot->CanUseItem(proto) != EQUIP_ERR_OK)
        return false;

    EquipSlots const slots = SlotsFor(proto->GetInventoryType());
    if (slots.Count == 0)
        return false;

    // Score the candidate on a temporary item. It is only stored when it is an upgrade.
    Item* candidate = Item::CreateItem(itemId, 1, context, bot);
    if (!candidate)
        return false;
    Rating const candidateRating = RatingOf(bot, candidate);
    delete candidate;

    // Pick the weakest slot this item can fill, so a ring or trinket replaces the lower one.
    std::uint8_t target = slots.Slot[0];
    Rating weakest = RatingOf(bot, bot->GetItemByPos(INVENTORY_SLOT_BAG_0, target));
    for (std::uint8_t i = 1; i < slots.Count; ++i)
    {
        std::uint8_t const slot = slots.Slot[i];
        Rating const rating = RatingOf(bot, bot->GetItemByPos(INVENTORY_SLOT_BAG_0, slot));
        if (rating.Level < weakest.Level)
        {
            weakest = rating;
            target = slot;
        }
    }

    if (candidateRating.Level <= weakest.Level || candidateRating.Score < weakest.Score)
        return false;

    Item* const old = bot->GetItemByPos(INVENTORY_SLOT_BAG_0, target);
    if (!bot->StoreNewItemInBestSlots(itemId, 1, context))
        return false;

    // The core may have equipped it straight away. Otherwise it is in the backpack and gets swapped onto the slot.
    int const slot = FindInBackpack(bot, itemId);
    if (slot < 0)
    {
        FCBOTS_DEBUG("FCBots items: {} stored item {} without a swap", bot->GetName(), itemId);
        return true;
    }

    bot->SwapItem(PosOf(INVENTORY_SLOT_BAG_0, static_cast<std::uint8_t>(slot)), PosOf(INVENTORY_SLOT_BAG_0, target));

    Item* const equipped = bot->GetItemByPos(INVENTORY_SLOT_BAG_0, target);
    if (!equipped || equipped->GetEntry() != itemId)
    {
        TC_LOG_ERROR("scripts", "FCBots items: {} could not equip item {} in slot {}", bot->GetName(), itemId, target);
        return true; // stored in the backpack, not equipped
    }

    // The old item moved to the backpack slot the new one came from. Drop it to keep the bags clear.
    if (old)
        bot->DestroyItem(INVENTORY_SLOT_BAG_0, static_cast<std::uint8_t>(slot), true);

    FCBOTS_DEBUG("FCBots items: {} equipped item {} in slot {}", bot->GetName(), itemId, target);
    return true;
}
}

// Mounting starts at level 10, the level riding becomes available in the core.
constexpr std::uint8_t MountMinLevel = 10;

// Finds the spell a starter-kit mount teaches, if the bot knows it, and casts it.
bool TryMount(Player* bot)
{
    if (!bot)
        return false;
    if (bot->IsMounted())
        return true;
    if (bot->GetLevel() < MountMinLevel)
        return false;
    if (bot->IsInCombat())
        return false;

    for (std::uint32_t entry : KitMounts)
    {
        ItemTemplate const* proto = sObjectMgr->GetItemTemplate(entry);
        if (!proto)
            continue;

        for (ItemEffectEntry const* effect : proto->Effects)
        {
            if (!effect || effect->SpellID <= 0)
                continue;

            SpellInfo const* spell = sSpellMgr->GetSpellInfo(static_cast<std::uint32_t>(effect->SpellID), DIFFICULTY_NONE);
            if (!spell)
                continue;

            for (SpellEffectInfo const& spellEffect : spell->GetEffects())
            {
                if (!spellEffect.IsEffect(SPELL_EFFECT_LEARN_SPELL) || spellEffect.TriggerSpell <= 0)
                    continue;

                std::uint32_t const mountSpell = static_cast<std::uint32_t>(spellEffect.TriggerSpell);
                if (!bot->HasSpell(mountSpell))
                    continue;

                SpellCastResult const result = bot->CastSpell(bot, mountSpell, CastSpellExtraArgs());
                if (result != SPELL_CAST_OK)
                {
                    FCBOTS_DEBUG("FCBots mount: {} cannot cast mount spell {} (result {})", bot->GetName(), mountSpell, static_cast<int>(result));
                    return false;
                }
                FCBOTS_DEBUG("FCBots mount: {} mounts with spell {} at level {}", bot->GetName(), mountSpell, static_cast<unsigned>(bot->GetLevel()));
                return true;
            }
        }
    }

    FCBOTS_DEBUG("FCBots mount: {} at level {} knows no starter mount spell", bot->GetName(), static_cast<unsigned>(bot->GetLevel()));
    return false;
}

void DismountForFight(Player* bot)
{
    if (bot && bot->IsMounted())
    {
        bot->Dismount();
        FCBOTS_DEBUG("FCBots mount: {} dismounts for a fight", bot->GetName());
    }
}

void EnsureStarterKit(Player* bot)
{
    if (!bot || HasKitBagEquipped(bot))
        return;

    // Empty and remove whatever bags the bot has now.
    for (std::uint8_t slot = BagSlotFirst; slot <= ReagentSlot; ++slot)
    {
        if (!RemoveBag(bot, slot))
            return; // try again on the next tick once space is free
    }

    // Give the kit through the core (not the mailbox).
    for (std::uint32_t entry : KitMounts)
        bot->StoreNewItemInBestSlots(entry, 1, ItemContext::NONE);
    for (int i = 0; i < 4; ++i)
        bot->StoreNewItemInBestSlots(KitBag, 1, ItemContext::NONE);
    bot->StoreNewItemInBestSlots(KitReagentBag, 1, ItemContext::NONE);

    // Learn the mounts (summoning waits for level 10 in the core).
    for (std::uint32_t entry : KitMounts)
        LearnMount(bot, entry);

    // Equip the reagent bag into its own slot.
    if (int const slot = FindInBackpack(bot, KitReagentBag); slot >= 0 && !bot->GetItemByPos(INVENTORY_SLOT_BAG_0, ReagentSlot))
        bot->SwapItem(PosOf(INVENTORY_SLOT_BAG_0, static_cast<std::uint8_t>(slot)), PosOf(INVENTORY_SLOT_BAG_0, ReagentSlot));

    // Equip the backpacks into the free bag slots.
    for (std::uint8_t bagSlot = BagSlotFirst; bagSlot < BagSlotEnd; ++bagSlot)
    {
        if (bot->GetItemByPos(INVENTORY_SLOT_BAG_0, bagSlot))
            continue;

        int const slot = FindInBackpack(bot, KitBag);
        if (slot < 0)
            break;
        bot->SwapItem(PosOf(INVENTORY_SLOT_BAG_0, static_cast<std::uint8_t>(slot)), PosOf(INVENTORY_SLOT_BAG_0, bagSlot));
    }

    FCBOTS_DEBUG("FCBots items: {} starter kit applied", bot->GetName());
}

bool LootCorpse(Player* bot, ObjectGuid const& corpseGuid)
{
    if (!bot)
        return true;

    Creature* corpse = ObjectAccessor::GetCreature(*bot, corpseGuid);
    if (!corpse)
        return true; // gone, or not a creature

    if (corpse->IsAlive())
        return false; // still fighting

    if (corpse->GetDistance(bot) > LootRangeYards)
        return true; // out of reach; bots do not walk back to corpses yet

    Loot* loot = corpse->GetLootForPlayer(bot);
    if (!loot)
        return true;

    auto const now = std::chrono::steady_clock::now();
    auto const botKey = bot->GetGUID().GetCounter();
    LootTimer& timer = LootTimers[botKey];

    // First visit: kneel, and take nothing until the kneel time is up.
    if (!timer.started)
    {
        timer.started = true;
        timer.until = now + LootKneelTime;
        bot->SetEmoteState(EMOTE_STATE_LOOT);
        return false;
    }

    // Items are already taken: wait out the pause, then the bot is free to move again.
    if (timer.looted)
    {
        if (now < timer.until)
            return false;
        LootTimers.erase(botKey);
        return true;
    }

    if (now < timer.until)
        return false; // still kneeling

    if (loot->gold > 0)
    {
        bot->ModifyMoney(loot->gold);
        FCBOTS_DEBUG("FCBots items: {} took {} copper from corpse", bot->GetName(), loot->gold);
        loot->gold = 0;
    }

    for (LootItem& item : loot->items)
    {
        if (item.is_looted)
            continue;

        // Quest items are always taken. Everything else only when it is an armour or weapon upgrade.
        bool const taken = item.needs_quest
            ? bot->StoreNewItemInBestSlots(item.itemid, item.count, item.context)
            : TryEquipUpgrade(bot, item.itemid, item.context);
        if (!taken)
            continue;

        item.is_looted = true;
        if (loot->unlootedCount > 0)
            --loot->unlootedCount;
    }

    // Stand up and start the pause. The corpse is done on the tick after the pause ends.
    bot->SetEmoteState(EMOTE_STATE_NONE);
    timer.looted = true;
    timer.until = now + LootPauseTime;
    return false;
}

bool IsLootBusy(Player const* bot)
{
    auto it = LootTimers.find(bot->GetGUID().GetCounter());
    return it != LootTimers.end() && std::chrono::steady_clock::now() < it->second.until;
}
}
