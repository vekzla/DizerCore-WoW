// Periodic tick for FCBots Warrior bots. Runs from the world update.
// Bots are registered with RegisterWarriorBot by autologin at worldserver start (OnStartup).
#include <cstdint>
#include <vector>

#include "ObjectAccessor.h"
#include "Player.h"
#include "../../Bot/Accounts/FCBots_Autologin.h"
#include "../../Bot/Group/FCBots_Group.h"
#include "../../Mgr/Item/FCBots_Items.h"
#include "../../Bot/Target/FCBots_Target.h"
#include "../../Bot/Login/FCBots_Login.h"
#include "../../Bot/Quest/FCBots_Quest.h"
#include "../../Mgr/Move/FCBots_Move.h"
#include "../../FCBots_Config.h"
#include "ScriptMgr.h"
#include "Unit.h"
#include "../../Bot/Engine/Warrior_Bot.h"

namespace FCBots::Class::Warrior::Bot
{
namespace
{
struct RegisteredBot
{
    ObjectGuid Guid;
    Engine::BotSetup Setup;
    Engine::BotProgress Progress;
    ObjectGuid LastVictim; // the creature being fought, looted once it dies
};

std::vector<RegisteredBot>& Registry()
{
    static std::vector<RegisteredBot> bots;
    return bots;
}

class FCBotsWarriorWorld : public WorldScript
{
public:
    FCBotsWarriorWorld() : WorldScript("fcbots_warrior_world") { }

    void OnStartup() override
    {
        FCBots::Autologin::RunAutologin();
    }

    void OnUpdate(uint32 diff) override
    {
        FCBots::Config::Settings const& cfg = FCBots::Config::Get();
        if (!cfg.Enabled || !cfg.WarriorEnabled)
            return;

        // Tick at FCBots.Tick.IntervalMs, not every world update.
        _elapsedMs += diff;
        if (_elapsedMs < static_cast<std::uint32_t>(cfg.TickIntervalMs))
            return;
        _elapsedMs = 0u;

        for (RegisteredBot& bot : Registry())
        {
            Player* player = ObjectAccessor::FindPlayer(bot.Guid);
            if (!player)
                continue;

            // Once after login: move the bot to the spot it was placed at (the core restores another position).
            float placedX = 0.0f, placedY = 0.0f, placedZ = 0.0f;
            if (FCBots::Login::TakePendingPosition(player->GetGUID().GetCounter(), placedX, placedY, placedZ))
                player->Relocate(placedX, placedY, placedZ, player->GetOrientation());

            // Group invites are handled even while the bot is dead.
            FCBots::Group::AcceptPendingInvite(player);

            // Starter kit (mounts and bags), given once. Runs while dead too.
            FCBots::Items::EnsureStarterKit(player);

            if (!player->IsAlive())
                continue;

            // Pick and keep an attack target, then run the class engine against it.
            Unit* target = FCBots::Target::UpdateTarget(player);
            // Any fight stops looting at once, including an attack from a creature the bot did not pick as its target.
            bool const inFight = target || player->IsInCombat() || !player->getAttackers().empty();
            if (inFight)
            {
                FCBots::Items::CancelLoot(player);
                FCBots::Items::DismountForFight(player);
            }

            if (target)
            {
                // The creature being fought is looted once it dies.
                if (bot.LastVictim != target->GetGUID())
                    FCBots::Target::ProbeVisibility(player, target); // TEMPORARY diagnostic, see FCBots_Target.h
                bot.LastVictim = target->GetGUID();
            }
            else if (bot.LastVictim.IsEmpty())
            {
                if (Unit* victim = player->GetVictim())
                    bot.LastVictim = victim->GetGUID();
            }
            TickBot(player, target, bot.Setup, bot.Progress);

            // No fight: mount if the level allows, follow the party leader if grouped, otherwise handle quests.
            // Not while kneeling to loot or in the pause after looting.
            if (!inFight && !FCBots::Items::IsLootBusy(player))
            {
                // A bot stopping to mount does not walk this tick.
                bool const mounting = FCBots::Items::TryMount(player);
                // A bot in the pause after a quest step stands still: no following, no walking.
                if (!mounting && !FCBots::QuestLogic::HoldForPause(player))
                {
                    FCBots::Mgr::Move::FollowGroupLeader(player);
                    FCBots::QuestLogic::Tick(player);
                }
            }

            // Loot the last kill once it is dead and in reach, and only when no fight is on.
            // The slot is freed when there is nothing more to do.
            if (!inFight && !bot.LastVictim.IsEmpty() && FCBots::Items::LootCorpse(player, bot.LastVictim))
                bot.LastVictim = ObjectGuid::Empty;
        }
    }

private:
    std::uint32_t _elapsedMs = 0u;
};
}

void RegisterWarriorBot(ObjectGuid guid, Engine::BotSetup const& setup)
{
    Registry().push_back(RegisteredBot{ guid, setup, Engine::BotProgress{} });
}
}

void AddSC_fcbots_warrior_world()
{
    new FCBots::Class::Warrior::Bot::FCBotsWarriorWorld();
}
