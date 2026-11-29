#include "FCBots_Config.h"

#include "Config.h"
#include "Log.h"

namespace FCBots::Config
{
Settings const& Get()
{
    static Settings const settings = []
    {
        // All FCBots.* keys live in worldserver.conf (guardrail 18). No separate fcbots.conf is loaded.
        Settings s;
        s.Enabled = sConfigMgr->GetBoolDefault("FCBots.Enabled", false);
        s.WarriorEnabled = sConfigMgr->GetBoolDefault("FCBots.Warrior.Enabled", false);
        s.DebugLogging = sConfigMgr->GetBoolDefault("FCBots.Debug.Logging", false);
        s.AccountPrefix = sConfigMgr->GetStringDefault("FCBots.AccountPrefix", "fcbot");
        s.AccountPoolSize = sConfigMgr->GetIntDefault("FCBots.AccountPoolSize", 10);
        s.TickIntervalMs = sConfigMgr->GetIntDefault("FCBots.Tick.IntervalMs", 200);
        s.ClientBuild = sConfigMgr->GetIntDefault("FCBots.ClientBuild", 0);

        s.AutologinEnabled = sConfigMgr->GetBoolDefault("FCBots.Autologin.Enabled", false);
        s.AutologinCount = sConfigMgr->GetIntDefault("FCBots.Autologin.Count", 10);
        s.AutologinOnlyWithRealPlayers = sConfigMgr->GetBoolDefault("FCBots.Autologin.OnlyWithRealPlayers", false);
        s.AutologinLoginDelaySeconds = sConfigMgr->GetIntDefault("FCBots.Autologin.LoginDelaySeconds", 30);
        s.AutologinLogoutDelaySeconds = sConfigMgr->GetIntDefault("FCBots.Autologin.LogoutDelaySeconds", 300);
        return s;
    }();
    return settings;
}
}
