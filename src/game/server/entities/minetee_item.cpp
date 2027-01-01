/* (c) Alexandre Díaz. See licence.txt in the root of the distribution for more information. */
/* If you are missing that file, acquire a complete release at https://github.com/CytraL/MineTee */
#include "minetee_item.h"

#include <engine/shared/protocol_ex.h>

#include <game/server/cell_data.h>
#include <game/server/entities/character.h>
#include <game/server/gamecontext.h>
#include <game/server/gamemodes/minetee.h>
#include <game/server/player.h>

namespace
{
// CGameWorld::ClosestCharacter has a loose radius and returns dead characters,
// dropped items need both to be exact, same living-player search as CPickup
CCharacter *ClosestAliveCharacter(class CGameWorld *pGameWorld, vec2 Pos, float Radius)
{
	CEntity *apEnts[MAX_CLIENTS];
	const int Num = pGameWorld->FindEntities(Pos, Radius, apEnts, MAX_CLIENTS, CGameWorld::ENTTYPE_CHARACTER);

	CCharacter *pClosest = nullptr;
	float ClosestRange = Radius;
	for(int i = 0; i < Num; ++i)
	{
		auto *pChr = static_cast<CCharacter *>(apEnts[i]);
		if(!pChr->IsAlive())
			continue;

		const float Len = distance(Pos, pChr->m_Pos);
		if(Len < ClosestRange)
		{
			ClosestRange = Len;
			pClosest = pChr;
		}
	}
	return pClosest;
}
} // namespace

CMineteeItem::CMineteeItem(class CGameWorld *pGameWorld, int Type, int Subtype, int Amount) :
	CEntity(pGameWorld, CGameWorld::ENTTYPE_PICKUP)
{
	m_Type = Type;
	m_Subtype = Subtype;
	m_Amount = Amount;
	m_Owner = -1;
	m_Vel = vec2(1.0f, 0.0f);

	m_CreateTick = Server()->Tick();
	// MineTee let dug blocks decay after 5 s, dropped stacks and food after 25 s
	if(Type == MTITEM_BLOCK)
		m_DestroyTick = m_CreateTick + Server()->TickSpeed() * 5;
	else
		m_DestroyTick = m_CreateTick + Server()->TickSpeed() * 25;

	GameWorld()->InsertEntity(this);
}

