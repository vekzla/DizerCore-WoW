#include "FCBots_Quest.h"

#include <cstdint>

#include "CellImpl.h"
#include "Creature.h"
#include "FCBots_Log.h"
#include "GridNotifiers.h"
#include "GridNotifiersImpl.h"
#include "MotionMaster.h"
#include "MovementDefines.h"
#include "ObjectMgr.h"
#include "Player.h"
#include "QuestDef.h"

namespace FCBots::QuestLogic
{
namespace
{
constexpr float QuestGiverSearchYards = 30.0f;
constexpr float InteractRangeYards = 4.0f;

// Finds a creature near the bot that matches a predicate. Trinity's last-found searcher, same pattern as Target.
template <typename Pred>
Creature* FindCreature(Player* bot, Pred pred)
{
    Creature* found = nullptr;
    Trinity::CreatureLastSearcher<Pred> searcher(bot, found, pred);
    Cell::VisitAllObjects(bot, searcher, QuestGiverSearchYards);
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
    if (bot->GetDistance(giver) <= InteractRangeYards)
        return true;

    bot->GetMotionMaster()->MoveChase(giver, ChaseRange(0.0f, InteractRangeYards));
    return false;
}

bool TurnInFinished(Player* bot)
{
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
            Creature* ender = FindCreature(bot, QuestGiverFor{ questGiverEntry });
            if (!ender)
                continue;

            if (!ReachGiver(bot, ender))
                return true; // walking to the giver this tick

            bot->RewardQuest(quest, LootItemType::Item, 0, ender);
            FCBOTS_DEBUG("FCBots quest: {} turned in {}", bot->GetName(), quest->GetQuestId());
            return true;
        }
    }
    return false;
}

bool AcceptNearby(Player* bot)
{
    Creature* giver = FindCreature(bot, AnyQuestGiver{});
    if (!giver)
        return false;

    for (std::uint32_t questId : sObjectMgr->GetCreatureQuestRelations(giver->GetEntry()))
    {
        Quest const* quest = sObjectMgr->GetQuestTemplate(questId);
        if (!quest || !bot->CanTakeQuest(quest, false))
            continue;

        if (!ReachGiver(bot, giver))
            return true; // walking to the giver this tick

        bot->AddQuestAndCheckCompletion(quest, giver);
        FCBOTS_DEBUG("FCBots quest: {} accepted {}", bot->GetName(), quest->GetQuestId());
        return true;
    }
    return false;
}
}

void Tick(Player* bot)
{
    if (!bot || !bot->IsAlive() || bot->IsInCombat())
        return;

    if (TurnInFinished(bot))
        return;

    AcceptNearby(bot);
}
}
