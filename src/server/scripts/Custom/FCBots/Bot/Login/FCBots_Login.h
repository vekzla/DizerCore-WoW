#ifndef FCBOTS_LOGIN_H
#define FCBOTS_LOGIN_H

#include <cstdint>
#include <string>

#include "ObjectGuid.h"

class WorldSession;

namespace FCBots::Login
{
// Builds a session for a bot account. The session is NOT added to the world yet.
WorldSession* MakeBotSession(std::uint32_t accountId, std::string const& accountName);

// Adds the session to the world and logs in the given character on it.
// Returns false if the account is already online or the session is invalid.
bool StartBotSession(WorldSession* session, ObjectGuid::LowType characterGuid);

// Returns the position saved for this character at login, once. Used to move the bot to its placed spot after it
// is in the world, because the core restores a different position at login.
bool TakePendingPosition(ObjectGuid::LowType characterGuid, float& x, float& y, float& z);
}

#endif // FCBOTS_LOGIN_H
