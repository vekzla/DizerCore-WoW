#include "FCBots_Target.h"

#include <cstdint>
#include <vector>

#include "CellImpl.h"
#include "Creature.h"
#include "FCBots_Log.h"
#include "GridNotifiers.h"
#include "GridNotifiersImpl.h"
#include "LootMgr.h"
#include "MotionMaster.h"
#include "MovementDefines.h"
#include "ObjectMgr.h"
#include "Player.h"
#include "QuestDef.h"
#include "Unit.h"

namespace FCBots::Target
{
namespace
{
// Yards. A new target is searched for within AcquireRange; the current one is dropped beyond LeashRange.
// Quest POI search is 100 yards, per design. Leash is wider so a bot does not drop a POI target at the edge.
constexpr float AcquireRange = 100.0f;
constexpr float LeashRange = 120.0f;

// Chase stops at this edge distance. 0.5 yards makes the core trim paths to points almost on top of each other
// (MoveSplineInitArgs::_checkPathLengths fails). 3 yards stopped the bot outside melee range in game.
// 1.5 yards brings bots into melee in game (tested 2026-12-02).
constexpr float MeleeChaseMaxRange = 1.5f;

// Half-angle the bot must face within to swing: 120 degrees in total, same arc as the core swing check.
constexpr float MeleeFrontArc = 2.0f * 3.14159265f / 3.0f;

// Health rules (percent of max health). Below DisengageHealthPct the bot stops, drops aggro and runs.
// New fights start only at EngageHealthPct or higher. Healing (potion, racial) is not built yet.
constexpr float DisengageHealthPct = 50.0f;
constexpr float EngageHealthPct = 90.0f;
constexpr std::uint32_t FleeTimeMs = 5000u;

// Nearest attackable hostile creature. Players are never picked, so the bot does not attack
// real players or their pets. Shaped like Trinity::NearestAttackableUnitInObjectRangeCheck.
// True when an incomplete quest of the bot needs this creature entry as a kill objective.
bool IsQuestTarget(Player* bot, Unit const* unit)
{
    for (auto const& [questId, status] : bot->getQuestStatusMap())
    {
        if (status.Status != QUEST_STATUS_INCOMPLETE)
            continue;

        Quest const* quest = sObjectMgr->GetQuestTemplate(questId);
        if (!quest)
            continue;

        for (QuestObjective const& objective : quest->GetObjectives())
        {
            if (objective.Type == QUEST_OBJECTIVE_MONSTER && objective.ObjectID == static_cast<int32>(unit->GetEntry()))
                return true;
        }
    }
    return false;
}

// True when this creature has the bot on its threat list, i.e. it is attacking the bot.
bool IsAttackingBot(Player* bot, Unit const* unit)
{
    return unit->GetThreatManager().IsThreatenedBy(bot);
}

// The player a creature is fighting, if that player is a player or a player's pet.
Player* EngagedPlayer(Unit const* unit)
{
    Unit* victim = unit->GetVictim();
    return victim ? victim->GetCharmerOrOwnerPlayerOrPlayerItself() : nullptr;
}

// True when the creature is fighting a player outside this bot's group. Such a creature is left alone.
bool EngagedWithOutsider(Player* bot, Unit const* unit)
{
    Player* owner = EngagedPlayer(unit);
    return owner && owner != bot && !bot->IsInSameGroupWith(owner);
}

// True when the creature is fighting a member of this bot's group.
bool EngagedWithGroupMember(Player* bot, Unit const* unit)
{
    Player* owner = EngagedPlayer(unit);
    return owner && owner != bot && bot->IsInSameGroupWith(owner);
}

// A bot fights a creature only when it is needed by a quest, attacking the bot, or fighting a group member.
// Creatures fighting a player outside the group are skipped; idle hostile mobs are never pulled.
// True when the creature drops a quest item this bot still needs, such as quest 18's item 752 from creature 38.
bool DropsNeededQuestItem(Player* bot, Unit const* unit)
{
    Creature const* creature = unit->ToCreature();
    if (!creature)
        return false;
    return LootTemplates_Creature.HaveQuestLootForPlayer(creature->GetLootId(), bot);
}

bool IsAllowedTarget(Player* bot, Unit const* unit)
{
    if (EngagedWithOutsider(bot, unit))
        return false;
    return IsQuestTarget(bot, unit) || DropsNeededQuestItem(bot, unit) || IsAttackingBot(bot, unit)
        || EngagedWithGroupMember(bot, unit);
}

class NearestHostileMobCheck
{
public:
    NearestHostileMobCheck(Player* bot, float range) : _bot(bot), _range(range) { }

