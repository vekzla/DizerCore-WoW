#include "FCBots_Login.h"

#include <array>
#include <unordered_map>

#include <fmt/format.h>

#include "ClientBuildInfo.h"
#include "Common.h"
#include "DatabaseEnv.h"
#include "FCBots_Config.h"
#include "Log.h"
#include "World.h"
#include "WorldSession.h"

namespace FCBots::Login
{
namespace
{
// Saved positions read at login, waiting for the bot to be in the world.
std::unordered_map<ObjectGuid::LowType, std::array<float, 3>> PendingPositions;

// Reads the saved position of a character from the characters table. Login is the one place this is allowed on the world thread.
void SavePendingPosition(ObjectGuid::LowType characterGuid)
{
    QueryResult result = CharacterDatabase.Query(fmt::format(
        "SELECT position_x, position_y, position_z FROM characters WHERE guid = {}", characterGuid).c_str());
    if (!result)
        return;

    Field* fields = result->Fetch();
    PendingPositions[characterGuid] = { fields[0].GetFloat(), fields[1].GetFloat(), fields[2].GetFloat() };
}
// Battle.net account id linked to this game account (auth.account.battlenet_account).
// Returns 0 if the account has no link, which is logged so it is visible.
std::uint32_t LookupBattlenetAccountId(std::uint32_t accountId)
{
    QueryResult result = LoginDatabase.Query(fmt::format("SELECT battlenet_account FROM account WHERE id = {}", accountId).c_str());
    if (!result)
    {
        TC_LOG_ERROR("scripts.fcbots", "FCBots login: account {} not found when looking up its Battle.net id", accountId);
        return 0u;
    }

    std::uint32_t battlenetAccountId = result->Fetch()[0].GetUInt32();
    if (battlenetAccountId == 0u)
        TC_LOG_ERROR("scripts.fcbots", "FCBots login: account {} has no Battle.net account linked", accountId);
    return battlenetAccountId;
}
}

WorldSession* MakeBotSession(std::uint32_t accountId, std::string const& accountName)
{
    ClientBuild::VariantId variant
    {
        .Platform = ClientBuild::Platform::Win_x64,
        .Arch = ClientBuild::Arch::x64,
        .Type = ClientBuild::Type::Retail
    };

    // Expansion 11 = Midnight. The build comes from FCBots.ClientBuild (worldserver.conf), not a placeholder.
    std::uint32_t const build = static_cast<std::uint32_t>(FCBots::Config::Get().ClientBuild);
    if (build == 0u)
        TC_LOG_ERROR("scripts.fcbots", "FCBots login: FCBots.ClientBuild is 0; bot session for account {} has no client build", accountId);
    std::uint32_t const battlenetAccountId = LookupBattlenetAccountId(accountId);
    return new WorldSession(accountId, std::string(accountName), battlenetAccountId, std::string(), nullptr, SEC_PLAYER, 11u, 0,
        std::string("Win"), Minutes(0), build, variant, LOCALE_enUS, 0u, false);
}

bool StartBotSession(WorldSession* session, ObjectGuid::LowType characterGuid)
{
    if (!session)
        return false;

    if (sWorld->FindSession(session->GetAccountId()))
        return false;

    sWorld->AddSession(session);
    SavePendingPosition(characterGuid);
    session->SetBotLoginGuid(ObjectGuid::Create<HighGuid::Player>(characterGuid));
    session->HandleContinuePlayerLogin();
    return true;
}

bool TakePendingPosition(ObjectGuid::LowType characterGuid, float& x, float& y, float& z)
{
    auto it = PendingPositions.find(characterGuid);
    if (it == PendingPositions.end())
        return false;

    x = it->second[0];
    y = it->second[1];
    z = it->second[2];
    PendingPositions.erase(it);
    return true;
}
}
