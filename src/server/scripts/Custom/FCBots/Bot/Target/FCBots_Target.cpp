#include "FCBots_Target.h"

#include <cstdint>

#include "CellImpl.h"
#include "FCBots_Log.h"
#include "GridNotifiers.h"
#include "GridNotifiersImpl.h"
#include "MotionMaster.h"
#include "MovementDefines.h"
#include "Player.h"
#include "Unit.h"

namespace FCBots::Target
{
namespace
{
// Yards. A new target is searched for within AcquireRange; the current one is dropped beyond LeashRange.
constexpr float AcquireRange = 30.0f;
constexpr float LeashRange = 40.0f;

// Chase distance that puts the bot in melee range.
constexpr float MeleeChaseDistance = 0.5f;

// Half-angle the bot must face within to swing: 120 degrees in total, same arc as the core swing check.
constexpr float MeleeFrontArc = 2.0f * 3.14159265f / 3.0f;

// Nearest attackable hostile creature. Players are never picked, so the bot does not attack
// real players or their pets. Shaped like Trinity::NearestAttackableUnitInObjectRangeCheck.
// Visibility probe for the canSee=false investigation (ticklist Phase 5). Logs each CanSeeOrDetect gate for the
// first few hostile candidates per process, only when FCBots.Debug.Logging is on. Remove once the failing gate is fixed.
void ProbeVisibility(Player const* bot, Unit const* unit)
{
    static int probeBudget = 12;
    if (probeBudget <= 0)
        return;
    --probeBudget;

    CanSeeOrDetectExtraArgs implicitArgs;
    implicitArgs.ImplicitDetection = true;
    CanSeeOrDetectExtraArgs ignorePhaseArgs;
    ignorePhaseArgs.IgnorePhaseShift = true;
    CanSeeOrDetectExtraArgs anyPrivateArgs;
    anyPrivateArgs.IncludeAnyPrivateObject = true;
    CanSeeOrDetectExtraArgs spawnArgs;
    spawnArgs.IncludeHiddenBySpawnTracking = true;

    FCBOTS_DEBUG("visprobe: bot={} target={} entry={} full={} implicitDetect={} ignorePhase={} "
        "anyPrivate={} spawnHidden={} reverse={} inLOS={} samePhase={} privateOwnerBot={} "
        "privateOwnerTarget={} botSession={}",
        bot->GetName(), unit->GetName(), unit->GetEntry(),
        bot->CanSeeOrDetect(unit),
        bot->CanSeeOrDetect(unit, implicitArgs),
        bot->CanSeeOrDetect(unit, ignorePhaseArgs),
        bot->CanSeeOrDetect(unit, anyPrivateArgs),
        bot->CanSeeOrDetect(unit, spawnArgs),
        unit->CanSeeOrDetect(bot),
        bot->IsWithinLOSInMap(unit),
        bot->InSamePhase(unit),
        unit->CheckPrivateObjectOwnerVisibility(bot),
        bot->CheckPrivateObjectOwnerVisibility(unit),
        bot->GetSession() ? bot->GetSession()->IsBotSession() : false);
}

class NearestHostileMobCheck
{
public:
    NearestHostileMobCheck(Player const* bot, float range) : _bot(bot), _range(range) { }

    bool operator()(Unit* unit)
    {
        if (unit->GetTypeId() != TYPEID_UNIT)
            return false;
        if (!unit->isTargetableForAttack())
            return false;
        if (!unit->GetCharmerOrOwnerGUID().IsEmpty())
            return false;
        if (!_bot->IsHostileTo(unit))
            return false;
        ProbeVisibility(_bot, unit);
        // TODO: visibility is not checked. Bot sessions report CanSeeOrDetect=false for every creature.
        if (!_bot->IsWithinDistInMap(unit, _range))
            return false;

        _range = _bot->GetDistance(unit); // nearer units win on the following checks
        return true;
    }

private:
    Player const* _bot;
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
        if (!IsStillValid(bot, attacker) || !bot->IsHostileTo(attacker))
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

// Starts attacking the target and chases it into melee range when needed.
Unit* EngageTarget(Player* bot, Unit* target)
{
    if (!bot->Attack(target, true))
    {
        TC_LOG_ERROR("scripts", "FCBots target: {} could not attack {}", bot->GetName(), target->GetName());
        return nullptr;
    }

    FCBOTS_DEBUG("FCBots target: {} attacking {} (entry {})", bot->GetName(), target->GetName(), target->GetEntry());

    bot->GetMotionMaster()->Remove(CHASE_MOTION_TYPE);
    if (!bot->IsWithinMeleeRange(target))
        bot->GetMotionMaster()->MoveChase(target, ChaseRange(MeleeChaseDistance));
    return target;
}
}

Unit* UpdateTarget(Player* bot)
{
    Unit* target = bot->GetVictim();

    // Retaliate: a hostile creature attacking the bot takes priority over the current victim.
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
            bot->GetMotionMaster()->MoveChase(target, ChaseRange(MeleeChaseDistance));
        }
        return target;
    }

    // The old victim is dead, gone or out of leash: drop it.
    if (target)
        DropTarget(bot);

    target = FindNearestHostileMob(bot);
    if (!target)
        return nullptr;

    return EngageTarget(bot, target);
}
}
