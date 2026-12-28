/* (c) Alexandre Díaz. See licence.txt in the root of the distribution for more information. */
/* If you are missing that file, acquire a complete release at https://github.com/CytraL/MineTee */
#include <engine/shared/config.h>
#include <game/server/gamecontext.h>
#include "game/server/player.h"
#include "animal.h"

MACRO_ALLOC_POOL_ID_IMPL(CAnimal, MAX_CLIENTS)

CAnimal::CAnimal(CGameWorld *pGameWorld, CNetObj_PlayerInput LastInput) :
	CCharacter(pGameWorld, LastInput)
{
	m_BotLastPos = vec2(0.0f, 0.0f);
	m_BotDir = 1;
	m_BotStuckCount = 0;
	m_BotLastStuckTime = 0;
	m_BotTimeLastOption = Server()->Tick();
	m_BotTimeLastSound = Server()->Tick();
	m_BotJumpTry = false;
}

void CAnimal::PreTick()
{
	if(IsAlive() && !IsPaused())
		TickBotAI();

	CCharacter::PreTick();
}

void CAnimal::Tick()
{
	CCharacter::Tick();

	// MineTee despawns every animal the moment sv_animals is switched off
	if(!g_Config.m_SvAnimals)
		Die(GetPlayer()->GetCID(), WEAPON_GAME);
}

void CAnimal::TickBotAI()
{
	// lowing every now and then
	if(Server()->Tick() - m_BotTimeLastSound > Server()->TickSpeed() * 5 && !(rand() % 50))
	{
		switch(GetPlayer()->GetBotSubType())
		{
		case BOT_ANIMAL_COW:
			GameServer()->CreateSound(m_Pos, SOUND_ANIMAL_TEECOW);
			break;
		case BOT_ANIMAL_SHEEP:
			GameServer()->CreateSound(m_Pos, SOUND_ANIMAL_TEESHEEP);
			break;
		case BOT_ANIMAL_PIG:
			GameServer()->CreateSound(m_Pos, SOUND_ANIMAL_TEEPIG);
			break;
		}
		m_BotTimeLastSound = Server()->Tick();
	}

	// clean the input, the animal never hooks or shoots
	m_Input.m_Hook = 0;
	m_Input.m_Fire = 0;
	m_Input.m_Jump = 0;

	// stare at the closest real player and follow it at a distance
	bool PlayerClose = false;
	bool PlayerFound = false;
	float LessDist = 500.0f;
	for(int i = 0; i < g_Config.m_SvMaxClients; i++)
	{
		CPlayer *pPlayer = GameServer()->m_apPlayers[i];
		if(!pPlayer || !pPlayer->GetCharacter() || pPlayer->IsBot())
			continue;

		const float Dist = distance(pPlayer->GetCharacter()->m_Pos, m_Pos);
		if(Dist < LessDist)
			LessDist = Dist;
		else
			continue;

		if(Dist < 280.0f)
		{
			if(Dist > 120.0f)
				m_BotDir = 0;
			else
				PlayerClose = true;

			m_Input.m_TargetX = (int)(pPlayer->GetCharacter()->m_Pos.x - m_Pos.x);
			m_Input.m_TargetY = (int)(pPlayer->GetCharacter()->m_Pos.y - m_Pos.y);
			PlayerFound = true;
		}
	}

	if(!PlayerFound)
	{
		m_Input.m_TargetX = m_BotDir;
		m_Input.m_TargetY = 0;
	}

	// wander off in a new direction every now and then
	if(Server()->Tick() - m_BotTimeLastOption > Server()->TickSpeed() * 10)
	{
		const int Action = rand() % 3;
		if(Action == 0)
			m_BotDir = -1;
		else if(Action == 1)
			m_BotDir = 1;
		else
			m_BotDir = 0;

		m_BotTimeLastOption = Server()->Tick();
	}

	// notice being stuck on a wall and hop over it
	const float RadiusZ = 14.0f; // half of the 28px character physics box
	if(distance(m_Pos, m_BotLastPos) < RadiusZ || abs(m_Pos.x - m_BotLastPos.x) < RadiusZ)
	{
		if(Server()->Tick() - m_BotLastStuckTime > Server()->TickSpeed() / 2)
		{
			m_BotStuckCount++;
			if(m_BotStuckCount == 15)
			{
				if(!m_BotJumpTry)
				{
					m_Input.m_Jump = 1;
					m_BotJumpTry = true;
				}
				else
				{
					m_BotDir = (rand() % 2) ? 1 : -1;
					m_BotJumpTry = false;
				}
				m_BotStuckCount = 0;
				m_BotLastStuckTime = Server()->Tick();
			}
		}
	}

	// MineTee: hop out of water and lava
	if(GameServer()->BlockManager()->IsFluid(Collision()->MineTeeTileIndexAt(m_Pos)))
		m_Input.m_Jump = 1;

	// never walk off the world edges
	const int Tx = (int)(m_Pos.x + m_BotDir * 45.0f);
	if(Tx < 0)
		m_BotDir = 1;
	else if(Tx >= Collision()->GetWidth() * 32)
		m_BotDir = -1;

	// walk where we look, and keep ddnet's input edge cases quiet
	m_Input.m_Direction = m_BotDir;
	m_Input.m_PlayerFlags = PLAYERFLAG_PLAYING;
	// no repeating the same jump/fire press without releasing it first
	if(m_LatestInput.m_Fire && m_Input.m_Fire)
		m_Input.m_Fire = 0;
	if(m_LatestInput.m_Jump && m_Input.m_Jump)
		m_Input.m_Jump = 0;
	// the animal only gets the ground jump, never the double one
	if(m_Input.m_Jump && (Core()->m_Jumped & 1) && !(Core()->m_Jumped & 2) && Core()->m_Vel.y < GameServer()->Tuning()->m_Gravity)
		m_Input.m_Jump = 0;

	m_LatestPrevInput = m_LatestInput = m_Input;
	m_BotLastPos = m_Pos;
}
