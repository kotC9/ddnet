/* Ported from MineTee (c) Alexandre Díaz. See licence.txt in the root of the distribution for more information. */
/* If you are missing that file, acquire a complete release at teeworlds.com.                */
#ifndef GAME_SERVER_ENTITIES_BOTS_PET_H
#define GAME_SERVER_ENTITIES_BOTS_PET_H

#include <game/server/entity.h>
#include <generated/server_data.h>
#include <generated/protocol.h>

#include <game/gamecore.h>
#include "../character.h"

class CPlayer;

class CPet : public CCharacter
{
	MACRO_ALLOC_POOL_ID()

public:
	//character's size
	static const int ms_PhysSize = 28;

	CPet(CGameWorld *pWorld);

	void Tick() override;
	bool TakeDamage(vec2 Force, int Dmg, int From, int Weapon) override;
	void Die(int Killer, int Weapon, bool SendKillMsg = true) override;
	bool Spawn(class CPlayer *pPlayer, vec2 Pos) override;

	CPlayer *GetOwner() const { return m_pOwner; }
	void SetOwner(CPlayer *pPlayer) { m_pOwner = pPlayer; }

private:
	CPlayer *m_pOwner;

	vec2 m_BotLastPos;
	int m_BotDir;
	int m_BotStuckCount;
	int m_BotClientIDFix;
	float m_BotLastStuckTime;
	float m_BotTimePlayerFound;
	float m_BotTimeGrounded;
	float m_BotTimeLastOption;
	float m_BotTimeLastDamage;
	float m_BotTimeLastSound;
	bool m_BotJumpTry;

	void TickBotAI();
};

#endif