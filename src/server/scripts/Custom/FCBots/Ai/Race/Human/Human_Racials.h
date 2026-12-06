#ifndef FCBOTS_HUMAN_RACIALS_H_H
#define FCBOTS_HUMAN_RACIALS_H_H

#include <cstdint>

class Player;

// Human racial spell IDs (wowhead: 20598, 458619, 59752).
namespace FCBots::Race::Human
{
constexpr std::uint32_t SPELL_THE_HUMAN_SPIRIT = 20598u;     // passive: +2% secondary stats
constexpr std::uint32_t SPELL_NO_PLACE_LIKE_HOME = 458619u;  // passive: Hearthstone cooldown -5 min, +1 charge
constexpr std::uint32_t SPELL_WILL_TO_SURVIVE = 59752u;      // active: removes stuns, 90 s shared cooldown
// Diplomacy (20599) is not in the in-game spellbook for Human, so it is not wired.
// UNVERIFIED: "Every Man for Himself" was not found in SpellName.csv.
// UNVERIFIED: "Perception" (1265001) is a candidate Human racial, not confirmed.

// Human starting zone: Northshire Valley (map 0, zone 6170). Human bots spawn in a line south of this point.
struct StartPoint
{
    std::uint32_t MapId;
    float X;
    float Y;
    float Z;
    float Orientation;
};

// Returns the Human start point. Other races get their own start point in their racial files.
StartPoint GetStartPoint();

// Learns the Human passives on a bot that does not have them yet. Safe to call every tick.
void LearnRacials(Player* bot);

// Casts Will to Survive when the bot is stunned and the spell is off cooldown. Returns true if it cast.
bool TryWillToSurvive(Player* bot);
}

#endif // FCBOTS_HUMAN_RACIALS_H_H
