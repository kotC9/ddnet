/* (c) Alexandre Díaz. See licence.txt in the root of the distribution for more information. */
/* If you are missing that file, acquire a complete release at https://github.com/CytraL/MineTee */
#include "minetee.h"

#include <base/system.h>

#include <engine/shared/config.h>
#include <game/minetee_light.h>
#include <game/server/entities/character.h>
#include <game/server/entities/minetee_item.h>
#include <game/server/gamecontext.h>
#include <game/server/mapgen.h>
#include <game/server/player.h>

#include <algorithm>
#include <cstdlib>

CGameControllerMineTee::CGameControllerMineTee(class CGameContext *pGameServer) :
	IGameController(pGameServer)
{
	m_pGameType = "MineTee";
	m_MapSpawn = vec2(0.0f, 0.0f);
	mem_zero(&m_aSentInventory, sizeof(m_aSentInventory));
	m_TimeVegetal = Server()->Tick();
	m_TimeEnv = Server()->Tick();
	m_TimeDestruction = Server()->Tick();
	m_TimeCook = Server()->Tick();
	m_TimeWear = Server()->Tick();

	m_pNoise = new CPerlinOctave(7, g_Config.m_SvMapGenerationSeed);

	m_BlockDamageDepth = 0;
	m_BlockDamageQueued = false;
	m_BlockDamageClientID = m_BlockDamageWeapon = m_BlockDamageAmount = 0;
	m_BossSpawnPos = vec2(0.0f, 0.0f);
	m_BossEverSpawned = false;
	mem_zero(m_aLastPutTick, sizeof(m_aLastPutTick));
	mem_zero(m_aLastUseTick, sizeof(m_aLastUseTick));
}

CGameControllerMineTee::~CGameControllerMineTee()
{
	delete m_pNoise;
	for(auto It = m_lpChests.begin(); It != m_lpChests.end(); ++It)
		delete It->second;
	m_lpChests.clear();
}

void CGameControllerMineTee::Tick()
{
	bool Vegetal = false, Envirionment = false, Destruction = false, Cook = false, Wear = false;

	if(m_pNoise->Perlin()->GetSeed() != (uint32_t)g_Config.m_SvMapGenerationSeed)
	{
		delete m_pNoise;
		m_pNoise = new CPerlinOctave(7, g_Config.m_SvMapGenerationSeed);
	}

	// Control Actions
	if(Server()->Tick() - m_TimeVegetal > Server()->TickSpeed() * 60)
	{
		Vegetal = true;
		m_TimeVegetal = Server()->Tick();
	}
	if(Server()->Tick() - m_TimeEnv > Server()->TickSpeed() * 3 / 4)
	{
		Envirionment = true;
		m_TimeEnv = Server()->Tick();
	}
	if(Server()->Tick() - m_TimeDestruction > Server()->TickSpeed() / 2)
	{
		Destruction = true;
		m_TimeDestruction = Server()->Tick();
	}
	if(Server()->Tick() - m_TimeCook > Server()->TickSpeed() * 5)
	{
		Cook = true;
		m_TimeCook = Server()->Tick();
	}
	if(Server()->Tick() - m_TimeWear > Server()->TickSpeed() * 75)
	{
		Wear = true;
		m_TimeWear = Server()->Tick();
	}

	// Actions
	if(Vegetal || Envirionment || Destruction || Cook || Wear)
	{
		CMapItemLayerTilemap *pTmap = GameServer()->Layers()->MineTeeLayer();
		if(pTmap)
		{
			CTile *pTiles = (CTile *)GameServer()->Layers()->Map()->GetData(pTmap->m_Data);
			CTile *pTempTiles = static_cast<CTile *>(malloc(sizeof(CTile) * pTmap->m_Width * pTmap->m_Height));
			mem_copy(pTempTiles, pTiles, sizeof(CTile) * pTmap->m_Width * pTmap->m_Height);

			int StartX, EndX, StartY, EndY;
			for(int q = 0; q < g_Config.m_SvMaxClients; q++)
			{
				if(!GetPlayerArea(q, &StartX, &EndX, &StartY, &EndY))
					continue;

				CCharacter *pChar = GameServer()->GetPlayerChar(q);
				// STUCK
				if(pChar && Server()->Tick() - pChar->m_TimeStuck > 5 * Server()->TickSpeed() &&
					GameServer()->Collision()->TestBox(pChar->Core()->m_Pos, vec2(28.0f, 28.0f)))
				{
					pChar->TakeDamage(vec2(0.0f, 0.0f), 1, q, WEAPON_GAME);
					pChar->m_TimeStuck = Server()->Tick();
				}

				for(int y = StartY; y < EndY; y++)
					for(int x = StartX; x < EndX; x++)
					{
						const int Index[NUM_TILE_POS] = {y * pTmap->m_Width + x, (y - 1) * pTmap->m_Width + (x - 1), (y - 1) * pTmap->m_Width + x, (y - 1) * pTmap->m_Width + (x + 1), y * pTmap->m_Width + (x - 1), y * pTmap->m_Width + (x + 1), (y + 1) * pTmap->m_Width + (x - 1), (y + 1) * pTmap->m_Width + x, (y + 1) * pTmap->m_Width + (x + 1)};
						const int TileIndex[NUM_TILE_POS] = {pTempTiles[Index[0]].m_Index, pTempTiles[Index[1]].m_Index, pTempTiles[Index[2]].m_Index, pTempTiles[Index[3]].m_Index, pTempTiles[Index[4]].m_Index, pTempTiles[Index[5]].m_Index, pTempTiles[Index[6]].m_Index, pTempTiles[Index[7]].m_Index, pTempTiles[Index[8]].m_Index};

						const CBlockManager::CBlockInfo *pBlockInfo = GameServer()->BlockManager()->GetBlockInfo(TileIndex[TILE_CENTER]);
						if(TileIndex[TILE_CENTER] != pTiles[Index[TILE_CENTER]].m_Index || !pBlockInfo)
						{
							x += pTiles[Index[TILE_CENTER]].m_Skip;
							continue;
						}

						if(Envirionment)
							EnvirionmentTick(pTempTiles, TileIndex, x, y, pBlockInfo);

						if(Destruction)
							DestructionTick(pTempTiles, TileIndex, x, y, pBlockInfo);

						if(Vegetal)
							VegetationTick(pTempTiles, TileIndex, x, y, pBlockInfo);

						// OnCook
						if(Cook && y > 0)
							CookTick(pTempTiles, TileIndex, x, y, pBlockInfo);

						// OnWear
						if(Wear && pBlockInfo->m_OnWear != -1)
							WearTick(pTempTiles, TileIndex, x, y, pBlockInfo);

						x += pTiles[Index[TILE_CENTER]].m_Skip;
					}
			}

			free(pTempTiles);
		}
	}

	// MineTee: a block damage deferred by the recursion cap runs once the stack unwinds
	if(m_BlockDamageQueued)
	{
		m_BlockDamageQueued = false;
		TakeBlockDamage(m_vBlockDamagePos, m_BlockDamageClientID, m_BlockDamageWeapon, m_BlockDamageAmount);
	}

	SyncInventoryCells();

	IGameController::Tick();
}

void CGameControllerMineTee::SyncInventoryCells()
{
	for(int cid = 0; cid < MAX_CLIENTS; cid++)
	{
		CPlayer *pPlayer = GameServer()->m_apPlayers[cid];
		if(!pPlayer || pPlayer->GetTeam() == TEAM_SPECTATORS)
		{
			// force a first send once this slot plays again
			m_aSentInventory[cid].m_Valid = false;
			continue;
		}

		unsigned char aItemIds[NUM_MT_CELLS_INVENTORY], aAmounts[NUM_MT_CELLS_INVENTORY];
		for(int i = 0; i < NUM_MT_CELLS_INVENTORY; i++)
		{
			aItemIds[i] = pPlayer->m_aInventory[i].m_ItemId;
			aAmounts[i] = pPlayer->m_aInventory[i].m_Amount;
		}
		if(m_aSentInventory[cid].m_Valid &&
			mem_comp(aItemIds, m_aSentInventory[cid].m_aItemIds, sizeof(aItemIds)) == 0 &&
			mem_comp(aAmounts, m_aSentInventory[cid].m_aAmounts, sizeof(aAmounts)) == 0)
			continue;

		GameServer()->SendMtCells(cid, CELLS_MT_INVENTORY, 0, NUM_MT_CELLS_INVENTORY, aItemIds, aAmounts);
		mem_copy(m_aSentInventory[cid].m_aItemIds, aItemIds, sizeof(aItemIds));
		mem_copy(m_aSentInventory[cid].m_aAmounts, aAmounts, sizeof(aAmounts));
		m_aSentInventory[cid].m_Valid = true;
	}
}

