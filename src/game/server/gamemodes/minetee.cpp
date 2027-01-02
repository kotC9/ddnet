/* (c) Alexandre Díaz. See licence.txt in the root of the distribution for more information. */
/* If you are missing that file, acquire a complete release at https://github.com/CytraL/MineTee */
#include "minetee.h"

#include <base/system.h>

#include <engine/shared/config.h>
#include <engine/shared/protocol_ex.h>
#include <game/minetee_light.h>
#include <game/server/entities/character.h>
#include <game/server/entities/minetee_item.h>
#include <game/server/entities/pet.h>
#include <game/server/gamecontext.h>
#include <game/server/mapgen.h>
#include <game/server/player.h>

#include <algorithm>
#include <cstdlib>
#include <limits>

namespace
{
// Block drops are picked up as NUM_WEAPONS + block id in an unsigned-char
// cell. Reject ids that would wrap or alias an extended hammer instead of
// destroying the source and losing the corresponding inventory item.
bool IsValidBlockDrop(int BlockId, int Amount)
{
	return Amount > 0 && Amount <= 255 && IsValidBlockId(BlockId) &&
		       BlockId < CBlockManager::MAX_BLOCKS;
}

bool HasValidCraftRecipe(const CBlockManager::CBlockInfo *pRecipe, int BlockId)
{
	if(!pRecipe || !pRecipe->HasValidCraftOutput() || !IsValidBlockDrop(BlockId, pRecipe->m_CraftNum))
		return false;
	for(int Cell = 0; Cell < NUM_MT_CELLS_CRAFT - 1; ++Cell)
	{
		for(const auto &Craft : pRecipe->m_vCraft[Cell])
		{
			if(Craft.first != 0 && !IsValidBlockDrop(Craft.first, Craft.second))
				return false;
		}
	}
	return true;
}
} // namespace

CGameControllerMineTee::CGameControllerMineTee(class CGameContext *pGameServer) :
	IGameController(pGameServer)
{
	m_pGameType = "MineTee";
	m_MapSpawn = vec2(0.0f, 0.0f);
	m_WorldDataLoadFailed = false;
	mem_zero(&m_aSentInventory, sizeof(m_aSentInventory));
	m_TimeVegetal = Server()->Tick();
	m_TimeEnv = Server()->Tick();
	m_TimeDestruction = Server()->Tick();
	m_TimeCook = Server()->Tick();
	m_TimeWear = Server()->Tick();
	m_AutoSaveTimer = time_get();

	m_pNoise = new CPerlinOctave(7, g_Config.m_SvMapGenerationSeed);

	m_BlockDamageDepth = 0;
	m_BlockDamageQueued = false;
	m_BlockDamageClientID = m_BlockDamageWeapon = m_BlockDamageAmount = 0;
	m_BlockTransactionActive = false;
	m_TestDropFailureAfter = -1;
	m_TestTileFailure = false;
	m_TestPutClient = -1;
	m_TestPutPos = ivec2(-1, -1);
	m_TestPutActiveBlock = -1;
	m_TestCookBlock = -1;
	m_BossSpawnPos = vec2(0.0f, 0.0f);
	m_BossEverSpawned = false;
	mem_zero(m_aLastPutTick, sizeof(m_aLastPutTick));
	mem_zero(m_aLastUseTick, sizeof(m_aLastUseTick));
}

