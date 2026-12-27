/* (c) Alexandre Díaz. See licence.txt in the root of the distribution for more information. */
/* If you are missing that file, acquire a complete release at https://github.com/CytraL/MineTee */
#include "minetee.h"

#include <base/system.h>

#include <engine/shared/config.h>
#include <game/server/entities/character.h>
#include <game/server/gamecontext.h>
#include <game/server/player.h>

#include <algorithm>
#include <cstdlib>

CGameControllerMineTee::CGameControllerMineTee(class CGameContext *pGameServer) :
	IGameController(pGameServer)
{
	m_pGameType = "MineTee";
	m_MapSpawn = vec2(0.0f, 0.0f);
	m_TimeVegetal = Server()->Tick();
	m_TimeEnv = Server()->Tick();
	m_TimeDestruction = Server()->Tick();
	m_TimeCook = Server()->Tick();
	m_TimeWear = Server()->Tick();

	m_pNoise = new CPerlinOctave(7, g_Config.m_SvMapGenerationSeed);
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

	IGameController::Tick();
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
	pChr->IncreaseHealth(10);

	if(!pChr->Core()->m_aWeapons[WEAPON_HAMMER].m_Got)
		pChr->GiveWeapon(WEAPON_HAMMER);

	// MineTee also handed out a torch and set up the fast inventory, see phase A7.
}

int CGameControllerMineTee::OnCharacterDeath(class CCharacter *pVictim, class CPlayer *pKiller, int Weapon)
{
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

	// keep the "world" client id of the MineTee ticks from leaking into player code
	const int Owner = (ClientID >= 0 && ClientID < MAX_CLIENTS) ? ClientID : -1;

	GameServer()->SendTileModif(-1, TilePos, GameServer()->Layers()->MineTeeGroupIndex(), GameServer()->Layers()->MineTeeLayerIndex(), 0, 0, 0);
	GameServer()->Collision()->ModifTile(TilePos, GameServer()->Layers()->MineTeeGroupIndex(), GameServer()->Layers()->MineTeeLayerIndex(), 0, 0, 0);

	if(pBlockInfo->m_Explode)
	{
		GameServer()->CreateExplosion(WorldTilePos, Owner, WEAPON_GRENADE, false, -1);
		GameServer()->CreateSound(WorldTilePos, SOUND_GRENADE_EXPLODE);
	}
	// TODO(phase A6): rubble effect and m_vOnBreak/m_vProbabilityOnBreak drops.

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

void CGameControllerMineTee::GetServerTime(bool *pIsDay, int64_t *pTime) const
{
	const int64_t Time = (Server()->Tick() - m_RoundStartTick) / (int64_t)Server()->TickSpeed();
	if(pTime)
		*pTime = Time;
	if(pIsDay)
		*pIsDay = (Time % DAY_NIGHT_DURATION) < DAY_NIGHT_DURATION / 2;
}
