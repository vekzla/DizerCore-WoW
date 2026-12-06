#include "Human_Racials.h"

#include "DB2Stores.h"
#include "Player.h"
#include "SharedDefines.h"
#include "SpellAuraDefines.h"
#include "SpellHistory.h"
#include "SpellInfo.h"
#include "SpellMgr.h"
#include "Unit.h"

namespace FCBots::Race::Human
{
StartPoint GetStartPoint()
{
    // Northshire Valley, measured in game (GM position read, zone 6170, area 9). Bots spawn here.
    return { 0u, -8914.570312f, -133.908997f, 80.537804f, 5.185702f };
}

void LearnRacials(Player* bot)
{
    if (!bot || bot->GetRace() != RACE_HUMAN)
        return;

    for (std::uint32_t spellId : { SPELL_THE_HUMAN_SPIRIT, SPELL_NO_PLACE_LIKE_HOME })
    {
        if (!bot->HasSpell(spellId))
            bot->LearnSpell(spellId, false);
    }
}

bool TryWillToSurvive(Player* bot)
{
    if (!bot || bot->GetRace() != RACE_HUMAN || !bot->IsAlive())
        return false;

    if (!bot->HasAuraType(SPELL_AURA_MOD_STUN) || !bot->HasSpell(SPELL_WILL_TO_SURVIVE))
        return false;

    SpellInfo const* info = sSpellMgr->GetSpellInfo(SPELL_WILL_TO_SURVIVE, DIFFICULTY_NONE);
    if (!info || !bot->GetSpellHistory()->IsReady(info))
        return false;

    bot->CastSpell(static_cast<WorldObject*>(bot), SPELL_WILL_TO_SURVIVE, CastSpellExtraArgs{});
    return true;
}
}