    bool operator()(Unit* unit)
    {
        if (unit->GetTypeId() != TYPEID_UNIT)
            return false;
        if (!unit->isTargetableForAttack())
            return false;
        if (!unit->GetCharmerOrOwnerGUID().IsEmpty())
            return false;
        if (!IsAllowedTarget(_bot, unit))
            return false;
        if (!_bot->IsWithinDistInMap(unit, _range))
            return false;

        _range = _bot->GetDistance(unit); // nearer units win on the following checks
        return true;
    }

private:
    Player* _bot;
    float _range;
};

Unit* FindNearestHostileMob(Player* bot)
{
    NearestHostileMobCheck check(bot, AcquireRange);
    Unit* found = nullptr;
    Trinity::UnitLastSearcher<NearestHostileMobCheck> searcher(bot, found, check);
    Cell::VisitAllObjects(bot, searcher, AcquireRange);
    return found;
}

bool IsStillValid(Player* bot, Unit* target)
{
    return target
        && target->IsInWorld()
        && target->IsAlive()
        && target->isTargetableForAttack()
        && IsAllowedTarget(bot, target)
        && bot->IsWithinDistInMap(target, LeashRange);
}

// Hostile creature currently attacking the bot, nearest first. Null when nothing is attacking.
Unit* FindAttacker(Player* bot)
{
    Unit* found = nullptr;
    for (Unit* attacker : bot->getAttackers())
    {
        if (!attacker || attacker->GetTypeId() != TYPEID_UNIT)
            continue;
        if (!IsStillValid(bot, attacker))
            continue;
        if (!found || bot->GetDistance(attacker) < bot->GetDistance(found))
            found = attacker;
    }
    return found;
}

// Drops the current victim and stops chasing it.
void DropTarget(Player* bot)
{
    bot->AttackStop();
    bot->GetMotionMaster()->Remove(CHASE_MOTION_TYPE);
}

// Stops the fight: clears every attacker's threat on the bot, drops the victim, and runs from the threat.
void DisengageAndRun(Player* bot, Unit* victim)
{
    std::vector<Unit*> attackers(bot->getAttackers().begin(), bot->getAttackers().end());

    Unit* threat = victim;
    for (Unit* attacker : attackers)
    {
        attacker->GetThreatManager().ClearThreat(bot);
        if (!threat)
            threat = attacker;
    }

    DropTarget(bot);
    if (threat)
        bot->GetMotionMaster()->MoveFleeing(threat, Milliseconds(FleeTimeMs));

    FCBOTS_DEBUG("FCBots target: {} disengaged at {:.0f}% health, {} attacker(s)", bot->GetName(),
        bot->GetHealthPct(), attackers.size());
}

// Starts attacking the target and chases it into melee range when needed.
Unit* EngageTarget(Player* bot, Unit* target)
{
    if (bot->GetVictim() != target && !bot->Attack(target, true))
    {
        TC_LOG_ERROR("scripts.fcbots", "FCBots target: {} could not attack {}", bot->GetName(), target->GetName());
        return nullptr;
    }

    FCBOTS_DEBUG("FCBots target: {} attacking {} (entry {})", bot->GetName(), target->GetName(), target->GetEntry());

    bot->GetMotionMaster()->Remove(CHASE_MOTION_TYPE);
    if (!bot->IsWithinMeleeRange(target))
        bot->GetMotionMaster()->MoveChase(target, ChaseRange(0.0f, MeleeChaseMaxRange));
    return target;
}
}

Unit* UpdateTarget(Player* bot)
{
    Unit* target = bot->GetVictim();

    // Below the disengage line: stop attacking, drop aggro and run. Nothing new is picked until healed.
    if (bot->GetHealthPct() < DisengageHealthPct)
    {
        if (target || !bot->getAttackers().empty())
            DisengageAndRun(bot, target);
        return nullptr;
    }

    // Retaliate: a creature attacking the bot takes priority over the current victim.
    if (Unit* attacker = FindAttacker(bot); attacker && attacker != target)
    {
        if (target)
            DropTarget(bot);
        FCBOTS_DEBUG("FCBots target: {} switching to attacker {} (entry {})", bot->GetName(), attacker->GetName(), attacker->GetEntry());
        return EngageTarget(bot, attacker);
    }

    if (IsStillValid(bot, target))
    {
        if (bot->IsWithinMeleeRange(target))
        {
            // In melee range: stand still, face the target, and swing.
            if (bot->GetMotionMaster()->GetCurrentMovementGeneratorType() == CHASE_MOTION_TYPE)
                bot->GetMotionMaster()->MoveIdle();
            if (!bot->HasInArc(MeleeFrontArc, target))
                bot->SetFacingToObject(target);
        }
        else if (bot->GetMotionMaster()->GetCurrentMovementGeneratorType() != CHASE_MOTION_TYPE)
        {
            bot->GetMotionMaster()->MoveChase(target, ChaseRange(0.0f, MeleeChaseMaxRange));
        }
        return target;
    }

    // The old victim is dead, gone or out of leash: drop it.
    if (target)
        DropTarget(bot);

    // New fights start only when healthy. Between 50% and 90% the bot still retaliates above.
    if (bot->GetHealthPct() < EngageHealthPct)
        return nullptr;

    target = FindNearestHostileMob(bot);
    if (!target)
        return nullptr;

    return EngageTarget(bot, target);
}
}

namespace FCBots::Target
{
// TEMPORARY DIAGNOSTIC: see FCBots_Target.h. Remove with the probe.
void ProbeVisibility(Player* bot, Unit* target)
{
    static std::uint32_t linesLeft = 12u;
    if (!bot || !target || linesLeft == 0u)
        return;
    --linesLeft;

    FCBOTS_DEBUG("FCBots probe: {} -> {} canSee={} validAttack={} losInMap={} inWorld={} alive={} dist={:.1f}",
        bot->GetName(), target->GetName(),
        bot->CanSeeOrDetect(target) ? 1 : 0,
        bot->IsValidAttackTarget(target) ? 1 : 0,
        bot->IsWithinLOSInMap(target) ? 1 : 0,
        target->IsInWorld() ? 1 : 0,
        target->IsAlive() ? 1 : 0,
        bot->GetDistance(target));
}
}
