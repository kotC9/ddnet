/* (c) Alexandre Díaz. See licence.txt in the root of the distribution for more information. */
/* If you are missing that file, acquire a complete release at https://github.com/CytraL/MineTee */
#ifndef GAME_SERVER_ENTITIES_BOSSDUNE_H
#define GAME_SERVER_ENTITIES_BOSSDUNE_H

#include <game/server/entities/character.h>

// MineTee: the dune boss, a fake client slot (like the animals, phase B1)
// running the original CBossDune AI: it sleeps until the first hit, answers
// with a chain of terrain-destroying explosions, taunts the players in chat,
// auto-switches gun/grenade/rifle/hammer and chases whoever annoyed it. The
// port keeps 205hp as an authoritative server-side health value, bypassing
// the 0..10 clamp of the hearts HUD the way the original bypassed it with its
// server-authoritative IncreaseHealth clamp (character.cpp:874-879, 0..999).
class CBossDune : public CCharacter
{
	MACRO_ALLOC_POOL_ID()

public:
	enum
	{
		MAX_HEALTH = 205, // original IncreaseHealth(200) on top of the 5hp spawn
	};

	CBossDune(CGameWorld *pGameWorld, CNetObj_PlayerInput LastInput);

	bool Spawn(class CPlayer *pPlayer, vec2 Pos);
	void PreTick() override;

	bool TakeDamage(vec2 Force, int Dmg, int From, int Weapon) override;

private:
	void TickBotAI();

	// health bookkeeping shared with MineTeeFluidDamage semantics (ddnet's
	// TakeDamage never touches the server-side health)
	void BossDamage(int Dmg, int Killer, int Weapon);

	vec2 m_BotLastPos;
	int m_BotDir;
	int m_BotStuckCount;
	int m_BotLastStuckTime;
	int m_BotTimeLastOption;
	int m_BotTimeLastDamage;
	int m_BotTimeFirstDamage;
	int m_BotTimeExplosion;
	int m_BotTimeLastChat;
	int m_BotTimeLastWeaponChange;
	int m_BotTimeNextWeaponChange;
	int m_BotClientIDFix;
	bool m_BotJumpTry;
	bool m_Damaged; // the boss only wakes up after the first hit
};

#endif
