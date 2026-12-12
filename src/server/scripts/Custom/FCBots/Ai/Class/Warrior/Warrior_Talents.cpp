#include "Warrior_Talents.h"

#include <algorithm>

namespace FCBots::Class::Warrior::Talents
{
namespace
{
// The BYPASS_* constants decide whether the prerequisite and level checks are skipped.
// The bypass path applies nodes with Player::ApplyTraitEntry, which does not check either.
// The checked path is not written yet, so when the bypass is off the spend stops here
// instead of silently skipping the checks.
// TODO: write the checked path (prerequisite and level gates) before turning the bypass off.
bool RequirementsBypassed()
{
    return BYPASS_PREREQUISITES && BYPASS_LEVEL_GATES;
}

bool IsHeroPick(TalentPick const& pick)
{
    return pick.SubTree != 0u;
}

// Ranks a pick already has in the saved config, capped at what the pick needs.
std::uint32_t HaveRanks(TalentPick const& pick, TraitRankFn const& rankOf)
{
    return std::min(rankOf(pick), pick.Rank);
}
}

std::uint32_t BuildTotalPoints(TalentPick const* build, std::size_t count)
{
    std::uint32_t total = 0u;
    for (std::size_t i = 0; i < count; ++i)
        total += build[i].Rank;
    return total;
}

std::uint32_t SpentPoints(TalentPick const* build, std::size_t count, TraitRankFn const& rankOf)
{
    std::uint32_t spent = 0u;
    for (std::size_t i = 0; i < count; ++i)
        spent += HaveRanks(build[i], rankOf);
    return spent;
}

void WriteKnownPicks(TalentPick const* build, std::size_t count, TraitRankFn const& rankOf, TraitApplyFn const& apply)
{
    for (std::size_t i = 0; i < count; ++i)
    {
        std::uint32_t const have = HaveRanks(build[i], rankOf);
        if (have > 0u)
            apply(static_cast<std::int32_t>(build[i].TraitNodeEntryId), static_cast<std::int32_t>(have), 0, true);
    }
}

std::uint32_t SpendTalentPoints(TalentPick const* build, std::size_t count,
    std::uint32_t availablePoints, TraitRankFn const& rankOf, TraitApplyFn const& apply)
{
    // Points already saved count against the caps, per pool.
    std::uint32_t specUsed = 0u;
    std::uint32_t heroUsed = 0u;
    for (std::size_t i = 0; i < count; ++i)
    {
        if (IsHeroPick(build[i]))
            heroUsed += HaveRanks(build[i], rankOf);
        else
            specUsed += HaveRanks(build[i], rankOf);
    }

    std::uint32_t spent = 0u;
    for (std::size_t i = 0; i < count; ++i)
    {
        if (!RequirementsBypassed())
            break;

        TalentPick const& pick = build[i];
        std::uint32_t const have = HaveRanks(pick, rankOf);
        if (have >= pick.Rank)
            continue; // already saved at full rank

        // Only the missing ranks cost points. Stop at the first pick that cannot be afforded so the order is kept.
        std::uint32_t const need = pick.Rank - have;
        if (need > availablePoints)
            break;

        if (!BYPASS_POINT_CAPS)
        {
            bool const hero = IsHeroPick(pick);
            std::uint32_t const used = hero ? heroUsed : specUsed;
            std::uint32_t const cap = hero ? CAP_HERO_TREE : (CAP_CLASS_TREE + CAP_SPEC_TREE);
            if (used + need > cap)
                break;
        }

        apply(static_cast<std::int32_t>(pick.TraitNodeEntryId),
              static_cast<std::int32_t>(pick.Rank), 0, true);

        if (IsHeroPick(pick))
            heroUsed += need;
        else
            specUsed += need;

        availablePoints -= need;
        spent += need;
    }
    return spent;
}
}
