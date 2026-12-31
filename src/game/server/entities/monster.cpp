/* (c) Alexandre Díaz. See licence.txt in the root of the distribution for more information. */
/* If you are missing that file, acquire a complete release at https://github.com/CytraL/MineTee */
#include "monster.h"

#include <engine/shared/config.h>

#include <game/server/gamecontext.h>
#include <game/server/player.h>

MACRO_ALLOC_POOL_ID_IMPL(CMonster, MAX_CLIENTS)

CMonster::CMonster(CGameWorld *pGameWorld, CNetObj_PlayerInput LastInput) :
	CCharacter(pGameWorld, LastInput)
{
	m_BotLastPos = vec2(0.0f, 0.0f);
	m_BotDir = 1;
	m_BotStuckCount = 0;
	m_BotClientIDFix = -1;
	m_BotLastStuckTime = 0;
	m_BotTimePlayerFound = Server()->Tick();
	m_BotTimeGrounded = Server()->Tick();
	m_BotTimeLastOption = Server()->Tick();
	m_BotTimeLastDamage = 0;
	m_BotTimeLastSound = Server()->Tick();
	m_BotJumpTry = false;
}

void CMonster::PreTick()
{
	if(IsAlive() && !IsPaused())
		TickBotAI();
	CCharacter::PreTick();
}

void CMonster::Tick()
{
	if(!g_Config.m_SvMonsters)
	{
		Die(GetPlayer()->GetCID(), WEAPON_GAME);
		return;
	}
	CCharacter::Tick();
}

bool CMonster::TakeDamage(vec2 Force, int Dmg, int From, int Weapon)
{
	if(!IsAlive())
		return false;
	CCharacter::TakeDamage(Force, Dmg, From, Weapon);

	// DDNet's hammer data has zero damage and its hit switches are gametype
	// dependent. Keep MineTee's authoritative one/two-point weapon mapping.
	const int Applied = Dmg > 0 ? Dmg : (Weapon == WEAPON_LASER ? 2 : (Weapon == WEAPON_HAMMER ? 1 : 0));
	if(Applied <= 0)
		return true;
	m_Health = maximum(0, m_Health - Applied);
	m_BotTimeLastDamage = Server()->Tick();
	if(m_Health <= 0)
		Die(From >= 0 ? From : GetPlayer()->GetCID(), Weapon);
	return true;
}

void CMonster::PlaySound()
{
	switch(GetPlayer()->GetBotSubType())
	{
	case BOT_MONSTER_ZOMBITEE:
		GameServer()->CreateSound(m_Pos, SOUND_ENEMY_ZOMBITEE, TeamMask());
		break;
	case BOT_MONSTER_SKELETEE:
		GameServer()->CreateSound(m_Pos, SOUND_ENEMY_SKELETEE, TeamMask());
		break;
	default:
		break;
	}
}

void CMonster::RunAction()
{
	switch(GetPlayer()->GetBotSubType())
	{
	case BOT_MONSTER_TEEPER:
		if(Server()->Tick() - m_BotTimePlayerFound > Server()->TickSpeed() * 0.35f ||
			Server()->Tick() - m_BotTimeGrounded > Server()->TickSpeed() * 4)
		{
			Die(GetPlayer()->GetCID(), WEAPON_SELF);
			GameServer()->CreateExplosion(m_Pos, GetPlayer()->GetCID(), WEAPON_GRENADE, false, TEAM_RED);
			GameServer()->CreateSound(m_Pos, SOUND_GRENADE_EXPLODE, TeamMask());
		}
		break;
	case BOT_MONSTER_EYE:
		if(m_BotClientIDFix == -1)
			m_Core.m_Vel = vec2(rand() % 2, rand() % 2);
		else
			m_Core.m_Vel.y = -GameServer()->Tuning()->m_Gravity;
		// The eye also uses the zombie's close-range attack and grounded timer.
		// fall through
	case BOT_MONSTER_ZOMBITEE:
		if(GetPlayer()->GetBotSubType() == BOT_MONSTER_ZOMBITEE &&
			Server()->Tick() - m_BotTimeGrounded > Server()->TickSpeed() * 4)
		{
			Die(GetPlayer()->GetCID(), WEAPON_SELF);
			break;
		}
		if(m_BotClientIDFix != -1 && GameServer()->m_apPlayers[m_BotClientIDFix])
		{
			CCharacter *pChar = GameServer()->m_apPlayers[m_BotClientIDFix]->GetCharacter();
			if(!pChar)
			{
				m_BotClientIDFix = -1;
				return;
			}
			if(Server()->Tick() - m_BotTimePlayerFound > Server()->TickSpeed() * 0.45f)
			{
				m_LatestInput.m_Fire = m_Input.m_Fire = 1;
				m_BotDir = 0;
				m_BotTimePlayerFound = Server()->Tick();
			}
			m_BotClientIDFix = -1;
		}
		break;
	case BOT_MONSTER_SKELETEE:
		if(Server()->Tick() - m_BotTimeGrounded > Server()->TickSpeed() * 4)
			Die(GetPlayer()->GetCID(), WEAPON_SELF);
		if(m_BotClientIDFix != -1 && GameServer()->m_apPlayers[m_BotClientIDFix])
		{
			CCharacter *pChar = GameServer()->m_apPlayers[m_BotClientIDFix]->GetCharacter();
			if(pChar && !Collision()->IntersectLine(m_Pos, pChar->m_Pos, nullptr, nullptr))
			{
				m_LatestInput.m_Fire = m_Input.m_Fire = 1;
				m_BotDir = 0;
			}
		}
		m_BotClientIDFix = -1;
		break;
	default:
		break;
	}
}

