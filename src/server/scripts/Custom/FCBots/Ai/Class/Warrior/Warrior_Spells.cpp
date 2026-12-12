#include "Warrior_Spells.h"

#include "Player.h"
#include "SpellInfo.h"
#include "SpellMgr.h"
#include <unordered_map>

// Spell and cooldown values are in the header.

namespace FCBots::Class::Warrior::Spells
{
namespace
{
constexpr std::size_t RoleCount = 7u; // one list per Role value, None to Passive

struct RoleCache
{
    std::size_t SpellCount = 0u;
    std::vector<std::uint32_t> ByRole[RoleCount];
};

// Keyed by the bot's guid counter, never by pointer (guardrail 13).
std::unordered_map<std::uint64_t, RoleCache> Cache;
}

Role ClassifyRole(SpellInfo const* info)
{
    if (!info)
        return Role::None;

    if (info->IsPassive())
        return Role::Passive;

    if (info->HasEffect(SPELL_EFFECT_INTERRUPT_CAST))
        return Role::Interrupt;

    if (info->HasEffect(SPELL_EFFECT_CHARGE))
        return Role::Closer;

    bool const damages = info->HasEffect(SPELL_EFFECT_SCHOOL_DAMAGE)
        || info->HasEffect(SPELL_EFFECT_WEAPON_PERCENT_DAMAGE)
        || info->HasEffect(SPELL_EFFECT_NORMALIZED_WEAPON_DMG);
    if (info->IsPositive())
        return Role::Buff;

    if (!damages)
        return Role::None;

    return info->IsTargetingArea() ? Role::Area : Role::Damage;
}

std::vector<std::uint32_t> KnownWithRole(Player* bot, Role role)
{
    if (!bot)
        return {};

    RoleCache& cache = Cache[static_cast<std::uint64_t>(bot->GetGUID().GetCounter())];
    std::size_t const count = bot->GetSpellMap().size();
    if (cache.SpellCount != count)
    {
        cache.SpellCount = count;
        for (std::vector<std::uint32_t>& list : cache.ByRole)
            list.clear();

        for (auto const& known : bot->GetSpellMap())
        {
            if (!bot->HasSpell(known.first))
                continue;

            SpellInfo const* info = sSpellMgr->GetSpellInfo(known.first, DIFFICULTY_NONE);
            cache.ByRole[static_cast<std::size_t>(ClassifyRole(info))].push_back(known.first);
        }
    }

    return cache.ByRole[static_cast<std::size_t>(role)];
}
}