void CGameControllerMineTee::EnvirionmentTick(CTile *pTempTiles, const int *pTileIndex, int x, int y, const CBlockManager::CBlockInfo *pBlockInfo)
{
	CMapItemLayerTilemap *pTmap = GameServer()->Layers()->MineTeeLayer();
	CTile *pTiles = (CTile *)GameServer()->Layers()->Map()->GetData(pTmap->m_Data);
	const ivec2 Positions[NUM_TILE_POS] = {ivec2(x, y), ivec2(x - 1, y - 1), ivec2(x, y - 1), ivec2(x + 1, y - 1), ivec2(x - 1, y), ivec2(x + 1, y), ivec2(x - 1, y + 1), ivec2(x, y + 1), ivec2(x + 1, y + 1)};
	const int Index[NUM_TILE_POS] = {y * pTmap->m_Width + x, (y - 1) * pTmap->m_Width + (x - 1), (y - 1) * pTmap->m_Width + x, (y - 1) * pTmap->m_Width + (x + 1), y * pTmap->m_Width + (x - 1), y * pTmap->m_Width + (x + 1), (y + 1) * pTmap->m_Width + (x - 1), (y + 1) * pTmap->m_Width + x, (y + 1) * pTmap->m_Width + (x + 1)};
	int FluidType = 0;
	bool IsFluid = GameServer()->BlockManager()->IsFluid(pTileIndex[TILE_CENTER], &FluidType);

	// Fluids
	if(IsFluid)
	{
		const CBlockManager::CBlockInfo *pBlockBottomInfo = GameServer()->BlockManager()->GetBlockInfo(pTileIndex[TILE_BOTTOM]);

		// Fall
		if(pTileIndex[TILE_BOTTOM] == 0 || (pBlockBottomInfo && !pBlockBottomInfo->m_PlayerCollide) ||
			(pTileIndex[TILE_BOTTOM] >= CBlockManager::WATER_A && pTileIndex[TILE_BOTTOM] < CBlockManager::WATER_C) ||
			(pTileIndex[TILE_BOTTOM] >= CBlockManager::LAVA_A && pTileIndex[TILE_BOTTOM] < CBlockManager::LAVA_C))
		{
			int TileIndexTemp = (FluidType == CBlockManager::FLUID_WATER) ? CBlockManager::WATER_C : CBlockManager::LAVA_C;
			ModifTile(ivec2(x, y + 1), TileIndexTemp);
		}
		// Create Obsidian?
		else if((FluidType == CBlockManager::FLUID_LAVA && pTileIndex[TILE_BOTTOM] >= CBlockManager::WATER_A && pTileIndex[TILE_BOTTOM] <= CBlockManager::WATER_D) ||
			(FluidType == CBlockManager::FLUID_WATER && pTileIndex[TILE_BOTTOM] >= CBlockManager::LAVA_A && pTileIndex[TILE_BOTTOM] <= CBlockManager::LAVA_D))
		{
			ModifTile(ivec2(x, y + 1), CBlockManager::OBSIDIAN_A);
		}

		// Spread To Right
		if(pTileIndex[TILE_RIGHT] == 0 && pTileIndex[TILE_BOTTOM] != 0 &&
			!GameServer()->BlockManager()->IsFluid(pTileIndex[TILE_BOTTOM]) &&
			!GameServer()->BlockManager()->IsFluid(pTileIndex[TILE_RIGHT_BOTTOM]) &&
			!GameServer()->BlockManager()->IsFluid(pTileIndex[TILE_RIGHT_TOP]) &&
			pTileIndex[TILE_CENTER] - 1 != CBlockManager::WATER_A - 1 && pTileIndex[TILE_CENTER] - 1 != CBlockManager::LAVA_A - 1)
		{
			ModifTile(ivec2(x + 1, y), pTiles[Index[TILE_CENTER]].m_Index - 1);
		}
		// Spread To Left
		if(pTileIndex[TILE_LEFT] == 0 && pTileIndex[TILE_BOTTOM] != 0 &&
			!GameServer()->BlockManager()->IsFluid(pTileIndex[TILE_BOTTOM]) &&
			!GameServer()->BlockManager()->IsFluid(pTileIndex[TILE_LEFT_BOTTOM]) &&
			!GameServer()->BlockManager()->IsFluid(pTileIndex[TILE_LEFT_TOP]) &&
			pTileIndex[TILE_CENTER] - 1 != CBlockManager::WATER_A - 1 && pTileIndex[TILE_CENTER] - 1 != CBlockManager::LAVA_A - 1)
		{
			ModifTile(ivec2(x - 1, y), pTiles[Index[TILE_CENTER]].m_Index - 1);
		}

		// Check for correct tiles
		int FluidTypeTop = 0;
		bool IsFluidTop = GameServer()->BlockManager()->IsFluid(pTileIndex[TILE_TOP], &FluidTypeTop);
		if(IsFluidTop && pTileIndex[TILE_CENTER] < CBlockManager::WATER_C)
		{
			ModifTile(ivec2(x, y), FluidTypeTop == CBlockManager::FLUID_WATER ? CBlockManager::WATER_C : CBlockManager::LAVA_C);
		}
	}

	// Mutations
	for(size_t i = 0; i < pBlockInfo->m_vMutations.size(); i += 2)
	{
		bool MutationCheck = true;
		const std::vector<int> &rArray = pBlockInfo->m_vMutations[i];
		const std::vector<int> &rArrayF = pBlockInfo->m_vMutations[i + 1];

		if(rArray.size() != NUM_TILE_POS - 1 || rArrayF.size() != NUM_TILE_POS)
			continue;

		for(int e = 0; e < (int)rArray.size(); e++)
		{
			const int MutaBlockID = rArray[e];
			if(MutaBlockID == -2)
				continue;
			else if((MutaBlockID == -1 && !pTileIndex[TILE_LEFT_TOP + e]) ||
				(MutaBlockID != -1 && pTileIndex[TILE_LEFT_TOP + e] != MutaBlockID))
			{
				MutationCheck = false;
				break;
			}
		}

		if(MutationCheck)
		{
			// MineTee also merged the contents of adjacent chests here, see phase A6.
			for(int e = 0; e < NUM_TILE_POS; e++)
			{
				if(rArrayF[e] == -1)
					continue;

				ModifTile(Positions[e], rArrayF[e]);
			}

			break;
		}
	}

	// Check what block are on top
	if(y > 0)
	{
		// OnSun. MineTee tested !(rand() % m_RandomActions) directly, which divides
		// by zero when randomActions is 0; treat 0 as "always act" like WearTick does.
		if(pBlockInfo->m_OnSun != -1 && (!pBlockInfo->m_RandomActions || !(rand() % pBlockInfo->m_RandomActions)))
		{
			bool Found = false;
			for(int o = y - 1; o >= 0; o--)
			{
				int TileIndexTemp = o * pTmap->m_Width + x;
				if(pTempTiles[TileIndexTemp].m_Index != 0)
				{
					Found = true;
					break;
				}
			}

			if(!Found)
			{
				if(!pBlockInfo->m_RandomActions)
					ModifTile(ivec2(x, y), pBlockInfo->m_OnSun);
				else if(!(rand() % pBlockInfo->m_RandomActions))
					ModifTile(ivec2(x, y), pBlockInfo->m_OnSun);
			}
		}
		// Turn On Oven if Coal touch one side
		else if(pTileIndex[TILE_CENTER] == CBlockManager::OVEN_OFF &&
			(pTileIndex[TILE_TOP] == CBlockManager::COAL || pTileIndex[TILE_LEFT] == CBlockManager::COAL || pTileIndex[TILE_RIGHT] == CBlockManager::COAL))
		{
			ivec2 TilePos(-1, -1);
			if(pTileIndex[TILE_TOP] == CBlockManager::COAL)
				TilePos = ivec2(x, y - 1);
			else if(pTileIndex[TILE_LEFT] == CBlockManager::COAL)
				TilePos = ivec2(x - 1, y);
			else if(pTileIndex[TILE_RIGHT] == CBlockManager::COAL)
				TilePos = ivec2(x + 1, y);

			ModifTile(ivec2(x, y), CBlockManager::OVEN_ON);
			ModifTile(TilePos, 0);
			OnPlayerDestroyBlock(-1, TilePos); // world action, no owner
		}
	}

	// Gravity
	if(pBlockInfo->m_Gravity && (pTileIndex[TILE_BOTTOM] == 0 || GameServer()->BlockManager()->IsFluid(pTileIndex[TILE_BOTTOM])))
	{
		ModifTile(ivec2(x, y + 1), pTileIndex[TILE_CENTER], pTiles[Index[TILE_CENTER]].m_Reserved);
		ModifTile(ivec2(x, y), 0);
	}

	// Damage
	if(pBlockInfo->m_Damage)
	{
		for(int e = 0; e < MAX_CLIENTS; e++)
		{
			if(!GameServer()->m_apPlayers[e] || !GameServer()->m_apPlayers[e]->GetCharacter() || !GameServer()->m_apPlayers[e]->GetCharacter()->IsAlive())
				continue;

			if(distance(GameServer()->m_apPlayers[e]->GetCharacter()->m_Pos, vec2((x << 5) + 16.0f, (y << 5) + 16.0f)) <= 36.0f)
				GameServer()->m_apPlayers[e]->GetCharacter()->TakeDamage(vec2(0.0f, 0.0f), 1, GameServer()->m_apPlayers[e]->GetCID(), WEAPON_WORLD);
		}
	}
}

void CGameControllerMineTee::DestructionTick(CTile *pTempTiles, const int *pTileIndex, int x, int y, const CBlockManager::CBlockInfo *pBlockInfo)
{
	// Place Check
	if(pBlockInfo->m_vPlace.size() == NUM_TILE_POS - 1)
	{
		int CheckCount = 0;
		for(int i = 0; i < (int)pBlockInfo->m_vPlace.size(); i++)
		{
			const std::vector<int> &rArray = pBlockInfo->m_vPlace[i];
			const int NumItems = rArray.size();

			bool PosCheck = false;
			for(int e = 0; e < NumItems; e++)
			{
				const int PlaceBlockID = rArray[e];
				if(PlaceBlockID == -2)
					PosCheck = true;
				else if((PlaceBlockID == -1 && pTileIndex[TILE_LEFT_TOP + i] != 0) ||
					(PlaceBlockID > -1 && pTileIndex[TILE_LEFT_TOP + i] == PlaceBlockID))
				{
					PosCheck = true;
					break;
				}
			}

			if(!PosCheck)
				break;

			++CheckCount;
		}

		if(CheckCount < NUM_TILE_POS - 1)
			OnPlayerDestroyBlock(-1, ivec2(x, y)); // world action, no owner
	}

	// Cut Fluids
	if((pTileIndex[TILE_CENTER] == CBlockManager::WATER_C || pTileIndex[TILE_CENTER] == CBlockManager::LAVA_C) &&
		!GameServer()->BlockManager()->IsFluid(pTileIndex[TILE_TOP]) &&
		!GameServer()->BlockManager()->IsFluid(pTileIndex[TILE_LEFT]) &&
		!GameServer()->BlockManager()->IsFluid(pTileIndex[TILE_RIGHT]))
	{
		ModifTile(ivec2(x, y), 0);
	}

	// Remove 'Dead' Blocks
	CMapItemLayerTilemap *pTmap = GameServer()->Layers()->MineTeeLayer();
	const int TileIndexTemp = y * pTmap->m_Width + x;
	if(pTileIndex[TILE_CENTER] && pTempTiles[TileIndexTemp].m_Reserved == 0 && pBlockInfo->m_Health != 0)
		OnPlayerDestroyBlock(-1, ivec2(x, y));
}

void CGameControllerMineTee::WearTick(CTile *pTempTiles, const int *pTileIndex, int x, int y, const CBlockManager::CBlockInfo *pBlockInfo)
{
	if(!pBlockInfo->m_RandomActions)
		ModifTile(ivec2(x, y), pBlockInfo->m_OnWear);
	else if(!(rand() % pBlockInfo->m_RandomActions))
		ModifTile(ivec2(x, y), pBlockInfo->m_OnWear);
}

void CGameControllerMineTee::CookTick(CTile *pTempTiles, const int *pTileIndex, int x, int y, const CBlockManager::CBlockInfo *pBlockInfo)
{
	if(pTileIndex[TILE_CENTER] == CBlockManager::OVEN_ON)
	{
		const CBlockManager::CBlockInfo *pCookedBlock = GameServer()->BlockManager()->GetBlockInfo(pTileIndex[TILE_TOP]);
		if(pCookedBlock)
		{
			// TODO(phase A7): drop the cooked items (m_vOnCook) as pickups once the
			// MineTee item <-> DDNet pickup mapping is ported.
		}

		ModifTile(ivec2(x, y - 1), 0);
	}
}

void CGameControllerMineTee::VegetationTick(CTile *pTempTiles, const int *pTileIndex, int x, int y, const CBlockManager::CBlockInfo *pBlockInfo)
{
	CMapItemLayerTilemap *pTmap = GameServer()->Layers()->MineTeeLayer();
	bool IsDay = false;
	GetServerTime(&IsDay, nullptr);

	if(IsDay)
	{
		const bool HasWaterNear = (GameServer()->Collision()->IsBlockNear(CBlockManager::WATER_A, ivec2(x, y), 3) ||
					   GameServer()->Collision()->IsBlockNear(CBlockManager::WATER_B, ivec2(x, y), 3) ||
					   GameServer()->Collision()->IsBlockNear(CBlockManager::WATER_C, ivec2(x, y), 3) ||
					   GameServer()->Collision()->IsBlockNear(CBlockManager::WATER_D, ivec2(x, y), 3));

		/** Growing **/
		// Need Water
		if(HasWaterNear)
		{
			if(pTileIndex[TILE_CENTER] == CBlockManager::SUGAR_CANE &&
				(pTileIndex[TILE_BOTTOM] == CBlockManager::SAND || pTileIndex[TILE_BOTTOM] == CBlockManager::GROUND_CULTIVATION_WET) &&
				pTileIndex[TILE_TOP] == 0)
			{
				int Tam = 0;
				bool CanC = false;
				for(int u = 1; u <= 5; u++)
				{
					int TileIndexTemp = (y + u) * pTmap->m_Width + x;
					if(pTempTiles[TileIndexTemp].m_Index == CBlockManager::SUGAR_CANE)
						Tam++;
					else
					{
						if(pTempTiles[TileIndexTemp].m_Index == CBlockManager::GROUND_CULTIVATION_WET)
							CanC = true;
						break;
					}
				}

				if(!(rand() % 10) && CanC && Tam < 5)
				{
					ModifTile(ivec2(x, y - 1), CBlockManager::SUGAR_CANE);
				}
			}
		}

		// Not need water near
		if(pTileIndex[TILE_CENTER] == CBlockManager::CACTUS &&
			(pTileIndex[TILE_BOTTOM] == CBlockManager::CACTUS || pTileIndex[TILE_BOTTOM] == CBlockManager::SAND) &&
			pTileIndex[TILE_TOP] == 0)
		{
			int Tam = 0;
			bool CanC = false;
			for(int u = 1; u <= 5; u++)
			{
				int TileIndexTemp = (y + u) * pTmap->m_Width + x;
				if(pTempTiles[TileIndexTemp].m_Index == CBlockManager::CACTUS)
					Tam++;
				else
				{
					if(pTempTiles[TileIndexTemp].m_Index == CBlockManager::SAND)
						CanC = true;
					break;
				}
			}

			if(!(rand() % 10) && CanC && Tam < 8)
			{
				ModifTile(ivec2(x, y - 1), CBlockManager::CACTUS);
			}
		}
		else if(pTileIndex[TILE_CENTER] >= CBlockManager::GRASS_A && pTileIndex[TILE_CENTER] < CBlockManager::GRASS_G)
		{
			// MineTee rolled rand()%1 here, i.e. it always grew.
			int NIndex = pTileIndex[TILE_CENTER] + 1;
			if(pTileIndex[TILE_BOTTOM] != CBlockManager::GROUND_CULTIVATION_WET && NIndex > CBlockManager::GRASS_D)
				NIndex = CBlockManager::GRASS_D;

			ModifTile(ivec2(x, y), NIndex);
		}

		/** Creation **/
		if(!(rand() % 100) && (pTileIndex[TILE_CENTER] == CBlockManager::SAND) && pTileIndex[TILE_TOP] == 0)
		{
			if(HasWaterNear)
			{
				ModifTile(ivec2(x, y - 1), CBlockManager::SUGAR_CANE);
			}
			else
			{
				bool Found = false;
				for(int i = -4; i < 5; i++)
				{
					int TileIndexTemp = (y - 1) * pTmap->m_Width + (x + i);
					if(pTempTiles[TileIndexTemp].m_Index == CBlockManager::CACTUS)
					{
						Found = true;
						break;
					}
				}

				if(!Found)
					ModifTile(ivec2(x, y - 1), CBlockManager::CACTUS);
			}
		}
		else if(!(rand() % 100) && pTileIndex[TILE_CENTER] == CBlockManager::GRASS_D && pTileIndex[TILE_RIGHT] == 0)
			ModifTile(ivec2(x + 1, y), CBlockManager::GRASS_A);
		else if(!(rand() % 100) && (pTileIndex[TILE_CENTER] == CBlockManager::BROWN_TREE_SAPLING || pTileIndex[TILE_CENTER] == CBlockManager::BIRCH_TREE_SAPLING))
			GenerateTree(ivec2(x, y));
	}

	/** Dead **/
	if(pTileIndex[TILE_CENTER] == CBlockManager::GROUND_CULTIVATION_WET && pTileIndex[TILE_TOP] == 0)
	{
		ModifTile(ivec2(x, y), CBlockManager::GROUND_CULTIVATION_DRY);
	}
	else if(pTileIndex[TILE_CENTER] == CBlockManager::GROUND_CULTIVATION_DRY && pTileIndex[TILE_TOP] == 0)
	{
		ModifTile(ivec2(x, y), CBlockManager::DIRT);
	}
}