void CMonster::TickBotAI()
{
	if(Server()->Tick() - m_BotTimeLastSound > Server()->TickSpeed() * 5 && !(rand() % 50))
	{
		PlaySound();
		m_BotTimeLastSound = Server()->Tick();
	}

	m_Input.m_Hook = 0;
	m_Input.m_Fire = 0;
	m_Input.m_Jump = 0;
	RunAction();
	if(!IsAlive())
		return;

	bool PlayerClose = false;
	bool PlayerFound = false;
	float LessDist = 500.0f;
	m_BotClientIDFix = -1;
	for(int i = 0; i < g_Config.m_SvMaxClients; ++i)
	{
		CPlayer *pPlayer = GameServer()->m_apPlayers[i];
		if(!pPlayer || !pPlayer->GetCharacter() || pPlayer->IsBot())
			continue;
		const float Dist = distance(pPlayer->GetCharacter()->m_Pos, m_Pos);
		if(Dist >= LessDist)
			continue;
		LessDist = Dist;

		if(GetPlayer()->GetBotSubType() == BOT_MONSTER_EYE && Dist < 600.0f)
			m_Core.m_Vel = normalize(pPlayer->GetCharacter()->m_Pos - m_Pos) * 6.0f;
		if(Dist >= 280.0f)
			continue;

		if(Dist > 120.0f)
		{
			if(GetPlayer()->GetBotSubType() == BOT_MONSTER_SKELETEE)
			{
				m_BotDir = 0;
				m_BotClientIDFix = pPlayer->GetCID();
			}
			else
				m_BotDir = pPlayer->GetCharacter()->m_Pos.x < m_Pos.x ? -1 : 1;
		}
		else
		{
			PlayerClose = true;
			if(GetPlayer()->GetBotSubType() == BOT_MONSTER_TEEPER)
				m_BotDir = 0;
			else if((GetPlayer()->GetBotSubType() == BOT_MONSTER_ZOMBITEE ||
						GetPlayer()->GetBotSubType() == BOT_MONSTER_EYE) && Dist < 42.0f)
			{
				m_BotDir = 0;
				m_BotClientIDFix = pPlayer->GetCID();
			}
		}
		m_Input.m_TargetX = (int)(pPlayer->GetCharacter()->m_Pos.x - m_Pos.x);
		m_Input.m_TargetY = (int)(pPlayer->GetCharacter()->m_Pos.y - m_Pos.y);
		PlayerFound = true;
	}

	if(!PlayerFound)
	{
		m_Input.m_TargetX = m_BotDir;
		m_Input.m_TargetY = 0;
	}
	else if(m_BotClientIDFix != -1)
	{
		CPlayer *pPlayer = GameServer()->m_apPlayers[m_BotClientIDFix];
		if(pPlayer && pPlayer->GetCharacter() && m_Pos.y > pPlayer->GetCharacter()->m_Pos.y)
			m_Input.m_Jump = 1;
	}

	if(!PlayerFound && Server()->Tick() - m_BotTimeLastOption > Server()->TickSpeed() * 10)
	{
		const int Action = rand() % 3;
		m_BotDir = Action == 0 ? -1 : (Action == 1 ? 1 : 0);
		m_BotTimeLastOption = Server()->Tick();
	}

	const float RadiusZ = 14.0f;
	if(distance(m_Pos, m_BotLastPos) < RadiusZ || abs(m_Pos.x - m_BotLastPos.x) < RadiusZ)
	{
		if(Server()->Tick() - m_BotLastStuckTime > Server()->TickSpeed() / 2)
		{
			++m_BotStuckCount;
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

	if(IsGrounded())
		m_BotTimeGrounded = Server()->Tick();
	if(GetPlayer()->GetBotSubType() != BOT_MONSTER_ZOMBITEE && m_Core.m_Vel.y > GameServer()->Tuning()->m_Gravity)
	{
		if(m_BotClientIDFix != -1)
		{
			CPlayer *pPlayer = GameServer()->m_apPlayers[m_BotClientIDFix];
			m_Input.m_Jump = pPlayer && pPlayer->GetCharacter() && m_Pos.y > pPlayer->GetCharacter()->m_Pos.y;
		}
		else
			m_Input.m_Jump = 1;
	}
	if(GameServer()->BlockManager()->IsFluid(Collision()->MineTeeTileIndexAt(m_Pos)))
		m_Input.m_Jump = 1;

	const int Tx = (int)(m_Pos.x + m_BotDir * 45.0f);
	if(Tx < 0)
		m_BotDir = 1;
	else if(Tx >= Collision()->GetWidth() * 32)
		m_BotDir = -1;
	if(!PlayerClose)
		m_BotTimePlayerFound = Server()->Tick();
	if(GetPlayer()->GetBotSubType() == BOT_MONSTER_EYE)
		m_Input.m_Jump = 0;

	m_Input.m_Direction = m_BotDir;
	m_Input.m_PlayerFlags = PLAYERFLAG_PLAYING;
	if(m_LatestPrevInput.m_Fire && m_Input.m_Fire)
		m_Input.m_Fire = 0;
	if(m_LatestInput.m_Jump && m_Input.m_Jump)
		m_Input.m_Jump = 0;
	if(m_Input.m_Jump && (m_Core.m_Jumped & 1) && !(m_Core.m_Jumped & 2) &&
		m_Core.m_Vel.y < GameServer()->Tuning()->m_Gravity)
		m_Input.m_Jump = 0;

	m_LatestPrevInput = m_LatestInput;
	m_LatestInput = m_Input;
	m_BotLastPos = m_Pos;
	FireWeapon();
}
