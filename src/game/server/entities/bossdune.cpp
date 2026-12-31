/* (c) Alexandre Díaz. See licence.txt in the root of the distribution for more information. */
/* If you are missing that file, acquire a complete release at https://github.com/CytraL/MineTee */
#include "bossdune.h"
#include "game/server/player.h"
#include <engine/shared/config.h>
#include <game/server/gamecontext.h>

MACRO_ALLOC_POOL_ID_IMPL(CBossDune, MAX_CLIENTS)

CBossDune::CBossDune(CGameWorld *pGameWorld, CNetObj_PlayerInput LastInput) :
	CCharacter(pGameWorld, LastInput)
{
	m_BotLastPos = vec2(0.0f, 0.0f);
	m_BotDir = 0;
	m_BotStuckCount = 0;
	m_BotLastStuckTime = 0;
	m_BotTimeLastOption = Server()->Tick();
	m_BotTimeLastDamage = 0;
	m_BotTimeFirstDamage = Server()->Tick();
	m_BotTimeExplosion = Server()->Tick();
	m_BotTimeLastChat = Server()->Tick();
	m_BotTimeLastWeaponChange = Server()->Tick();
	m_BotTimeNextWeaponChange = Server()->TickSpeed();
	m_BotClientIDFix = -1;
	m_BotJumpTry = false;
	m_Damaged = false;
}

bool CBossDune::Spawn(class CPlayer *pPlayer, vec2 Pos)
{
	if(!CCharacter::Spawn(pPlayer, Pos))
		return false;

	// original SpawnBoss(gamecontext.cpp:1870-1903): gun, grenade, iron hammer
	// (= the plain hammer here) and rifle with full ammo, 205hp, the hammer on
	// hand until the first hit wakes it up
	GiveWeapon(WEAPON_GUN);
	SetWeaponAmmo(WEAPON_GUN, 255);
	GiveWeapon(WEAPON_GRENADE);
	SetWeaponAmmo(WEAPON_GRENADE, 255);
	GiveWeapon(WEAPON_LASER);
	SetWeaponAmmo(WEAPON_LASER, 255);
	// the original: 5hp spawn + IncreaseHealth(200), clamped at 999; ddnet has
	// no max-health cap above MAX_HEALTH so it is set directly
	m_Health = 205;
	SetWeapon(WEAPON_HAMMER);
	return true;
}

void CBossDune::PreTick()
{
	if(IsAlive() && !IsPaused())
		TickBotAI();

	CCharacter::PreTick();
}

void CBossDune::BossDamage(int Dmg, int Killer, int Weapon)
{
	if(m_Health <= 0)
		return;

	if(Dmg)
	{
		m_EmoteType = EMOTE_PAIN;
		m_EmoteStop = Server()->Tick() + 500 * Server()->TickSpeed() / 1000;
	}

	m_Health = maximum(0, m_Health - Dmg);
	if(m_Health <= 0)
		Die(Killer, Weapon);
}

bool CBossDune::TakeDamage(vec2 Force, int Dmg, int From, int Weapon)
{
	// the original 0.7 explosions/impacts never hurt their own owner, but
	// ddnet lets a character take damage from its own grenades and explosions,
	// which would make the tantrum suicide the boss
	if(From == m_pPlayer->GetCID())
		return false;

	// knockback + pain emote like everyone else
	CCharacter::TakeDamage(Force, Dmg, From, Weapon);

	// ddnet hands hammers a data-file damage of 0 and its guns/grenades hit
	// nobody without sv_hit, so in practice only pick swings (1), the rifle
	// laser (2) and explosions (their own Dmg number) hurt the boss; the
	// mapping keeps the original's weapon-table ratios
	const int Applied = Dmg > 0 ? Dmg : (Weapon == WEAPON_LASER ? 2 : (Weapon == WEAPON_HAMMER ? 1 : 0));
	if(Applied <= 0)
		return false;

	BossDamage(Applied, From, Weapon);

	// first contact: announce itself and start the tantrum
	if(!m_Damaged)
	{
		char aBuf[256];
		str_format(aBuf, sizeof(aBuf), "[DUNE BOSS] Ohh... '%s' found me! Diiieeee!!!!",
			From >= 0 && From < MAX_CLIENTS && Server()->ClientIngame(From) ? Server()->ClientName(From) : "someone");
		GameServer()->SendChat(-1, CGameContext::CHAT_ALL, aBuf);
		m_BotTimeFirstDamage = Server()->Tick();
	}
	m_Damaged = true;
	m_BotTimeLastDamage = Server()->Tick();
	return true;
}

