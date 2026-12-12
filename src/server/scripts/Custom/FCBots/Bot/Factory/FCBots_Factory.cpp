#include "FCBots_Factory.h"
#include "../../FCBots_Log.h"
#include "../../Ai/Race/Human/Human_Racials.h"

#include "CharacterCache.h"
#include "CharacterPackets.h"
#include "DB2Stores.h"
#include "DatabaseEnv.h"
#include "Log.h"
#include "Map.h"
#include "MapManager.h"
#include "ObjectMgr.h"
#include "Player.h"
#include "SharedDefines.h"
#include "WorldSession.h"

#include <fmt/format.h>

#include <algorithm>
#include <cmath>
#include <memory>
#include <random>
#include <chrono>
#include <set>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace FCBots::Factory
{
namespace
{
constexpr int MaxNameAttempts = 20;

// Names being created right now in this process. The database save is committed asynchronously, so a name
// taken a moment earlier may not show in the database yet; two bots then got the same name (Cedric).
// A name is held only while its bot is being created. Once the character is in the database, the database
// check decides, so a name whose character is deleted is free again.
std::set<std::string> ReservedNames;

// Holds a name for the life of one creation attempt.
struct NameReservation
{
    explicit NameReservation(std::string name) : Name(std::move(name)) { }
    ~NameReservation() { ReservedNames.erase(Name); }
    std::string Name;
};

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

        if (ReservedNames.count(candidate))
            continue;

        CharacterDatabasePreparedStatement* stmt = CharacterDatabase.GetPreparedStatement(CHAR_SEL_CHECK_NAME);
        stmt->setString(0, candidate);
        if (PreparedQueryResult taken = CharacterDatabase.Query(stmt))
            continue;

        ReservedNames.insert(candidate);
        return candidate;
    }
    return std::string();
}
}

namespace
{
// Attempts with a random appearance before the character is created with the default one.
constexpr int MaxAppearanceAttempts = 3;

// True when a localized name equals `wanted` in English.
bool NamedAs(LocalizedString const& name, char const* wanted)
{
    char const* text = name[LOCALE_enUS];
    return text && std::string(text) == wanted;
}

// One random player-model choice per customization option of this race and gender (face, hair, skin, and so on).
// Options used by a non-player model (shapeshift forms) are skipped. The core validates the result in
// Player::Create (WorldSession::ValidateAppearance); a rejected roll is retried by the caller.
void RollAppearance(WorldSession* session, std::uint8_t race, std::uint8_t classId, std::uint8_t gender,
    WorldPackets::Character::CharacterCreateInfo& info)
{
    static std::mt19937 gen{ std::random_device{}() };

    std::vector<ChrCustomizationOptionEntry const*> const* options = sDB2Manager.GetCustomiztionOptions(race, gender);
    if (!options)
        return;

    std::vector<UF::ChrCustomizationChoice> chosen;
    for (ChrCustomizationOptionEntry const* option : *options)
    {
        if (sDB2Manager.GetZeroIfOptionUsedForPlayerModel(option->ID) != 0)
            continue;

        std::vector<ChrCustomizationChoiceEntry const*> const* choices = sDB2Manager.GetCustomiztionChoices(option->ID);
        if (!choices || choices->empty())
            continue;

        // Shuffle the choices and keep the first one the core accepts together with the picks so far.
        // Choices with a requirement (achievement, quest, race rule) are rejected by the core, so they are skipped.
        // Eyesight is always "Both" (no blind or single-blind eyes), so only that choice is considered for it.
        bool const eyesight = NamedAs(option->Name, "Eyesight");
        std::vector<ChrCustomizationChoiceEntry const*> order;
        for (ChrCustomizationChoiceEntry const* choice : *choices)
        {
            if (!eyesight || NamedAs(choice->Name, "Both"))
                order.push_back(choice);
        }
        std::shuffle(order.begin(), order.end(), gen);
        for (ChrCustomizationChoiceEntry const* choice : order)
        {
            UF::ChrCustomizationChoice candidate;
            candidate.ChrCustomizationOptionID = option->ID;
            candidate.ChrCustomizationChoiceID = choice->ID;

            chosen.push_back(candidate);
            if (session->ValidateAppearance(Races(race), Classes(classId), Gender(gender), MakeChrCustomizationChoiceRange(chosen)))
                break;
            chosen.pop_back();
        }
    }

    for (UF::ChrCustomizationChoice const& choice : chosen)
        info.Customizations.push_back(choice);
}

// Every bot spawns on this measured spot (Northshire Valley, next to Marshal McBride). Bots stack here by design;
// they move away once they have a job.
constexpr float BlockOriginX = -8914.570312f;
constexpr float BlockOriginY = -133.908997f;
constexpr float BlockOriginZ = 80.537804f;

// Wait for a just-saved character to show in the database: up to SaveWaitAttempts * SaveWaitStepMs.
constexpr int SaveWaitAttempts = 60;
constexpr int SaveWaitStepMs = 50;

bool CharacterRowExists(ObjectGuid::LowType guid)
{
    std::string const sql = fmt::format("SELECT 1 FROM characters WHERE guid = {} LIMIT 1", guid);
    return CharacterDatabase.Query(sql.c_str()) != nullptr;
}

// Every bot spawns on the same measured spot.
void FindSpawnSpot(Player const* newChar, float& x, float& y, float& z)
{
    (void)newChar;
    x = BlockOriginX;
    y = BlockOriginY;
    z = BlockOriginZ;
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
        TC_LOG_ERROR("scripts.fcbots", "FCBots: no free NameGen name for race {} gender {}",
            static_cast<unsigned>(race), static_cast<unsigned>(gender));
        return 0;
    }
    NameReservation const hold{ name };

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
            RollAppearance(session, race, classId, gender, *createInfo);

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

    TC_LOG_ERROR("scripts.fcbots", "FCBots: Player::Create failed for {} after {} attempts", name, MaxAppearanceAttempts);
    return 0;
}

ObjectGuid::LowType FinishCharacter(std::shared_ptr<Player> const& newChar, ObjectGuid::LowType guid,
    std::uint32_t accountId, std::string const& name)
{
    // Place the bot on clear, open ground near its start point, then save it at that spot.
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    FindSpawnSpot(newChar.get(), x, y, z);
    newChar->Relocate(x, y, z, newChar->GetOrientation());
    FCBOTS_DEBUG("FCBots: {} relocated to {:.2f} {:.2f} {:.2f} before save", newChar->GetName(), x, y, z);

    newChar->setCinematic(1);
    newChar->SaveToDB(true);

    // The save is committed asynchronously. Wait briefly for the row; if it never appears, the save failed
    // and the bot would log in with no character, so report it instead of returning a guid.
    bool saved = false;
    for (int i = 0; i < SaveWaitAttempts && !saved; ++i)
    {
        saved = CharacterRowExists(guid);
        if (!saved)
            std::this_thread::sleep_for(std::chrono::milliseconds(SaveWaitStepMs));
    }
    if (!saved)
    {
        TC_LOG_ERROR("scripts.fcbots", "FCBots: character {} (guid {}) did not reach the database; bot not created", name, guid);
        return 0;
    }

    sCharacterCache->AddCharacterCacheEntry(newChar->GetGUID(), accountId, newChar->GetName(),
        newChar->GetNativeGender(), newChar->GetRace(), newChar->GetClass(), newChar->GetLevel(), false);

    FCBOTS_DEBUG("FCBots: created character {} (guid {}) on account {}", name, guid, accountId);
    return guid;
}
}
