/* (c) Alexandre Díaz. See licence.txt in the root of the distribution for more information. */
/* If you are missing that file, acquire a complete release at https://github.com/CytraL/MineTee */
#include "pet.h"

#include <engine/shared/config.h>

#include <game/server/gamecontext.h>
#include <game/server/player.h>

#include <cmath>

MACRO_ALLOC_POOL_ID_IMPL(CPet, MAX_CLIENTS)

CPet::CPet(CGameWorld *pGameWorld, CNetObj_PlayerInput LastInput) :
	CCharacter(pGameWorld, LastInput)
{
	m_pOwner = nullptr;
	m_BotDir = 0;
}

CPet::~CPet()
{
	if(m_pOwner)
	{
		m_pOwner->SetPet(nullptr);
		m_pOwner = nullptr;
	}
}

bool CPet::Spawn(class CPlayer *pPlayer, vec2 Pos)
{
	if(!CCharacter::Spawn(pPlayer, Pos))
		return false;
	// Pets float around their owner and do not collide with other characters.
	m_Core.m_CollisionDisabled = true;
	return true;
}

void CPet::PreTick()
{
	if(IsAlive() && !IsPaused())
		TickBotAI();
	CCharacter::PreTick();
}

void CPet::Die(int Killer, int Weapon, bool SendKillMsg)
{
	CCharacter::Die(Killer, Weapon, SendKillMsg);
	if(m_pOwner)
	{
		m_pOwner->SetPet(nullptr);
		m_pOwner = nullptr;
	}
}

bool CPet::TakeDamage(vec2 Force, int Dmg, int From, int Weapon)
{
	if(!IsAlive())
		return false;
	CCharacter::TakeDamage(Force, Dmg, From, Weapon);
	const int Applied = Dmg > 0 ? Dmg : (Weapon == WEAPON_LASER ? 2 : (Weapon == WEAPON_HAMMER ? 1 : 0));
	if(Applied > 0)
	{
		m_Health = maximum(0, m_Health - Applied);
		if(m_Health <= 0)
			Die(From >= 0 ? From : GetPlayer()->GetCID(), Weapon);
	}
	return true;
}

void CPet::TickBotAI()
{
	if(!m_pOwner)
	{
		Die(GetPlayer()->GetCID(), WEAPON_GAME);
		return;
	}

	// Remove gravity and keep the pet floating around its owner.
	m_Core.m_Vel.y = -GameServer()->Tuning()->m_Gravity;
	m_Core.m_Vel.x = 0.0f;
	m_Input.m_Hook = 0;
	m_Input.m_Fire = 0;
	m_Input.m_Jump = 0;
	m_BotDir = 0;

	if(m_pOwner->GetCharacter())
	{
		const vec2 CharPos = m_pOwner->GetCharacter()->m_Pos - vec2(35.0f, 35.0f);
		const float Dist = length(CharPos - m_Pos);
		if(Dist > 1500.0f)
		{
			GameServer()->CreatePlayerSpawn(CharPos);
			m_Core.m_Pos = m_Pos = CharPos;
		}
		else if(Dist > 150.0f)
		{
			const vec2 Direction = normalize(CharPos - m_Pos);
			m_BotDir = m_Pos.x > CharPos.x ? -1 : 1;
			m_Pos += Direction * 8.0f;
			m_Core.m_Pos = m_Pos;
			m_Input.m_TargetX = (int)(CharPos.x - m_Pos.x);
			m_Input.m_TargetY = (int)(CharPos.y - m_Pos.y);
		}
		else
		{
			const float Time = (float)time_get() / (float)time_freq();
			m_Pos.x += std::cos(Time);
			m_Pos.y += std::sin(Time);
			m_Core.m_Pos = m_Pos;

			// Fire at a nearby character without blocking on the owner.
			for(int i = 0; i < MAX_CLIENTS; ++i)
			{
				CPlayer *pPlayer = GameServer()->m_apPlayers[i];
				if(!pPlayer || pPlayer->IsBot() || pPlayer == m_pPlayer || pPlayer == m_pOwner || !pPlayer->GetCharacter())
					continue;
				const vec2 BotPos = pPlayer->GetCharacter()->m_Pos;
				if(length(BotPos - m_Pos) < 300.0f && !Collision()->IntersectLine(m_Pos, BotPos, nullptr, nullptr))
				{
					m_Input.m_TargetX = (int)(BotPos.x - m_Pos.x);
					m_Input.m_TargetY = (int)(BotPos.y - m_Pos.y);
					m_Input.m_Fire = 1;
					break;
				}
			}
		}
	}

	m_Input.m_Direction = m_BotDir;
	m_Input.m_PlayerFlags = PLAYERFLAG_PLAYING;
	if(m_LatestInput.m_Fire && m_Input.m_Fire)
		m_Input.m_Fire = 0;
	if(m_LatestInput.m_Jump && m_Input.m_Jump)
		m_Input.m_Jump = 0;
	if(m_Input.m_Jump && (m_Core.m_Jumped & 1) && !(m_Core.m_Jumped & 2) &&
		m_Core.m_Vel.y < GameServer()->Tuning()->m_Gravity)
		m_Input.m_Jump = 0;
	m_LatestPrevInput = m_LatestInput;
	m_LatestInput = m_Input;
}