void CMineteeItem::Tick()
{
	if(Server()->Tick() > m_DestroyTick)
	{
		delete this;
		return;
	}

	// MineTee: for the first 2.5 s only the player that threw the stack may pick
	// it back up, so dropped items do not fly straight into the thrower again
	const bool OwnerWindow =
		m_Type == MTITEM_DROPITEM && m_Owner >= 0 &&
		Server()->Tick() - m_CreateTick <= Server()->TickSpeed() * 5 / 2;

	CCharacter *pPickuper = nullptr;
	if(m_Type == MTITEM_DROPITEM)
	{
		// MineTee: dropped stacks fall through the world and, once the grace
		// period passed, get pulled to the closest player
		if(!OwnerWindow)
		{
			CCharacter *pAttract = ClosestAliveCharacter(GameWorld(), m_Pos, 60.0f);
			if(pAttract)
			{
				const float d = distance(m_Pos, pAttract->m_Pos);
				if(d > 0.01f)
					m_Vel += normalize(pAttract->m_Pos - m_Pos) * abs((100.0f - d) * 5.5f / 100.0f);
			}
		}

		// MineTee moved these with a 32x32 box and 0.5 elasticity, DDNet MoveBox
		// takes half extents, so the box is half that
		GameServer()->Collision()->MoveBox(&m_Pos, &m_Vel, vec2(16.0f, 16.0f), vec2(0.5f, 0.5f));
		m_Vel.y += TuningList()->m_Gravity;
		m_Vel.x += (m_Vel.x < 0.0f) ? 0.05f : -0.05f;

		pPickuper = ClosestAliveCharacter(GameWorld(), m_Pos, 20.0f);
		if(pPickuper && OwnerWindow && (!pPickuper->GetPlayer() || pPickuper->GetPlayer()->GetCID() != m_Owner))
			pPickuper = nullptr;
	}
	else if(m_Type == MTITEM_BLOCK)
	{
		// MineTee: dug blocks slide toward the closest player without gravity
		CCharacter *pAttract = ClosestAliveCharacter(GameWorld(), m_Pos, 96.0f);
		if(pAttract)
		{
			const float d = distance(m_Pos, pAttract->m_Pos);
			if(d > 0.01f)
				m_Pos += normalize(pAttract->m_Pos - m_Pos) * abs((100.0f - d) * 5.5f / 100.0f);
		}
		pPickuper = ClosestAliveCharacter(GameWorld(), m_Pos, 20.0f);
	}
	else
		pPickuper = ClosestAliveCharacter(GameWorld(), m_Pos, 20.0f);

	if(!pPickuper)
		return;

	CPlayer *pPlayer = pPickuper->GetPlayer();
	bool Picked = false;
	switch(m_Type)
	{
	case MTITEM_DROPITEM:
		Picked = pPlayer && pPlayer->AddInventoryCells(m_Subtype, m_Amount);
		break;
	case MTITEM_BLOCK:
		Picked = pPlayer && pPlayer->AddInventoryCells(NUM_WEAPONS + m_Subtype, m_Amount);
		break;
	case MTITEM_FOOD:
		// MineTee: cow meat heals 2 and adds armor, pork heals 1
		if(m_Subtype == MTFOOD_COW)
			Picked = pPickuper->IncreaseHealthAndArmor(2, 1);
		else
			Picked = pPickuper->IncreaseHealth(1);
		break;
	default:
		break;
	}

	if(Picked)
	{
		// MineTee had a dedicated pickup-block sound, the DDNet sample list does not
		GameServer()->CreateSound(m_Pos, m_Type == MTITEM_FOOD ? SOUND_PICKUP_HEALTH : SOUND_PICKUP_NINJA);
		if(pPlayer && pPlayer->GetCharacter() && pPlayer->GetCharacter()->m_ActiveBlockId != CCharacter::MT_VIEW_CLOSED)
			GameServer()->GetController()->SendCellsData(pPlayer->GetCID(), CELLS_MT_NONE);
		delete this;
	}
}

void CMineteeItem::Snap(int SnappingClient)
{
	if(NetworkClipped(SnappingClient))
		return;

	const int SnappingClientVersion = GameServer()->GetClientVersion(SnappingClient);
	const bool Sixup = Server()->IsSixup(SnappingClient);

	int Type = m_Type;
	int Subtype = m_Subtype;
	if(m_Type == MTITEM_DROPITEM)
	{
		// MineTee packed the full item id into the type and the stack into m_Subtype
		Type += m_Subtype;
		Subtype = m_Amount;
	}

	const bool HasPickupArt = SnappingClient < 0 || Server()->ClientHasCapability(SnappingClient, CLIENTCAPFLAG_MINETEE_PICKUPART);
	if(!HasPickupArt)
	{
		// Older DDNet clients still interpret these numbers as armor pickups.
		// Preserve a useful vanilla fallback until they negotiate pickup art.
		if(m_Type == MTITEM_BLOCK)
		{
			Type = POWERUP_ARMOR;
			Subtype = 0;
		}
		else if(m_Type == MTITEM_FOOD)
		{
			Type = POWERUP_HEALTH;
			Subtype = 0;
		}
		else if(m_Type == MTITEM_DROPITEM)
		{
			if(IsWeaponCell(m_Subtype))
			{
				Type = POWERUP_WEAPON;
				Subtype = m_Subtype >= 1 && m_Subtype <= NUM_WEAPONS ? m_Subtype - 1 : WEAPON_HAMMER;
			}
			else
			{
				Type = POWERUP_ARMOR;
				Subtype = 0;
			}
		}
	}

	GameServer()->SnapPickup(CSnapContext(SnappingClientVersion, Sixup), GetID(), m_Pos, Type, Subtype, 0);
}