void CGameControllerMineTee::OnCharacterSpawn(class CCharacter *pChr)
{
	// the teams wiring is ddnet-only, MineTee 0.6 had no teams and CCharacter::Spawn
	// reads the team in DDRaceInit right after this hook
	pChr->SetTeams(&Teams());
	Teams().OnCharacterSpawn(pChr->GetPlayer()->GetCID());

	pChr->IncreaseHealth(10);

	// MineTee 0.7 is a deathmatch world: weapons always hurt tees, unlike
	// ddnet's race-server default of disabled gun/grenade/laser hits
	pChr->Core()->m_HammerHitDisabled = false;
	pChr->Core()->m_ShotgunHitDisabled = false;
	pChr->Core()->m_GrenadeHitDisabled = false;
	pChr->Core()->m_LaserHitDisabled = false;

	if(!pChr->Core()->m_aWeapons[WEAPON_HAMMER].m_Got)
		pChr->GiveWeapon(WEAPON_HAMMER);
	// MineTee players dig before anything else, so the hammer starts in hand
	pChr->SetActiveWeapon(WEAPON_HAMMER);

	// MineTee handed out the pickaxe as a 255 stack and a torch (original
	// OnCharacterSpawn:551-559); the port numbers weapon cell items like the
	// original protocol (WEAPON_HAMMER == 1), so cell 0 stays visible on the
	// hotbar where id 0 would mean an empty cell
	CPlayer *pPlayer = pChr->GetPlayer();
	if(pPlayer->m_aInventory[0].m_ItemId == 0)
		pPlayer->m_aInventory[0] = {(unsigned char)(WEAPON_HAMMER + 1), 255};
	if(pPlayer->m_aInventory[1].m_ItemId == 0)
		pPlayer->m_aInventory[1] = {(unsigned char)(NUM_WEAPONS + CBlockManager::TORCH), 1};
}

int CGameControllerMineTee::OnCharacterDeath(class CCharacter *pVictim, class CPlayer *pKiller, int Weapon)
{
	// MineTee: an animal death leaves its produce behind and is not a real kill
	CPlayer *pVictimPlayer = pVictim->GetPlayer();
	if(pVictimPlayer->IsBot() && pVictimPlayer->GetBotType() == BOT_ANIMAL)
	{
		if(pVictimPlayer != pKiller)
		{
			switch(pVictimPlayer->GetBotSubType())
			{
			case BOT_ANIMAL_COW:
			{
				CMineteeItem *pFood = new CMineteeItem(&GameServer()->m_World, CMineteeItem::MTITEM_FOOD,
					CMineteeItem::MTFOOD_COW, 1);
				pFood->m_Pos = pVictim->m_Pos;
				CMineteeItem *pLeather = new CMineteeItem(&GameServer()->m_World, CMineteeItem::MTITEM_BLOCK,
					CBlockManager::COW_LEATHER, 1);
				pLeather->m_Pos = pVictim->m_Pos;
				break;
			}
			case BOT_ANIMAL_PIG:
			{
				CMineteeItem *pFood = new CMineteeItem(&GameServer()->m_World, CMineteeItem::MTITEM_FOOD,
					CMineteeItem::MTFOOD_PIG, 1);
				pFood->m_Pos = pVictim->m_Pos;
				break;
			}
			default:
				break;
			}
		}
		return 0;
	}

	// MineTee B8: the dune boss death ends the fight, no respawn before the
	// next map load; the original posts no chat line, the client kill feed
	// (victim=BOSS, killer=attacker) is the death announcement
	if(pVictimPlayer->IsBot() && pVictimPlayer->GetBotType() == BOT_BOSS)
	{
		m_BossEverSpawned = true;
		return IGameController::OnCharacterDeath(pVictim, pKiller, Weapon);
	}

	// MineTee dropped the fast inventory as pickups here, see phase A7.
	return IGameController::OnCharacterDeath(pVictim, pKiller, Weapon);
}

bool CGameControllerMineTee::CanJoinTeam(int Team, int NotThisID)
{
	if(!Server()->ClientAuthed(NotThisID) && Team == TEAM_SPECTATORS)
	{
		GameServer()->SendChatTarget(NotThisID, "Players can't join to spectators team.");
		return false;
	}

	return IGameController::CanJoinTeam(Team, NotThisID);
}

bool CGameControllerMineTee::CanSpawn(int Team, vec2 *pOutPos, int DDTeam)
{
	// spectators can't spawn
	if(Team == TEAM_SPECTATORS)
		return false;

	// no MineTee world (DDNet map): fall back to the game layer spawn points
	if(!GameServer()->Layers()->MineTeeLayer())
		return IGameController::CanSpawn(Team, pOutPos, DDTeam);

	CSpawnEval Eval;
	GenerateRandomSpawn(&Eval);

	*pOutPos = Eval.m_Pos;
	return Eval.m_Got;
}

// MineTee: animal bots spawn in an expanded area around real players, only
// above ground, only on dry non-fluid tiles, and (original) only during daytime
bool CGameControllerMineTee::CanSpawnBot(int Team, vec2 *pOutPos, int BotType)
{
	if(Team == TEAM_SPECTATORS)
		return false;

	// MineTee B8: the dune boss always wakes at its generated spawn point and
	// stays dead once killed (until the next map load); m_BossSpawnPos is set
	// before the conversion, the bed-spawn branch in TryRespawn never runs for bots
	if(BotType == BOT_BOSS)
	{
		if(m_BossEverSpawned || (m_BossSpawnPos.x == 0.0f && m_BossSpawnPos.y == 0.0f))
			return false;
		*pOutPos = m_BossSpawnPos;
		return true;
	}

	// only animals exist so far; with no MineTee world fall back to player spawns
	if(!g_Config.m_SvAnimals || !GameServer()->Layers()->MineTeeLayer())
		return CanSpawn(Team, pOutPos, -1);

	bool IsDay = false;
	GetServerTime(&IsDay, nullptr);
	if(!IsDay)
		return false;

	CSpawnEval Eval;
	const int MapW = GameServer()->Collision()->GetWidth();
	const int MapH = GameServer()->Collision()->GetHeight();
	for(int q = 0; q < g_Config.m_SvMaxClients; q++)
	{
		int StartX, EndX, StartY, EndY;
		if(!GetPlayerArea(q, &StartX, &EndX, &StartY, &EndY))
			continue;

		// widen the area so animals can spawn just outside the player's view
		StartX = maximum(1, StartX - 10);
		EndX = minimum(MapW, EndX + 10);
		StartY = maximum(1, StartY - 10);
		EndY = minimum(MapH, EndY + 10);
		if(EndX <= 0 || EndY <= 0 || StartX >= MapW || StartY >= MapH) // totally out of the game zone
			continue;

		// drop one random column of the area from the sky; the first solid tile
		// that is not water or lava below a free tile is the grazing spot
		vec2 P((float)(rand() % (EndX - StartX + 1) + StartX), 16.0f);
		P.x = P.x * 32.0f + 16.0f;
		bool Found = false;
		for(int i = (int)P.y; i < MapH * 32 - 32; i += 32)
		{
			const int TileIndex = GameServer()->Collision()->MineTeeTileIndexAt(vec2(P.x, (float)i - 32.0f));
			if(GameServer()->Collision()->CheckPoint(vec2(P.x, (float)i)) && !GameServer()->BlockManager()->IsFluid(TileIndex))
			{
				P.y = (float)(i - 32);
				Found = true;
				break;
			}
		}
		if(!Found)
			continue;

		P.y -= 8.0f; // make sure not to spawn stuck in the floor
		if(!Eval.m_Got)
		{
			Eval.m_Got = true;
			Eval.m_Score = 0.0f;
			Eval.m_Pos = P;
		}

		// MineTee keeps animals away from cave-rich regions with perlin noise
		const float Frequency = 64.0f / (float)GameServer()->Layers()->MineTeeLayer()->m_Width;
		const ivec2 MapPos = ivec2((int)(P.x / 32.0f), (int)(P.y / 32.0f));
		if(m_pNoise->Noise((float)MapPos.x * Frequency, (float)MapPos.y * Frequency) < 0.3f)
		{
			Eval.m_Got = false;
			continue;
		}

		// no other tees (players or animals) on top of the spawn spot. MineTee used a
		// 1200px exclusion, but its spawn area was the same 24 tiles widened by 10, so
		// only the far corners of that box could ever clear it; with DDNet's maps that
		// left animals effectively unable to spawn, so the port keeps a tighter radius
		CEntity *apEnts[8];
		if(GameServer()->m_World.FindEntities(P, 700.0f, apEnts, 8, CGameWorld::ENTTYPE_CHARACTER))
		{
			Eval.m_Got = false;
			continue;
		}
		// MineTee gated spawns on the mt-light tile: animals only on fully lit
		// tiles, monsters (phase B4) only in total darkness. Recomputing the whole
		// overlay per candidate is what the mod itself flagged as laggy; the rect
		// is small and the scan stops at the first accepted spot.
		int LightStartX, LightEndX, LightStartY, LightEndY;
		if(GetPlayerArea(P, &LightStartX, &LightEndX, &LightStartY, &LightEndY))
		{
			UpdateLayerLights(P);
			CTile *pLights = GameServer()->Layers()->MineTeeLightsTiles();
			const CMapItemLayerTilemap *pLightMap = GameServer()->Layers()->MineTeeLightsLayer();
			if(pLights && pLightMap)
			{
				const int TileLightIndex = (int)(P.y / 32) * pLightMap->m_Width + (int)(P.x / 32);
				const bool LightOk = (BotType == BOT_ANIMAL) ? (pLights[TileLightIndex].m_Index == 0) :
									       (pLights[TileLightIndex].m_Index == 202);
				if(!LightOk)
				{
					Eval.m_Got = false;
					continue;
				}
			}
		}
	}

	*pOutPos = Eval.m_Pos;
	return Eval.m_Got;
}

