#include "Warrior_Bot.h"

#include "DB2Stores.h"
#include "DBCEnums.h"
#include "../../FCBots_Log.h"
#include "Player.h"
#include "SpellAuras.h"
#include "SpellHistory.h"
#include "SpellInfo.h"
#include "SpellMgr.h"
#include "Unit.h"
#include "../../Ai/Class/Warrior/Warrior_Spells.h"
#include "../../Ai/Class/Warrior/Warrior_Talents.h"
#include "../../Ai/Race/Human/Human_Racials.h"

namespace FCBots::Class::Warrior::Bot
{
namespace
{
// Massacre (281001) is the Protection talent that moves Execute to 35% health.
constexpr std::uint32_t SPELL_MASSACRE_TALENT = 281001u;

// Known, off cooldown, and in range of the target.
bool CanCastOn(Player* bot, Unit* target, std::uint32_t spellId)
{
    if (!bot->HasSpell(spellId))
        return false;

    SpellInfo const* info = sSpellMgr->GetSpellInfo(spellId, DIFFICULTY_NONE);
    if (!info)
        return false;

    if (!bot->GetSpellHistory()->IsReady(info))
        return false;

    // Level gate: a spell is used only once the bot has reached its level.
    if (info->SpellLevel > bot->GetLevel())
        return false;

    // Power: a cast with too little rage is refused (SPELL_FAILED_NO_POWER, code 108). Checked before the cast.
    for (SpellPowerCost const& cost : info->CalcPowerCost(bot, info->GetSchoolMask()))
    {
        if (cost.Amount > 0 && bot->GetPower(cost.Power) < cost.Amount)
            return false;
    }

    // Global cooldown: a cast inside it is refused (SPELL_FAILED_NOT_READY, code 91).
    if (info->StartRecoveryTime != 0 && bot->GetSpellHistory()->HasGlobalCooldown(info))
        return false;

    if (target)
    {
        float const maxRange = info->GetMaxRange(true, bot);
        bool const inRange = (maxRange == 0.0f) ? bot->IsWithinMeleeRange(target)
                                                : bot->IsWithinCombatRange(target, maxRange);
        // Charge and similar spells need a minimum distance (8 yards for Charge); closer than that they fail.
        float const minRange = info->GetMinRange(true);
        bool const pastMinRange = bot->GetDistance(target) >= minRange;
        if (!inRange || !pastMinRange)
            return false;
    }
    return true;
}

Engine::BotView ReadView(Player* bot, Unit* target)
{
    Engine::BotView view;

    // Talent points at this level, from the server's own table.
    view.TalentPointsAtLevel = static_cast<std::uint32_t>(
        sDB2Manager.GetNumTalentsAtLevel(bot->GetLevel(), static_cast<Classes>(bot->GetClass())));

    view.ApplyTrait = [bot](std::int32_t nodeEntryId, std::int32_t rank, std::int32_t granted, bool on)
    {
        bot->ApplyTraitEntry(nodeEntryId, rank, granted, on);
        // Also write the node into the active config, so the inspect view lists it (core patch, see core-patches doc).
        bot->SetActiveTraitEntry(nodeEntryId, on ? rank : 0, on ? granted : 0);
    };

    // A talent pick counts as taken when the bot knows the spell it teaches. Known spells are saved with the
    // character, so this survives a restart the same way a player's talents do.
    view.TraitRank = [bot](FCBots::Class::Warrior::Talents::TalentPick const& pick) -> std::uint32_t
    {
        return bot->HasSpell(pick.SpellId) ? pick.Rank : 0u;
    };

    // Rage is stored as raw points (Player.cpp compares it to max rage directly).
    view.Combat.Rage = static_cast<std::uint32_t>(bot->GetPower(POWER_RAGE));
    view.Combat.PlayerHealthPct = static_cast<std::uint32_t>(bot->GetHealthPct());
    view.Combat.TargetCasting = target && target->IsNonMeleeSpellCast(false);
    // Proxy for "several enemies": how many units are attacking the bot now.
    view.Combat.EnemiesNearby = static_cast<std::uint32_t>(bot->getAttackers().size());
    view.Combat.TargetHealthPct = target ? static_cast<std::uint32_t>(target->GetHealthPct()) : 100u;

    // Bot-side auras.
    view.Combat.SuddenDeathActive = bot->HasAura(SPELL_SUDDEN_DEATH);
    if (Aura* sudden = bot->GetAura(SPELL_SUDDEN_DEATH))
        view.Combat.SuddenDeathStacks = sudden->GetStackAmount();
    // TODO(UNVERIFIED): Opportunist stack buff is read from the talent spell 444774. Confirm the buff ID.
    if (Aura* opportunist = bot->GetAura(444774u))
        view.Combat.OpportunistStacks = opportunist->GetStackAmount();
    view.Combat.HackAndSlashActive = bot->HasAura(SPELL_HACK_AND_SLASH);
    view.Combat.HasProtExecuteTalent = bot->HasSpell(SPELL_MASSACRE_TALENT);
    view.Combat.CooldownsActive = bot->HasAura(SPELL_RECKLESSNESS);
    if (Aura* imminent = bot->GetAura(SPELL_IMMINENT_DEMISE))
        view.Combat.ImminentDemiseStacks = imminent->GetStackAmount();

    // Target-side auras applied by this bot.
    if (target)
    {
        view.Combat.ColossusSmashActive = target->HasAura(SPELL_COLOSSUS_SMASH, bot->GetGUID());
        if (Aura* rend = target->GetAura(SPELL_REND_ARMS, bot->GetGUID()))
            view.Combat.RendRemainingMs = static_cast<std::uint32_t>(rend->GetDuration());
    }

    view.CanCast = [bot, target](std::uint32_t spellId) { return CanCastOn(bot, target, spellId); };
    return view;
}
}

namespace
{
// Casts a self buff when the bot knows it, is at its level, is off cooldown, and the aura is not already up.
bool CastBuffIfMissing(Player* bot, std::uint32_t spellId)
{
    if (!bot->HasSpell(spellId) || bot->HasAura(spellId))
        return false;

    SpellInfo const* info = sSpellMgr->GetSpellInfo(spellId, DIFFICULTY_NONE);
    if (!info || info->SpellLevel > bot->GetLevel() || !bot->GetSpellHistory()->IsReady(info))
        return false;

    SpellCastResult const result = bot->CastSpell(bot, spellId, CastSpellExtraArgs{});
    if (result != SPELL_CAST_OK)
    {
        FCBOTS_DEBUG("FCBots buff: {} cannot cast {} (result {})", bot->GetName(), spellId, static_cast<int>(result));
        return false;
    }
    FCBOTS_DEBUG("FCBots buff: {} cast {}", bot->GetName(), spellId);
    return true;
}

// Buffs and survival spells, checked before any attack. Survival comes first when the bot is hurt in a fight.
// Returns true when a buff was cast this tick.
bool TryBuff(Player* bot)
{
    bool const inFight = !bot->getAttackers().empty();
    float const healthPct = bot->GetHealthPct();

    if (inFight && healthPct < 50.0f && CastBuffIfMissing(bot, SPELL_RALLYING_CRY))
        return true;
    if (inFight && healthPct < 70.0f && CastBuffIfMissing(bot, SPELL_IGNORE_PAIN))
        return true;
    if (inFight && CastBuffIfMissing(bot, SPELL_SHIELD_BLOCK))
        return true;
    if (CastBuffIfMissing(bot, SPELL_BATTLE_SHOUT))
        return true;
    if (CastBuffIfMissing(bot, SPELL_ENRAGE_AURA))
        return true;
    return false;
}
}

std::uint32_t TickBot(Player* bot, Unit* target, Engine::BotSetup const& setup, Engine::BotProgress& progress)
{
    // Racials first: passives are learned once, and Will to Survive is cast when the bot is stunned.
    FCBots::Race::Human::LearnRacials(bot);
    if (FCBots::Race::Human::TryWillToSurvive(bot))
        return 0u;

    // Buffs and survival spells are kept up before any attack.
    if (TryBuff(bot))
        return 0u;

    Engine::BotView view = ReadView(bot, target);
    Engine::TickResult result = Engine::Tick(setup, view, progress);

    // Rotation spells need a target. With none, a cast went at the bot itself and was refused (result 13, dist 0).
    if (result.SpellToCast && target)
    {
        SpellCastResult const castResult = bot->CastSpell(target, result.SpellToCast, CastSpellExtraArgs{});
        if (castResult != SPELL_CAST_OK)
        {
            // Distance and line of sight are logged with each refusal, to tell range and path problems apart.
            float const dist = target ? bot->GetDistance(target) : 0.0f;
            bool const los = target && bot->IsWithinLOSInMap(target);
            // TEMPORARY (remove when the rage check is confirmed, see claude/fcbots-working-rules.md): rage and the
            // computed cost at refusal, to see why Slam is refused for no power.
            SpellInfo const* refused = sSpellMgr->GetSpellInfo(result.SpellToCast, DIFFICULTY_NONE);
            int32 const cost = refused && !refused->CalcPowerCost(bot, refused->GetSchoolMask()).empty()
                ? refused->CalcPowerCost(bot, refused->GetSchoolMask()).front().Amount : -1;
            FCBOTS_DEBUG("FCBots spell: {} cannot cast {} (result {}) dist={:.1f} los={} rage={} cost={}", bot->GetName(), result.SpellToCast,
                static_cast<int>(castResult), dist, los ? 1 : 0, bot->GetPower(POWER_RAGE), cost);
        }
    }
    return result.SpellToCast;
}
}
