/* (c) Alexandre Díaz. See licence.txt in the root of the distribution for more information. */
/* If you are missing that file, acquire a complete release at https://github.com/CytraL/MineTee */
#ifndef GAME_SERVER_ENTITIES_ANIMAL_H
#define GAME_SERVER_ENTITIES_ANIMAL_H

#include <game/server/entities/character.h>

// MineTee: cows, pigs and sheep are AI-driven characters hosted by fake client
// slots (CPlayer with IsBot(), see phase B1). The AI writes the character
// input right before CCharacter::PreTick feeds it to the core, mirroring the
// original MineTee 0.7 bot code.
class CAnimal : public CCharacter
{
	MACRO_ALLOC_POOL_ID()

public:
	CAnimal(CGameWorld *pGameWorld, CNetObj_PlayerInput LastInput);

	void PreTick() override;
	void Tick() override;

private:
	void TickBotAI();

	vec2 m_BotLastPos;
	int m_BotDir;
	int m_BotStuckCount;
	int m_BotLastStuckTime;
	int m_BotTimeLastOption;
	int m_BotTimeLastSound;
	bool m_BotJumpTry;
};

#endif