void CGameControllerMineTee::GenerateMapSpawn()
{
	if(m_MapSpawn.x != 0.0f || m_MapSpawn.y != 0.0f)
		return;

	// GenerateRandomSpawn scans the MineTee layer, without it no spawn can be found
	if(!GameServer()->Layers()->MineTeeLayer())
		return;

	CSpawnEval SpawnEval;
	GenerateRandomSpawn(&SpawnEval);
	if(!SpawnEval.m_Got)
	{
		dbg_msg("minetee", "no world spawn found, the MineTee layer offers no dry ground");
		return;
	}
	m_MapSpawn = SpawnEval.m_Pos;
}

void CGameControllerMineTee::GenerateRandomSpawn(CSpawnEval *pEval)
{
	bool Found = false;
	vec2 P(0.0f, 0.0f);
	int Attempts = 0;
	do
	{
		++Attempts;
		Found = false;
		P = vec2(rand() % GameServer()->Collision()->GetWidth(), 0);
		P = vec2(P.x * 32.0f + 16.0f, 16.0f);
		const int TotalH = (GameServer()->Collision()->GetHeight() - 1) * 32;
		for(int i = P.y; i < TotalH; i += 32)
		{
			const int TileIndex = GameServer()->Collision()->MineTeeTileIndexAt(vec2(P.x, i - 32));
			if(GameServer()->Collision()->CheckPoint(vec2(P.x, i)))
			{
				if(GameServer()->BlockManager()->IsFluid(TileIndex))
					break;

				P.y = i - 32;
				Found = true;
				break;
			}
		}
	} while(!Found && Attempts < MAX_SPAWN_ATTEMPTS);

	if(!Found)
	{
		// MineTee kept searching here forever, which hangs the server on a map without dry ground
		dbg_msg("minetee", "gave up finding a world spawn after %d columns", Attempts);
		pEval->m_Got = false;
		return;
	}

	float S = EvaluateSpawnPos(pEval, P, -1);
	if(!pEval->m_Got || pEval->m_Score > S)
	{
		pEval->m_Got = true;
		pEval->m_Score = S;
		P.y -= 8; // Be secure that not spawn stuck
		pEval->m_Pos = P;
	}
}

// FIXME: Duplicated from MapGen
void CGameControllerMineTee::GenerateTree(ivec2 Pos)
{
	// plant the tree \o/
	int TreeHeight = m_pNoise->Perlin()->GetURandom(4, 5);
	for(int h = 0; h <= TreeHeight; h++)
		ModifTile(ivec2(Pos.x, Pos.y - h), CBlockManager::WOOD_BROWN);

	// add the leafs
	for(int l = 0; l <= TreeHeight / 2.5f; l++)
		ModifTile(ivec2(Pos.x, Pos.y - TreeHeight - l), CBlockManager::LEAFS);

	int TreeWidth = TreeHeight / 1.2f;
	if(!(TreeWidth % 2)) // odd numbers please
		TreeWidth++;
	for(int h = 0; h <= TreeHeight / 2; h++)
	{
		for(int w = 0; w < TreeWidth; w++)
		{
			if(GameServer()->Collision()->MineTeeTileIndexAt(vec2((Pos.x - (w - (TreeWidth / 2))) * 32, (Pos.y - (TreeHeight - (TreeHeight / 2.5f) + h)) * 32)) != CBlockManager::AIR)
				continue;

			ModifTile(ivec2(Pos.x - (w - (TreeWidth / 2)), Pos.y - (TreeHeight - (TreeHeight / 2.5f) + h)), CBlockManager::LEAFS);
		}
	}
}

bool CGameControllerMineTee::CheckBlockPosition(ivec2 MapPos)
{
	// Inside
	if(MapPos.x <= 1 || MapPos.x >= GameServer()->Layers()->MineTeeLayer()->m_Width - 2 || MapPos.y <= 0 || MapPos.y >= GameServer()->Layers()->MineTeeLayer()->m_Height - 2)
		return false;

	// Protect Map Spawn
	const ivec2 MapSpawn = ivec2(m_MapSpawn.x / 32, m_MapSpawn.y / 32);

	if(MapPos.x >= MapSpawn.x - 30 && MapPos.x <= MapSpawn.x + 30 && MapPos.y <= MapSpawn.y + 30)
		return false;

	return true;
}

void CGameControllerMineTee::ModifTile(ivec2 MapPos, int TileIndex, int Reserved)
{
	if(!CheckBlockPosition(MapPos))
		return;

	if(Reserved == -1)
	{
		const CBlockManager::CBlockInfo *pBlockInfo = GameServer()->BlockManager()->GetBlockInfo(TileIndex);
		Reserved = pBlockInfo ? pBlockInfo->m_Health : 1;
	}

	GameServer()->SendTileModif(-1, MapPos, GameServer()->Layers()->MineTeeGroupIndex(), GameServer()->Layers()->MineTeeLayerIndex(), TileIndex, 0, Reserved);
	GameServer()->Collision()->ModifTile(MapPos, GameServer()->Layers()->MineTeeGroupIndex(), GameServer()->Layers()->MineTeeLayerIndex(), TileIndex, 0, Reserved);
}

void CGameControllerMineTee::OnPlayerDestroyBlock(int ClientID, ivec2 TilePos)
{
	const vec2 WorldTilePos = vec2(TilePos.x * 32.0f + 16.0f, TilePos.y * 32.0f + 16.0f);
	CTile *pTile = GameServer()->Collision()->MineTeeTileAt(WorldTilePos);
	if(!pTile)
		return;

	const int TileIndex = pTile->m_Index;
	const CBlockManager::CBlockInfo *pBlockInfo = GameServer()->BlockManager()->GetBlockInfo(TileIndex);
	if(!pBlockInfo)
		return;

	const bool IsChest = str_comp(pBlockInfo->m_Functionality.m_aType, "chest") == 0;
	const bool IsSign = str_comp(pBlockInfo->m_Functionality.m_aType, "sign") == 0;

	// keep the "world" client id of the MineTee ticks from leaking into player code
	const int Owner = (ClientID >= 0 && ClientID < MAX_CLIENTS) ? ClientID : -1;

	GameServer()->SendTileModif(-1, TilePos, GameServer()->Layers()->MineTeeGroupIndex(), GameServer()->Layers()->MineTeeLayerIndex(), 0, 0, 0);
	GameServer()->Collision()->ModifTile(TilePos, GameServer()->Layers()->MineTeeGroupIndex(), GameServer()->Layers()->MineTeeLayerIndex(), 0, 0, 0);

	// MineTee emptied the chest / sign registries along with the block
	const int TileId = TilePos.y * GameServer()->Collision()->GetWidth() + TilePos.x;
	if(TileId >= 0 && TileId < (int)m_vBlockHp.size())
		m_vBlockHp[TileId] = 0;
	if(IsSign)
		m_lpSigns.erase(TileId);
	if(IsChest)
	{
		auto It = m_lpChests.find(TileId);
		if(It != m_lpChests.end())
		{
			// MineTee scattered the stored cells around the broken chest
			for(const CCellData &Cell : It->second->m_apItems)
			{
				if(Cell.m_ItemId == 0)
					continue;

				CMineteeItem *pItem = new CMineteeItem(&GameServer()->m_World, CMineteeItem::MTITEM_DROPITEM,
					Cell.m_ItemId, Cell.m_Amount);
				pItem->m_Pos = WorldTilePos;
			}
			m_lpChests.erase(It);
		}
	}

	// MineTee spawned a magnetised block pickup here; handing the cell straight to
	// the digger reaches the same outcome server-side, and a stack that does not
	// fit drops as a pickup like MineTee's 255-overflow
	if(Owner >= 0 && GameServer()->m_apPlayers[Owner] &&
		!GameServer()->m_apPlayers[Owner]->AddInventoryCells(NUM_WEAPONS + TileIndex, 1))
	{
		CMineteeItem *pDrop = new CMineteeItem(&GameServer()->m_World, CMineteeItem::MTITEM_BLOCK, TileIndex, 1);
		pDrop->m_Pos = WorldTilePos;
	}

	if(pBlockInfo->m_Explode)
	{
		GameServer()->CreateExplosion(WorldTilePos, Owner, WEAPON_GRENADE, false, -1);
		GameServer()->CreateSound(WorldTilePos, SOUND_GRENADE_EXPLODE);
	}
	// TODO(phase B1): rubble effect and m_vOnBreak/m_vProbabilityOnBreak drops.

	// MineTee played its own destroy-block sound here, DDNet has the hammer hit
	GameServer()->CreateSound(WorldTilePos, SOUND_HAMMER_HIT);

	// MineTee emptied the chest/sign registries here, see phase A6.
}

bool CGameControllerMineTee::GetPlayerArea(int ClientID, int *pStartX, int *pEndX, int *pStartY, int *pEndY)
{
	const int PlayerRadius = 24; // In Tiles
	*pStartX = *pEndX = *pStartY = *pEndY = 0;
	if(ClientID < 0 || ClientID >= MAX_CLIENTS || !GameServer()->m_apPlayers[ClientID] || !GameServer()->m_apPlayers[ClientID]->GetCharacter())
		return false;

	const vec2 ClientWorldPos = GameServer()->m_apPlayers[ClientID]->GetCharacter()->m_Pos;
	const ivec2 ClientMapPos(ClientWorldPos.x / 32, ClientWorldPos.y / 32);

	*pStartX = std::max(ClientMapPos.x - PlayerRadius, 1);
	*pEndX = std::min(ClientMapPos.x + PlayerRadius, GameServer()->Collision()->GetWidth() - 2);
	*pStartY = std::max(ClientMapPos.y - PlayerRadius, 1);
	*pEndY = std::min(ClientMapPos.y + PlayerRadius, GameServer()->Collision()->GetHeight() - 2);
	return true;
}

bool CGameControllerMineTee::GetPlayerArea(vec2 Pos, int *pStartX, int *pEndX, int *pStartY, int *pEndY)
{
	const int PlayerRadius = 24; // In Tiles
	*pStartX = *pEndX = *pStartY = *pEndY = 0;

	const ivec2 MapPos((int)(Pos.x / 32), (int)(Pos.y / 32));
	*pStartX = std::max(MapPos.x - PlayerRadius, 1);
	*pEndX = std::min(MapPos.x + PlayerRadius, GameServer()->Collision()->GetWidth() - 2);
	*pStartY = std::max(MapPos.y - PlayerRadius, 1);
	*pEndY = std::min(MapPos.y + PlayerRadius, GameServer()->Collision()->GetHeight() - 2);
	return *pEndX > *pStartX && *pEndY > *pStartY;
}

void CGameControllerMineTee::GetServerTime(bool *pIsDay, int64_t *pTime) const
{
	const int64_t Time = (Server()->Tick() - m_RoundStartTick) / (int64_t)Server()->TickSpeed();
	if(pTime)
		*pTime = Time;
	if(pIsDay)
		*pIsDay = (Time % DAY_NIGHT_DURATION) < DAY_NIGHT_DURATION / 2;
}

void CGameControllerMineTee::SetServerTime(int64_t Seconds)
{
	m_RoundStartTick = (int)(Server()->Tick() - Seconds * (int64_t)Server()->TickSpeed());
}

int CGameControllerMineTee::ComputeLightLevel() const
{
	bool IsDay = false;
	int64_t Time = 0;
	GetServerTime(&IsDay, &Time);
	return MtLightLevel(IsDay, (float)Time, DAY_NIGHT_DURATION);
}

int CGameControllerMineTee::GetMtLightLevel()
{
	// without an mt-light layer there is nothing to darken, vanilla clients and the
	// server broadcast skip the Sv_MtLight message then
	if(!GameServer()->Layers()->MineTeeLightsLayer())
		return -1;
	return ComputeLightLevel();
}

void CGameControllerMineTee::UpdateLayerLights(vec2 Pos)
{
	const int LightLevel = ComputeLightLevel();
	if(LightLevel < 0)
		return;

	int StartX, EndX, StartY, EndY;
	if(!GetPlayerArea(Pos, &StartX, &EndX, &StartY, &EndY))
		return;
	GameServer()->Collision()->UpdateLayerLights(StartX * 32.0f, StartY * 32.0f, EndX * 32.0f, EndY * 32.0f, LightLevel);
}