CGameControllerMineTee::~CGameControllerMineTee()
{
	delete m_pNoise;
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
				CPlayer *pPlayer = GameServer()->m_apPlayers[q];
				// Fake bot slots reuse the same player-area scans for spawning,
				// but they must not multiply the world simulation work. Environment
				// and lighting updates are driven by real players only.
				if(!pPlayer || pPlayer->IsBot() || !GetPlayerArea(q, &StartX, &EndX, &StartY, &EndY))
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

	// Auto-save world data and the save-backed tile map. SaveData also re-arms
	// the timer after manual save attempts.
	if(MineteeAutoSaveDue(time_get(), m_AutoSaveTimer, g_Config.m_SvMapAutoSave))
	{
		const bool WorldSaved = SaveData();
		const bool MapSaved = GameServer()->SaveMap();
		if(!WorldSaved || !MapSaved)
			dbg_msg("minetee", "autosave failed; retrying after the next interval");
	}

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

		// Inventory moves, drops, pickups and crafting can change the selected
		// cell without changing the hotbar index. Keep the snapshot weapon and
		// ammo authoritative on every world tick, including same-tick mutations
		// that explicitly refresh this mirror.
		if(CCharacter *pChr = pPlayer->GetCharacter())
			pChr->SyncMineTeeInventoryWeapon();
		if(pPlayer->IsBot())
		{
			// Fake client slots have no network connection and may be above
			// sv_max_clients; never send inventory messages to them.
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

	// Fluids move instead of being duplicated into empty neighbours.
	if(IsFluid && CheckBlockPosition(ivec2(x, y)))
	{
		const CBlockManager::CBlockInfo *pBlockBottomInfo = GameServer()->BlockManager()->GetBlockInfo(pTileIndex[TILE_BOTTOM]);
		bool FluidHandled = false;
		auto MoveFluid = [&](ivec2 Destination, int NewIndex, int OldDestination) {
			if(!ModifTile(Destination, NewIndex))
				return false;
			if(ModifTile(ivec2(x, y), 0))
				return true;
			// The source is protected: restore the destination rather than
			// leaving two copies of the same fluid behind.
			ModifTile(Destination, OldDestination);
			return false;
		};

		// Fall
		if(pTileIndex[TILE_BOTTOM] == 0 || (pBlockBottomInfo && !pBlockBottomInfo->m_PlayerCollide) ||
			(pTileIndex[TILE_BOTTOM] >= CBlockManager::WATER_A && pTileIndex[TILE_BOTTOM] < CBlockManager::WATER_C) ||
			(pTileIndex[TILE_BOTTOM] >= CBlockManager::LAVA_A && pTileIndex[TILE_BOTTOM] < CBlockManager::LAVA_C))
		{
			const int TileIndexTemp = (FluidType == CBlockManager::FLUID_WATER) ? CBlockManager::WATER_C : CBlockManager::LAVA_C;
			FluidHandled = MoveFluid(ivec2(x, y + 1), TileIndexTemp, pTileIndex[TILE_BOTTOM]);
		}
		// Create Obsidian? Keep the source fluid: the reaction consumes the
		// lower fluid and must not also spawn a horizontal copy.
		else if((FluidType == CBlockManager::FLUID_LAVA && pTileIndex[TILE_BOTTOM] >= CBlockManager::WATER_A && pTileIndex[TILE_BOTTOM] <= CBlockManager::WATER_D) ||
			(FluidType == CBlockManager::FLUID_WATER && pTileIndex[TILE_BOTTOM] >= CBlockManager::LAVA_A && pTileIndex[TILE_BOTTOM] <= CBlockManager::LAVA_D))
		{
			FluidHandled = ModifTile(ivec2(x, y + 1), CBlockManager::OBSIDIAN_A);
		}

		if(!FluidHandled)
		{
			// Spread To Right
			if(pTileIndex[TILE_RIGHT] == 0 && pTileIndex[TILE_BOTTOM] != 0 &&
				!GameServer()->BlockManager()->IsFluid(pTileIndex[TILE_BOTTOM]) &&
				!GameServer()->BlockManager()->IsFluid(pTileIndex[TILE_RIGHT_BOTTOM]) &&
				!GameServer()->BlockManager()->IsFluid(pTileIndex[TILE_RIGHT_TOP]) &&
				pTileIndex[TILE_CENTER] - 1 != CBlockManager::WATER_A - 1 && pTileIndex[TILE_CENTER] - 1 != CBlockManager::LAVA_A - 1)
			{
				FluidHandled = MoveFluid(ivec2(x + 1, y), pTiles[Index[TILE_CENTER]].m_Index - 1, pTileIndex[TILE_RIGHT]);
			}
			// Spread To Left
			if(!FluidHandled && pTileIndex[TILE_LEFT] == 0 && pTileIndex[TILE_BOTTOM] != 0 &&
				!GameServer()->BlockManager()->IsFluid(pTileIndex[TILE_BOTTOM]) &&
				!GameServer()->BlockManager()->IsFluid(pTileIndex[TILE_LEFT_BOTTOM]) &&
				!GameServer()->BlockManager()->IsFluid(pTileIndex[TILE_LEFT_TOP]) &&
				pTileIndex[TILE_CENTER] - 1 != CBlockManager::WATER_A - 1 && pTileIndex[TILE_CENTER] - 1 != CBlockManager::LAVA_A - 1)
			{
				FluidHandled = MoveFluid(ivec2(x - 1, y), pTiles[Index[TILE_CENTER]].m_Index - 1, pTileIndex[TILE_LEFT]);
			}
		}

		if(!FluidHandled)
		{
			// Check for correct tiles without creating another fluid block.
			int FluidTypeTop = 0;
			const bool IsFluidTop = GameServer()->BlockManager()->IsFluid(pTileIndex[TILE_TOP], &FluidTypeTop);
			if(IsFluidTop && pTileIndex[TILE_CENTER] < CBlockManager::WATER_C)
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
			const bool IsChest = str_comp(pBlockInfo->m_Functionality.m_aType, "chest") == 0;
			int NumChanged = 0;
			for(const int Tile : rArrayF)
				NumChanged += Tile != -1;
			const bool OwnsBlockTransaction = (IsChest || NumChanged > 1) && !m_BlockTransactionActive;
			if(OwnsBlockTransaction && !BeginBlockTransaction())
				continue;

			if(IsChest)
			{
				const int NewCells = pBlockInfo->m_Functionality.m_MutatedItems;
				const int TileId = y * pTmap->m_Width + x;
				if(NewCells < 0 || NewCells > NUM_MT_CELLS_CHEST_MAX ||
					!MergeChestMutation(TileId, Positions, rArrayF, NewCells))
				{
					// Do not turn the tiles into a merged chest if doing so could
					// discard a logical cell from an existing save or registry.
					if(m_BlockTransactionActive)
						RollbackBlockTransaction();
					continue;
				}
			}

			bool MutationApplied = true;
			for(int e = 0; e < NUM_TILE_POS; e++)
			{
				if(rArrayF[e] == -1)
					continue;
				if(!ModifTile(Positions[e], rArrayF[e]))
				{
					MutationApplied = false;
					break;
				}
			}
			if(!MutationApplied)
			{
				if(m_BlockTransactionActive)
					RollbackBlockTransaction();
				continue;
			}
			if(OwnsBlockTransaction)
				CommitBlockTransaction();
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

			// Ignite and consume the coal as one transaction. In particular, a
			// refused coal destruction must restore both the oven and the coal.
			const bool OwnsBlockTransaction = !m_BlockTransactionActive;
			if(OwnsBlockTransaction && !BeginBlockTransaction())
				return;
			if(!ModifTile(ivec2(x, y), CBlockManager::OVEN_ON))
			{
				if(OwnsBlockTransaction)
					RollbackBlockTransaction();
				return;
			}
			if(!OnPlayerDestroyBlock(-1, TilePos)) // world action, no owner
			{
				if(OwnsBlockTransaction)
					RollbackBlockTransaction();
				return;
			}
			if(OwnsBlockTransaction)
				CommitBlockTransaction();
		}
	}

	// Gravity
	if(pBlockInfo->m_Gravity && (pTileIndex[TILE_BOTTOM] == 0 || GameServer()->BlockManager()->IsFluid(pTileIndex[TILE_BOTTOM])))
	{
		const bool OwnsBlockTransaction = !m_BlockTransactionActive;
		if(OwnsBlockTransaction && !BeginBlockTransaction())
			return;
		if(!ModifTile(ivec2(x, y + 1), pTileIndex[TILE_CENTER], pTiles[Index[TILE_CENTER]].m_Reserved) ||
			!ModifTile(ivec2(x, y), 0))
		{
			if(m_BlockTransactionActive)
				RollbackBlockTransaction();
			return;
		}
		if(OwnsBlockTransaction)
			CommitBlockTransaction();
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
	if(pTileIndex[TILE_CENTER] != CBlockManager::OVEN_ON)
		return;

	// Several players can have overlapping scan areas in one world tick. Read
	// the live tiles as well as the snapshot so a second scan cannot drop the
	// same cooked stack twice after the first scan cleared the input block.
	const CTile *pOven = GameServer()->Collision()->MineTeeTileAt(vec2(x * 32.0f + 16.0f, y * 32.0f + 16.0f));
	const CTile *pInput = GameServer()->Collision()->MineTeeTileAt(vec2(x * 32.0f + 16.0f, (y - 1) * 32.0f + 16.0f));
	if(!pOven || pOven->m_Index != CBlockManager::OVEN_ON || !pInput || pInput->m_Index != pTileIndex[TILE_TOP])
		return;

	const CBlockManager::CBlockInfo *pCookedBlock = GameServer()->BlockManager()->GetBlockInfo(pInput->m_Index);
	if(!pCookedBlock || !pCookedBlock->HasValidCookOutput())
		return;
	for(const auto &Cook : pCookedBlock->m_vOnCook)
	{
		if(!IsValidBlockDrop(Cook.first, Cook.second))
			return;
	}

	const vec2 DropPos(x * 32.0f + 8.0f, (y - 1) * 32.0f + 8.0f);
	CMineteeItem *apCreated[CBlockManager::MAX_BLOCKS] = {};
	int NumCreated = 0;
	auto RollbackDrops = [this, &apCreated, &NumCreated]() {
		for(int Created = 0; Created < NumCreated; ++Created)
			DeleteItemDrop(apCreated[Created]);
	};
	for(const auto &Cook : pCookedBlock->m_vOnCook)
	{
		// HasValidCookOutput has already validated the complete recipe. Keep a
		// defensive failure here rather than skipping an entry if the data changes.
		if(Cook.first <= 0 || Cook.first >= CBlockManager::MAX_BLOCKS || Cook.second == 0)
		{
			RollbackDrops();
			return;
		}
		if(NumCreated >= CBlockManager::MAX_BLOCKS)
		{
			RollbackDrops();
			return;
		}
		CMineteeItem *pItem = CreateItemDrop(CMineteeItem::MTITEM_BLOCK, Cook.first, Cook.second, DropPos, -1, false);
		if(!pItem)
		{
			// The input is consumed only after every configured output exists.
			// Roll back earlier outputs if a later drop cannot be represented.
			RollbackDrops();
			return;
		}
		apCreated[NumCreated++] = pItem;
	}

	if(!ModifTile(ivec2(x, y - 1), 0))
	{
		// ModifTile can refuse protected spawn tiles or a missing layer. Do not
		// leave outputs behind while the input remains available for another cook.
		RollbackDrops();
		return;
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

	CPlayer *pPlayer = pChr->GetPlayer();
	if(pPlayer->IsBot() && pPlayer->GetBotType() != BOT_BOSS)
	{
		switch(pPlayer->GetBotType())
		{
		case BOT_ANIMAL:
			pChr->SetHealth(5);
			break;
		case BOT_MONSTER:
			switch(pPlayer->GetBotSubType())
			{
			case BOT_MONSTER_TEEPER:
				pChr->SetHealth(10);
				pPlayer->m_aInventory[0] = {(unsigned char)(NUM_WEAPONS + CBlockManager::TNT), 1};
				break;
			case BOT_MONSTER_ZOMBITEE:
			case BOT_MONSTER_EYE:
				pChr->SetHealth(15);
				pPlayer->m_aInventory[0] = {(unsigned char)(WEAPON_HAMMER + 1), 255};
				break;
			case BOT_MONSTER_SKELETEE:
				pChr->SetHealth(20);
				pPlayer->m_aInventory[0] = {(unsigned char)(WEAPON_GRENADE + 1), 255};
				pChr->GiveWeapon(WEAPON_GRENADE);
				break;
			default:
				break;
			}
			break;
		case BOT_PET:
			pChr->SetHealth(5);
			pPlayer->m_aInventory[0] = {(unsigned char)(WEAPON_HAMMER + 1), 255};
			break;
		default:
			break;
		}
	}
	else if(!pPlayer->IsBot())
	{
		// MineTee handed out the pickaxe as a 255 stack and a torch (original
		// OnCharacterSpawn:551-559); the port numbers weapon cell items like the
		// original protocol, so cell 0 stays visible on the hotbar.
		if(pPlayer->m_aInventory[0].m_ItemId == 0)
			pPlayer->m_aInventory[0] = {(unsigned char)(WEAPON_HAMMER + 1), 255};
		if(pPlayer->m_aInventory[1].m_ItemId == 0)
			pPlayer->m_aInventory[1] = {(unsigned char)(NUM_WEAPONS + CBlockManager::TORCH), 1};
	}
	pChr->SetInventoryItem(0);
	pChr->SyncMineTeeInventoryWeapon();
}

int CGameControllerMineTee::OnCharacterDeath(class CCharacter *pVictim, class CPlayer *pKiller, int Weapon)
{
	// MineTee: an animal death leaves its produce behind and is not a real kill
	CPlayer *pVictimPlayer = pVictim->GetPlayer();
	CMineteeItem *apCreated[NUM_MT_CELLS_HOTBAR] = {};
	int NumCreated = 0;
	auto RollbackDrops = [this, &apCreated, &NumCreated]() {
		for(int Created = 0; Created < NumCreated; ++Created)
			DeleteItemDrop(apCreated[Created]);
	};
	auto CreateDrop = [&](int Type, int Subtype, int Amount, vec2 Pos, int Owner, bool Throw) {
		if(NumCreated >= NUM_MT_CELLS_HOTBAR)
			return false;
		CMineteeItem *pItem = CreateItemDrop(Type, Subtype, Amount, Pos, Owner, Throw);
		if(!pItem)
			return false;
		apCreated[NumCreated++] = pItem;
		return true;
	};

	// MineTee: an animal death leaves its produce behind and is not a real kill
	if(pVictimPlayer->IsBot() && pVictimPlayer->GetBotType() == BOT_ANIMAL)
	{
		// A self-kill keeps the normal death result; only another killer's
		// animal death is a special, non-respawning animal event.
		if(pVictimPlayer == pKiller)
			return 1;
		switch(pVictimPlayer->GetBotSubType())
		{
		case BOT_ANIMAL_COW:
			if(!CreateDrop(CMineteeItem::MTITEM_FOOD, CMineteeItem::MTFOOD_COW, 1, pVictim->m_Pos, -1, false) ||
				!CreateDrop(CMineteeItem::MTITEM_BLOCK, CBlockManager::COW_LEATHER, 1, pVictim->m_Pos, -1, false))
				RollbackDrops();
			break;
		case BOT_ANIMAL_PIG:
			if(!CreateDrop(CMineteeItem::MTITEM_FOOD, CMineteeItem::MTFOOD_PIG, 1, pVictim->m_Pos, -1, false))
				RollbackDrops();
			break;
		default:
			break;
		}
		return 0;
	}

	// MineTee B8: the dune boss death ends the fight, no respawn before the
	// next map load; the original posts no chat line, the client kill feed
	// (victim=BOSS, killer=attacker) is the death announcement
	if(pVictimPlayer->IsBot() && pVictimPlayer->GetBotType() == BOT_BOSS)
	{
		m_BossEverSpawned = true;
		IGameController::OnCharacterDeath(pVictim, pKiller, Weapon);
		return 1;
	}

	if(pVictimPlayer->IsBot() && pVictimPlayer->GetBotType() == BOT_MONSTER)
	{
		IGameController::OnCharacterDeath(pVictim, pKiller, Weapon);
		switch(pVictimPlayer->GetBotSubType())
		{
		case BOT_MONSTER_TEEPER:
			if(!CreateDrop(CMineteeItem::MTITEM_BLOCK, CBlockManager::GUNPOWDER, 1, pVictim->m_Pos, -1, false))
				RollbackDrops();
			break;
		case BOT_MONSTER_SKELETEE:
			if(!CreateDrop(CMineteeItem::MTITEM_BLOCK, CBlockManager::BONE, 1, pVictim->m_Pos, -1, false))
				RollbackDrops();
			break;
		default:
			break;
		}
		return 0;
	}

	IGameController::OnCharacterDeath(pVictim, pKiller, Weapon);

	// MineTee drops the nine fast-bar cells on a player-caused death. The port
	// keeps those cells in the session inventory, so create the complete drop set
	// before clearing any stack. A failed drop rolls back the set and leaves the
	// entire inventory unchanged; otherwise respawning would duplicate items.
	if(pVictimPlayer != pKiller && Weapon > WEAPON_WORLD)
	{
		int aDroppedCells[NUM_MT_CELLS_HOTBAR] = {};
		int NumDroppedCells = 0;
		for(int Cell = 0; Cell < NUM_MT_CELLS_HOTBAR; ++Cell)
		{
			const CCellData &InventoryCell = pVictimPlayer->m_aInventory[Cell];
			if(InventoryCell.m_ItemId == 0 || IsWeaponCell(InventoryCell.m_ItemId) ||
				!IsBlockCell(InventoryCell.m_ItemId) || InventoryCell.m_Amount == 0)
				continue;
			if(!CreateDrop(CMineteeItem::MTITEM_DROPITEM, InventoryCell.m_ItemId,
				   InventoryCell.m_Amount, pVictim->m_Pos - vec2(0.0f, 18.0f),
				   pVictimPlayer->GetCID(), true))
			{
				RollbackDrops();
				return 1;
			}
			aDroppedCells[NumDroppedCells++] = Cell;
		}
		for(int Dropped = 0; Dropped < NumDroppedCells; ++Dropped)
			pVictimPlayer->m_aInventory[aDroppedCells[Dropped]] = {};
	}
	return 1;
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

	// Real players always use the saved world spawn. Bots keep their own
	// randomized spawn rules in CanSpawnBot.
	if((m_MapSpawn.x != 0.0f || m_MapSpawn.y != 0.0f) &&
		!GameServer()->Collision()->CheckPoint(m_MapSpawn))
	{
		*pOutPos = m_MapSpawn;
		return true;
	}

	CSpawnEval Eval;
	GenerateRandomSpawn(&Eval);
	if(Eval.m_Got && (m_MapSpawn.x != Eval.m_Pos.x || m_MapSpawn.y != Eval.m_Pos.y))
	{
		m_MapSpawn = Eval.m_Pos;
		SaveData();
	}
	*pOutPos = Eval.m_Pos;
	return Eval.m_Got;
}

// MineTee: animal bots spawn in an expanded area around real players, only
// above ground, only on dry non-fluid tiles, and (original) only during daytime
bool CGameControllerMineTee::CanSpawnBot(int Team, vec2 *pOutPos, int BotType, int BotSubType)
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

	const bool IsAnimal = BotType == BOT_ANIMAL;
	const bool IsMonster = BotType == BOT_MONSTER;
	if(!IsAnimal && !IsMonster)
		return false;
	if(!GameServer()->Layers()->MineTeeLayer())
		return IsAnimal ? CanSpawn(Team, pOutPos, -1) : false;
	if((IsAnimal && !g_Config.m_SvAnimals) || (IsMonster && !g_Config.m_SvMonsters))
		return false;

	bool IsDay = false;
	GetServerTime(&IsDay, nullptr);
	if(IsAnimal && !IsDay)
		return false;

	CSpawnEval Eval;
	const int MapW = GameServer()->Collision()->GetWidth();
	const int MapH = GameServer()->Collision()->GetHeight();
	for(int q = 0; q < g_Config.m_SvMaxClients; q++)
	{
		CPlayer *pPlayer = GameServer()->m_apPlayers[q];
		// Spawn searches are driven by real players. Fake bot slots must not
		// recursively expand the search area or keep respawning without a player.
		if(!pPlayer || pPlayer->IsBot())
			continue;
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
		if(IsAnimal && m_pNoise->Noise((float)MapPos.x * Frequency, (float)MapPos.y * Frequency) < 0.3f)
		{
			Eval.m_Got = false;
			continue;
		}

		// Keep other tees out of the spawn tile without excluding the whole search
		// area around the real player that drives this spawn search.
		CEntity *apEnts[8];
		if(GameServer()->m_World.FindEntities(P, 64.0f, apEnts, 8, CGameWorld::ENTTYPE_CHARACTER))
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

	if(IsMonster && BotSubType == BOT_MONSTER_EYE)
	{
		const int EyeSpawnLevel = PercOf(TUNNEL_LEVEL, MapH);
		if(Eval.m_Got && Eval.m_Pos.y < EyeSpawnLevel)
			Eval.m_Got = false;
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
	SaveData();
}

void CGameControllerMineTee::GenerateRandomSpawn(CSpawnEval *pEval)
{
	const int MapWidth = GameServer()->Collision()->GetWidth();
	if(MapWidth <= 0)
	{
		pEval->m_Got = false;
		return;
	}
	const int StartColumn = (int)((((int64_t)Config()->m_SvMapGenerationSeed * 1103515245 + 12345) % MapWidth + MapWidth) % MapWidth);
	bool Found = false;
	vec2 P(0.0f, 0.0f);
	int Attempts = 0;
	do
	{
		++Attempts;
		Found = false;
		P = vec2((StartColumn + Attempts - 1) % MapWidth, 0);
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
		// The game-layer mirror can be stale after a map reload. Fall back to a
		// direct MineTee-layer scan for a non-fluid block with air above it.
		const int Width = GameServer()->Collision()->GetWidth();
		const int Height = GameServer()->Collision()->GetHeight();
		for(int X = 1; X < Width - 1 && !Found; ++X)
		{
			for(int Y = 1; Y < Height - 1; ++Y)
			{
				const int Current = GameServer()->Collision()->MineTeeTileIndexAt(vec2(X * 32.0f + 16.0f, Y * 32.0f + 16.0f));
				const int Above = GameServer()->Collision()->MineTeeTileIndexAt(vec2(X * 32.0f + 16.0f, (Y - 1) * 32.0f + 16.0f));
				if(Current > 0 && Above == 0 && !GameServer()->BlockManager()->IsFluid(Current))
				{
					P = vec2(X * 32.0f + 16.0f, Y * 32.0f - 8.0f);
					Found = true;
					break;
				}
			}
		}
	}

	if(!Found)
	{
		// CanSpawn also calls this function directly. Create the same minimal
		// fallback platform here so real players and bots can both spawn.
		const int Width = GameServer()->Collision()->GetWidth();
		const int Height = GameServer()->Collision()->GetHeight();
		if(Width >= 3 && Height >= 3)
		{
			const int SpawnX = Width / 2;
			const int PlatformY = Height - 2;
			for(int Offset = -1; Offset <= 1; ++Offset)
			{
				GameServer()->Collision()->ModifTile(ivec2(SpawnX + Offset, PlatformY),
					GameServer()->Layers()->MineTeeGroupIndex(), GameServer()->Layers()->MineTeeLayerIndex(),
					CBlockManager::STONE, 0, 20, false, true, nullptr);
			}
			P = vec2(SpawnX * 32.0f + 16.0f, (PlatformY - 1) * 32.0f + 16.0f);
			Found = true;
			const bool MapSaved = GameServer()->SaveMap();
			const bool WorldSaved = SaveData();
			dbg_msg("minetee", "created fallback spawn platform at (%d,%d), map saved=%d world saved=%d",
				SpawnX, PlatformY, MapSaved, WorldSaved);
		}
	}

	if(!Found)
	{
		// MineTee kept searching here forever, which hangs the server on a map without dry ground
		int NumBlocks = 0;
		int NumFluid = 0;
		const int Width = GameServer()->Collision()->GetWidth();
		const int Height = GameServer()->Collision()->GetHeight();
		for(int Y = 0; Y < Height; ++Y)
		{
			for(int X = 0; X < Width; ++X)
			{
				const int Current = GameServer()->Collision()->MineTeeTileIndexAt(vec2(X * 32.0f + 16.0f, Y * 32.0f + 16.0f));
				if(Current > 0)
				{
					++NumBlocks;
					NumFluid += GameServer()->BlockManager()->IsFluid(Current) ? 1 : 0;
				}
			}
		}
		dbg_msg("minetee", "gave up finding a world spawn after %d columns (map=%dx%d blocks=%d fluid=%d)", Attempts, Width, Height, NumBlocks, NumFluid);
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
	const bool OwnsBlockTransaction = !m_BlockTransactionActive;
	if(OwnsBlockTransaction && !BeginBlockTransaction())
		return;
	auto FailTree = [&]() {
		if(m_BlockTransactionActive)
			RollbackBlockTransaction();
	};

	// plant the tree \o/
	int TreeHeight = m_pNoise->Perlin()->GetURandom(4, 5);
	for(int h = 0; h <= TreeHeight; h++)
	{
		if(!ModifTile(ivec2(Pos.x, Pos.y - h), CBlockManager::WOOD_BROWN))
		{
			FailTree();
			return;
		}
	}

	// add the leafs
	for(int l = 0; l <= TreeHeight / 2.5f; l++)
	{
		if(!ModifTile(ivec2(Pos.x, Pos.y - TreeHeight - l), CBlockManager::LEAFS))
		{
			FailTree();
			return;
		}
	}

	int TreeWidth = TreeHeight / 1.2f;
	if(!(TreeWidth % 2)) // odd numbers please
		TreeWidth++;
	for(int h = 0; h <= TreeHeight / 2; h++)
	{
		for(int w = 0; w < TreeWidth; w++)
		{
			if(GameServer()->Collision()->MineTeeTileIndexAt(vec2((Pos.x - (w - (TreeWidth / 2))) * 32, (Pos.y - (TreeHeight - (TreeHeight / 2.5f) + h)) * 32)) != CBlockManager::AIR)
				continue;

			if(!ModifTile(ivec2(Pos.x - (w - (TreeWidth / 2)), Pos.y - (TreeHeight - (TreeHeight / 2.5f) + h)), CBlockManager::LEAFS))
			{
				FailTree();
				return;
			}
		}
	}
	if(OwnsBlockTransaction)
		CommitBlockTransaction();
}

void CGameControllerMineTee::GenerateTreeAt(int TileX, int TileY)
{
	GenerateTree(ivec2(TileX, TileY));
}

bool CGameControllerMineTee::CheckBlockPosition(ivec2 MapPos)
{
	const CMapItemLayerTilemap *pTmap = GameServer()->Layers()->MineTeeLayer();
	if(!pTmap || pTmap->m_Width <= 0 || pTmap->m_Height <= 0)
		return false;

	// Inside
	if(MapPos.x <= 1 || MapPos.x >= pTmap->m_Width - 2 || MapPos.y <= 0 || MapPos.y >= pTmap->m_Height - 2)
		return false;

	// Protect Map Spawn
	const ivec2 MapSpawn = ivec2(m_MapSpawn.x / 32, m_MapSpawn.y / 32);

	if(MapPos.x >= MapSpawn.x - 30 && MapPos.x <= MapSpawn.x + 30 && MapPos.y <= MapSpawn.y + 30)
		return false;

	return true;
}

bool CGameControllerMineTee::ModifTile(ivec2 MapPos, int TileIndex, int Reserved)
{
	if(!CheckBlockPosition(MapPos))
		return false;

	if(Reserved == -1)
	{
		const CBlockManager::CBlockInfo *pBlockInfo = GameServer()->BlockManager()->GetBlockInfo(TileIndex);
		Reserved = pBlockInfo ? pBlockInfo->m_Health : 1;
	}

	if(m_TestTileFailure)
	{
		m_TestTileFailure = false;
		return false;
	}
	if(!GameServer()->Collision()->ModifTile(MapPos, GameServer()->Layers()->MineTeeGroupIndex(), GameServer()->Layers()->MineTeeLayerIndex(), TileIndex, 0, Reserved))
		return false;
	GameServer()->SendTileModif(-1, MapPos, GameServer()->Layers()->MineTeeGroupIndex(), GameServer()->Layers()->MineTeeLayerIndex(), TileIndex, 0, Reserved);
	return true;
}

void CGameControllerMineTee::EnvironTickAt(int TileX, int TileY)
{
	CMapItemLayerTilemap *pTmap = GameServer()->Layers()->MineTeeLayer();
	if(!pTmap || pTmap->m_Width <= 0 || pTmap->m_Height <= 0 || TileX <= 0 || TileY <= 0 ||
		TileX >= pTmap->m_Width - 1 || TileY >= pTmap->m_Height - 1 ||
		(size_t)pTmap->m_Width > std::numeric_limits<size_t>::max() / (size_t)pTmap->m_Height)
		return;
	CTile *pTiles = static_cast<CTile *>(GameServer()->Layers()->Map()->GetData(pTmap->m_Data));
	if(!pTiles)
		return;
	const size_t TileCount = (size_t)pTmap->m_Width * (size_t)pTmap->m_Height;
	std::vector<CTile> TempTiles(TileCount);
	mem_copy(TempTiles.data(), pTiles, TileCount * sizeof(CTile));
	const int Index[NUM_TILE_POS] = {TileY * pTmap->m_Width + TileX, (TileY - 1) * pTmap->m_Width + (TileX - 1),
		(TileY - 1) * pTmap->m_Width + TileX, (TileY - 1) * pTmap->m_Width + (TileX + 1), TileY * pTmap->m_Width + (TileX - 1),
		TileY * pTmap->m_Width + (TileX + 1), (TileY + 1) * pTmap->m_Width + (TileX - 1), (TileY + 1) * pTmap->m_Width + TileX,
		(TileY + 1) * pTmap->m_Width + (TileX + 1)};
	int TileIndex[NUM_TILE_POS];
	for(int Pos = 0; Pos < NUM_TILE_POS; ++Pos)
		TileIndex[Pos] = TempTiles[Index[Pos]].m_Index;
	const CBlockManager::CBlockInfo *pBlockInfo = GameServer()->BlockManager()->GetBlockInfo(TileIndex[TILE_CENTER]);
	if(pBlockInfo)
		EnvirionmentTick(TempTiles.data(), TileIndex, TileX, TileY, pBlockInfo);
}

bool CGameControllerMineTee::OnPlayerDestroyBlock(int ClientID, ivec2 TilePos)
{
	const int Width = GameServer()->Collision()->GetWidth();
	const int Height = GameServer()->Collision()->GetHeight();
	if(TilePos.x < 0 || TilePos.y < 0 || TilePos.x >= Width || TilePos.y >= Height)
		return false;
	const vec2 WorldTilePos = vec2(TilePos.x * 32.0f + 16.0f, TilePos.y * 32.0f + 16.0f);
	CTile *pTile = GameServer()->Collision()->MineTeeTileAt(WorldTilePos);
	if(!pTile || pTile->m_Index == CBlockManager::AIR)
		return false;

	const int TileIndex = pTile->m_Index;
	const CBlockManager::CBlockInfo *pBlockInfo = GameServer()->BlockManager()->GetBlockInfo(TileIndex);
	if(!pBlockInfo)
		return false;

	// Validate the complete break table before creating even the first chest or
	// block drop. A malformed mixed recipe must leave the source untouched.
	if(!pBlockInfo->m_Explode && TileIndex > 0)
	{
		if(!pBlockInfo->HasValidBreakOutput())
			return false;
		if(!pBlockInfo->m_vOnBreak.empty())
		{
			for(const auto &Break : pBlockInfo->m_vOnBreak)
			{
				if(Break.first != 0 && !IsValidBlockDrop(Break.first, Break.second))
					return false;
			}
		}
		else if(!IsValidBlockDrop(TileIndex, 1))
			return false;
	}

	const bool IsChest = str_comp(pBlockInfo->m_Functionality.m_aType, "chest") == 0;
	const bool IsSign = str_comp(pBlockInfo->m_Functionality.m_aType, "sign") == 0;

	// keep the "world" client id of the MineTee ticks from leaking into player code
	const int Owner = (ClientID >= 0 && ClientID < MAX_CLIENTS) ? ClientID : -1;
	const int TileId = TilePos.y * Width + TilePos.x;

	// Resolve the canonical record before removing anything. A merged chest can
	// be broken through either alias, but its contents must spill exactly once.
	// Create every required drop before changing the tile or registries. If any
	// drop or the tile update fails, roll the new entities back and leave the
	// source chest and block intact.
	const int CanonicalChest = IsChest ? CanonicalChestTile(TileId) : -1;
	CMineteeItem *apCreated[NUM_MT_CELLS_CHEST_MAX + CBlockManager::MAX_BLOCKS] = {};
	int NumCreated = 0;
	auto RollbackDrops = [this, &apCreated, &NumCreated]() {
		for(int Created = 0; Created < NumCreated; ++Created)
			DeleteItemDrop(apCreated[Created]);
	};
	auto CreateDrop = [&](int Type, int Subtype, int Amount, vec2 Pos, int DropOwner, bool Throw) {
		if(NumCreated >= (int)(sizeof(apCreated) / sizeof(apCreated[0])))
			return false;
		CMineteeItem *pItem = CreateItemDrop(Type, Subtype, Amount, Pos, DropOwner, Throw);
		if(!pItem)
			return false;
		apCreated[NumCreated++] = pItem;
		return true;
	};
	const bool OwnsBlockTransaction = !m_BlockTransactionActive;
	if(OwnsBlockTransaction && !BeginBlockTransaction())
		return false;
	auto FailDestroy = [&]() {
		RollbackDrops();
		if(OwnsBlockTransaction)
			RollbackBlockTransaction();
		return false;
	};
	if(IsChest && CanonicalChest >= 0)
	{
		const auto It = m_lpChests.find(CanonicalChest);
		if(It != m_lpChests.end() && It->second.m_NumItems > NUM_MT_CELLS_CHEST_MAX)
			return FailDestroy();
		if(It != m_lpChests.end())
		{
			for(unsigned Cell = 0; Cell < It->second.m_NumItems; ++Cell)
			{
				const CCellData &Stored = It->second.m_apItems[Cell];
				if(Stored.m_ItemId == 0 || Stored.m_Amount == 0)
					continue;
				if(!CreateDrop(CMineteeItem::MTITEM_DROPITEM, Stored.m_ItemId, Stored.m_Amount,
					   WorldTilePos - vec2(0.0f, 18.0f), Owner, true))
					return FailDestroy();
			}
		}
	}

	if(!pBlockInfo->m_Explode && TileIndex > 0)
	{
		if(!pBlockInfo->m_vOnBreak.empty())
		{
			for(const auto &Break : pBlockInfo->m_vOnBreak)
			{
				if(Break.first <= 0 || Break.second == 0)
					continue;
				const auto Probability = pBlockInfo->m_vProbabilityOnBreak.find(Break.first);
				if(Probability != pBlockInfo->m_vProbabilityOnBreak.end() && Probability->second > 0 &&
					rand() % Probability->second != 0)
					continue;
				if(!CreateDrop(CMineteeItem::MTITEM_BLOCK, Break.first, Break.second,
					   WorldTilePos - vec2(8.0f, 8.0f), -1, false))
					return FailDestroy();
			}
		}
		else if(!CreateDrop(CMineteeItem::MTITEM_BLOCK, TileIndex, 1,
				 WorldTilePos - vec2(8.0f, 8.0f), -1, false))
			return FailDestroy();
	}

	if(!ModifTile(TilePos, 0, 0))
		return FailDestroy();

	if(TileId >= 0 && TileId < (int)m_vBlockHp.size())
		m_vBlockHp[TileId] = 0;
	if(IsSign)
		m_lpSigns.erase(TileId);
	if(IsChest)
	{
		std::vector<int> AliasesToErase;
		for(const auto &Alias : m_ChestAliases)
		{
			if(Alias.first == TileId || Alias.second == CanonicalChest ||
				(CanonicalChest >= 0 && CanonicalChestTile(Alias.first) == CanonicalChest))
				AliasesToErase.push_back(Alias.first);
		}
		for(const int Alias : AliasesToErase)
			m_ChestAliases.erase(Alias);
		if(CanonicalChest >= 0)
			m_lpChests.erase(CanonicalChest);
		else
		{
			m_lpChests.erase(TileId);
			m_ChestAliases.erase(TileId);
		}
	}

	if(pBlockInfo->m_Explode)
	{
		if(!GameServer()->CreateExplosion(WorldTilePos, Owner, TileIndex + NUM_WEAPONS, false, -1))
			return FailDestroy();
		GameServer()->CreateSound(WorldTilePos, SOUND_GRENADE_EXPLODE);
	}

	// MineTee played its own destroy-block sound here, DDNet has the hammer hit
	GameServer()->CreateSound(WorldTilePos, SOUND_HAMMER_HIT);
	if(OwnsBlockTransaction)
		CommitBlockTransaction();
	return true;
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
	GameServer()->Collision()->UpdateLayerLights(StartX * 32.0f, StartY * 32.0f, EndX * 32.0f, EndY * 32.0f, LightLevel, nullptr);
}

bool CGameControllerMineTee::SetHotbarItem(int ClientID, int Slot, int BlockId, unsigned char Amount)
{
	if(Slot < 0 || Slot >= NUM_ACTIVE_BLOCKS || ClientID < 0 || ClientID >= MAX_CLIENTS ||
		!IsValidBlockDrop(BlockId, Amount))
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
	CCharacter *pChr = pPlayer->GetCharacter();
	const int Active = pChr ? pChr->ActiveInventoryItem() : -1;
	auto Consume = [&](int Index) {
		CCellData &Cell = pPlayer->m_aInventory[Index];
		if(Cell.m_ItemId != (unsigned char)CellItemId || Cell.m_Amount == 0)
			return false;
		--Cell.m_Amount;
		if(Cell.m_Amount == 0)
			Cell.m_ItemId = 0;
		if(pChr)
			pChr->SyncMineTeeInventoryWeapon();
		SyncInventoryCells();
		return true;
	};
	// Spend the selected stack first so the snapshot ammo and the inventory
	// cannot drift when the same tool occupies several cells.
	if(Active >= 0 && Active < NUM_MT_CELLS_HOTBAR && Consume(Active))
		return true;
	// The tool can be moved to any inventory cell by the window.
	for(int Index = 0; Index < NUM_MT_CELLS_INVENTORY; ++Index)
	{
		if(Index != Active && Consume(Index))
			return true;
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

void CGameControllerMineTee::SetNextTileFailure(int ClientID, ivec2 TilePos, int ActiveBlock)
{
	m_TestPutClient = ClientID;
	m_TestPutPos = TilePos;
	m_TestPutActiveBlock = ActiveBlock;
}

bool CGameControllerMineTee::SetCookFailure(int BlockId)
{
	CBlockManager::CBlockInfo *pBlockInfo = GameServer()->BlockManager()->GetBlockInfo(BlockId);
	if(!pBlockInfo || BlockId <= 0 || pBlockInfo->m_vOnCook.empty() || m_TestCookBlock >= 0)
		return false;

	m_TestCookBlock = BlockId;
	m_TestCookBackup = pBlockInfo->m_vOnCook;
	// std::map orders this after every real block id. The recipe therefore has
	// a valid first output followed by a malformed later output.
	pBlockInfo->m_vOnCook[CBlockManager::MAX_BLOCKS] = 1;
	return true;
}

void CGameControllerMineTee::RestoreCookFailure()
{
	if(m_TestCookBlock < 0)
		return;
	CBlockManager::CBlockInfo *pBlockInfo = GameServer()->BlockManager()->GetBlockInfo(m_TestCookBlock);
	if(pBlockInfo)
		pBlockInfo->m_vOnCook = m_TestCookBackup;
	m_TestCookBackup.clear();
	m_TestCookBlock = -1;
}

void CGameControllerMineTee::CookNow()
{
	// The regular world tick owns the scan and its real-player area checks.
	// Make that pass due instead of duplicating the world iteration here.
	m_TimeCook = Server()->Tick() - Server()->TickSpeed() * 5;
}

CMineteeItem *CGameControllerMineTee::CreateItemDrop(int Type, int Subtype, int Amount, vec2 Pos, int Owner, bool Throw)
{
	if(Amount <= 0 || Amount > 255 || Owner < -1 || Owner >= MAX_CLIENTS)
		return nullptr;
	if(Type == CMineteeItem::MTITEM_BLOCK)
	{
		if(!IsValidBlockId(Subtype) || Subtype >= CBlockManager::MAX_BLOCKS)
			return nullptr;
	}
	else if(Type == CMineteeItem::MTITEM_DROPITEM)
	{
		if(Subtype <= 0 || Subtype > 255)
			return nullptr;
	}
	else if(Type == CMineteeItem::MTITEM_FOOD)
	{
		if(Subtype != CMineteeItem::MTFOOD_COW && Subtype != CMineteeItem::MTFOOD_PIG)
			return nullptr;
	}
	else
		return nullptr;

	if(m_TestDropFailureAfter == 0)
		return nullptr;
	if(m_TestDropFailureAfter > 0)
		--m_TestDropFailureAfter;

	CMineteeItem *pItem = new CMineteeItem(&GameServer()->m_World, Type, Subtype, Amount);
	if(!pItem)
		return nullptr;
	pItem->m_Pos = Pos;
	pItem->m_Owner = Owner;
	if(Throw)
	{
		// Match the source's sideways throw so a dropped stack does not land on
		// the thrower and get picked up again immediately.
		pItem->m_Vel = vec2(((rand() % 2 == 0) ? 1.0f : -1.0f) * (rand() % 10), -5.0f);
	}
	if(m_BlockTransactionActive)
		m_vTransactionDrops.push_back(pItem);
	return pItem;
}

void CGameControllerMineTee::DeleteItemDrop(CMineteeItem *pItem)
{
	if(!pItem)
		return;
	const auto It = std::find(m_vTransactionDrops.begin(), m_vTransactionDrops.end(), pItem);
	if(It != m_vTransactionDrops.end())
		m_vTransactionDrops.erase(It);
	delete pItem;
}

bool CGameControllerMineTee::BeginBlockTransaction()
{
	if(m_BlockTransactionActive)
		return true;

	const int Width = GameServer()->Collision()->GetWidth();
	const int Height = GameServer()->Collision()->GetHeight();
	CTile *pMineTeeTiles = GameServer()->Collision()->MineTeeTiles();
	CMapItemLayerTilemap *pGameLayer = GameServer()->Layers()->GameLayer();
	if(Width <= 0 || Height <= 0 || !pMineTeeTiles || !pGameLayer || !GameServer()->Layers()->Map())
		return false;
	CTile *pGameTiles = static_cast<CTile *>(GameServer()->Layers()->Map()->GetData(pGameLayer->m_Data));
	if(!pGameTiles || (size_t)Width > std::numeric_limits<size_t>::max() / (size_t)Height)
		return false;
	const size_t TileCount = (size_t)Width * (size_t)Height;

	m_vMineTeeTilesBeforeDamage.resize(TileCount);
	m_vGameTilesBeforeDamage.resize(TileCount);
	mem_copy(m_vMineTeeTilesBeforeDamage.data(), pMineTeeTiles, TileCount * sizeof(CTile));
	mem_copy(m_vGameTilesBeforeDamage.data(), pGameTiles, TileCount * sizeof(CTile));
	m_vBlockHpBeforeDamage = m_vBlockHp;
	m_ChestsBeforeDamage = m_lpChests;
	m_ChestAliasesBeforeDamage = m_ChestAliases;
	m_SignsBeforeDamage = m_lpSigns;
	m_BlockDamageQueuedBeforeDamage = m_BlockDamageQueued;
	m_vBlockDamagePosBeforeDamage = m_vBlockDamagePos;
	m_BlockDamageClientIDBeforeDamage = m_BlockDamageClientID;
	m_BlockDamageWeaponBeforeDamage = m_BlockDamageWeapon;
	m_BlockDamageAmountBeforeDamage = m_BlockDamageAmount;
	m_vTransactionDrops.clear();
	m_BlockTransactionActive = true;
	return true;
}

void CGameControllerMineTee::CommitBlockTransaction()
{
	if(!m_BlockTransactionActive)
		return;
	m_BlockTransactionActive = false;
	m_vMineTeeTilesBeforeDamage.clear();
	m_vGameTilesBeforeDamage.clear();
	m_vBlockHpBeforeDamage.clear();
	m_ChestsBeforeDamage.clear();
	m_ChestAliasesBeforeDamage.clear();
	m_SignsBeforeDamage.clear();
	m_vTransactionDrops.clear();
}

void CGameControllerMineTee::RollbackBlockTransaction()
{
	if(!m_BlockTransactionActive)
		return;

	const int Width = GameServer()->Collision()->GetWidth();
	const int Height = GameServer()->Collision()->GetHeight();
	CTile *pMineTeeTiles = GameServer()->Collision()->MineTeeTiles();
	CMapItemLayerTilemap *pGameLayer = GameServer()->Layers()->GameLayer();
	CTile *pGameTiles = pGameLayer ? static_cast<CTile *>(GameServer()->Layers()->Map()->GetData(pGameLayer->m_Data)) : nullptr;
	if(Width > 0 && Height > 0 && pMineTeeTiles && pGameTiles &&
		m_vMineTeeTilesBeforeDamage.size() == (size_t)Width * (size_t)Height &&
		m_vGameTilesBeforeDamage.size() == (size_t)Width * (size_t)Height)
	{
		const size_t TileCount = (size_t)Width * (size_t)Height;
		// RegenerateSkip can change neighbouring skip runs. Broadcast every
		// differing tile before restoring the exact pre-transaction bytes.
		for(size_t Tile = 0; Tile < TileCount; ++Tile)
		{
			if(mem_comp(&pMineTeeTiles[Tile], &m_vMineTeeTilesBeforeDamage[Tile], sizeof(CTile)) == 0)
				continue;
			const CTile &OldTile = m_vMineTeeTilesBeforeDamage[Tile];
			const ivec2 Pos((int)(Tile % (size_t)Width), (int)(Tile / (size_t)Width));
			GameServer()->SendTileModif(-1, Pos, GameServer()->Layers()->MineTeeGroupIndex(),
				GameServer()->Layers()->MineTeeLayerIndex(), OldTile.m_Index, OldTile.m_Flags, OldTile.m_Reserved);
		}
		mem_copy(pMineTeeTiles, m_vMineTeeTilesBeforeDamage.data(), TileCount * sizeof(CTile));
		mem_copy(pGameTiles, m_vGameTilesBeforeDamage.data(), TileCount * sizeof(CTile));
	}

	m_vBlockHp = m_vBlockHpBeforeDamage;
	m_lpChests = m_ChestsBeforeDamage;
	m_ChestAliases = m_ChestAliasesBeforeDamage;
	m_lpSigns = m_SignsBeforeDamage;
	m_BlockDamageQueued = m_BlockDamageQueuedBeforeDamage;
	m_vBlockDamagePos = m_vBlockDamagePosBeforeDamage;
	m_BlockDamageClientID = m_BlockDamageClientIDBeforeDamage;
	m_BlockDamageWeapon = m_BlockDamageWeaponBeforeDamage;
	m_BlockDamageAmount = m_BlockDamageAmountBeforeDamage;
	for(CMineteeItem *pItem : m_vTransactionDrops)
		delete pItem;

	m_BlockTransactionActive = false;
	m_vMineTeeTilesBeforeDamage.clear();
	m_vGameTilesBeforeDamage.clear();
	m_vBlockHpBeforeDamage.clear();
	m_ChestsBeforeDamage.clear();
	m_ChestAliasesBeforeDamage.clear();
	m_SignsBeforeDamage.clear();
	m_vTransactionDrops.clear();
}

bool CGameControllerMineTee::CreateChestSingle(int ClientID, ivec2 TilePos, int NumItems, const CCellData *pCellData)
{
	const int Width = GameServer()->Collision()->GetWidth();
	const int Height = GameServer()->Collision()->GetHeight();
	if(Width <= 0 || Height <= 0 || TilePos.x < 0 || TilePos.y < 0 ||
		TilePos.x >= Width || TilePos.y >= Height ||
		NumItems < 0 || NumItems > NUM_MT_CELLS_CHEST_MAX)
		return false;
	const int64_t TileId64 = (int64_t)TilePos.y * Width + TilePos.x;
	if(TileId64 < 0 || TileId64 > std::numeric_limits<int>::max())
		return false;
	const int TileId = (int)TileId64;
	// A loaded save, including an alias for a merged chest, wins over map loot.
	if(m_lpChests.count(TileId) != 0 || m_ChestAliases.count(TileId) != 0)
		return false;

	CChest Chest;
	Chest.m_NumItems = (unsigned)NumItems;
	if(pCellData)
	{
		for(int Cell = 0; Cell < NumItems; ++Cell)
			Chest.m_apItems[Cell] = pCellData[Cell];
	}
	char aIdent[MINETEE_IDENT_SIZE] = {0};
	ClientIdentity(GameServer(), ClientID, aIdent, sizeof(aIdent));
	str_copy(Chest.m_aOwner, aIdent, sizeof(Chest.m_aOwner));
	return m_lpChests.emplace(TileId, Chest).second;
}

bool CGameControllerMineTee::OnFunctionalBlock(int BlockID, ivec2 TilePos)
{
	if(IGameController::OnFunctionalBlock(BlockID, TilePos))
		return false;
	if(BlockID != CBlockManager::CHEST)
		return false;

	const int Width = GameServer()->Collision()->GetWidth();
	const int Height = GameServer()->Collision()->GetHeight();
	if(TilePos.x < 0 || TilePos.y < 0 || TilePos.x >= Width || TilePos.y >= Height)
		return false;
	const int TileId = TilePos.y * Width + TilePos.x;
	if(m_lpChests.count(TileId) != 0 || m_ChestAliases.count(TileId) != 0)
		return true;

	const CBlockManager::CBlockInfo *pBlockInfo = GameServer()->BlockManager()->GetBlockInfo(BlockID);
	if(!pBlockInfo)
		return false;
	const int NumItems = pBlockInfo->m_Functionality.m_NormalItems;
	if(NumItems <= 0 || NumItems > NUM_MT_CELLS_CHEST_MAX)
		return false;

	CCellData aCells[NUM_MT_CELLS_CHEST_MAX] = {};
	for(int Cell = 0; Cell < NumItems; ++Cell)
	{
		if(rand() % 10)
			continue;
		const int Amount = rand() % 125;
		if(Amount <= 0)
			continue;

		int ItemId = 0;
		// Keep the source's loot rules, but bound the retry loop and keep ids in
		// the unsigned-char cell representation. Invalid/fluid block loot is skipped.
		for(int Attempt = 0; Attempt < CBlockManager::MAX_BLOCKS * 2; ++Attempt)
		{
			const int Candidate = rand() % 255 + 1;
			if(Candidate >= NUM_WEAPONS)
			{
				const int CandidateBlock = Candidate - NUM_WEAPONS;
				const CBlockManager::CBlockInfo *pCandidate = GameServer()->BlockManager()->GetBlockInfo(CandidateBlock);
				if(!pCandidate || str_find(pCandidate->m_aName, "NOT USED") ||
					GameServer()->BlockManager()->IsFluid(CandidateBlock))
					continue;
			}
			ItemId = Candidate;
			break;
		}
		if(ItemId > 0)
			aCells[Cell] = {(unsigned char)ItemId, (unsigned char)Amount};
	}
	return CreateChestSingle(-1, TilePos, NumItems, aCells);
}

bool CGameControllerMineTee::MergeChestMutation(int TileId, const ivec2 *pPositions, const std::vector<int> &rArrayF, int NewCells)
{
	if(!pPositions || rArrayF.size() != NUM_TILE_POS || NewCells < 0 || NewCells > NUM_MT_CELLS_CHEST_MAX)
		return false;
	const int Width = GameServer()->Collision()->GetWidth();
	const int Height = GameServer()->Collision()->GetHeight();
	if(Width <= 0 || Height <= 0)
		return false;

	auto TileIdAt = [Width, Height](ivec2 Pos, int *pTileId) {
		if(Pos.x < 0 || Pos.y < 0 || Pos.x >= Width || Pos.y >= Height)
			return false;
		const int64_t TileId64 = (int64_t)Pos.y * Width + Pos.x;
		if(TileId64 > std::numeric_limits<int>::max())
			return false;
		*pTileId = (int)TileId64;
		return true;
	};
	auto IsChestBlock = [this](int BlockId) {
		const CBlockManager::CBlockInfo *pInfo = GameServer()->BlockManager()->GetBlockInfo(BlockId);
		return pInfo && str_comp(pInfo->m_Functionality.m_aType, "chest") == 0;
	};
	auto ChestAfterMutation = [&](int WantedTileId) {
		for(int Index = 0; Index < NUM_TILE_POS; ++Index)
		{
			int PositionTileId = -1;
			if(!TileIdAt(pPositions[Index], &PositionTileId) || PositionTileId != WantedTileId)
				continue;
			if(rArrayF[Index] >= 0)
				return IsChestBlock(rArrayF[Index]);
			const ivec2 Pos = pPositions[Index];
			const CTile *pTile = GameServer()->Collision()->MineTeeTileAt(
				vec2(Pos.x * 32.0f + 16.0f, Pos.y * 32.0f + 16.0f));
			return pTile && IsChestBlock(pTile->m_Index);
		}
		// Aliases outside the mutated 3x3 area are unchanged chest tiles.
		if(WantedTileId < 0 || WantedTileId >= Width * Height)
			return false;
		const ivec2 Pos(WantedTileId % Width, WantedTileId / Width);
		const CTile *pTile = GameServer()->Collision()->MineTeeTileAt(
			vec2(Pos.x * 32.0f + 16.0f, Pos.y * 32.0f + 16.0f));
		return pTile && IsChestBlock(pTile->m_Index);
	};

	std::vector<int> AffectedTiles;
	auto AddAffectedTile = [&](int AffectedTileId) {
		if(std::find(AffectedTiles.begin(), AffectedTiles.end(), AffectedTileId) == AffectedTiles.end())
			AffectedTiles.push_back(AffectedTileId);
	};
	AddAffectedTile(TileId);
	for(int Index = 1; Index < NUM_TILE_POS; ++Index)
	{
		if(rArrayF[Index] == -1)
			continue;
		int PositionTileId = -1;
		if(TileIdAt(pPositions[Index], &PositionTileId))
			AddAffectedTile(PositionTileId);
	}

	std::vector<int> AffectedCanonical;
	for(const int AffectedTileId : AffectedTiles)
	{
		const int CanonicalId = CanonicalChestTile(AffectedTileId);
		if(CanonicalId >= 0 && std::find(AffectedCanonical.begin(), AffectedCanonical.end(), CanonicalId) == AffectedCanonical.end())
			AffectedCanonical.push_back(CanonicalId);
	}
	if(AffectedCanonical.empty())
		return true;

	int RequiredCells = 0;
	for(const int CanonicalId : AffectedCanonical)
	{
		const auto It = m_lpChests.find(CanonicalId);
		if(It == m_lpChests.end() || It->second.m_NumItems > NUM_MT_CELLS_CHEST_MAX)
			return false;
		RequiredCells += (int)It->second.m_NumItems;
	}
	if(RequiredCells > NewCells)
		return false;

	CChest Merged;
	Merged.m_NumItems = (unsigned)NewCells;
	const int CenterCanonical = CanonicalChestTile(TileId);
	const int OwnerChestId = CenterCanonical >= 0 ? CenterCanonical : AffectedCanonical.front();
	const auto OwnerIt = m_lpChests.find(OwnerChestId);
	if(OwnerIt != m_lpChests.end())
		str_copy(Merged.m_aOwner, OwnerIt->second.m_aOwner, sizeof(Merged.m_aOwner));
	int OutputCell = 0;
	for(const int CanonicalId : AffectedCanonical)
	{
		const CChest &Chest = m_lpChests[CanonicalId];
		for(unsigned Cell = 0; Cell < Chest.m_NumItems; ++Cell)
			Merged.m_apItems[OutputCell++] = Chest.m_apItems[Cell];
	}

	int NewCanonical = ChestAfterMutation(TileId) ? TileId : -1;
	if(NewCanonical < 0)
	{
		for(const int AffectedTileId : AffectedTiles)
		{
			if(ChestAfterMutation(AffectedTileId))
			{
				NewCanonical = AffectedTileId;
				break;
			}
		}
	}
	if(NewCanonical < 0)
		return false;

	// Resolve aliases while the old registry is still intact, then rebuild the
	// affected part without leaving aliases to erased canonical records.
	std::map<int, int> ResolvedAliases;
	for(const auto &Alias : m_ChestAliases)
		ResolvedAliases[Alias.first] = CanonicalChestTile(Alias.first);
	std::map<int, int> NewAliases;
	for(const auto &Alias : m_ChestAliases)
	{
		if(!ChestAfterMutation(Alias.first))
			continue;
		const int Resolved = ResolvedAliases[Alias.first];
		if(std::find(AffectedCanonical.begin(), AffectedCanonical.end(), Resolved) != AffectedCanonical.end())
		{
			if(Alias.first != NewCanonical)
				NewAliases[Alias.first] = NewCanonical;
		}
		else if(Resolved >= 0 && m_lpChests.count(Resolved) != 0)
			NewAliases[Alias.first] = Resolved;
	}
	for(const int AffectedTileId : AffectedTiles)
	{
		if(AffectedTileId != NewCanonical && ChestAfterMutation(AffectedTileId))
			NewAliases[AffectedTileId] = NewCanonical;
	}

	for(const int CanonicalId : AffectedCanonical)
		m_lpChests.erase(CanonicalId);
	m_lpChests[NewCanonical] = Merged;
	m_ChestAliases.swap(NewAliases);
	return true;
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

	const int Width = GameServer()->Collision()->GetWidth();
	const int Height = GameServer()->Collision()->GetHeight();
	const ivec2 TilePos((int)WorldPos.x / 32, (int)WorldPos.y / 32);
	if(Width <= 0 || Height <= 0 || TilePos.x < 0 || TilePos.y < 0 || TilePos.x >= Width || TilePos.y >= Height)
		return false;
	if(!CheckBlockPosition(TilePos))
		return false;
	const int64_t TileId64 = (int64_t)TilePos.y * Width + TilePos.x;
	if(TileId64 < 0 || TileId64 > std::numeric_limits<int>::max())
		return false;
	const int TileId = (int)TileId64;

	if(Damage <= 0)
		return true;

	// Keep the exact prior vector state so a refused destruction does not even
	// leave a newly resized/initialized health entry behind.
	const size_t OldHpSize = m_vBlockHp.size();
	const unsigned char OldHp = TileId < (int)OldHpSize ? m_vBlockHp[TileId] : 0;
	if(m_vBlockHp.size() <= (size_t)TileId)
		m_vBlockHp.resize(TileId + 1, 0);
	if(m_vBlockHp[TileId] == 0)
	{
		// The tile reserved value is the persistent health between hits. Fall
		// back to the configured value for a newly placed or loaded block.
		const int Health = pTile->m_Reserved > 0 ? pTile->m_Reserved :
							 (pBlockInfo->m_Health > 0 ? pBlockInfo->m_Health : 1);
		m_vBlockHp[TileId] = (unsigned char)std::min(Health, 255);
	}

	if(m_vBlockHp[TileId] > Damage)
	{
		const unsigned char NewHp = (unsigned char)(m_vBlockHp[TileId] - Damage);
		m_vBlockHp[TileId] = NewHp;
		if(!ModifTile(TilePos, pTile->m_Index, NewHp))
		{
			m_vBlockHp.resize(OldHpSize);
			if(TileId < (int)OldHpSize)
				m_vBlockHp[TileId] = OldHp;
			return false;
		}
		GameServer()->CreateSound(WorldPos, SOUND_HAMMER_HIT, CClientMask().set());
		return true;
	}

	// destruction can detonate TNT, whose explosion re-enters TakeBlockDamage;
	// count that nesting so the defer guard above can cap the stack
	++m_BlockDamageDepth;
	const bool Destroyed = OnPlayerDestroyBlock(ClientID, TilePos);
	--m_BlockDamageDepth;
	if(!Destroyed)
	{
		m_vBlockHp.resize(OldHpSize);
		if(TileId < (int)OldHpSize)
			m_vBlockHp[TileId] = OldHp;
		return false;
	}
	if(TileId < (int)m_vBlockHp.size())
		m_vBlockHp[TileId] = 0;
	return true;
}

void CGameControllerMineTee::OnClientPutBlock(int ClientID, ivec2 TilePos, int ActiveBlock)
{
	if(ClientID < 0 || ClientID >= MAX_CLIENTS)
		return;
	CCharacter *pChr = GameServer()->GetPlayerChar(ClientID);
	if(!pChr || !pChr->IsAlive())
		return;

	// one placement per tick per client, the flag is held across ticks while firing
	if(m_aLastPutTick[ClientID] == Server()->Tick())
		return;
	m_aLastPutTick[ClientID] = Server()->Tick();

	CPlayer *pPlayer = GameServer()->m_apPlayers[ClientID];
	if(!pPlayer)
		return;
	// Capable clients use the server's inventory and latest input as the
	// authority for placement. Older clients retain their supplied ActiveBlock.
	if(Server()->ClientHasCapability(ClientID, CLIENTCAPFLAG_MINETEEEXTENDEDCELLS))
		ActiveBlock = SelectPlacementCell(pPlayer->m_aInventory, GameServer()->GetLastPlayerInput(ClientID).m_WantedWeapon);
	// MineTee placed out of and consumed from its nine fast-bar cells; here the
	// fast bar is the first nine inventory cells, so /give fills them and
	// SyncInventoryCells pushes the shrinking stacks back to the client HUD
	if(ActiveBlock < 1 || ActiveBlock > NUM_ACTIVE_BLOCKS)
		return;
	const CCellData ActiveItem = pPlayer->m_aInventory[ActiveBlock - 1];
	if(ActiveItem.m_ItemId == 0 || !IsBlockCell(ActiveItem.m_ItemId) || ActiveItem.m_Amount == 0)
		return; // an empty cell, a weapon, or a zero stack places nothing
	const CBlockManager::CBlockInfo *pBlockInfo = GameServer()->BlockManager()->GetBlockInfo(ActiveItem.m_ItemId - NUM_WEAPONS);
	if(!pBlockInfo || pBlockInfo->m_OnPut == -1)
		return;
	const CBlockManager::CBlockInfo *pPlacedBlockInfo = GameServer()->BlockManager()->GetBlockInfo(pBlockInfo->m_OnPut);
	if(!pPlacedBlockInfo)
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
	if(Width <= 0 || Height <= 0 || TargetPos.x < 0 || TargetPos.y < 0 || TargetPos.x >= Width || TargetPos.y >= Height)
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

	const int64_t TileId64 = (int64_t)TargetPos.y * Width + TargetPos.x;
	if(TileId64 < 0 || TileId64 > std::numeric_limits<int>::max())
		return;
	const int TileId = (int)TileId64;
	if(!GameServer()->Collision()->MineTeeTileAt(Center))
		return;

	const bool IsChest = str_comp(pPlacedBlockInfo->m_Functionality.m_aType, "chest") == 0;
	const bool IsSign = str_comp(pPlacedBlockInfo->m_Functionality.m_aType, "sign") == 0;
	const bool IsBed = str_comp(pPlacedBlockInfo->m_Functionality.m_aType, "bed") == 0;
	bool ChestRegistered = false;
	auto OldSign = m_lpSigns.find(TileId);
	const bool HadOldSign = OldSign != m_lpSigns.end();
	const CSign OldSignData = HadOldSign ? OldSign->second : CSign();
	auto RestoreSign = [&]() {
		if(HadOldSign)
			m_lpSigns[TileId] = OldSignData;
		else
			m_lpSigns.erase(TileId);
	};

	if(IsChest)
	{
		int NumItems = pPlacedBlockInfo->m_Functionality.m_NormalItems;
		if(NumItems <= 0)
			NumItems = NUM_MT_CELLS_CHEST;
		// Reserve a chest before the tile update. If the tile is refused, this
		// reservation is removed and the inventory is still untouched.
		if(NumItems > NUM_MT_CELLS_CHEST_MAX || m_lpChests.count(TileId) != 0 || m_ChestAliases.count(TileId) != 0 ||
			!CreateChestSingle(ClientID, TargetPos, NumItems, nullptr))
		{
			if(Debug)
				dbg_msg("minetee", "put refused, chest registration failed at (%d,%d)", TargetPos.x, TargetPos.y);
			return;
		}
		ChestRegistered = true;
	}
	else if(IsSign)
	{
		// Register before the tile broadcast so there is no fallible post-update
		// step. Restore the previous sign if the tile update is refused.
		if(!RegisterPlacedBlock(ClientID, TargetPos, pBlockInfo->m_OnPut))
		{
			RestoreSign();
			return;
		}
	}

	if(ClientID == m_TestPutClient && TargetPos == m_TestPutPos && ActiveBlock == m_TestPutActiveBlock)
	{
		m_TestTileFailure = true;
		m_TestPutClient = -1;
		m_TestPutPos = ivec2(-1, -1);
		m_TestPutActiveBlock = -1;
	}
	if(!ModifTile(TargetPos, pBlockInfo->m_OnPut, pBlockInfo->m_Health))
	{
		if(ChestRegistered)
			m_lpChests.erase(TileId);
		if(IsSign)
			RestoreSign();
		if(Debug)
			dbg_msg("minetee", "put refused, tile update failed at (%d,%d)", TargetPos.x, TargetPos.y);
		return;
	}
	if(IsBed)
	{
		// This side effect is deliberately after the successful tile update;
		// RegisterPlacedBlock's bed path also sends the confirmation chat.
		pPlayer->m_SpawnPos = vec2(TargetPos.x * 32.0f + 16.0f, (TargetPos.y - 1) * 32.0f + 16.0f);
		GameServer()->SendChatTarget(ClientID, "Home changed successfully!");
	}
	if(Debug)
		dbg_msg("minetee", "put ok, (%d,%d) block id=%d", TargetPos.x, TargetPos.y, ActiveItem.m_ItemId - NUM_WEAPONS);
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
	// Keep the base controller hook for callers that only need the functional
	// side effect. Client placement uses RegisterPlacedBlock directly so it can
	// include registration in its tile transaction.
	RegisterPlacedBlock(ClientID, TilePos, BlockID);
}

bool CGameControllerMineTee::RegisterPlacedBlock(int ClientID, ivec2 TilePos, int BlockID)
{
	const CBlockManager::CBlockInfo *pBlockInfo = GameServer()->BlockManager()->GetBlockInfo(BlockID);
	const int Width = GameServer()->Collision()->GetWidth();
	const int Height = GameServer()->Collision()->GetHeight();
	if(!pBlockInfo || Width <= 0 || Height <= 0 || TilePos.x < 0 || TilePos.y < 0 ||
		TilePos.x >= Width || TilePos.y >= Height)
		return false;
	const int64_t TileId64 = (int64_t)TilePos.y * Width + TilePos.x;
	if(TileId64 < 0 || TileId64 > std::numeric_limits<int>::max())
		return false;
	const int TileId = (int)TileId64;

	const bool IsChest = str_comp(pBlockInfo->m_Functionality.m_aType, "chest") == 0;
	const bool IsSign = str_comp(pBlockInfo->m_Functionality.m_aType, "sign") == 0;
	const bool IsBed = str_comp(pBlockInfo->m_Functionality.m_aType, "bed") == 0;

	if(IsChest)
	{
		int NumItems = pBlockInfo->m_Functionality.m_NormalItems;
		if(NumItems <= 0)
			NumItems = NUM_MT_CELLS_CHEST;
		return CreateChestSingle(ClientID, TilePos, NumItems, nullptr);
	}
	if(IsSign)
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
	return true;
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

	if(str_startswith_nocase(pText, "/pet") && (pText[4] == '\0' || pText[4] == ' '))
	{
		const char *pArgs = pText + 4;
		while(*pArgs == ' ')
			++pArgs;
		CPlayer *pPlayer = GameServer()->m_apPlayers[ClientID];
		if(!pPlayer)
			return false;
		if(str_comp_nocase(pArgs, "create") == 0 || str_startswith_nocase(pArgs, "create "))
		{
			int SubType = BOT_PET_DEFAULT;
			const char *pSubtype = pArgs + 6;
			while(*pSubtype == ' ')
				++pSubtype;
			if(*pSubtype)
				SubType = str_toint(pSubtype);
			CCharacter *pChr = pPlayer->GetCharacter();
			if(pChr && GameServer()->SpawnPet(pPlayer, pChr->m_Pos - vec2(35.0f, 35.0f), SubType))
				GameServer()->SendChatTarget(ClientID, "Pet Created!");
			else
				GameServer()->SendChatTarget(ClientID, "No free pet slot or invalid pet subtype.");
			return false;
		}
		if(str_startswith_nocase(pArgs, "name "))
		{
			CPet *pPet = pPlayer->GetPet();
			if(pPet)
			{
				const char *pName = pArgs + 5;
				Server()->SetClientName(pPet->GetPlayer()->GetCID(), pName);
			}
			return false;
		}
		if(str_comp_nocase(pArgs, "die") == 0)
		{
			if(CPet *pPet = pPlayer->GetPet())
				pPet->Die(ClientID, WEAPON_GAME);
			return false;
		}
		if(str_startswith_nocase(pArgs, "skin "))
		{
			CPet *pPet = pPlayer->GetPet();
			const int SubType = str_toint(pArgs + 5);
			if(pPet && SubType >= 0 && SubType < NUM_PETS)
			{
				pPet->GetPlayer()->SetBotSubType(SubType);
				GameServer()->UpdateBotInfo(pPet->GetPlayer()->GetCID());
			}
			return false;
		}
		if(str_comp_nocase(pArgs, "info") == 0)
		{
			CPet *pPet = pPlayer->GetPet();
			if(pPet)
			{
				char aBuf[128];
				str_format(aBuf, sizeof(aBuf), "Pet slot=%d subtype=%d skin=%s", pPet->GetPlayer()->GetCID(),
					pPet->GetPlayer()->GetBotSubType(), pPet->GetPlayer()->m_TeeInfos.m_aSkinName);
				GameServer()->SendChatTarget(ClientID, aBuf);
			}
			else
				GameServer()->SendChatTarget(ClientID, "You have no pet. Use /pet create.");
			return false;
		}
		GameServer()->SendChatTarget(ClientID, "Pet commands: /pet create [subtype], name, die, skin, info");
		return false;
	}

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

bool CGameControllerMineTee::CalculateTileCount(unsigned *pNumTiles) const
{
	if(pNumTiles == nullptr)
		return false;
	const int Width = GameServer()->Collision()->GetWidth();
	const int Height = GameServer()->Collision()->GetHeight();
	const int64_t TileCount = (int64_t)Width * (int64_t)Height;
	if(TileCount <= 0 || TileCount > (int64_t)std::numeric_limits<unsigned>::max())
		return false;
	*pNumTiles = (unsigned)TileCount;
	return true;
}

void CGameControllerMineTee::LoadData()
{
	if(!GameServer()->Layers()->MineTeeLayer())
		return;

	char aFilePath[IO_MAX_PATH_LENGTH];
	str_format(aFilePath, sizeof(aFilePath), "worlds/%s/minetee.dat", Server()->GetMapName());
	IStorage *pStorage = GameServer()->Storage();
	if(!pStorage->FileExists(aFilePath, IStorage::TYPE_SAVE))
	{
		m_WorldDataLoadFailed = false;
		return;
	}

	unsigned NumTiles = 0;
	if(!CalculateTileCount(&NumTiles))
	{
		m_WorldDataLoadFailed = true;
		dbg_msg("minetee", "cannot determine the map tile count; saved world data ignored");
		return;
	}

	CMineteeWorldData Loaded;
	if(!LoadMineteeWorld(pStorage, aFilePath, NumTiles, &Loaded))
	{
		m_WorldDataLoadFailed = true;
		dbg_msg("minetee", "'%s' is unsupported or damaged; keeping the current world data", aFilePath);
		return;
	}
	m_WorldDataLoadFailed = false;

	// LoadMineteeWorld has validated the complete file, so replacing the live
	// registries here cannot leave a partially loaded world behind.
	m_lpChests.swap(Loaded.m_Chests);
	m_ChestAliases.swap(Loaded.m_ChestAliases);
	m_lpSigns.swap(Loaded.m_Signs);
	m_MapSpawn = Loaded.m_MapSpawn;
}

bool CGameControllerMineTee::SaveData()
{
	// Re-arm after every attempt, including manual saves. This avoids an
	// immediate duplicate autosave and avoids retrying a failed write every tick.
	m_AutoSaveTimer = time_get();

	if(!GameServer()->Layers()->MineTeeLayer())
		return true;

	unsigned NumTiles = 0;
	if(!CalculateTileCount(&NumTiles))
	{
		dbg_msg("minetee", "cannot determine the map tile count; world data was not saved");
		return false;
	}

	char aFilePath[IO_MAX_PATH_LENGTH];
	str_format(aFilePath, sizeof(aFilePath), "worlds/%s/minetee.dat", Server()->GetMapName());
	if(m_WorldDataLoadFailed)
	{
		dbg_msg("minetee", "refusing to overwrite rejected world data in '%s'", aFilePath);
		return false;
	}

	IStorage *pStorage = GameServer()->Storage();
	// The per-map save folder may not exist yet (DDNet only creates maps/ itself).
	if(!pStorage->FolderExists("worlds", IStorage::TYPE_SAVE) &&
		!pStorage->CreateFolder("worlds", IStorage::TYPE_SAVE))
	{
		dbg_msg("minetee", "failed to create the MineTee worlds folder");
		return false;
	}
	char aWorldFolder[IO_MAX_PATH_LENGTH];
	str_format(aWorldFolder, sizeof(aWorldFolder), "worlds/%s", Server()->GetMapName());
	if(!pStorage->FolderExists(aWorldFolder, IStorage::TYPE_SAVE) &&
		!pStorage->CreateFolder(aWorldFolder, IStorage::TYPE_SAVE))
	{
		dbg_msg("minetee", "failed to create the MineTee world folder '%s'", aWorldFolder);
		return false;
	}

	const bool Success = SaveMineteeWorld(pStorage, aFilePath, m_lpChests, m_ChestAliases, m_lpSigns, m_MapSpawn, NumTiles);
	if(!Success)
		dbg_msg("minetee", "failed to save MineTee world data to '%s'", aFilePath);
	return Success;
}

// ---------------------------------------------------------------------------
// Inventory / chest cell views (phase A7), see src/game/server/cell_data.h

int CGameControllerMineTee::CanonicalChestTile(int TileId) const
{
	// Alias chains are not produced by the current merger, but follow them with
	// a bound anyway so a damaged runtime/save registry cannot loop forever.
	int CanonicalId = TileId;
	for(size_t Depth = 0; Depth <= m_ChestAliases.size(); ++Depth)
	{
		if(m_lpChests.count(CanonicalId) != 0)
			return CanonicalId;
		auto Alias = m_ChestAliases.find(CanonicalId);
		if(Alias == m_ChestAliases.end())
			return -1;
		CanonicalId = Alias->second;
	}
	return -1;
}

bool CGameControllerMineTee::CellTypeOfTile(int TileId, int *pCellsType)
{
	const int Width = GameServer()->Collision()->GetWidth();
	const int Height = GameServer()->Collision()->GetHeight();
	if(TileId < 0 || TileId >= Width * Height || pCellsType == nullptr)
		return false;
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
		return CanonicalChestTile(TileId) >= 0;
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

	// View-relative cells for the unchanged 46-slot legacy message. Extended
	// chest data has its own 36-cell buffers and never shares those bounds.
	unsigned char aItemIds[MT_CELLS_TOTAL] = {0};
	unsigned char aAmounts[MT_CELLS_TOTAL] = {0};
	unsigned char aExtendedItemIds[NUM_MT_CELLS_CHEST_MAX] = {0};
	unsigned char aExtendedAmounts[NUM_MT_CELLS_CHEST_MAX] = {0};
	int NumItems = 0;
	int ExtendedChestCells = -1;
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
		const int CanonicalId = CanonicalChestTile(pChr->m_ActiveBlockId);
		auto It = CanonicalId >= 0 ? m_lpChests.find(CanonicalId) : m_lpChests.end();
		if(It != m_lpChests.end())
		{
			const int ChestCells = clamp((int)It->second.m_NumItems, 0, (int)NUM_MT_CELLS_CHEST_MAX);
			NumItems = std::min(ChestCells, (int)NUM_MT_CELLS_CHEST);
			for(int i = 0; i < ChestCells; i++)
			{
				aExtendedItemIds[i] = It->second.m_apItems[i].m_ItemId;
				aExtendedAmounts[i] = It->second.m_apItems[i].m_Amount;
				if(i < NUM_MT_CELLS_CHEST)
				{
					aItemIds[i] = It->second.m_apItems[i].m_ItemId;
					aAmounts[i] = It->second.m_apItems[i].m_Amount;
				}
			}
			// The legacy message is always sent first. SendMtChestCells records the
			// complete logical chest for demos and gates only its live delivery, so
			// older clients keep the original nine-cell view without losing data.
			ExtendedChestCells = ChestCells;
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
	if(ExtendedChestCells >= 0)
		GameServer()->SendMtChestCells(ClientID, ExtendedChestCells, aExtendedItemIds, aExtendedAmounts);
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

	// Using the same chest through either tile of a merged pair closes the
	// window again. Craft tables and other blocks still compare by tile id.
	const int CanonicalId = CanonicalChestTile(TileId);
	const int ActiveCanonicalId = pChr->m_ActiveBlockId >= 0 ?
									  CanonicalChestTile(pChr->m_ActiveBlockId) :
									  -1;
	if(pChr->m_ActiveBlockId == TileId ||
		(CanonicalId >= 0 && ActiveCanonicalId == CanonicalId))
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
// craft cell) and remembered in m_aCraftRecipe for the take move. If no block
// recipe matches, the portable hard-coded hammer/gun/shotgun/grenade/laser
// recipes are matched by the same atomic cell representation.
void CGameControllerMineTee::CheckCraft(int ClientID)
{
	CCharacter *pChr = GameServer()->GetPlayerChar(ClientID);
	if(!pChr)
		return;
	CPlayer *pPlayer = pChr->GetPlayer();

	mem_zero(pPlayer->m_aCraftRecipe, sizeof(pPlayer->m_aCraftRecipe));
	CCellData aMatchedRecipe[NUM_MT_CELLS_CRAFT - 1] = {};
	bool DoCraft = false;
	for(int BlockId = 0; BlockId < CBlockManager::MAX_BLOCKS; BlockId++)
	{
		const CBlockManager::CBlockInfo *pBlockInfo = GameServer()->BlockManager()->GetBlockInfo(BlockId);
		if(!HasValidCraftRecipe(pBlockInfo, BlockId))
			continue;

		// Build a complete candidate without touching the live recipe. In
		// particular, a later bad cell must not leave a partially matched recipe
		// that could consume ingredients when the output is taken.
		CCellData aCandidate[NUM_MT_CELLS_CRAFT - 1] = {};
		bool Crafted = true;
		for(int Cell = 0; Cell < NUM_MT_CELLS_CRAFT - 1; Cell++)
		{
			bool CellMatched = false;
			for(const auto &Craft : pBlockInfo->m_vCraft[Cell])
			{
				if(Craft.first == 0)
				{
					if(Craft.second == 0 && pPlayer->m_aCraft[Cell].m_ItemId == 0 && pPlayer->m_aCraft[Cell].m_Amount == 0)
					{
						aCandidate[Cell] = {};
						CellMatched = true;
						break;
					}
					continue;
				}
				if(pPlayer->m_aCraft[Cell].m_ItemId == NUM_WEAPONS + Craft.first &&
					Craft.second <= pPlayer->m_aCraft[Cell].m_Amount)
				{
					aCandidate[Cell] = {(unsigned char)(NUM_WEAPONS + Craft.first), (unsigned char)Craft.second};
					CellMatched = true;
					break;
				}
			}
			if(!CellMatched)
			{
				Crafted = false;
				break;
			}
		}

		if(Crafted)
		{
			mem_copy(aMatchedRecipe, aCandidate, sizeof(aMatchedRecipe));
			pPlayer->m_aCraft[NUM_MT_CELLS_CRAFT - 1].m_ItemId = (unsigned char)(NUM_WEAPONS + BlockId);
			pPlayer->m_aCraft[NUM_MT_CELLS_CRAFT - 1].m_Amount = (unsigned char)pBlockInfo->m_CraftNum;
			DoCraft = true;
			break;
		}
	}

	if(!DoCraft)
	{
		CCellData WeaponResult;
		if(MatchWeaponRecipe(pPlayer->m_aCraft, aMatchedRecipe, &WeaponResult))
		{
			pPlayer->m_aCraft[NUM_MT_CELLS_CRAFT - 1] = WeaponResult;
			DoCraft = true;
		}
	}

	if(DoCraft)
		mem_copy(pPlayer->m_aCraftRecipe, aMatchedRecipe, sizeof(aMatchedRecipe));
	else
	{
		pPlayer->m_aCraft[NUM_MT_CELLS_CRAFT - 1] = {};
		mem_zero(pPlayer->m_aCraftRecipe, sizeof(pPlayer->m_aCraftRecipe));
	}
}

// recipe matcher for /craft: grid cells draw their items from inventory stacks.
// MineTee's 3x3 grid could only ever hold nine stacks of at most 28 items each,
// so filling two grid cells from one ddnet stack (up to 255) never happened
// there; chat crafting tracks per-stack remaining amounts instead and lets one
// stack feed several cells. Air recipe positions are skipped, and one stack is
// never used twice for more than its amount. Item ids carry the NUM_WEAPONS block offset.
bool CGameControllerMineTee::RecipeMatchesInventory(const CBlockManager::CBlockInfo *pRecipe,
	const CPlayer *pPlayer, int aCellIdx[NUM_MT_CELLS_CRAFT - 1], int aCellAmt[NUM_MT_CELLS_CRAFT - 1])
{
	if(!pRecipe || !pPlayer || !aCellIdx || !aCellAmt || !pRecipe->HasValidCraftOutput())
		return false;
	for(int Cell = 0; Cell < NUM_MT_CELLS_CRAFT - 1; ++Cell)
	{
		for(const auto &Craft : pRecipe->m_vCraft[Cell])
		{
			if(Craft.first != 0 && !IsValidBlockDrop(Craft.first, Craft.second))
				return false;
		}
	}

	int aRemain[NUM_MT_CELLS_INVENTORY];
	for(int Cell = 0; Cell < NUM_MT_CELLS_INVENTORY; Cell++)
		aRemain[Cell] = pPlayer->m_aInventory[Cell].m_ItemId == 0 ? 0 : (int)pPlayer->m_aInventory[Cell].m_Amount;

	for(int Cell = 0; Cell < NUM_MT_CELLS_CRAFT - 1; ++Cell)
	{
		aCellIdx[Cell] = -1;
		aCellAmt[Cell] = 0;
	}

	// Map-defined recipes can offer several block alternatives per position.
	// Search both alternatives and stack assignments instead of committing to
	// the first fit, which can strand a larger later requirement.
	int aGridOrder[NUM_MT_CELLS_CRAFT - 1];
	int NumConcrete = 0;
	for(int Cell = 0; Cell < NUM_MT_CELLS_CRAFT - 1; ++Cell)
	{
		if(pRecipe->m_vCraft[Cell].empty())
			return false;
		for(const auto &Craft : pRecipe->m_vCraft[Cell])
		{
			if(Craft.first != 0)
			{
				aGridOrder[NumConcrete++] = Cell;
				break;
			}
		}
		// Air-only positions need no inventory cell, including a full inventory.
	}
	auto Match = [&](auto &&Self, int Position) -> bool {
		if(Position == NumConcrete)
			return true;
		const int GridCell = aGridOrder[Position];
		for(const auto &Craft : pRecipe->m_vCraft[GridCell])
		{
			if(Craft.first == 0)
				continue;
			const int ItemId = NUM_WEAPONS + Craft.first;
			for(int Cell = 0; Cell < NUM_MT_CELLS_INVENTORY; ++Cell)
			{
				const CCellData &Inv = pPlayer->m_aInventory[Cell];
				if(Inv.m_ItemId != ItemId || aRemain[Cell] < Craft.second)
					continue;
				bool Equivalent = false;
				for(int Previous = 0; Previous < Cell; ++Previous)
				{
					if(pPlayer->m_aInventory[Previous].m_ItemId == ItemId &&
						aRemain[Previous] == aRemain[Cell])
					{
						Equivalent = true;
						break;
					}
				}
				if(Equivalent)
					continue;

				aRemain[Cell] -= Craft.second;
				aCellIdx[GridCell] = Cell;
				aCellAmt[GridCell] = Craft.second;
				if(Self(Self, Position + 1))
					return true;
				aRemain[Cell] += Craft.second;
				aCellIdx[GridCell] = -1;
				aCellAmt[GridCell] = 0;
			}
		}
		return false;
	};
	if(Match(Match, 0))
		return true;

	for(int Cell = 0; Cell < NUM_MT_CELLS_CRAFT - 1; ++Cell)
	{
		aCellIdx[Cell] = -1;
		aCellAmt[Cell] = 0;
	}
	return false;
}

bool CGameControllerMineTee::CraftRecipeFromInventory(int ClientID, int BlockId)
{
	if(ClientID < 0 || ClientID >= MAX_CLIENTS || !GameServer()->m_apPlayers[ClientID])
		return false;
	CPlayer *pPlayer = GameServer()->m_apPlayers[ClientID];

	const CBlockManager::CBlockInfo *pRecipe = GameServer()->BlockManager()->GetBlockInfo(BlockId);
	if(!HasValidCraftRecipe(pRecipe, BlockId))
		return false;

	const int Num = pRecipe->m_CraftNum;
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
		// Check the complete output stack against the simulated inventory. The
		// real inventory is changed only after both consumption and insertion fit.
		if(!AddCellsToInventory(aSim, NUM_MT_CELLS_INVENTORY, NUM_WEAPONS + BlockId, Num))
			break;

		// A stacked result that lands on a just-emptied ingredient cell survives
		// as the fresh result, like taking output in the craft-table window.
		memcpy(pPlayer->m_aInventory, aSim, sizeof(aSim));
		CraftedOne = true;
	}

	if(CraftedOne)
	{
		SyncInventoryCells();
		SendCellsData(ClientID, CELLS_MT_NONE);
	}
	return CraftedOne;
}

bool CGameControllerMineTee::CraftWeaponRecipeFromInventory(int ClientID, int CellId)
{
	if(ClientID < 0 || ClientID >= MAX_CLIENTS || !GameServer()->m_apPlayers[ClientID])
		return false;
	CPlayer *pPlayer = GameServer()->m_apPlayers[ClientID];
	CCellData aRecipe[NUM_MT_CELLS_CRAFT - 1];
	CCellData Result;
	if(!GetWeaponRecipe(CellId, aRecipe, &Result))
		return false;

	int aCellIdx[NUM_MT_CELLS_CRAFT - 1];
	int aCellAmt[NUM_MT_CELLS_CRAFT - 1];
	bool CraftedOne = false;
	for(int Pass = 0; Pass < NUM_MT_CELLS_INVENTORY; ++Pass)
	{
		if(!MatchInventoryRecipe(aRecipe, pPlayer->m_aInventory, NUM_MT_CELLS_INVENTORY, aCellIdx, aCellAmt))
			break;

		CCellData aSim[NUM_MT_CELLS_INVENTORY];
		mem_copy(aSim, pPlayer->m_aInventory, sizeof(aSim));
		for(int Cell = 0; Cell < NUM_MT_CELLS_CRAFT - 1; ++Cell)
		{
			if(aCellAmt[Cell] == 0)
				continue;
			CCellData &Sim = aSim[aCellIdx[Cell]];
			Sim.m_Amount = (unsigned char)(Sim.m_Amount - aCellAmt[Cell]);
			if(Sim.m_Amount == 0)
				Sim.m_ItemId = 0;
		}
		if(!AddCellsToInventory(aSim, NUM_MT_CELLS_INVENTORY, Result.m_ItemId, Result.m_Amount))
			break;
		mem_copy(pPlayer->m_aInventory, aSim, sizeof(aSim));
		CraftedOne = true;
	}
	if(CraftedOne)
	{
		SyncInventoryCells();
		SendCellsData(ClientID, CELLS_MT_NONE);
	}
	return CraftedOne;
}

void CGameControllerMineTee::OnClientMoveCell(int ClientID, int From, int To, int Qty)
{
	if(From < 0 || From >= MT_CELLS_TOTAL || To < -1 || To >= MT_CELLS_TOTAL || Qty <= 0)
		return;

	const int ExtendedFrom = MtCellIndexToExtended(From);
	const int ExtendedTo = To == -1 ? -1 : MtCellIndexToExtended(To);
	if(ExtendedFrom < 0 || (To != -1 && ExtendedTo < 0))
		return;
	OnClientMoveCellExtended(ClientID, ExtendedFrom, ExtendedTo, Qty);
}

void CGameControllerMineTee::OnClientMoveChestCell(int ClientID, int From, int To, int Qty)
{
	if(!Server()->ClientHasCapability(ClientID, CLIENTCAPFLAG_MINETEEEXTENDEDCELLS))
		return;
	OnClientMoveCellExtended(ClientID, From, To, Qty);
}

void CGameControllerMineTee::OnClientMoveCellExtended(int ClientID, int From, int To, int Qty)
{
	if(ClientID < 0 || ClientID >= MAX_CLIENTS || !GameServer()->m_apPlayers[ClientID])
		return;
	CPlayer *pPlayer = GameServer()->m_apPlayers[ClientID];
	CCharacter *pChr = pPlayer->GetCharacter();
	if(!pChr || !pChr->IsAlive())
		return;
	if(From < 0 || From >= MT_CELLS_TOTAL_EXTENDED || To < -1 ||
		To >= MT_CELLS_TOTAL_EXTENDED || From == To || Qty <= 0)
		return;

	int CellsType = CELLS_MT_NONE;
	if(pChr->m_ActiveBlockId == CCharacter::MT_VIEW_INVENTORY)
		CellsType = CELLS_MT_INVENTORY;
	else if(pChr->m_ActiveBlockId >= 0 && !CellTypeOfTile(pChr->m_ActiveBlockId, &CellsType))
	{
		pChr->m_ActiveBlockId = CCharacter::MT_VIEW_CLOSED;
		return;
	}
	if(CellsType == CELLS_MT_NONE)
		return;

	// The chest zone addresses the canonical record of the chest this character
	// looks at. A merged chest can be opened through any of its alias tiles.
	CChest *pChest = nullptr;
	if(CellsType == CELLS_MT_CHEST)
	{
		const int CanonicalId = CanonicalChestTile(pChr->m_ActiveBlockId);
		auto It = CanonicalId >= 0 ? m_lpChests.find(CanonicalId) : m_lpChests.end();
		if(It != m_lpChests.end())
			pChest = &It->second;
	}

	auto CellAt = [pPlayer, pChest](int Index) -> CCellData * {
		if(Index >= MT_CELLS_INVENTORY_BASE && Index < MT_CELLS_CHEST_BASE)
			return &pPlayer->m_aInventory[Index];
		if(Index >= MT_CELLS_CHEST_BASE && Index < MT_CELLS_CRAFT_BASE_EXTENDED)
		{
			const int ChestIndex = Index - MT_CELLS_CHEST_BASE;
			return pChest && ChestIndex < (int)pChest->m_NumItems ?
				       &pChest->m_apItems[ChestIndex] :
				       nullptr;
		}
		if(Index >= MT_CELLS_CRAFT_BASE_EXTENDED && Index < MT_CELLS_TOTAL_EXTENDED)
			return &pPlayer->m_aCraft[Index - MT_CELLS_CRAFT_BASE_EXTENDED];
		return nullptr;
	};
	auto IsInventoryCell = [](int Index) {
		return Index >= MT_CELLS_INVENTORY_BASE && Index < MT_CELLS_CHEST_BASE;
	};
	auto IsCraftCell = [](int Index) {
		return Index >= MT_CELLS_CRAFT_BASE_EXTENDED && Index < MT_CELLS_TOTAL_EXTENDED;
	};
	auto IsVisibleCell = [&](int Index) {
		if(IsInventoryCell(Index))
			return true;
		if(CellsType == CELLS_MT_CHEST)
			return Index >= MT_CELLS_CHEST_BASE && Index < MT_CELLS_CRAFT_BASE_EXTENDED && CellAt(Index) != nullptr;
		if(CellsType == CELLS_MT_CRAFT_TABLE)
			return IsCraftCell(Index);
		return false;
	};
	if(!IsVisibleCell(From) || (To != -1 && !IsVisibleCell(To)))
		return;

	// The last craft cell is the CheckCraft output. It can only be taken as a
	// whole stack into inventory or thrown outside; it cannot feed the grid.
	const int CraftResult = MT_CELLS_CRAFT_BASE_EXTENDED + NUM_MT_CELLS_CRAFT - 1;
	const bool IsFromCraftRes = From == CraftResult;
	const bool IsToCraftRes = To == CraftResult;
	const bool IsFromCraftZone = IsCraftCell(From) && !IsFromCraftRes;
	const bool IsToCraftZone = IsCraftCell(To) && !IsToCraftRes;

	CCellData *pFrom = CellAt(From);
	if(!pFrom || pFrom->m_ItemId == 0 || pFrom->m_Amount == 0 || Qty > pFrom->m_Amount)
		return;

	if(IsFromCraftRes)
	{
		if(Qty != pFrom->m_Amount)
			return;
		if(To == -1)
		{
			// Prepare the consumed grid first, then create exactly one complete
			// drop. If entity creation fails, the real grid remains untouched.
			CCellData aCraft[NUM_MT_CELLS_CRAFT];
			mem_copy(aCraft, pPlayer->m_aCraft, sizeof(aCraft));
			if(!TakeCraftResult(aCraft, pPlayer->m_aCraftRecipe))
				return;
			CMineteeItem *pItem = CreateItemDrop(CMineteeItem::MTITEM_DROPITEM, pFrom->m_ItemId,
				pFrom->m_Amount, pChr->m_Pos - vec2(0.0f, 18.0f), ClientID, true);
			if(!pItem)
				return;
			mem_copy(pPlayer->m_aCraft, aCraft, sizeof(aCraft));
			CheckCraft(ClientID);
			SyncInventoryCells();
			SendCellsData(ClientID, CELLS_MT_NONE);
			return;
		}

		// Inventory insertion includes the complete output stack and all recipe
		// consumption in one all-or-nothing transaction.
		if(!IsInventoryCell(To) ||
			!TakeCraftResultToInventory(pPlayer->m_aInventory, pPlayer->m_aCraft, pPlayer->m_aCraftRecipe))
			return;
		CheckCraft(ClientID);
		SyncInventoryCells();
		SendCellsData(ClientID, CELLS_MT_NONE);
		return;
	}

	// To == -1 throws the selected amount out of the active window.
	if(To == -1)
	{
		CCellData NewFrom = *pFrom;
		if(!MoveCellData(&NewFrom, nullptr, Qty))
			return;
		CMineteeItem *pItem = CreateItemDrop(CMineteeItem::MTITEM_DROPITEM, pFrom->m_ItemId, Qty,
			pChr->m_Pos - vec2(0.0f, 18.0f), ClientID, true);
		if(!pItem)
			return;
		*pFrom = NewFrom;
		if(IsFromCraftZone)
			CheckCraft(ClientID);
		SyncInventoryCells();
		SendCellsData(ClientID, CELLS_MT_NONE);
		return;
	}

	CCellData *pTo = CellAt(To);
	if(!pTo || pTo == pFrom || IsToCraftRes)
		return;

	CCellData NewFrom = *pFrom;
	CCellData NewTo = *pTo;
	if(!MoveCellData(&NewFrom, &NewTo, Qty))
		return;
	*pFrom = NewFrom;
	*pTo = NewTo;

	if(IsFromCraftZone || IsToCraftZone)
		CheckCraft(ClientID);

	// Refresh both halves of the client's window mirror: the data-only feed for
	// inventory rows and SendCellsData for the open chest/craft view.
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

	CMineteeItem *pItem = CreateItemDrop(CMineteeItem::MTITEM_DROPITEM, Cell.m_ItemId, Cell.m_Amount,
		pChr->m_Pos - vec2(0.0f, 18.0f), ClientID, true);
	if(!pItem)
		return;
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