void CBossDune::TickBotAI()
{
	bool PlayerClose = false;

	// clean the input every tick
	m_Input.m_Direction = 0;
	m_Input.m_Hook = 0;
	m_Input.m_Fire = 0;
	m_Input.m_Jump = 0;

	if(m_Damaged)
	{
		// first three seconds after the first hit: rain explosions around
		// itself, 20 ticks apart, the same as the original
		if(Server()->Tick() - m_BotTimeFirstDamage < 3 * Server()->TickSpeed() &&
			Server()->Tick() - m_BotTimeExplosion >= 20)
		{
			vec2 ExpPos(rand() % 60 * ((rand() % 2) ? 1.0f : -1.0f), rand() % 60 * ((rand() % 2) ? 1.0f : -1.0f));
			// ddnet's grenade hit gating (sv_hit off + default grenade
			// disabling) keeps this terrain-only, matching the observed
			// original: the tantrum reshapes the map, it does not chunk tees
			GameServer()->CreateExplosion(m_Pos + ExpPos, m_pPlayer->GetCID(), WEAPON_GAME, false, TEAM_RED);
			GameServer()->CreateSound(m_Pos + ExpPos, SOUND_GRENADE_EXPLODE);
			m_BotTimeExplosion = Server()->Tick();
		}

		// pick the nearest real player, stay on it like the original
		bool PlayerFound = false;
		float LessDist = 500.0f;
		m_BotClientIDFix = -1;
		for(int i = 0; i < g_Config.m_SvMaxClients; i++)
		{
			CPlayer *pPlayer = GameServer()->m_apPlayers[i];
			if(!pPlayer || !pPlayer->GetCharacter() || pPlayer->IsBot())
				continue;

			const float Dist = distance(pPlayer->GetCharacter()->m_Pos, m_Pos);
			if(Dist >= LessDist)
				continue;
			LessDist = Dist;

			if(Dist < 280.0f)
			{
				if(Dist > 120.0f)
				{
					if(m_Core.m_ActiveWeapon == WEAPON_GRENADE)
					{
						m_BotDir = 0;
						m_BotClientIDFix = pPlayer->GetCID();
					}
					else
						m_BotDir = (pPlayer->GetCharacter()->m_Pos.x - m_Pos.x) < 0 ? -1 : 1;
				}
				else
				{
					PlayerClose = true;
					// the melee form only locks on point blank, guns keep a distance
					if(m_Core.m_ActiveWeapon != WEAPON_HAMMER || Dist < 42.0f)
					{
						m_BotDir = 0;
						m_BotClientIDFix = pPlayer->GetCID();
					}
				}

				m_Input.m_TargetX = (int)(pPlayer->GetCharacter()->m_Pos.x - m_Pos.x);
				m_Input.m_TargetY = (int)(pPlayer->GetCharacter()->m_Pos.y - m_Pos.y);
				PlayerFound = true;
			}
		}

		// roll a new weapon every 1..4 seconds (original SetInventoryItem(rand()%4))
		if(Server()->Tick() - m_BotTimeLastWeaponChange > m_BotTimeNextWeaponChange)
		{
			static const int apWeapons[] = {WEAPON_GUN, WEAPON_GRENADE, WEAPON_LASER, WEAPON_HAMMER};
			SetWeapon(apWeapons[rand() % 4]);
			m_BotTimeLastWeaponChange = Server()->Tick();
			m_BotTimeNextWeaponChange = (1 + rand() % 4) * Server()->TickSpeed();
		}

		if(!PlayerFound)
		{
			m_Input.m_TargetX = m_BotDir;
			m_Input.m_TargetY = 0;
		}
		else if(m_BotClientIDFix != -1)
		{
			// hop up towards a target that sits above us, and keep firing
			CPlayer *pPlayer = GameServer()->m_apPlayers[m_BotClientIDFix];
			if(pPlayer && pPlayer->GetCharacter() && m_Pos.y > pPlayer->GetCharacter()->m_Pos.y)
				m_Input.m_Jump = 1;

			// the original force-fires: mark this press as already latest so
			// the input edge check below cannot swallow it (bossdune.cpp:171)
			m_LatestInput.m_Fire = m_Input.m_Fire = 1;
		}

		// wander around while nobody is close
		if(!PlayerFound && Server()->Tick() - m_BotTimeLastOption > 10 * Server()->TickSpeed())
		{
			const int Action = rand() % 3;
			m_BotDir = Action == 0 ? -1 : (Action == 1 ? 1 : 0);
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
	}

	// taunt a random nearby player once a minute (original 6 phrases)
	if(Server()->Tick() - m_BotTimeLastChat > 60 * Server()->TickSpeed())
	{
		// pick the player first so the %s phrases stay grammatical
		CPlayer *pTarget = nullptr;
		for(int i = 0; i < g_Config.m_SvMaxClients; i++)
		{
			CPlayer *pPlayer = GameServer()->m_apPlayers[i];
			if(!pPlayer || !pPlayer->GetCharacter() || pPlayer->IsBot())
				continue;
			if(distance(pPlayer->GetCharacter()->m_Pos, m_Pos) > 800.0f)
				continue;
			if(!pTarget || distance(pPlayer->GetCharacter()->m_Pos, m_Pos) < distance(pTarget->GetCharacter()->m_Pos, m_Pos))
				pTarget = pPlayer;
		}

		char aBuf[256];
		const int Phrase = rand() % 6;
		if(pTarget)
		{
			switch(Phrase)
			{
			case 0:
				str_format(aBuf, sizeof(aBuf), "[DUNE BOSS] Hi %s, you use Gamer Client? no??? DIEEE!!", Server()->ClientName(pTarget->GetCID()));
				break;
			case 1:
				str_format(aBuf, sizeof(aBuf), "[DUNE BOSS] What %s?! Why you are playing this mod? This is not Teeworlds!", Server()->ClientName(pTarget->GetCID()));
				break;
			case 2:
				str_copy(aBuf, "[DUNE BOSS] I can see you... ¬¬");
				break;
			case 3:
				str_format(aBuf, sizeof(aBuf), "[DUNE BOSS] Knock %s! Fight with me if you like die... muahahahaha", Server()->ClientName(pTarget->GetCID()));
				break;
			case 4:
				str_format(aBuf, sizeof(aBuf), "[DUNE BOSS] Please %s, i'm a boss... run and safe your life!", Server()->ClientName(pTarget->GetCID()));
				break;
			default:
				str_copy(aBuf, "[DUNE BOSS] ... ... ...");
				break;
			}
		}
		else if(Phrase == 2)
			str_copy(aBuf, "[DUNE BOSS] I can see you... ¬¬");
		else if(Phrase == 5)
			str_copy(aBuf, "[DUNE BOSS] ... ... ...");
		else
			aBuf[0] = '\0';

		if(aBuf[0])
		{
			if(pTarget)
				GameServer()->SendChatTarget(pTarget->GetCID(), aBuf);
			else
				GameServer()->SendChat(-1, CGameContext::CHAT_ALL, aBuf);
		}
		m_BotTimeLastChat = Server()->Tick();
	}

	// fall-jump: chase upward while falling, panic-jump with no target
	if(m_Core.m_Vel.y > GameServer()->Tuning()->m_Gravity)
	{
		if(m_BotClientIDFix != -1)
		{
			CPlayer *pPlayer = GameServer()->m_apPlayers[m_BotClientIDFix];
			m_Input.m_Jump = (pPlayer && pPlayer->GetCharacter() && m_Pos.y > pPlayer->GetCharacter()->m_Pos.y) ? 1 : 0;
		}
		else
			m_Input.m_Jump = 1;
	}

	// hop out of water and lava
	if(GameServer()->BlockManager()->IsFluid(Collision()->MineTeeTileIndexAt(m_Pos)))
		m_Input.m_Jump = 1;

	// never walk off the world edges
	const int Tx = (int)(m_Pos.x + m_BotDir * 45.0f);
	if(Tx < 0)
		m_BotDir = 1;
	else if(Tx >= Collision()->GetWidth() * 32)
		m_BotDir = -1;

	// keep the chase honest: forget the lock-on as soon as the player left
	if(!PlayerClose)
		m_BotClientIDFix = -1;

	// walk where we look, and keep ddnet's input edge cases quiet
	m_Input.m_Direction = m_BotDir;
	m_Input.m_PlayerFlags = PLAYERFLAG_PLAYING;
	// no repeating the same jump press without releasing it first
	if(m_LatestInput.m_Jump && m_Input.m_Jump)
		m_Input.m_Jump = 0;
	// the boss only gets the ground jump, never the double one
	if(m_Input.m_Jump && (Core()->m_Jumped & 1) && !(Core()->m_Jumped & 2) && Core()->m_Vel.y < GameServer()->Tuning()->m_Gravity)
		m_Input.m_Jump = 0;

	// the force-fire press survives the edge checks: prev stays released so
	// CountInput sees a fresh press every tick, FireWeapon's own reload timer
	// keeps the rate sane
	if(m_Input.m_Fire)
	{
		m_LatestPrevInput.m_Fire = 0;
		m_LatestInput.m_Fire = 1;
	}

	m_LatestPrevInput = m_LatestInput;
	m_LatestInput = m_Input;
	m_BotLastPos = m_Pos;

	// the original calls FireWeapon() from the AI (bossdune.cpp:295); ddnet
	// runs it inside PreTick, so the input we just wrote is enough
}