bool CGameControllerMineTee::SetHotbarItem(int ClientID, int Slot, int BlockId, unsigned char Amount)
{
	if(Slot < 0 || Slot >= NUM_ACTIVE_BLOCKS || ClientID < 0 || ClientID >= MAX_CLIENTS)
		return false;
	CPlayer *pPlayer = GameServer()->m_apPlayers[ClientID];
	if(!pPlayer)
		return false;

	pPlayer->m_aInventory[Slot] = {static_cast<unsigned char>(NUM_WEAPONS + BlockId), Amount};
	SyncInventoryCells();
	return true;
}

bool CGameControllerMineTee::ConsumeSwingStack(int ClientID, int CellItemId)
{
	if(ClientID < 0 || ClientID >= MAX_CLIENTS || !GameServer()->m_apPlayers[ClientID])
		return true;
	CPlayer *pPlayer = GameServer()->m_apPlayers[ClientID];
	// bots (the dune boss's iron hammer) carry no inventory stacks
	if(pPlayer->IsBot())
		return true;
	// the tool can be moved to any inventory cell by the window, search them all
	for(auto &Cell : pPlayer->m_aInventory)
	{
		if(Cell.m_ItemId == (unsigned char)CellItemId && Cell.m_Amount > 0)
		{
			Cell.m_Amount--;
			if(Cell.m_Amount == 0)
				Cell.m_ItemId = 0;
			return true;
		}
	}
	return false; // original removes the empty stack, the swing goes nowhere
}

void CGameControllerMineTee::ClientIdentity(class CGameContext *pGameServer, int ClientID, char *pIdent, int Size)
{
	pIdent[0] = '\0';
	if(ClientID < 0 || ClientID >= MAX_CLIENTS || !pGameServer->Server()->ClientIngame(ClientID))
		return;

	// MineTee 0.7 keyed chests / signs on the RSA client key; DDNet master has no
	// ClientKey and accounts are not ported yet, so the auth login name (falling
	// back to the address) is the best stable identity available here.
	const char *pName = pGameServer->Server()->GetAuthName(ClientID);
	if(pName && pName[0])
		str_copy(pIdent, pName, Size);
	else
		pGameServer->Server()->GetClientAddr(ClientID, pIdent, Size);
}

bool CGameControllerMineTee::GetSignTarget(int ClientID, ivec2 *pTilePos)
{
	CCharacter *pChr = GameServer()->GetPlayerChar(ClientID);
	if(!pChr)
		return false;

	const vec2 Direction = normalize(vec2(pChr->InputTarget().x, pChr->InputTarget().y));
	vec2 FinishPos;
	if(GameServer()->Collision()->MineTeeTileIndexAt(pChr->m_Pos) != 0)
		FinishPos = pChr->m_Pos;
	else if(GameServer()->Collision()->MineTeeTileIndexAt(pChr->m_Pos + Direction * 32.0f) != 0)
		FinishPos = pChr->m_Pos + Direction * 32.0f;
	else
		return false;

	*pTilePos = ivec2((int)FinishPos.x / 32, (int)FinishPos.y / 32);
	return true;
}

void CGameControllerMineTee::CreateChestSingle(int ClientID, ivec2 TilePos)
{
	const int Width = GameServer()->Collision()->GetWidth();
	const int TileId = TilePos.y * Width + TilePos.x;
	if(TileId < 0)
		return;

	char aIdent[MINETEE_IDENT_SIZE] = {0};
	ClientIdentity(GameServer(), ClientID, aIdent, sizeof(aIdent));

	CChest *pChest = new CChest();
	str_copy(pChest->m_aOwner, aIdent, sizeof(pChest->m_aOwner));
	m_lpChests[TileId] = pChest;
}

bool CGameControllerMineTee::TakeBlockDamage(vec2 WorldPos, int ClientID, int Weapon, int Damage)
{
	// no mt-break layer on plain DDNet maps
	if(!GameServer()->Layers()->MineTeeLayer())
		return false;

	CTile *pTile = GameServer()->Collision()->MineTeeTileAt(WorldPos);
	if(!pTile || pTile->m_Index == CBlockManager::AIR)
		return false;

	// a TNT chain must not recurse past what the stack can carry; the breaking
	// block is still counted as hit, its own damage runs on the next tick
	if(m_BlockDamageDepth >= MAX_BLOCK_DAMAGE_DEPTH)
	{
		if(!m_BlockDamageQueued)
		{
			m_vBlockDamagePos = WorldPos;
			m_BlockDamageClientID = ClientID;
			m_BlockDamageWeapon = Weapon;
			m_BlockDamageAmount = Damage;
			m_BlockDamageQueued = true;
		}
		return true;
	}

	const CBlockManager::CBlockInfo *pBlockInfo = GameServer()->BlockManager()->GetBlockInfo(pTile->m_Index);
	if(!pBlockInfo)
		return false;

	const ivec2 TilePos((int)WorldPos.x / 32, (int)WorldPos.y / 32);
	const int TileId = TilePos.y * GameServer()->Collision()->GetWidth() + TilePos.x;
	if(TileId < 0)
		return false;

	if(Damage <= 0)
		return true;

	if(m_vBlockHp.size() <= (size_t)TileId)
		m_vBlockHp.resize(TileId + 1, 0);
	if(m_vBlockHp[TileId] == 0)
	{
		// first hit on this block, start from its configured health
		const int Health = pBlockInfo->m_Health > 0 ? pBlockInfo->m_Health : 1;
		m_vBlockHp[TileId] = (unsigned char)std::min(Health, 255);
	}

	if(m_vBlockHp[TileId] > Damage)
	{
		m_vBlockHp[TileId] -= (unsigned char)Damage;
		GameServer()->CreateSound(WorldPos, SOUND_HAMMER_HIT, CClientMask().set());
		return true;
	}

	m_vBlockHp[TileId] = 0;
	// destruction can detonate TNT, whose explosion re-enters TakeBlockDamage;
	// count that nesting so the defer guard above can cap the stack
	++m_BlockDamageDepth;
	OnPlayerDestroyBlock(ClientID, TilePos);
	--m_BlockDamageDepth;
	return true;
}

void CGameControllerMineTee::OnClientPutBlock(int ClientID, ivec2 TilePos, int ActiveBlock)
{
	CCharacter *pChr = GameServer()->GetPlayerChar(ClientID);
	if(!pChr || !pChr->IsAlive())
		return;

	// one placement per tick per client, the flag is held across ticks while firing
	if(m_aLastPutTick[ClientID] == Server()->Tick())
		return;
	m_aLastPutTick[ClientID] = Server()->Tick();

	// MineTee placed out of and consumed from its fast-bar cells; here the two
	// fast-bar slots are the first two inventory cells, so /give fills them and
	// SyncInventoryCells pushes the shrinking stacks back to the client HUD
	if(ActiveBlock < 1 || ActiveBlock > NUM_ACTIVE_BLOCKS)
		return;
	CPlayer *pPlayer = GameServer()->m_apPlayers[ClientID];
	if(!pPlayer)
		return;
	const CCellData ActiveItem = pPlayer->m_aInventory[ActiveBlock - 1];
	if(ActiveItem.m_ItemId == 0 || ActiveItem.m_ItemId <= NUM_WEAPONS)
		return; // an empty cell or a weapon places nothing
	const CBlockManager::CBlockInfo *pBlockInfo = GameServer()->BlockManager()->GetBlockInfo(ActiveItem.m_ItemId - NUM_WEAPONS);
	if(!pBlockInfo || pBlockInfo->m_OnPut == -1)
		return;

	// MineTee's placement ray is replayed by the client (probe from the character,
	// walk the aim, back off the first solid hit) which then sends the tile it
	// means. The server deliberately does not re-raycast from InputTarget(): when
	// this message is processed, ddnet's predicted inputs may have left the
	// character with a stale or zeroed aim offset. Refusals stay silent to the
	// player, MineTee 0.7 was too, but sv_debug 1 shows them so an operator can
	// tell why a click did nothing.
	const bool Debug = g_Config.m_Debug != 0;
	const ivec2 TargetPos = TilePos;
	const int Width = GameServer()->Collision()->GetWidth();
	const int Height = GameServer()->Collision()->GetHeight();
	if(TargetPos.x < 0 || TargetPos.y < 0 || TargetPos.x >= Width || TargetPos.y >= Height)
	{
		if(Debug)
			dbg_msg("minetee", "put refused, (%d,%d) is outside the map", TargetPos.x, TargetPos.y);
		return;
	}

	const vec2 Center(TargetPos.x * 32.0f + 16.0f, TargetPos.y * 32.0f + 16.0f);
	if(GameServer()->Collision()->CheckPoint(Center))
	{
		if(Debug)
			dbg_msg("minetee", "put refused, (%d,%d) is solid", TargetPos.x, TargetPos.y);
		return;
	}

	// the reach limits the client's ray enforces, widened by about one tile for
	// the difference between its back-off point and the tile center; the original
	// MineTee trusted the client's aim vector just as much, so no line-of-sight
	// test here — the checks above already keep placements on the map, out of
	// walls and within reach
	const float Dist = distance(pChr->m_Pos, Center);
	if(Dist < 24.0f || Dist > 560.0f)
	{
		if(Debug)
			dbg_msg("minetee", "put refused, (%d,%d) is out of reach", TargetPos.x, TargetPos.y);
		return;
	}

	// refuse to entomb any alive player standing in the target tile; the
	// original MineTee truncated both positions into whole tiles before the
	// distance test (ivec2(pChar->m_Pos.x / 32, ...) < 2), so a tee standing
	// with its feet two tiles off still takes the placement
	for(int q = 0; q < MAX_CLIENTS; q++)
	{
		CCharacter *pOther = GameServer()->GetPlayerChar(q);
		if(!pOther || !pOther->IsAlive())
			continue;
		if(distance(vec2((float)(int)(pOther->m_Pos.x / 32.0f), (float)(int)(pOther->m_Pos.y / 32.0f)),
			   vec2((float)TargetPos.x, (float)TargetPos.y)) < 2.0f)
		{
			if(Debug)
				dbg_msg("minetee", "put refused, a player stands too close to (%d,%d)", TargetPos.x, TargetPos.y);
			return;
		}
	}

	if(!CheckBlockPosition(TargetPos))
	{
		if(Debug)
			dbg_msg("minetee", "put refused, (%d,%d) is in the world spawn protection zone", TargetPos.x, TargetPos.y);
		return;
	}

	ModifTile(TargetPos, pBlockInfo->m_OnPut, pBlockInfo->m_Health);
	if(Debug)
		dbg_msg("minetee", "put ok, (%d,%d) block id=%d", TargetPos.x, TargetPos.y, ActiveItem.m_ItemId - NUM_WEAPONS);
	OnPlayerPutBlock(ClientID, TargetPos, pBlockInfo->m_OnPut);
	GameServer()->CreateSound(vec2(TargetPos.x * 32.0f, TargetPos.y * 32.0f), SOUND_HAMMER_HIT);

	// the original fast bar paid one item for every placement
	CCellData &Src = pPlayer->m_aInventory[ActiveBlock - 1];
	if(--Src.m_Amount <= 0)
	{
		Src.m_ItemId = 0;
		Src.m_Amount = 0;
	}
	SyncInventoryCells();
}

void CGameControllerMineTee::OnPlayerPutBlock(int ClientID, ivec2 TilePos, int BlockID)
{
	const CBlockManager::CBlockInfo *pBlockInfo = GameServer()->BlockManager()->GetBlockInfo(BlockID);
	if(!pBlockInfo)
		return;

	const int Width = GameServer()->Collision()->GetWidth();
	const int TileId = TilePos.y * Width + TilePos.x;

	const bool IsChest = str_comp(pBlockInfo->m_Functionality.m_aType, "chest") == 0;
	const bool IsSign = str_comp(pBlockInfo->m_Functionality.m_aType, "sign") == 0;
	const bool IsBed = str_comp(pBlockInfo->m_Functionality.m_aType, "bed") == 0;

	if(IsChest)
		CreateChestSingle(ClientID, TilePos);
	else if(IsSign && TileId >= 0)
	{
		CSign Sign;
		ClientIdentity(GameServer(), ClientID, Sign.m_aOwner, sizeof(Sign.m_aOwner));
		m_lpSigns[TileId] = Sign;
	}
	else if(IsBed && ClientID >= 0 && ClientID < MAX_CLIENTS && GameServer()->m_apPlayers[ClientID])
	{
		// MineTee turned the bed you place into your respawn point, one tile above it
		GameServer()->m_apPlayers[ClientID]->m_SpawnPos = vec2(TilePos.x * 32.0f + 16.0f, (TilePos.y - 1) * 32.0f + 16.0f);
		GameServer()->SendChatTarget(ClientID, "Home changed successfully!");
	}
}

