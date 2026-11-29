#include "FCBots_Factory.h"
#include "../../FCBots_Log.h"

#include "CharacterCache.h"
#include "CharacterPackets.h"
#include "DB2Stores.h"
#include "DatabaseEnv.h"
#include "Log.h"
#include "ObjectMgr.h"
#include "Player.h"
#include "SharedDefines.h"
#include "WorldSession.h"

#include <memory>
#include <random>
#include <string>
#include <vector>

namespace FCBots::Factory
{
namespace
{
constexpr int MaxNameAttempts = 20;

// Random name from NameGen.db2 that passes the name rules and is not taken.
std::string PickFreeName(std::uint8_t race, std::uint8_t gender)
{
    for (int attempt = 0; attempt < MaxNameAttempts; ++attempt)
    {
        std::string candidate = sDB2Manager.GetNameGenEntry(race, gender);
        if (candidate.empty())
            continue;

        if (ObjectMgr::CheckPlayerName(candidate, LOCALE_enUS, true) != CHAR_NAME_SUCCESS)
            continue;

        CharacterDatabasePreparedStatement* stmt = CharacterDatabase.GetPreparedStatement(CHAR_SEL_CHECK_NAME);
        stmt->setString(0, candidate);
        if (PreparedQueryResult taken = CharacterDatabase.Query(stmt))
            continue;

        return candidate;
    }
    return std::string();
}
}

namespace
{
// Attempts with a random appearance before the character is created with the default one.
constexpr int MaxAppearanceAttempts = 3;

// One random player-model choice per customization option of this race and gender (face, hair, skin, and so on).
// Options used by a non-player model (shapeshift forms) are skipped. The core validates the result in
// Player::Create (WorldSession::ValidateAppearance); a rejected roll is retried by the caller.
void RollAppearance(std::uint8_t race, std::uint8_t gender, WorldPackets::Character::CharacterCreateInfo& info)
{
    static std::mt19937 gen{ std::random_device{}() };

    std::vector<ChrCustomizationOptionEntry const*> const* options = sDB2Manager.GetCustomiztionOptions(race, gender);
    if (!options)
        return;

    for (ChrCustomizationOptionEntry const* option : *options)
    {
        if (sDB2Manager.GetZeroIfOptionUsedForPlayerModel(option->ID) != 0)
            continue;

        std::vector<ChrCustomizationChoiceEntry const*> const* choices = sDB2Manager.GetCustomiztionChoices(option->ID);
        if (!choices || choices->empty())
            continue;

        std::uniform_int_distribution<std::size_t> pick(0, choices->size() - 1);
        UF::ChrCustomizationChoice choice;
        choice.ChrCustomizationOptionID = option->ID;
        choice.ChrCustomizationChoiceID = (*choices)[pick(gen)]->ID;
        info.Customizations.push_back(choice);
    }
}
}

ObjectGuid::LowType FinishCharacter(std::shared_ptr<Player> const& newChar, ObjectGuid::LowType guid,
    std::uint32_t accountId, std::string const& name);

ObjectGuid::LowType CreateCharacter(WorldSession* session, std::uint32_t accountId,
    std::uint8_t race, std::uint8_t classId, std::uint8_t gender)
{
    if (!session)
        return 0;

    std::string const name = PickFreeName(race, gender);
    if (name.empty())
    {
        TC_LOG_ERROR("scripts", "FCBots: no free NameGen name for race {} gender {}",
            static_cast<unsigned>(race), static_cast<unsigned>(gender));
        return 0;
    }

    for (int attempt = 1; attempt <= MaxAppearanceAttempts; ++attempt)
    {
        auto createInfo = std::make_shared<WorldPackets::Character::CharacterCreateInfo>();
        createInfo->Race = race;
        createInfo->Class = classId;
        createInfo->Sex = gender;
        createInfo->Name = name;
        createInfo->CharCount = 0;

        // The last attempt uses the default appearance so a bot is never left uncreated by a bad roll.
        if (attempt < MaxAppearanceAttempts)
            RollAppearance(race, gender, *createInfo);

        std::shared_ptr<Player> newChar(new Player(session), [](Player* ptr)
        {
            ptr->CleanupsBeforeDelete();
            delete ptr;
        });
        newChar->GetMotionMaster()->Initialize();

        ObjectGuid::LowType const guid = sObjectMgr->GetGenerator<HighGuid::Player>().Generate();
        if (!newChar->Create(guid, createInfo.get()))
        {
            FCBOTS_DEBUG("FCBots: Player::Create rejected appearance for {} (attempt {} of {})",
                name, attempt, MaxAppearanceAttempts);
            continue;
        }

        return FinishCharacter(newChar, guid, accountId, name);
    }

    TC_LOG_ERROR("scripts", "FCBots: Player::Create failed for {} after {} attempts", name, MaxAppearanceAttempts);
    return 0;
}

ObjectGuid::LowType FinishCharacter(std::shared_ptr<Player> const& newChar, ObjectGuid::LowType guid,
    std::uint32_t accountId, std::string const& name)
{
    newChar->setCinematic(1);
    newChar->SaveToDB(true);
    sCharacterCache->AddCharacterCacheEntry(newChar->GetGUID(), accountId, newChar->GetName(),
        newChar->GetNativeGender(), newChar->GetRace(), newChar->GetClass(), newChar->GetLevel(), false);

    FCBOTS_DEBUG("FCBots: created character {} (guid {}) on account {}", name, guid, accountId);
    return guid;
}
}
