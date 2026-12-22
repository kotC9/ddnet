/* Ported from MineTee (c) Alexandre Díaz. See licence.txt in the root of the distribution for more information. */
/* If you are missing that file, acquire a complete release at teeworlds.com.                */
#include <new>
#include <stdlib.h>

#include <base/cephes_math.h>
#include <base/time.h>
#include <engine/shared/config.h>
#include <game/server/gamecontext.h>
#include <game/server/player.h>
#include <game/mapitems.h>

#include "pet.h"
#include "../character.h"

MACRO_ALLOC_POOL_ID_IMPL(CPet, MAX_CLIENTS)

CPet::CPet(CGameWorld *pWorld)
: CCharacter(pWorld, CNetObj_PlayerInput())
{
	m_BotDir = 1;
	m_BotLastPos = m_Pos;
	m_BotLastStuckTime = 0.0f;
	m_BotStuckCount = 0;
	m_BotTimePlayerFound = Server()->Tick();
	m_BotTimeGrounded = Server()->Tick();
	m_BotTimeLastOption = Server()->Tick();
	m_BotTimeLastDamage = 0.0f;
	m_BotClientIDFix = -1;
	m_BotTimeLastSound = Server()->Tick();
	m_BotJumpTry = false;
	m_pOwner = nullptr;
}

void CPet::Tick()
{
	TickBotAI();
	CCharacter::Tick();
}

bool CPet::TakeDamage(vec2 Force, int Dmg, int From, int Weapon)
{
	if (CCharacter::TakeDamage(Force, Dmg, From, Weapon))
	{
		m_BotTimeLastDamage = Server()->Tick();
		return true;
	}

	return false;
}

void CPet::Die(int Killer, int Weapon, bool SendKillMsg)
{
	CCharacter::Die(Killer, Weapon, SendKillMsg);
	if (m_pOwner)
		m_pOwner->SetPet(nullptr);
}

bool CPet::Spawn(class CPlayer *pPlayer, vec2 Pos)
{
	const bool Spawned = CCharacter::Spawn(pPlayer, Pos);
	// MineTee: the original set the core's m_CanCollide to false; the ported
	// engine splits that into collision- and hook-hit-disabled flags.
	m_Core.m_CollisionDisabled = true;
	m_Core.m_HookHitDisabled = true;
	return Spawned;
}

void CPet::TickBotAI()
{
	// Remove Gravity
	m_Core.m_Vel.y = -GlobalTuning()->m_Gravity;
	m_Core.m_Vel.x = 0.0f;

	//Clean m_Input
	m_Input.m_Hook = 0;
	m_Input.m_Fire = 0;
	m_Input.m_Jump = 0;

	// Follow Owner
	m_BotDir = 0;
	if (m_pOwner && m_pOwner->GetCharacter())
	{
		const vec2 charPos = m_pOwner->GetCharacter()->m_Pos-vec2(ms_PhysSize*1.25f, ms_PhysSize*1.25f);
		const float dist = length(charPos - m_Pos);
		if (dist > 1500.0f)
		{
			GameServer()->CreatePlayerSpawn(charPos);
			m_Core.m_Pos = m_Pos = charPos;
		}
		else if (dist > 150.0f)
		{
			const vec2 dir = normalize(charPos-m_Pos);
			if (m_Pos.x > charPos.x)
				m_BotDir = -1;
			else
				m_BotDir = 1;
			m_Pos += dir*8.0f;
			m_Core.m_Pos = m_Pos;
			m_Input.m_TargetX = static_cast<int>(charPos.x - m_Pos.x);
			m_Input.m_TargetY = static_cast<int>(charPos.y - m_Pos.y);
		}
		else
		{
			float timelaps = (int)time_get()/time_freq();
			m_Pos.x += cephes_cosf(timelaps);
			m_Pos.y += cephes_sinf(timelaps);
			m_Core.m_Pos = m_Pos;

			for (int i = g_Config.m_SvMaxClients; i < MAX_CLIENTS; i++)
			{
				CPlayer *pPlayer = GameServer()->m_apPlayers[i];
				if (!pPlayer || pPlayer == m_pPlayer || !pPlayer->GetCharacter())
					continue;

				const vec2 botPos = pPlayer->GetCharacter()->m_Pos;
				if (length(botPos-m_Pos) < 300.0f && !GameServer()->Collision()->IntersectLine(m_Pos, botPos, 0x0, 0x0) &&
						GameServer()->IntersectCharacter(botPos, m_Pos) != m_pOwner->GetCid())
				{
					m_Input.m_TargetX = static_cast<int>(pPlayer->GetCharacter()->m_Pos.x - m_Pos.x);
					m_Input.m_TargetY = static_cast<int>(pPlayer->GetCharacter()->m_Pos.y - m_Pos.y);
					m_Input.m_Fire = 1;
					break;
				}
			}
		}
	}
	else if (!m_pOwner)
	{
		Die(m_pPlayer->GetCid(), WEAPON_GAME);
		return;
	}

	//Set data
	m_Input.m_Direction = m_BotDir;
	m_Input.m_PlayerFlags = PLAYERFLAG_PLAYING;
	//Check for legacy input
	if (m_LatestInput.m_Fire && m_Input.m_Fire) m_Input.m_Fire = 0;
	if (m_LatestInput.m_Jump && m_Input.m_Jump) m_Input.m_Jump = 0;
	//Ceck Double Jump
	if (m_Input.m_Jump && (m_Core.m_Jumped&1) && !(m_Core.m_Jumped&2) && m_Core.m_Vel.y < GlobalTuning()->m_Gravity)
		m_Input.m_Jump = 0;

	m_LatestPrevInput = m_LatestInput = m_Input;
	m_SavedInput = m_Input; // MineTee: DDRaceTick restores m_Input from m_SavedInput every tick - keep bot input alive
	m_BotLastPos = m_Pos;
}