// MineTee gamecontroller.cpp:169-173: the generated game layer carries one
// ENTITY_SPAWN_BOSS_DUNE tile; the original spawned the boss right there when
// the entities were created. InitBots() runs before CreateAllEntities, so a
// bot slot already exists and the conversion can start immediately.
bool CGameControllerMineTee::OnEntity(int Index, int x, int y, int Layer, int Flags, bool Initial, int Number)
{
	if(Index == ENTITY_SPAWN_BOSS_DUNE && Initial && Layer == LAYER_GAME)
	{
		const vec2 Pos(x * 32.0f + 16.0f, y * 32.0f + 16.0f);
		if(m_BossSpawnPos.x == 0.0f && m_BossSpawnPos.y == 0.0f)
		{
			m_BossSpawnPos = Pos;
			GameServer()->SpawnBoss(Pos, BOT_BOSS_DUNE);
		}
		return true;
	}
	return IGameController::OnEntity(Index, x, y, Layer, Flags, Initial, Number);
}

bool CGameControllerMineTee::OnPlayerChat(int ClientID, int Team, const char *pText)
{
	if(pText[0] != '/')
		return true;

	if(str_startswith_nocase(pText, "/text"))
	{
		const char *pNewText = pText + 5;
		while(*pNewText == ' ')
			pNewText++;

		ivec2 SignPos;
		if(!GetSignTarget(ClientID, &SignPos))
		{
			GameServer()->SendChatTarget(ClientID, "Any block near to change text on it :/");
			return false;
		}

		const int TileId = SignPos.y * GameServer()->Collision()->GetWidth() + SignPos.x;
		auto It = m_lpSigns.find(TileId);
		if(It == m_lpSigns.end())
		{
			GameServer()->SendChatTarget(ClientID, "Any block near to change text on it :/");
			return false;
		}

		char aIdent[MINETEE_IDENT_SIZE] = {0};
		ClientIdentity(GameServer(), ClientID, aIdent, sizeof(aIdent));
		if(str_comp(It->second.m_aOwner, aIdent) != 0)
		{
			GameServer()->SendChatTarget(ClientID, "You aren't the owner of this sign!");
			return false;
		}

		str_copy(It->second.m_aText, pNewText, sizeof(It->second.m_aText));
		GameServer()->SendChatTarget(ClientID, "Sign text changed successfully!");
		return false;
	}
	else if((str_startswith_nocase(pText, "/minetee") && (pText[8] == '\0' || pText[8] == ' ')) ||
		str_startswith_nocase(pText, "/cmdlist"))
	{
		GameServer()->SendChatTarget(ClientID, "--------------------------- --------- --------");
		GameServer()->SendChatTarget(ClientID, "MINETEE (DDNet port)");
		GameServer()->SendChatTarget(ClientID, "======================================");
		GameServer()->SendChatTarget(ClientID, " - /text <text>     > Change the text of the nearest sign.");
		GameServer()->SendChatTarget(ClientID, " - /setblock <0-1> <id> > Choose the block of a hotbar slot.");
		GameServer()->SendChatTarget(ClientID, " - /give <id> [n]   > Add blocks from blocks.json to your inventory.");
		GameServer()->SendChatTarget(ClientID, " - /minetee         > Show this list and world info.");
		return false;
	}

	// unknown '/' command: MineTee swallowed these with an "Oops" message
	GameServer()->SendChatTarget(ClientID, "Oops!: Unknown command");
	return false;
}

void CGameControllerMineTee::LoadData()
{
	if(!GameServer()->Layers()->MineTeeLayer())
		return;

	char aFilePath[IO_MAX_PATH_LENGTH];
	str_format(aFilePath, sizeof(aFilePath), "worlds/%s/minetee.dat", Server()->GetMapName());
	IOHANDLE File = GameServer()->Storage()->OpenFile(aFilePath, IOFLAG_READ, IStorage::TYPE_SAVE);
	if(!File)
		return;

	short Version = 0;
	bool Keep = io_read(File, &Version, sizeof(short)) == sizeof(short) && Version == MINETEE_SAVE_VERSION;

	unsigned ItemCount = 0;
	if(Keep)
		Keep = io_read(File, &ItemCount, sizeof(unsigned)) == sizeof(unsigned) && ItemCount <= 16;

	const int Width = GameServer()->Collision()->GetWidth();
	const int Height = GameServer()->Collision()->GetHeight();
	const unsigned NumTiles = (unsigned)Width * Height;

	for(unsigned q = 0; Keep && q < ItemCount; q++)
	{
		unsigned ItemType = 0, NumRegs = 0;
		if(io_read(File, &ItemType, sizeof(unsigned)) != sizeof(unsigned) ||
			io_read(File, &NumRegs, sizeof(unsigned)) != sizeof(unsigned))
		{
			Keep = false;
			break;
		}
		if(NumRegs > NumTiles)
		{
			dbg_msg("minetee", "'%s' claims %u records of type %u, more than the map has tiles", aFilePath, NumRegs, ItemType);
			Keep = false;
			break;
		}

		if(ItemType == TYPE_CHESTS)
		{
			for(unsigned i = 0; i < NumRegs; i++)
			{
				int ChestId = 0;
				unsigned NumItems = 0;
				char aOwner[MINETEE_IDENT_SIZE] = {0};
				if(io_read(File, &ChestId, sizeof(int)) != sizeof(int) ||
					io_read(File, &NumItems, sizeof(unsigned)) != sizeof(unsigned) ||
					io_read(File, aOwner, MINETEE_IDENT_SIZE) != MINETEE_IDENT_SIZE ||
					NumItems > NUM_MT_CELLS_CHEST)
				{
					Keep = false;
					break;
				}
				if(ChestId < 0 || (unsigned)ChestId >= NumTiles)
				{
					io_skip(File, (int)(NumItems * sizeof(CCellData)));
					continue;
				}

				CChest *pChest = new CChest();
				str_copy(pChest->m_aOwner, aOwner, sizeof(pChest->m_aOwner));
				if(NumItems > 0)
				{
					const size_t ItemBytes = NumItems * sizeof(CCellData);
					if(io_read(File, pChest->m_apItems, (int)ItemBytes) != ItemBytes)
					{
						delete pChest;
						Keep = false;
						break;
					}
				}
				if(m_lpChests.count(ChestId))
					delete m_lpChests[ChestId];
				m_lpChests[ChestId] = pChest;
			}
		}
		else if(ItemType == TYPE_SIGNS)
		{
			for(unsigned i = 0; i < NumRegs; i++)
			{
				int SignId = 0;
				CSign Sign;
				if(io_read(File, &SignId, sizeof(int)) != sizeof(int) ||
					io_read(File, Sign.m_aText, sizeof(Sign.m_aText)) != (int)sizeof(Sign.m_aText) ||
					io_read(File, Sign.m_aOwner, sizeof(Sign.m_aOwner)) != (int)sizeof(Sign.m_aOwner))
				{
					Keep = false;
					break;
				}
				if(Sign.m_aText[sizeof(Sign.m_aText) - 1] != '\0')
					Sign.m_aText[sizeof(Sign.m_aText) - 1] = '\0';
				if(Sign.m_aOwner[sizeof(Sign.m_aOwner) - 1] != '\0')
					Sign.m_aOwner[sizeof(Sign.m_aOwner) - 1] = '\0';
				if(SignId < 0 || (unsigned)SignId >= NumTiles)
					continue;
				m_lpSigns[SignId] = Sign;
			}
		}
		else if(ItemType == TYPE_MAP_SPAWN)
		{
			if(io_read(File, &m_MapSpawn, sizeof(vec2)) != sizeof(vec2))
				Keep = false;
		}
		// unknown item types have NumRegs == 0 by our writer, nothing to skip
	}

	io_close(File);

	if(!Keep)
		dbg_msg("minetee", "'%s' has an unsupported format, world data partially or fully ignored", aFilePath);
}

void CGameControllerMineTee::SaveData()
{
	if(!GameServer()->Layers()->MineTeeLayer())
		return;

	char aFilePath[IO_MAX_PATH_LENGTH];
	str_format(aFilePath, sizeof(aFilePath), "worlds/%s/minetee.dat", Server()->GetMapName());
	// the per-map save folder may not exist yet (ddnet only creates maps/ itself)
	GameServer()->Storage()->CreateFolder("worlds", IStorage::TYPE_SAVE);
	char aWorldFolder[IO_MAX_PATH_LENGTH];
	str_format(aWorldFolder, sizeof(aWorldFolder), "worlds/%s", Server()->GetMapName());
	GameServer()->Storage()->CreateFolder(aWorldFolder, IStorage::TYPE_SAVE);
	IOHANDLE File = GameServer()->Storage()->OpenFile(aFilePath, IOFLAG_WRITE, IStorage::TYPE_SAVE);
	if(!File)
	{
		dbg_msg("minetee", "failed to open '%s' for saving", aFilePath);
		return;
	}

	const short Version = MINETEE_SAVE_VERSION;
	io_write(File, &Version, sizeof(short));

	// the item count is only known at the end, leave a hole and patch it later
	unsigned ItemCount = 0;
	const unsigned ItemCountOffset = io_tell(File);
	io_write(File, &ItemCount, sizeof(unsigned));

	// chests
	++ItemCount;
	unsigned ItemType = TYPE_CHESTS;
	io_write(File, &ItemType, sizeof(unsigned));
	unsigned NumRegs = (unsigned)m_lpChests.size();
	io_write(File, &NumRegs, sizeof(unsigned));
	for(auto It = m_lpChests.begin(); It != m_lpChests.end(); ++It)
	{
		const int ChestId = It->first;
		io_write(File, &ChestId, sizeof(int));
		// the full fixed-size view is stored, empty cells included, so the
		// position of every stack inside the 9-cell grid survives a reload
		NumRegs = NUM_MT_CELLS_CHEST;
		io_write(File, &NumRegs, sizeof(unsigned));
		io_write(File, It->second->m_aOwner, MINETEE_IDENT_SIZE);
		io_write(File, It->second->m_apItems, sizeof(It->second->m_apItems));
	}

	// signs
	++ItemCount;
	ItemType = TYPE_SIGNS;
	io_write(File, &ItemType, sizeof(unsigned));
	NumRegs = (unsigned)m_lpSigns.size();
	io_write(File, &NumRegs, sizeof(unsigned));
	for(auto It = m_lpSigns.begin(); It != m_lpSigns.end(); ++It)
	{
		const int SignId = It->first;
		io_write(File, &SignId, sizeof(int));
		io_write(File, It->second.m_aText, sizeof(It->second.m_aText));
		io_write(File, It->second.m_aOwner, sizeof(It->second.m_aOwner));
	}

	// world spawn
	++ItemCount;
	ItemType = TYPE_MAP_SPAWN;
	io_write(File, &ItemType, sizeof(unsigned));
	NumRegs = 1;
	io_write(File, &NumRegs, sizeof(unsigned));
	io_write(File, &m_MapSpawn, sizeof(vec2));

	io_seek(File, ItemCountOffset, IOSEEK_START);
	io_write(File, &ItemCount, sizeof(unsigned));
	io_close(File);
}

// ---------------------------------------------------------------------------
// Inventory / chest cell views (phase A7), see src/game/server/cell_data.h

bool CGameControllerMineTee::CellTypeOfTile(int TileId, int *pCellsType)
{
	const int Width = GameServer()->Collision()->GetWidth();
	const ivec2 TilePos(TileId % Width, TileId / Width);
	const CTile *pTile = GameServer()->Collision()->MineTeeTileAt(
		vec2(TilePos.x * 32.0f + 16.0f, TilePos.y * 32.0f + 16.0f));
	if(!pTile)
		return false;

	const CBlockManager::CBlockInfo *pBlockInfo = GameServer()->BlockManager()->GetBlockInfo(pTile->m_Index);
	if(!pBlockInfo)
		return false;

	if(str_comp(pBlockInfo->m_Functionality.m_aType, "chest") == 0)
	{
		*pCellsType = CELLS_MT_CHEST;
		return m_lpChests.count(TileId) > 0;
	}
	if(str_comp(pBlockInfo->m_Functionality.m_aType, "craft-table") == 0)
	{
		*pCellsType = CELLS_MT_CRAFT_TABLE;
		return true;
	}
	return false;
}

