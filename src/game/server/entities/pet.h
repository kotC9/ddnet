/* (c) Alexandre Díaz. See licence.txt in the root of the distribution for more information. */
/* If you are missing that file, acquire a complete release at https://github.com/CytraL/MineTee */
#ifndef GAME_SERVER_ENTITIES_PET_H
#define GAME_SERVER_ENTITIES_PET_H

#include <game/server/entities/character.h>

// MineTee P2 pet. Pets are session-only companions: the owner pointer is a
// non-owning link and account-backed name/skin/inventory persistence is deferred.
class CPet : public CCharacter
{
	MACRO_ALLOC_POOL_ID()

public:
	CPet(CGameWorld *pGameWorld, CNetObj_PlayerInput LastInput);
	~CPet() override;

	void SetOwner(class CPlayer *pOwner) { m_pOwner = pOwner; }
	void PreTick() override;
	void Die(int Killer, int Weapon, bool SendKillMsg = true) override;
	bool TakeDamage(vec2 Force, int Dmg, int From, int Weapon) override;
	bool Spawn(class CPlayer *pPlayer, vec2 Pos) override;

private:
	void TickBotAI();

	class CPlayer *m_pOwner;
	int m_BotDir;
};

#endif
