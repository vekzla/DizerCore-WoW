#include "FCBots_Autologin.h"
#include "../../FCBots_Log.h"

#include "DB2Stores.h"
#include "DatabaseEnv.h"
#include "Log.h"
#include "Player.h"
#include "SharedDefines.h"
#include "WorldSession.h"

#include <algorithm>
#include <random>
#include <vector>

#include "FCBots_Accounts.h"
#include "../Factory/FCBots_Factory.h"
#include "../Login/FCBots_Login.h"
#include "../../FCBots_Config.h"
#include "../Engine/Warrior_Bot.h"
#include "../../Ai/Class/Warrior/Warrior_Talents.h"

namespace FCBots::Autologin
{
namespace
{
// Flags the account as an FCBot in fcbots.bot_accounts (account_type 1).
void MarkBotAccount(std::uint32_t accountId)
{
    FCBotsDatabasePreparedStatement* stmt = FCBotsDatabase.GetPreparedStatement(FCBOTS_INS_BOT_ACCOUNT);
    stmt->setUInt32(0, accountId);
    FCBotsDatabase.Execute(stmt);
}

// First character guid on the account, or 0 if it has none.
ObjectGuid::LowType FindCharacter(std::uint32_t accountId)
{
    CharacterDatabasePreparedStatement* stmt = CharacterDatabase.GetPreparedStatement(CHAR_SEL_CHARS_BY_ACCOUNT_ID);
    stmt->setUInt32(0, accountId);
    if (PreparedQueryResult result = CharacterDatabase.Query(stmt))
        return result->Fetch()[0].GetUInt64();
    return 0;
}

// Races the autologin roster can create as Warrior, read from CharBaseInfo (ClassID = Warrior).
// Human only for now; the other races are commented out and come back once each phase works for Human.
// Faction follows from the race.
std::vector<std::uint8_t> WarriorRaces()
{
    // Candidate races. Only Human is enabled; add the others here once each phase works for Human.
    // Later: RACE_DWARF, RACE_NIGHTELF, RACE_GNOME, RACE_DRAENEI, RACE_WORGEN, RACE_PANDAREN_ALLIANCE,
    // RACE_ORC, RACE_UNDEAD_PLAYER, RACE_TAUREN, RACE_TROLL, RACE_BLOODELF, RACE_GOBLIN, RACE_PANDAREN_HORDE
    static constexpr Races candidates[] = { RACE_HUMAN };

    std::vector<std::uint8_t> races;
    for (Races race : candidates)
    {
        // Keep only races that have a Warrior row in CharBaseInfo.
        if (sDB2Manager.GetCharBaseInfo(race, CLASS_WARRIOR))
            races.push_back(static_cast<std::uint8_t>(race));
    }
    return races;
}
}

void RunAutologin()
{
    FCBots::Config::Settings const& cfg = FCBots::Config::Get();
    if (!cfg.Enabled || !cfg.WarriorEnabled || !cfg.AutologinEnabled)
        return;

    std::vector<FCBots::Accounts::BotAccount> accounts =
        FCBots::Accounts::EnsureBotAccounts(cfg.AccountPrefix, static_cast<std::uint32_t>(cfg.AccountPoolSize));

    // Pick AutologinCount accounts at random from the pool.
    std::random_device rd;
    std::mt19937 gen(rd());
    std::shuffle(accounts.begin(), accounts.end(), gen);
    if (accounts.size() > static_cast<std::size_t>(cfg.AutologinCount))
        accounts.resize(static_cast<std::size_t>(cfg.AutologinCount));

    std::vector<std::uint8_t> const races = WarriorRaces();
    if (races.empty())
    {
        TC_LOG_ERROR("scripts.fcbots", "FCBots: no Warrior races in CharBaseInfo; autologin skipped");
        return;
    }

    for (FCBots::Accounts::BotAccount const& account : accounts)
    {
        WorldSession* session = FCBots::Login::MakeBotSession(account.AccountId, account.Username);

        ObjectGuid::LowType guid = FindCharacter(account.AccountId);
        if (!guid)
        {
            // New bot: random Warrior race and random gender. Existing characters keep their look.
            std::uniform_int_distribution<std::size_t> racePick(0, races.size() - 1);
            std::uniform_int_distribution<int> sexPick(0, 1);
            std::uint8_t const race = races[racePick(gen)];
            std::uint8_t const gender = static_cast<std::uint8_t>(sexPick(gen));

            guid = FCBots::Factory::CreateCharacter(session, account.AccountId, race, CLASS_WARRIOR, gender);
            if (guid)
            {
                bool const alliance = Player::TeamForRace(race) == ALLIANCE;
                FCBOTS_DEBUG("FCBots: new Warrior race {} gender {} faction {} on account {}",
                    static_cast<unsigned>(race), static_cast<unsigned>(gender),
                    alliance ? "Alliance" : "Horde", account.Username);
            }
        }

        if (!guid || !FCBots::Login::StartBotSession(session, guid))
        {
            TC_LOG_ERROR("scripts.fcbots", "FCBots: could not log in bot account {}", account.Username);
            delete session;
            continue;
        }

        FCBots::Class::Warrior::Engine::BotSetup setup{
            FCBots::Class::Warrior::Talents::Spec::Arms,
            FCBots::Class::Warrior::Talents::HeroTree::Slayer };
        FCBots::Class::Warrior::Bot::RegisterWarriorBot(ObjectGuid::Create<HighGuid::Player>(guid), setup);
        MarkBotAccount(account.AccountId);
        FCBOTS_DEBUG("FCBots: logged in Warrior on account {}", account.Username);
    }
}
}