void CGameControllerMineTee::SendCellsData(int ClientID, int CellsType)
{
	if(ClientID < 0 || ClientID >= MAX_CLIENTS || !GameServer()->m_apPlayers[ClientID])
		return;
	CPlayer *pPlayer = GameServer()->m_apPlayers[ClientID];
	CCharacter *pChr = pPlayer->GetCharacter();
	if(!pChr)
		return;

	// CELLS_MT_NONE re-sends whatever this character has open; with nothing
	// open the empty view tells the client to close its cells window
	if(CellsType == CELLS_MT_NONE)
	{
		if(pChr->m_ActiveBlockId == CCharacter::MT_VIEW_INVENTORY)
			CellsType = CELLS_MT_INVENTORY;
		else if(pChr->m_ActiveBlockId >= 0 && !CellTypeOfTile(pChr->m_ActiveBlockId, &CellsType))
		{
			// the chest or craft table was broken while its window was open
			pChr->m_ActiveBlockId = CCharacter::MT_VIEW_CLOSED;
			CellsType = CELLS_MT_NONE;
		}
	}

	// view-relative cells, the client places them on the grid for the view type
	unsigned char aItemIds[MT_CELLS_TOTAL] = {0};
	unsigned char aAmounts[MT_CELLS_TOTAL] = {0};
	int NumItems = 0;
	if(CellsType == CELLS_MT_INVENTORY)
	{
		NumItems = NUM_MT_CELLS_INVENTORY;
		for(int i = 0; i < NumItems; i++)
		{
			aItemIds[i] = pPlayer->m_aInventory[i].m_ItemId;
			aAmounts[i] = pPlayer->m_aInventory[i].m_Amount;
		}
	}
	else if(CellsType == CELLS_MT_CHEST && pChr->m_ActiveBlockId >= 0)
	{
		auto It = m_lpChests.find(pChr->m_ActiveBlockId);
		if(It != m_lpChests.end())
		{
			NumItems = NUM_MT_CELLS_CHEST;
			for(int i = 0; i < NumItems; i++)
			{
				aItemIds[i] = It->second->m_apItems[i].m_ItemId;
				aAmounts[i] = It->second->m_apItems[i].m_Amount;
			}
		}
		else
			CellsType = CELLS_MT_NONE;
	}
	else if(CellsType == CELLS_MT_CRAFT_TABLE)
	{
		// CheckCraft fills the last (output) cell; the grid is movable storage
		NumItems = NUM_MT_CELLS_CRAFT;
		for(int i = 0; i < NumItems; i++)
		{
			aItemIds[i] = pPlayer->m_aCraft[i].m_ItemId;
			aAmounts[i] = pPlayer->m_aCraft[i].m_Amount;
		}
	}

	// Open=1 only for a real window view; an empty view tells the client to close
	GameServer()->SendMtCells(ClientID, CellsType, CellsType != CELLS_MT_NONE ? 1 : 0, NumItems, aItemIds, aAmounts);
}

void CGameControllerMineTee::OnClientOpenInventory(int ClientID)
{
	CCharacter *pChr = GameServer()->GetPlayerChar(ClientID);
	if(!pChr || !pChr->IsAlive())
		return;

	// the client pulses the flag once per press, DDNet clients that hold the
	// key still get at most one toggle per tick from this guard
	if(m_aLastUseTick[ClientID] == Server()->Tick())
		return;
	m_aLastUseTick[ClientID] = Server()->Tick();

	if(pChr->m_ActiveBlockId == CCharacter::MT_VIEW_INVENTORY)
	{
		pChr->m_ActiveBlockId = CCharacter::MT_VIEW_CLOSED;
		GameServer()->SendMtCells(ClientID, CELLS_MT_NONE, 0, 0, nullptr, nullptr);
		return;
	}
	else if(pChr->m_ActiveBlockId >= 0)
	{
		// MineTee's ESC closes any open window in one press, so from a chest
		// or craft table view this key closes the block window instead of
		// switching over to the inventory like OnClientActiveBlock's toggle
		pChr->m_ActiveBlockId = CCharacter::MT_VIEW_CLOSED;
		GameServer()->SendMtCells(ClientID, CELLS_MT_NONE, 0, 0, nullptr, nullptr);
		return;
	}

	pChr->m_ActiveBlockId = CCharacter::MT_VIEW_INVENTORY;
	SendCellsData(ClientID, CELLS_MT_INVENTORY);
}

void CGameControllerMineTee::OnClientActiveBlock(int ClientID, ivec2 TilePos)
{
	CCharacter *pChr = GameServer()->GetPlayerChar(ClientID);
	if(!pChr || !pChr->IsAlive())
		return;

	// same pulse guard as OnClientOpenInventory
	if(m_aLastUseTick[ClientID] == Server()->Tick())
		return;
	m_aLastUseTick[ClientID] = Server()->Tick();

	// MineTee used the tile under its block cursor; this port has the client
	// raycast like the placement ray and send the solid tile it hit (-1 = the
	// ray hit nothing). The server trusts it for the same reason OnClientPutBlock
	// does: a re-raycast from InputTarget() would read the possibly stale aim the
	// predicted inputs leave behind
	if(TilePos.x < 0 || TilePos.y < 0)
		return;
	const int Width = GameServer()->Collision()->GetWidth();
	const int Height = GameServer()->Collision()->GetHeight();
	if(TilePos.x >= Width || TilePos.y >= Height)
		return;
	const ivec2 TargetPos = TilePos;
	const int TileId = TargetPos.y * Width + TargetPos.x;
	const vec2 Center(TargetPos.x * 32.0f + 16.0f, TargetPos.y * 32.0f + 16.0f);
	// one tile of slack over the client's 512 px ray, as in OnClientPutBlock
	if(distance(pChr->m_Pos, Center) > 560.0f)
		return;

	// using the block whose window is already open closes the window again
	if(pChr->m_ActiveBlockId == TileId)
	{
		pChr->m_ActiveBlockId = CCharacter::MT_VIEW_CLOSED;
		GameServer()->SendMtCells(ClientID, CELLS_MT_NONE, 0, 0, nullptr, nullptr);
		return;
	}

	const CTile *pTile = GameServer()->Collision()->MineTeeTileAt(Center);
	if(!pTile)
		return;

	const CBlockManager::CBlockInfo *pBlockInfo = GameServer()->BlockManager()->GetBlockInfo(pTile->m_Index);
	if(!pBlockInfo)
		return;

	const char *pType = pBlockInfo->m_Functionality.m_aType;
	if(str_comp(pType, "sign") == 0)
	{
		// MineTee opened its on-screen text editor (phase B3); read the sign out
		// in chat until then
		char aBuf[256];
		auto It = m_lpSigns.find(TileId);
		if(It != m_lpSigns.end() && It->second.m_aText[0])
			str_format(aBuf, sizeof(aBuf), "Sign: %s", It->second.m_aText);
		else
			str_format(aBuf, sizeof(aBuf), "Empty sign at %d,%d, write on it with /text <text>", TargetPos.x, TargetPos.y);
		GameServer()->SendChatTarget(ClientID, aBuf);
		return;
	}
	else if(str_comp(pType, "bed") == 0)
	{
		CPlayer *pPlayer = GameServer()->m_apPlayers[ClientID];
		// MineTee's bed respawns one tile above itself, same as on placement
		pPlayer->m_SpawnPos = vec2(TargetPos.x * 32.0f + 16.0f, (TargetPos.y - 1) * 32.0f + 16.0f);
		GameServer()->SendChatTarget(ClientID, "Home changed successfully!");
		return;
	}

	int CellsType = CELLS_MT_NONE;
	if(!CellTypeOfTile(TileId, &CellsType))
	{
		return;
	}

	pChr->m_ActiveBlockId = TileId;
	SendCellsData(ClientID, CellsType);
}

// ported from MineTee CGameControllerMineTee::CheckCraft. Every blocks.json
// block may define a 3x3 craft recipe (per grid cell a set of accepted item
// ids with amounts) plus craftNum output items. The grid is matched against
// every recipe in file order; the winner is shown in the output cell (last
// craft cell) and remembered in m_aCraftRecipe for the take move. Deviation:
// MineTee's hard-coded weapons recipes (hammer/gun/laser cell grids) are not
// ported, crafted weapon cells would need the unported account fast-bar.
void CGameControllerMineTee::CheckCraft(int ClientID)
{
	CCharacter *pChr = GameServer()->GetPlayerChar(ClientID);
	if(!pChr)
		return;
	CPlayer *pPlayer = pChr->GetPlayer();

	bool DoCraft = false;
	for(int q = 0; q < CBlockManager::MAX_BLOCKS; q++)
	{
		mem_zero(pPlayer->m_aCraftRecipe, sizeof(pPlayer->m_aCraftRecipe));

		const CBlockManager::CBlockInfo *pBlockInfo = GameServer()->BlockManager()->GetBlockInfo(q);
		if(!pBlockInfo)
			continue;

		bool NoCrafts = false;
		for(int i = 0; i < NUM_MT_CELLS_CRAFT - 1; i++)
		{
			if(pBlockInfo->m_vCraft[i].empty())
			{
				NoCrafts = true;
				break;
			}

			for(const auto &Craft : pBlockInfo->m_vCraft[i])
			{
				if(Craft.first > 0 && pPlayer->m_aCraft[i].m_ItemId == 0)
				{
					pPlayer->m_aCraftRecipe[i].m_ItemId = (unsigned char)(NUM_WEAPONS + Craft.first);
					pPlayer->m_aCraftRecipe[i].m_Amount = Craft.second;
				}
				else if(NUM_WEAPONS + Craft.first == pPlayer->m_aCraft[i].m_ItemId &&
					Craft.second <= pPlayer->m_aCraft[i].m_Amount)
				{
					pPlayer->m_aCraftRecipe[i].m_ItemId = (unsigned char)(NUM_WEAPONS + Craft.first);
					pPlayer->m_aCraftRecipe[i].m_Amount = Craft.second;
					break;
				}
			}
		}

		if(NoCrafts)
			continue;

		bool Crafted = true;
		for(int i = 0; i < NUM_MT_CELLS_CRAFT - 1; i++)
		{
			if(pPlayer->m_aCraftRecipe[i].m_ItemId != pPlayer->m_aCraft[i].m_ItemId)
			{
				Crafted = false;
				break;
			}
		}

		// q = 0 is air, it never crafts even with an all-empty grid
		if(Crafted && q != 0)
		{
			pPlayer->m_aCraft[NUM_MT_CELLS_CRAFT - 1].m_ItemId = (unsigned char)(NUM_WEAPONS + q);
			pPlayer->m_aCraft[NUM_MT_CELLS_CRAFT - 1].m_Amount = (unsigned char)pBlockInfo->m_CraftNum;
			DoCraft = true;
			break;
		}
	}

	if(!DoCraft)
	{
		pPlayer->m_aCraft[NUM_MT_CELLS_CRAFT - 1].m_ItemId = 0;
		pPlayer->m_aCraft[NUM_MT_CELLS_CRAFT - 1].m_Amount = 0;
	}
}

