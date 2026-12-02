#ifndef FCBOTS_UTIL_FCBOTS_UTIL_H_H
#define FCBOTS_UTIL_FCBOTS_UTIL_H_H

#include <array>
#include <cstdint>

// Shared resources for every bot. Keep data here, not in the feature folders.
namespace FCBots::Util
{
// Starter kit item IDs, from PlayerStart.StarterKit. Warstalker is Alliance and Horde, and a bot can only equip one
// mount, so the Horde copy is left out while Horde races are off.
inline constexpr std::array<std::uint32_t, 7> KitMounts = { 69224u, 187644u, 200118u, 206167u, 220768u, 223318u, 243596u };
inline constexpr std::uint32_t KitBag = 240161u;        // Pure bag, equipped in bag slots (bags are replaced when upgraded)
inline constexpr std::uint32_t KitReagentBag = 240158u; // Material/reagent bag, reagent bag slot only (not a pure bag)

// Race languages go here when chat needs them (not built yet).
}

#endif // FCBOTS_UTIL_FCBOTS_UTIL_H_H
