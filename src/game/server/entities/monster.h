/* (c) Alexandre Díaz. See licence.txt in the root of the distribution for more information. */
/* If you are missing that file, acquire a complete release at https://github.com/CytraL/MineTee */
#ifndef GAME_SERVER_ENTITIES_MONSTER_H
#define GAME_SERVER_ENTITIES_MONSTER_H

#include <game/server/entities/character.h>

// MineTee P2: hostile fake-client characters. The four subtypes keep the
// original teeper/zombitee/skeletee/eye behaviour while using DDNet's
// server-authoritative character and input APIs.
class CMonster : public CCharacter
{
	MACRO_ALLOC_POOL_ID()

public:
	CMonster(CGameWorld *pGameWorld, CNetObj_PlayerInput LastInput);

	void PreTick() override;
	void Tick() override;
	bool TakeDamage(vec2 Force, int Dmg, int From, int Weapon) override;

private:
	void TickBotAI();
	void PlaySound();
	void RunAction();

	vec2 m_BotLastPos;
	int m_BotDir;
	int m_BotStuckCount;
	int m_BotClientIDFix;
	int m_BotLastStuckTime;
	int m_BotTimePlayerFound;
	int m_BotTimeGrounded;
	int m_BotTimeLastOption;
	int m_BotTimeLastDamage;
	int m_BotTimeLastSound;
	bool m_BotJumpTry;
};

#endif
