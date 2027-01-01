/* (c) Magnus Auvinen. See licence.txt in the root of the distribution for more information. */
/* If you are missing that file, acquire a complete release at teeworlds.com.                */
#ifndef GAME_CLIENT_COMPONENTS_ITEMS_H
#define GAME_CLIENT_COMPONENTS_ITEMS_H
#include <engine/shared/protocol.h>

#include <game/client/component.h>
#include <game/generated/protocol.h>

class CProjectileData;
class CLaserData;

class CExtraProjectileBuffer
{
	enum
	{
		// One five-projectile shotgun burst per client can start in a tick.
		MAX_PROJECTILES = MAX_CLIENTS * 5,
	};
	CNetObj_Projectile m_aProjectiles[MAX_PROJECTILES];
	int m_NumProjectiles = 0;

public:
	void Reset()
	{
		m_NumProjectiles = 0;
	}

	void ExpireBefore(int StartTick)
	{
		int WriteIndex = 0;
		for(int ReadIndex = 0; ReadIndex < m_NumProjectiles; ++ReadIndex)
		{
			if(m_aProjectiles[ReadIndex].m_StartTick < StartTick)
				continue;
			if(WriteIndex != ReadIndex)
				m_aProjectiles[WriteIndex] = m_aProjectiles[ReadIndex];
			++WriteIndex;
		}
		m_NumProjectiles = WriteIndex;
	}

	bool Add(const CNetObj_Projectile *pProjectile)
	{
		if(pProjectile == nullptr || m_NumProjectiles >= MAX_PROJECTILES ||
			pProjectile->m_Type < 0 || pProjectile->m_Type >= NUM_WEAPONS)
			return false;
		m_aProjectiles[m_NumProjectiles++] = *pProjectile;
		return true;
	}

	int Count() const
	{
		return m_NumProjectiles;
	}

	const CNetObj_Projectile *At(int Index) const
	{
		return Index >= 0 && Index < m_NumProjectiles ? &m_aProjectiles[Index] : nullptr;
	}
};

class CItems : public CComponent
{
	CExtraProjectileBuffer m_ExtraProjectiles;

	void RenderProjectile(const CProjectileData *pCurrent, int ItemID);
	void RenderPickup(const CNetObj_Pickup *pPrev, const CNetObj_Pickup *pCurrent, bool IsPredicted = false);
	void RenderFlag(const CNetObj_Flag *pPrev, const CNetObj_Flag *pCurrent, const CNetObj_GameData *pPrevGameData, const CNetObj_GameData *pCurGameData);
	void RenderLaser(const CLaserData *pCurrent, bool IsPredicted = false);
	bool IsExtraProjectileRendered(const CNetObj_Projectile *pProjectile) const;

	int m_ItemsQuadContainerIndex;

public:
	virtual int Sizeof() const override { return sizeof(*this); }
	virtual void OnReset() override;
	virtual void OnRender() override;
	virtual void OnInit() override;

	void AddExtraProjectile(const CNetObj_Projectile *pProjectile);

	void ReconstructSmokeTrail(const CProjectileData *pCurrent, int DestroyTick);

private:
	int m_BlueFlagOffset;
	int m_RedFlagOffset;
	int m_PickupHealthOffset;
	int m_PickupArmorOffset;
	int m_aPickupWeaponOffset[NUM_WEAPONS];
	int m_PickupNinjaOffset;
	int m_aPickupWeaponArmorOffset[4];
	int m_aProjectileOffset[NUM_WEAPONS];
	int m_aParticleSplatOffset[3];
};

#endif
