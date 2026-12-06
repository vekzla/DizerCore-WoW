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

// Bots keep this far from each other, and from any character, creature or game object on the map.
constexpr float BotSpacingYards = 2.5f;
// A spot is rejected when its ground is more than this far above or below the start (inside a building or underground).
constexpr float MaxGroundDifferenceYards = 3.0f;
// Bots stand in a line, one slot every LineSpacingYards south of the start point. A slot blocked by an object,
// character or ground that is too high or low is skipped, and the next slot is tried.
constexpr float LineSpacingYards = 3.0f;

// Direction of the line along the y-axis from the start point. -1.0f = south (UNVERIFIED in game).
constexpr float SouthStepSign = -1.0f;
constexpr int MaxSpawnAttempts = 24;

constexpr float SearchAreaYards = 80.0f;

// Start points of bots created in this process. Not all of them are committed to the database yet.
std::vector<std::pair<float, float>> PlacedBots;

// Positions of the rows of `table` on this map inside a box of `radius` around (x, y). One query per table, run
// once per bot. An unindexed position search per candidate spot scanned whole world tables on the world thread.
template <typename Pool>
void CollectPositions(Pool& pool, char const* table, std::uint32_t mapId, float x, float y, float radius,
    std::vector<std::pair<float, float>>& out)
{
    std::string const sql = fmt::format(
        "SELECT position_x, position_y FROM {} WHERE map = {} AND position_x BETWEEN {:.3f} AND {:.3f} "
        "AND position_y BETWEEN {:.3f} AND {:.3f}",
        table, mapId, x - radius, x + radius, y - radius, y + radius);
    QueryResult result = pool.Query(sql.c_str());
    if (!result)
        return;

    do
    {
        Field* fields = result->Fetch();
        out.emplace_back(fields[0].GetFloat(), fields[1].GetFloat());
    } while (result->NextRow());
}

bool NearAnyOf(std::vector<std::pair<float, float>> const& points, float x, float y, float radius)
{
    for (std::pair<float, float> const& point : points)
    {
        if (std::hypot(point.first - x, point.second - y) < radius)
            return true;
    }
    return false;
}

// Wait for a just-saved character to show in the database: up to SaveWaitAttempts * SaveWaitStepMs.
constexpr int SaveWaitAttempts = 60;
constexpr int SaveWaitStepMs = 50;

bool CharacterRowExists(ObjectGuid::LowType guid)
{
    std::string const sql = fmt::format("SELECT 1 FROM characters WHERE guid = {} LIMIT 1", guid);
    return CharacterDatabase.Query(sql.c_str()) != nullptr;
}

bool NearPlacedBot(float x, float y, float radius)
{
    for (std::pair<float, float> const& placed : PlacedBots)
    {
        if (std::hypot(placed.first - x, placed.second - y) < radius)
            return true;
    }
    return false;
}

// Picks a spot near the start point with open ground and no bot, character or world object close by.
// Falls back to the start point when no attempt qualifies.
void FindSpawnSpot(Player const* newChar, float& x, float& y, float& z)
{
    // Human start point from the race file. The first bot stands LineSpacingYards south of it.
    FCBots::Race::Human::StartPoint const sp = FCBots::Race::Human::GetStartPoint();
    Position const start(sp.X, sp.Y, sp.Z);
    std::uint32_t const mapId = newChar->GetMapId();
    Map* map = sMapMgr->FindMap(mapId, 0);

    // Everything that could block a spot, fetched once for the search area.
    std::vector<std::pair<float, float>> occupied;
    float const area = SearchAreaYards;
    CollectPositions(CharacterDatabase, "characters", mapId, start.GetPositionX(), start.GetPositionY(), area, occupied);
    CollectPositions(WorldDatabase, "creature", mapId, start.GetPositionX(), start.GetPositionY(), area, occupied);
    CollectPositions(WorldDatabase, "gameobject", mapId, start.GetPositionX(), start.GetPositionY(), area, occupied);

    // Attempt 0 is the anchor itself, so the line starts at attempt 1: every bot stands south of the anchor.
    for (int attempt = 1; attempt < MaxSpawnAttempts; ++attempt)
    {
        // Line runs south of the start point. UNVERIFIED sign: if bots line up north, flip SouthStepSign to +1.0f.
        float const cx = start.GetPositionX();
        float const cy = start.GetPositionY() + SouthStepSign * static_cast<float>(attempt) * LineSpacingYards;

        if (NearPlacedBot(cx, cy, BotSpacingYards) || NearAnyOf(occupied, cx, cy, BotSpacingYards))
            continue;

        float cz = start.GetPositionZ();
        if (map)
        {
            float const groundZ = map->GetHeight(newChar->GetPhaseShift(), cx, cy, start.GetPositionZ() + 2.0f, true, 10.0f);
            if (groundZ <= INVALID_HEIGHT || std::fabs(groundZ - start.GetPositionZ()) > MaxGroundDifferenceYards)
                continue;
            cz = groundZ;
        }

        x = cx;
        y = cy;
        z = cz;
        PlacedBots.emplace_back(cx, cy);
        return;
    }

    x = start.GetPositionX();
    y = start.GetPositionY();
    z = start.GetPositionZ();
    PlacedBots.emplace_back(x, y);
    FCBOTS_DEBUG("FCBots: no clear spawn spot for {}; placed at the start point", newChar->GetName());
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

    TC_LOG_ERROR("scripts", "FCBots: Player::Create failed for {} after {} attempts", name, MaxAppearanceAttempts);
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
        TC_LOG_ERROR("scripts", "FCBots: character {} (guid {}) did not reach the database; bot not created", name, guid);
        return 0;
    }

    sCharacterCache->AddCharacterCacheEntry(newChar->GetGUID(), accountId, newChar->GetName(),
        newChar->GetNativeGender(), newChar->GetRace(), newChar->GetClass(), newChar->GetLevel(), false);

    FCBOTS_DEBUG("FCBots: created character {} (guid {}) on account {}", name, guid, accountId);
    return guid;
}
}
