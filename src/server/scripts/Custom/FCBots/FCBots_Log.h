#ifndef FCBOTS_FCBOTS_LOG_H_H
#define FCBOTS_FCBOTS_LOG_H_H

#include "FCBots_Config.h"
#include "Log.h"

// FCBots debug output. Silent unless FCBots.Debug.Logging = 1 in worldserver.conf.
// Use for routine and diagnostic messages. Real failures stay as TC_LOG_ERROR.
#define FCBOTS_DEBUG(...) \
    do { if (FCBots::Config::Get().DebugLogging) TC_LOG_ERROR("scripts.fcbots", __VA_ARGS__); } while (0)

#endif // FCBOTS_FCBOTS_LOG_H_H
