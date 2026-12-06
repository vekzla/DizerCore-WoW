#include "FCBots_Quest.h"

#include <chrono>
#include <cmath>
#include <cstdint>
#include <list>
#include <unordered_map>
#include <vector>

#include "CellImpl.h"
#include "Creature.h"
#include "FCBots_Log.h"
#include "Map.h"
#include "../../Mgr/Move/FCBots_Move.h"
#include "GridNotifiers.h"
#include "GridNotifiersImpl.h"
#include "MotionMaster.h"
#include "MovementDefines.h"
#include "ObjectMgr.h"
#include "Player.h"
#include "QuestDef.h"
#include "SpawnData.h"

namespace FCBots::QuestLogic
{
namespace
{
// Quest givers are searched for within 200 yards, so a bot can find one outside its own zone.
// Accept hands the walk to Move (ReachGiver), then accepts once the bot is in reach.
constexpr float QuestGiverSearchYards = 200.0f;
constexpr float InteractRangeYards = 4.0f;
constexpr float TalkRangeYards = 10.0f;
// Finishers of completed quests can be farther away than givers, so turn-ins search wider.
constexpr float QuestTurnInSearchYards = 100.0f;
// Objective walks stop this far short of the spawn, inside Target's 100-yard acquire range.
constexpr float ObjectiveStopYards = 90.0f;

// Finds a creature near the bot that matches a predicate. Trinity's last-found searcher, same pattern as Target.
// Cell::VisitAllObjects only picks the cells to visit, so the yard limit is checked here, in the predicate.
template <typename Pred>
Creature* FindCreature(Player* bot, Pred pred, float radius = QuestGiverSearchYards)
{
    auto inRange = [bot, pred, radius](Creature* creature) {
        return creature->GetDistance(bot) <= radius && pred(creature);
    };
    Creature* found = nullptr;
    Trinity::CreatureLastSearcher<decltype(inRange)> searcher(bot, found, inRange);
    Cell::VisitAllObjects(bot, searcher, radius);
    return found;
}

struct QuestGiverFor
{
    std::uint32_t Entry;
    bool operator()(Creature* creature) const
    {
        return creature->GetEntry() == Entry && creature->IsAlive() && creature->IsQuestGiver();
    }
};

struct AnyQuestGiver
{
    bool operator()(Creature* creature) const
    {
        return creature->IsAlive() && creature->IsQuestGiver();
    }
};

// Walks to the giver when it is out of reach. Returns true when the bot is in reach and can act.
bool ReachGiver(Player* bot, Creature* giver)
{
    if (FCBots::Mgr::Move::WalkToward(bot, giver, InteractRangeYards))
        return true;

    FCBOTS_DEBUG("FCBots quest: {} walks to giver {} from {:.1f} yards", bot->GetName(), giver->GetEntry(), bot->GetDistance(giver));
    return false;
}

// Pause between quest pick-ups and hand-ins, so bots do not all act on the same tick. Walking is not paused.
constexpr std::chrono::seconds QuestActionPause{ 10 };
std::unordered_map<std::uint64_t, std::chrono::steady_clock::time_point> NextQuestActionAt;

// True when this bot may accept or hand in a quest now.
bool PauseElapsed(Player const* bot)
{
    auto it = NextQuestActionAt.find(bot->GetGUID().GetCounter());
    return it == NextQuestActionAt.end() || std::chrono::steady_clock::now() >= it->second;
}

// Starts the pause after a bot accepts or hands in a quest.
void StartPause(Player const* bot)
{
    NextQuestActionAt[bot->GetGUID().GetCounter()] = std::chrono::steady_clock::now() + QuestActionPause;
    FCBOTS_DEBUG("FCBots quest: {} pauses {} seconds after a quest action", bot->GetName(), QuestActionPause.count());
}

bool WalkToSpawnOf(Player* bot, std::uint32_t entry, float stopYards);
void SpreadPoint(Player const* bot, Position const& spawn, float& x, float& y, float& z);

bool TurnInFinished(Player* bot)
{
    // "Speak with" objectives are completed by talking to the NPC. Bots talk to a quest's NPC when they stand
    // near it, so a talk objective completes without walking.
    for (auto const& [questId, status] : bot->getQuestStatusMap())
    {
        if (status.Status != QUEST_STATUS_INCOMPLETE)
            continue;
        // The core decides when a quest's objectives are done (including quests with no objectives, such as a talk-only quest).
        if (bot->CanCompleteQuest(questId))
        {
            if (!PauseElapsed(bot))
                return true; // waiting out the pause before completing
            bot->CompleteQuest(questId);
            StartPause(bot);
            FCBOTS_DEBUG("FCBots quest: {} completed quest {} (objectives done)", bot->GetName(), questId);
            return true;
        }
        for (auto const& [keyQuestId, questGiverEntry] : sObjectMgr->GetCreatureQuestInvolvedRelationReverseBounds(questId))
        {
            (void)keyQuestId;
            Creature* ender = FindCreature(bot, QuestGiverFor{ questGiverEntry });
            if (ender && bot->GetDistance(ender) <= TalkRangeYards)
            {
                bot->TalkedToCreature(questGiverEntry, ender->GetGUID());
                FCBOTS_DEBUG("FCBots quest: {} talked to {} for quest {}", bot->GetName(), questGiverEntry, questId);
            }
        }
    }

    for (auto const& [questId, status] : bot->getQuestStatusMap())
    {
        if (status.Status != QUEST_STATUS_COMPLETE)
            continue;

        Quest const* quest = sObjectMgr->GetQuestTemplate(questId);
        if (!quest || !bot->CanRewardQuest(quest, false))
            continue;

        for (auto const& [keyQuestId, questGiverEntry] : sObjectMgr->GetCreatureQuestInvolvedRelationReverseBounds(questId))
        {
            (void)keyQuestId;
            Creature* ender = FindCreature(bot, QuestGiverFor{ questGiverEntry }, QuestTurnInSearchYards);
            if (!ender)
            {
                // The ender is out of the search range: walk back to its spawn to hand the quest in.
                if (WalkToSpawnOf(bot, questGiverEntry, InteractRangeYards))
                    return true;
                continue;
            }

            if (!ReachGiver(bot, ender))
                return true; // walking to the giver this tick
            if (!PauseElapsed(bot))
                return true; // in reach, waiting out the pause before handing in

            bot->RewardQuest(quest, LootItemType::Item, 0, ender);
            StartPause(bot);
            FCBOTS_DEBUG("FCBots quest: {} turned in {}", bot->GetName(), quest->GetQuestId());
            return true;
        }
    }
    return false;
}

// Names the CanTakeQuest checks that fail for this bot, so a refusal log says which rule blocked it.
std::string FailedGates(Player const* bot, Quest const* quest)
{
    std::string out;
    auto check = [&](char const* name, bool ok)
    {
        if (!ok)
            out += out.empty() ? name : std::string(" ") + name;
    };
    check("status", bot->SatisfyQuestStatus(quest, false));
    check("exclusive", bot->SatisfyQuestExclusiveGroup(quest, false));
    check("class", bot->SatisfyQuestClass(quest, false));
    check("race", bot->SatisfyQuestRace(quest, false));
    check("level", bot->SatisfyQuestLevel(quest, false));
    check("skill", bot->SatisfyQuestSkill(quest, false));
    check("reputation", bot->SatisfyQuestReputation(quest, false));
    check("dependent", bot->SatisfyQuestDependentQuests(quest, false));
    check("timed", bot->SatisfyQuestTimed(quest, false));
    check("day", bot->SatisfyQuestDay(quest, false));
    check("week", bot->SatisfyQuestWeek(quest, false));
    check("month", bot->SatisfyQuestMonth(quest, false));
    check("seasonal", bot->SatisfyQuestSeasonal(quest, false));
    check("conditions", bot->SatisfyQuestConditions(quest, false));
    check("expansion", bot->SatisfyQuestExpansion(quest, false));
    return out.empty() ? "none" : out;
}

bool AcceptNearby(Player* bot)
{
    // Every quest giver in range, nearest first, so a chain can start at any of them (e.g. Willem's 783 before McBride's 7).
    auto inRange = [bot](Creature* creature)
    {
        return creature->IsAlive() && creature->IsQuestGiver() && creature->GetDistance(bot) <= QuestGiverSearchYards;
    };
    std::list<Creature*> givers;
    Trinity::CreatureListSearcher<decltype(inRange)> searcher(bot->GetPhaseShift(), givers, inRange);
    Cell::VisitAllObjects(bot, searcher, QuestGiverSearchYards);
    // Givers in the bot's own zone come first, nearest first; givers outside the zone come after them.
    uint32 const botZone = bot->GetZoneId();
    givers.sort([bot, botZone](Creature* a, Creature* b)
    {
        bool const aHere = a->GetZoneId() == botZone;
        bool const bHere = b->GetZoneId() == botZone;
        if (aHere != bHere)
            return aHere;
        return a->GetDistance(bot) < b->GetDistance(bot);
    });

    if (givers.empty())
    {
        FCBOTS_DEBUG("FCBots quest: {} sees no quest giver within {:.0f} yards", bot->GetName(), QuestGiverSearchYards);
        return false;
    }

    for (Creature* giver : givers)
    {
        FCBOTS_DEBUG("FCBots quest: {} sees giver {} at {:.1f} yards", bot->GetName(), giver->GetEntry(), bot->GetDistance(giver));
        for (std::uint32_t questId : sObjectMgr->GetCreatureQuestRelations(giver->GetEntry()))
        {
            Quest const* quest = sObjectMgr->GetQuestTemplate(questId);
            if (!quest)
            {
                FCBOTS_DEBUG("FCBots quest: {} giver {} offers quest {} with no template", bot->GetName(), giver->GetEntry(), questId);
                continue;
            }
            if (!bot->CanTakeQuest(quest, false))
            {
                FCBOTS_DEBUG("FCBots quest: {} cannot take quest {} (bot level {}, failed: {})",
                    bot->GetName(), questId, static_cast<unsigned>(bot->GetLevel()), FailedGates(bot, quest));
                continue;
            }

            if (!ReachGiver(bot, giver))
                return true; // walking to this giver this tick
            if (!PauseElapsed(bot))
                return true; // in reach, waiting out the pause before accepting

            bot->AddQuestAndCheckCompletion(quest, giver);
            StartPause(bot);
            FCBOTS_DEBUG("FCBots quest: {} accepted {}", bot->GetName(), quest->GetQuestId());
            return true;
        }
        FCBOTS_DEBUG("FCBots quest: {} took no quest from giver {}", bot->GetName(), giver->GetEntry());
    }
    return false;
}

// Creature spawns grouped by template entry. Built once, on first use, from the core's in-memory spawn table.
// No database query is made, and the spawn points are not changed.
std::unordered_map<std::uint32_t, std::vector<SpawnData const*>> const& SpawnsByEntry()
{
    static std::unordered_map<std::uint32_t, std::vector<SpawnData const*>> const byEntry = []
    {
        std::unordered_map<std::uint32_t, std::vector<SpawnData const*>> spawns;
        for (auto const& [spawnId, data] : sObjectMgr->GetAllCreatureData())
        {
            (void)spawnId;
            spawns[data.id].push_back(&data);
        }
        return spawns;
    }();
    return byEntry;
}

// Walks toward the nearest spawn of an incomplete quest's kill objective on the bot's map. The walk stops
// ObjectiveStopYards short of the spawn, inside Target's acquire range, so Target starts the fight on arrival.
// Returns true when a walk was issued this tick.
bool WalkToObjective(Player* bot)
{
    SpawnData const* best = nullptr;
    float bestDistance = 0.0f;
    for (auto const& [questId, status] : bot->getQuestStatusMap())
    {
        if (status.Status != QUEST_STATUS_INCOMPLETE)
            continue;

        Quest const* quest = sObjectMgr->GetQuestTemplate(questId);
        if (!quest)
            continue;

        for (QuestObjective const& objective : quest->GetObjectives())
        {
            if (objective.Type != QUEST_OBJECTIVE_MONSTER)
                continue;

            auto const& spawns = SpawnsByEntry();
            auto it = spawns.find(static_cast<std::uint32_t>(objective.ObjectID));
            if (it == spawns.end())
                continue;

            for (SpawnData const* spawn : it->second)
            {
                if (spawn->mapId != bot->GetMapId())
                    continue;
                float const distance = bot->GetDistance(spawn->spawnPoint);
                if (!best || distance < bestDistance)
                {
                    best = spawn;
                    bestDistance = distance;
                }
            }
        }
    }

    if (!best)
    {
        FCBOTS_DEBUG("FCBots quest: {} has no kill objective spawn on map {}", bot->GetName(), bot->GetMapId());
        return false;
    }

    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    SpreadPoint(bot, best->spawnPoint, x, y, z);
    if (FCBots::Mgr::Move::WalkTo(bot, x, y, z, ObjectiveStopYards))
        return false; // already within reach; Target takes over

    FCBOTS_DEBUG("FCBots quest: {} walks to objective spawn {} from {:.1f} yards", bot->GetName(), best->id, bestDistance);
    return true;
}

// Another living player within ClashYards of the point. Bots that would stand on each other are kept apart.
constexpr float ClashYards = 3.0f;

bool PointClashes(Player const* bot, float x, float y, float z)
{
    for (MapReference const& ref : bot->GetMap()->GetPlayers())
    {
        Player const* other = ref.GetSource();
        if (!other || other == bot || !other->IsInWorld() || !other->IsAlive())
            continue;

        float const dx = other->GetPositionX() - x;
        float const dy = other->GetPositionY() - y;
        float const dz = other->GetPositionZ() - z;
        if (std::sqrt(dx * dx + dy * dy + dz * dz) < ClashYards)
            return true;
    }
    return false;
}

// Walk point near a spawn, unique to this bot. Tries a ring of 12 angles at 4 to 10 yards and takes the first
// one with no other player within ClashYards. If every slot clashes, the bot's first slot is used.
void SpreadPoint(Player const* bot, Position const& spawn, float& x, float& y, float& z)
{
    constexpr float TwoPi = 6.28318530f;
    constexpr std::uint32_t Slots = 12u;
    auto const counter = bot->GetGUID().GetCounter();

    for (std::uint32_t i = 0; i < Slots; ++i)
    {
        std::uint64_t const slot = counter + i;
        float const angle = static_cast<float>(slot % Slots) * (TwoPi / static_cast<float>(Slots));
        float const radius = 4.0f + static_cast<float>(slot % 4u) * 2.0f;
        float const cx = spawn.GetPositionX() + radius * std::cos(angle);
        float const cy = spawn.GetPositionY() + radius * std::sin(angle);
        float const cz = spawn.GetPositionZ();
        if (!PointClashes(bot, cx, cy, cz))
        {
            x = cx;
            y = cy;
            z = cz;
            return;
        }
    }

    float const angle = static_cast<float>(counter % Slots) * (TwoPi / static_cast<float>(Slots));
    float const radius = 4.0f + static_cast<float>(counter % 4u) * 2.0f;
    x = spawn.GetPositionX() + radius * std::cos(angle);
    y = spawn.GetPositionY() + radius * std::sin(angle);
    z = spawn.GetPositionZ();
}

// Walks the bot to the nearest spawn of a creature entry on its map, stopping stopYards short of it.
// Returns true when a walk was issued this tick.
bool WalkToSpawnOf(Player* bot, std::uint32_t entry, float stopYards)
{
    auto const& spawns = SpawnsByEntry();
    auto it = spawns.find(entry);
    if (it == spawns.end())
        return false;

    SpawnData const* best = nullptr;
    float bestDistance = 0.0f;
    for (SpawnData const* spawn : it->second)
    {
        if (spawn->mapId != bot->GetMapId())
            continue;
        float const distance = bot->GetDistance(spawn->spawnPoint);
        if (!best || distance < bestDistance)
        {
            best = spawn;
            bestDistance = distance;
        }
    }
    if (!best)
    {
        FCBOTS_DEBUG("FCBots quest: {} has no spawn of {} on map {}", bot->GetName(), entry, bot->GetMapId());
        return false;
    }

    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    SpreadPoint(bot, best->spawnPoint, x, y, z);
    if (FCBots::Mgr::Move::WalkTo(bot, x, y, z, stopYards))
        return false;

    FCBOTS_DEBUG("FCBots quest: {} walks to spawn of {} from {:.1f} yards", bot->GetName(), entry, bestDistance);
    return true;
}
}

void Tick(Player* bot)
{
    if (!bot || !bot->IsAlive() || bot->IsInCombat())
    {
        if (bot)
            FCBOTS_DEBUG("FCBots quest: {} skipped (alive {}, in combat {})", bot->GetName(), bot->IsAlive(), bot->IsInCombat());
        return;
    }

    // After a pick-up or hand-in the bot stands still for the pause, then moves on to the next step.
    if (!PauseElapsed(bot))
    {
        if (bot->GetMotionMaster()->GetCurrentMovementGeneratorType() == POINT_MOTION_TYPE)
            bot->GetMotionMaster()->MoveIdle();
        return;
    }

    if (TurnInFinished(bot))
        return;

    if (AcceptNearby(bot))
        return;

    WalkToObjective(bot);
}
}