// recipe matcher for /craft: grid cells draw their items from inventory stacks.
// MineTee's 3x3 grid could only ever hold nine stacks of at most 28 items each,
// so filling two grid cells from one ddnet stack (up to 255) never happened
// there; chat crafting tracks per-stack remaining amounts instead and lets one
// stack feed several cells. Cells that accept the air placeholder (id 0) still
// need an inventory cell to be empty, and one stack is never used twice for
// more than its amount. Item ids carry the NUM_WEAPONS block offset.
bool CGameControllerMineTee::RecipeMatchesInventory(const CBlockManager::CBlockInfo *pRecipe,
	const CPlayer *pPlayer, int aCellIdx[NUM_MT_CELLS_CRAFT - 1], int aCellAmt[NUM_MT_CELLS_CRAFT - 1])
{
	int aRemain[NUM_MT_CELLS_INVENTORY];
	bool aAirUsed[NUM_MT_CELLS_INVENTORY] = {false};
	for(int Cell = 0; Cell < NUM_MT_CELLS_INVENTORY; Cell++)
		aRemain[Cell] = pPlayer->m_aInventory[Cell].m_ItemId == 0 ? 0 : (int)pPlayer->m_aInventory[Cell].m_Amount;

	for(int i = 0; i < NUM_MT_CELLS_CRAFT - 1; i++)
	{
		if(pRecipe->m_vCraft[i].empty())
			return false;

		aCellIdx[i] = -1;
		aCellAmt[i] = 0;

		// concrete item ids first, in map order like CheckCraft's grid match;
		// the air placeholder (id 0) only matches after no id fit was found
		for(int Want = 1; Want <= 2; Want++)
		{
			for(const auto &Craft : pRecipe->m_vCraft[i])
			{
				if((Craft.first > 0) != (Want == 1))
					continue;
				for(int Cell = 0; Cell < NUM_MT_CELLS_INVENTORY; Cell++)
				{
					const CCellData &Inv = pPlayer->m_aInventory[Cell];
					if(Want == 1 && Inv.m_ItemId == NUM_WEAPONS + Craft.first && aRemain[Cell] >= Craft.second)
					{
						aRemain[Cell] -= Craft.second;
						aCellIdx[i] = Cell;
						aCellAmt[i] = Craft.second;
						break;
					}
					if(Want == 2 && aRemain[Cell] == 0 && !aAirUsed[Cell])
					{
						// stand-in empty cell for the air placeholder, nothing to consume
						aAirUsed[Cell] = true;
						aCellIdx[i] = Cell;
						aCellAmt[i] = 0;
						break;
					}
				}
				if(aCellIdx[i] >= 0)
					break;
			}
			if(aCellIdx[i] >= 0)
				break;
		}

		if(aCellIdx[i] < 0)
			return false;
	}
	return true;
}

bool CGameControllerMineTee::CraftRecipeFromInventory(int ClientID, int BlockId)
{
	if(ClientID < 0 || ClientID >= MAX_CLIENTS || !GameServer()->m_apPlayers[ClientID])
		return false;
	CPlayer *pPlayer = GameServer()->m_apPlayers[ClientID];

	const CBlockManager::CBlockInfo *pRecipe = GameServer()->BlockManager()->GetBlockInfo(BlockId);
	if(!pRecipe || BlockId <= 0)
		return false;

	const int Num = clamp(pRecipe->m_CraftNum, 1, 255);
	int aCellIdx[NUM_MT_CELLS_CRAFT - 1];
	int aCellAmt[NUM_MT_CELLS_CRAFT - 1];
	bool CraftedOne = false;

	// Deviation from the one-craft-per-grid window: chat crafting keeps going
	// while materials remain, so a single big ingredient stack can feed several
	// grid cells (ddnet stacks of one id can hold a whole recipe's worth)
	for(int Pass = 0; Pass < NUM_MT_CELLS_INVENTORY; Pass++)
	{
		if(!RecipeMatchesInventory(pRecipe, pPlayer, aCellIdx, aCellAmt))
			break;

		// simulate the consumption first: the result needs a matching or empty
		// cell, and on a full inventory we stop before any item is lost
		CCellData aSim[NUM_MT_CELLS_INVENTORY];
		memcpy(aSim, pPlayer->m_aInventory, sizeof(aSim));
		for(int i = 0; i < NUM_MT_CELLS_CRAFT - 1; i++)
		{
			if(aCellAmt[i] == 0)
				continue;
			CCellData &Sim = aSim[aCellIdx[i]];
			Sim.m_Amount = (unsigned char)(Sim.m_Amount - aCellAmt[i]);
			if(Sim.m_Amount == 0)
				Sim.m_ItemId = 0;
		}
		bool Fits = false;
		for(int Cell = 0; Cell < NUM_MT_CELLS_INVENTORY && !Fits; Cell++)
			Fits = aSim[Cell].m_ItemId == NUM_WEAPONS + BlockId || aSim[Cell].m_ItemId == 0;
		if(!Fits)
			break;

		// apply the simulated consumption, then hand out the result; a stacked
		// result that lands on a just-emptied ingredient cell survives as the
		// fresh result, like taking output in the craft-table window
		memcpy(pPlayer->m_aInventory, aSim, sizeof(aSim));
		pPlayer->AddInventoryCells(NUM_WEAPONS + BlockId, Num);
		CraftedOne = true;
	}

	if(CraftedOne)
		SendCellsData(ClientID, CELLS_MT_NONE);
	return CraftedOne;
}

void CGameControllerMineTee::OnClientMoveCell(int ClientID, int From, int To, int Qty)
{
	if(ClientID < 0 || ClientID >= MAX_CLIENTS || !GameServer()->m_apPlayers[ClientID])
		return;
	CPlayer *pPlayer = GameServer()->m_apPlayers[ClientID];
	CCharacter *pChr = pPlayer->GetCharacter();
	if(!pChr || !pChr->IsAlive())
		return;
	if(From < 0 || From >= MT_CELLS_TOTAL || To < -1 || To >= MT_CELLS_TOTAL || From == To)
		return;

	// the chest zone addresses the cells of the chest this character looks at
	CChest *pChest = nullptr;
	if(pChr->m_ActiveBlockId >= 0)
	{
		auto It = m_lpChests.find(pChr->m_ActiveBlockId);
		if(It != m_lpChests.end())
			pChest = It->second;
	}

	auto CellAt = [pPlayer, pChest](int Index) -> CCellData * {
		if(Index < MT_CELLS_CHEST_BASE)
			return &pPlayer->m_aInventory[Index];
		if(Index < MT_CELLS_CRAFT_BASE)
			return pChest ? &pChest->m_apItems[Index - MT_CELLS_CHEST_BASE] : nullptr;
		if(Index < MT_CELLS_CRAFT_BASE + NUM_MT_CELLS_CRAFT)
			return &pPlayer->m_aCraft[Index - MT_CELLS_CRAFT_BASE];
		return nullptr;
	};
	// the last craft cell is the CheckCraft output, movable only outwards
	const bool IsFromCraftRes = From == MT_CELLS_CRAFT_BASE + NUM_MT_CELLS_CRAFT - 1;
	const bool IsToCraftRes = To == MT_CELLS_CRAFT_BASE + NUM_MT_CELLS_CRAFT - 1;
	const bool IsFromCraftZone = From >= MT_CELLS_CRAFT_BASE && !IsFromCraftRes;
	const bool IsToCraftZone = To >= MT_CELLS_CRAFT_BASE && !IsToCraftRes;

	CCellData *pFrom = CellAt(From);
	if(!pFrom || pFrom->m_ItemId == 0)
		return;

	const int Amount = clamp(Qty, 1, (int)pFrom->m_Amount);

	// To == -1 throws the stack out of the window, MineTee's drag-to-ground
	if(To == -1)
	{
		const int ItemId = pFrom->m_ItemId;
		pFrom->m_Amount = (unsigned char)(pFrom->m_Amount - Amount);
		if(pFrom->m_Amount == 0)
			pFrom->m_ItemId = 0;

		CMineteeItem *pItem = new CMineteeItem(&GameServer()->m_World, CMineteeItem::MTITEM_DROPITEM, ItemId, Amount);
		pItem->m_Pos = pChr->m_Pos;
		pItem->m_Pos.y -= 18.0f;
		// MineTee throws the stack to the side so it does not land on the thrower
		pItem->m_Vel = vec2(((rand() % 2 == 0) ? 1.0f : -1.0f) * (rand() % 10), -5.0f);
		pItem->m_Owner = ClientID;
		// the inventory mirror the client keeps under the chest/craft windows
		// only refreshes through the data-only feed, SendCellsData below
		// repeats the open block view
		SyncInventoryCells();
		SendCellsData(ClientID, CELLS_MT_NONE);
		return;
	}

	CCellData *pTo = CellAt(To);
	if(!pTo || pTo == pFrom)
		return;

	// MineTee: the result cell takes no items and cannot feed the grid back
	if(IsFromCraftRes && IsToCraftZone)
		return;
	if(IsToCraftRes)
		return;

	if(pTo->m_ItemId == 0)
	{
		pTo->m_ItemId = pFrom->m_ItemId;
		pTo->m_Amount = (unsigned char)Amount;
		pFrom->m_Amount = (unsigned char)(pFrom->m_Amount - Amount);
		if(pFrom->m_Amount == 0)
			pFrom->m_ItemId = 0;
	}
	else if(pTo->m_ItemId == pFrom->m_ItemId)
	{
		// MineTee stacks to 255 per cell and dropped the overflow as a pickup;
		// here the remainder simply stays in the source cell
		const int Space = 255 - (int)pTo->m_Amount;
		const int Moved = std::min(Amount, Space);
		if(Moved <= 0)
			return;
		pTo->m_Amount = (unsigned char)(pTo->m_Amount + Moved);
		pFrom->m_Amount = (unsigned char)(pFrom->m_Amount - Moved);
		if(pFrom->m_Amount == 0)
			pFrom->m_ItemId = 0;
	}
	else
	{
		// MineTee swapped the two cells whole when the ids differ
		const CCellData Temp = *pTo;
		*pTo = *pFrom;
		*pFrom = Temp;
	}

	// MineTee: pulling the output cell out of the window consumes one recipe's
	// worth from the matched grid, so repeated crafting keeps working
	if(IsFromCraftRes)
	{
		for(int i = 0; i < NUM_MT_CELLS_CRAFT - 1; i++)
		{
			if(pPlayer->m_aCraftRecipe[i].m_ItemId == 0)
				continue;
			if(pPlayer->m_aCraftRecipe[i].m_ItemId == pPlayer->m_aCraft[i].m_ItemId)
			{
				pPlayer->m_aCraft[i].m_Amount = (unsigned char)std::max(0,
					(int)pPlayer->m_aCraft[i].m_Amount - (int)pPlayer->m_aCraftRecipe[i].m_Amount);
				if(pPlayer->m_aCraft[i].m_Amount == 0)
					pPlayer->m_aCraft[i].m_ItemId = 0;
			}
		}
	}

	if(IsFromCraftZone || IsToCraftZone || IsFromCraftRes)
		CheckCraft(ClientID);

	// refresh both halves of the client's window mirror: the data-only feed
	// for the inventory rows, SendCellsData for the open chest/craft view
	SyncInventoryCells();
	SendCellsData(ClientID, CELLS_MT_NONE);
}

void CGameControllerMineTee::OnClientDropItem(int ClientID, int Slot)
{
	if(ClientID < 0 || ClientID >= MAX_CLIENTS || !GameServer()->m_apPlayers[ClientID])
		return;
	CPlayer *pPlayer = GameServer()->m_apPlayers[ClientID];
	CCharacter *pChr = pPlayer->GetCharacter();
	if(!pChr || !pChr->IsAlive() || Slot < 0 || Slot >= NUM_MT_CELLS_INVENTORY)
		return;

	CCellData &Cell = pPlayer->m_aInventory[Slot];
	if(Cell.m_ItemId == 0)
		return;

	CMineteeItem *pItem = new CMineteeItem(&GameServer()->m_World, CMineteeItem::MTITEM_DROPITEM, Cell.m_ItemId,
		Cell.m_Amount);
	pItem->m_Pos = pChr->m_Pos;
	pItem->m_Pos.y -= 18.0f;
	// MineTee throws the stack to the side so it does not land on the thrower
	pItem->m_Vel = vec2(((rand() % 2 == 0) ? 1.0f : -1.0f) * (rand() % 10), -5.0f);
	pItem->m_Owner = ClientID;
	Cell.m_ItemId = 0;
	Cell.m_Amount = 0;
	// same mirror refresh as in OnClientMoveCell, the feed carries the change
	SyncInventoryCells();
	SendCellsData(ClientID, CELLS_MT_NONE);
}

void CGameControllerMineTee::OnClientCellsRelease(int ClientID)
{
	if(ClientID < 0 || ClientID >= MAX_CLIENTS || !GameServer()->m_apPlayers[ClientID])
		return;

	CCharacter *pChr = GameServer()->m_apPlayers[ClientID]->GetCharacter();
	if(pChr)
		pChr->m_ActiveBlockId = CCharacter::MT_VIEW_CLOSED;

	// the character closed the window on its own (walked away), tell the client
	GameServer()->SendMtCells(ClientID, CELLS_MT_NONE, 0, 0, nullptr, nullptr);
}
