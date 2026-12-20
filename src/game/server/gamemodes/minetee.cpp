/* Ported from MineTee (c) Alexandre Díaz. See licence.txt in the root of the distribution for more information. */
/* MineTee */
#include "minetee.h"

#include <base/math.h>
#include <base/mem.h>
#include <base/time.h>
#include <engine/shared/config.h>

#include <game/server/entities/character.h>
#include <game/server/entities/pickup.h>
#include <game/server/gamecontext.h>
#include <game/server/player.h>

#include <generated/protocol.h>

#include <game/block_manager.h>
#include <game/layers.h>
#include <game/mapitems.h>

#include <algorithm>
#include <cstdlib>

CGameControllerMineTee::CGameControllerMineTee(CGameContext *pGameServer) :
	IGameController(pGameServer)
{
	m_pGameType = "MineTee";

	// MineTee
	m_MapSpawn = vec2(0.0f, 0.0f);
	mem_zero(m_aBedPos, sizeof(m_aBedPos));
	m_AutoSaveTimer = time_get();
	//
}

// MineTee
void CGameControllerMineTee::Tick()
{
	IGameController::Tick();

	// periodically save the world so player builds persist (the world file
	// is always owned by this server, not just after generation)
	if(g_Config.m_SvMapAutoSave > 0 && time_get() - m_AutoSaveTimer >= g_Config.m_SvMapAutoSave * time_freq())
	{
		m_AutoSaveTimer = time_get();
		GameServer()->SaveWorld();
	}
}

void CGameControllerMineTee::GenerateMapSpawn()
{
	if(m_MapSpawn.x != 0.0f || m_MapSpawn.y != 0.0f)
		return;

	// find a random column and drop down to the first solid, non-fluid tile
	CSpawnEval Eval;
	bool Found = false;
	vec2 P = vec2(0.0f, 0.0f);
	int Attempts = 0;
	while(!Found && Attempts < 1000)
	{
		Attempts++;
		Found = false;
		P.x = (rand() % (GameServer()->Collision()->GetWidth() - 8) + 4) * 32.0f + 16.0f;
		P.y = 16.0f;

		const int TotalH = (GameServer()->Collision()->GetHeight() - 1) * 32;
		for(int i = (int)P.y; i < TotalH; i += 32)
		{
			if(!GameServer()->Collision()->CheckPoint(P.x, (float)i))
				continue;

			const int TileIndex = GameServer()->Collision()->GetMineTeeTileIndexAt(vec2(P.x, (float)(i - 32)));
			if(GameServer()->BlockManager()->IsFluid(TileIndex))
				break;

			P.y = (float)(i - 32);
			Found = true;
			break;
		}
	}

	if(!Found)
		return;

	const float S = EvaluateSpawnPos(&Eval, P, -1);
	Eval.m_Got = true;
	Eval.m_Score = S;
	Eval.m_Pos = P - vec2(0.0f, 8.0f); // be secure that not spawn stuck
	m_MapSpawn = Eval.m_Pos;
}

// MineTee
bool CGameControllerMineTee::CanSpawn(int Team, vec2 *pOutPos, int ClientId)
{
	// players that set a bed as home spawn there
	if(ClientId >= 0 && ClientId < MAX_CLIENTS && m_aBedPos[ClientId] != vec2(0.0f, 0.0f))
	{
		*pOutPos = m_aBedPos[ClientId];
		return true;
	}

	return IGameController::CanSpawn(Team, pOutPos, ClientId);
}

bool CGameControllerMineTee::CheckBlockPosition(ivec2 MapPos)
{
	// inside
	if(MapPos.x <= 1 || MapPos.x >= GameServer()->Layers()->MineTeeLayer()->m_Width - 2 ||
	   MapPos.y <= 0 || MapPos.y >= GameServer()->Layers()->MineTeeLayer()->m_Height - 2)
		return false;

	// protect map spawn
	const ivec2 MapSpawn(m_MapSpawn.x / 32, m_MapSpawn.y / 32);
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

	GameServer()->SendTileModif(-1, MapPos, GameServer()->Layers()->GetMineTeeGroupIndex(), GameServer()->Layers()->GetMineTeeLayerIndex(), TileIndex, 0, Reserved);
	GameServer()->Collision()->ModifTile(MapPos, GameServer()->Layers()->GetMineTeeGroupIndex(), GameServer()->Layers()->GetMineTeeLayerIndex(), TileIndex, 0, Reserved);
}

void CGameControllerMineTee::OnPlayerPutBlock(int ClientID, ivec2 TilePos, int BlockID, int BlockFlags, int Reserved)
{
	GameServer()->SendTileModif(-1, TilePos, GameServer()->Layers()->GetMineTeeGroupIndex(), GameServer()->Layers()->GetMineTeeLayerIndex(), BlockID, BlockFlags, Reserved);
	GameServer()->CreateSound(vec2(TilePos.x * 32.0f, TilePos.y * 32.0f), SOUND_DESTROY_BLOCK, CClientMask().set());

	// TODO(MineTee): create chest/sign objects for functional blocks (needs the chest/sign storage)
}

void CGameControllerMineTee::OnPlayerDestroyBlock(int ClientID, ivec2 TilePos)
{
	const vec2 WorldTilePos = vec2(TilePos.x * 32.0f + 16.0f, TilePos.y * 32.0f + 16.0f);
	CTile *pTile = GameServer()->Collision()->GetMineTeeTileAt(WorldTilePos);
	if(!pTile)
		return;

	const int TileIndex = pTile->m_Index;
	const int ItemID = TileIndex + NUM_WEAPONS;
	CBlockManager::CBlockInfo *pBlockInfo = GameServer()->BlockManager()->GetBlockInfo(TileIndex);
	if(!pBlockInfo)
		return;

	GameServer()->CreateBlockRubble(WorldTilePos, TileIndex);
	GameServer()->SendTileModif(-1, TilePos, GameServer()->Layers()->GetMineTeeGroupIndex(), GameServer()->Layers()->GetMineTeeLayerIndex(), 0, 0, 0);
	GameServer()->Collision()->ModifTile(TilePos, GameServer()->Layers()->GetMineTeeGroupIndex(), GameServer()->Layers()->GetMineTeeLayerIndex(), 0, 0, 0);

	if(pBlockInfo->m_Explode)
	{
		GameServer()->CreateExplosion(WorldTilePos, ClientID, ItemID, false, -1);
		GameServer()->CreateSound(WorldTilePos, SOUND_GRENADE_EXPLODE, CClientMask().set());
	}
	else if(!pBlockInfo->m_vOnBreak.empty())
	{
		for(std::map<int, unsigned char>::iterator it = pBlockInfo->m_vOnBreak.begin(); it != pBlockInfo->m_vOnBreak.end(); ++it)
		{
			if(it->first == 0)
				continue;

			std::map<int, unsigned int>::iterator itProb = pBlockInfo->m_vProbabilityOnBreak.find(it->first);
			if(itProb != pBlockInfo->m_vProbabilityOnBreak.end() && itProb->second > 0 && rand() % (int)itProb->second == 0)
			{
				CPickup *pPickup = new CPickup(&GameServer()->m_World, POWERUP_BLOCK, it->first, 0, 0, 0);
				pPickup->m_Pos = WorldTilePos - vec2(8.0f, 8.0f);
				pPickup->m_Amount = it->second;
			}
		}
	}
	else
	{
		CPickup *pPickup = new CPickup(&GameServer()->m_World, POWERUP_BLOCK, TileIndex, 0, 0, 0);
		pPickup->m_Pos = WorldTilePos - vec2(8.0f, 8.0f);
	}

	GameServer()->CreateSound(WorldTilePos, SOUND_DESTROY_BLOCK, CClientMask().set());

	// TODO(MineTee): drop the content of chests and remove signs (needs the chest/sign storage)
}

bool CGameControllerMineTee::TakeBlockDamage(vec2 WorldPos, int WeaponItemID, int Dmg, int Owner)
{
	CTile *pTile = GameServer()->Collision()->GetMineTeeTileAt(WorldPos);
	if(pTile && pTile->m_Index > 0)
	{
		const ivec2 TilePos = ivec2(WorldPos.x / 32, WorldPos.y / 32);
		if(!CheckBlockPosition(TilePos))
			return false;

		pTile->m_MustBe0 = (unsigned char)std::max(0, (int)pTile->m_MustBe0 - Dmg);

		if(pTile->m_MustBe0 == 0)
		{
			if(WeaponItemID < NUM_WEAPONS)
				OnPlayerDestroyBlock(Owner, TilePos);
			return true;
		}

		ModifTile(TilePos, pTile->m_Index, pTile->m_MustBe0);
		GameServer()->CreateSound(WorldPos, SOUND_DESTROY_BLOCK, CClientMask().set());
		return true;
	}

	return false;
}

void CGameControllerMineTee::OnClientActiveBlock(int ClientID)
{
	CCharacter *pChar = GameServer()->GetPlayerChar(ClientID);
	if(!pChar)
		return;

	bool Actived = false;
	bool Collide = false;
	const vec2 NextPos = pChar->m_Pos + pChar->GetMouseDirection() * 32.0f;
	vec2 FinishPos;

	if(GameServer()->Collision()->GetMineTeeTileIndexAt(pChar->m_Pos) != 0)
	{
		FinishPos = pChar->m_Pos;
		Collide = true;
	}
	else if(GameServer()->Collision()->GetMineTeeTileIndexAt(NextPos) != 0)
	{
		FinishPos = NextPos;
		Collide = true;
	}

	if(Collide)
	{
		const int MTTIndex = GameServer()->Collision()->GetMineTeeTileIndexAt(FinishPos);
		CBlockManager::CBlockInfo *pBlockInfo = GameServer()->BlockManager()->GetBlockInfo(MTTIndex);

		if(!pBlockInfo || pBlockInfo->m_Functionality.m_aType[0] == 0)
		{
			pChar->m_ActiveBlockId = -1;
			return;
		}

		const ivec2 FinishMapPos = ivec2(FinishPos.x / 32, FinishPos.y / 32);
		const int BlockID = FinishMapPos.y * GameServer()->Collision()->GetWidth() + FinishMapPos.x;

		// check if block are used by other player
		for(int i = 0; i < MAX_CLIENTS; i++)
		{
			CCharacter *pCompChar = GameServer()->GetPlayerChar(i);
			if(!pCompChar || i == ClientID)
				continue;

			if(pCompChar->m_ActiveBlockId == BlockID)
			{
				char aBuf[128];
				str_format(aBuf, sizeof(aBuf), "'%s' is using this...", Server()->ClientName(ClientID));
				GameServer()->SendChatTarget(ClientID, aBuf);
				pChar->m_ActiveBlockId = -1;
				return;
			}
		}

		if(str_comp(pBlockInfo->m_Functionality.m_aType, "chest") == 0)
		{
			// TODO(MineTee): open the chest storage (needs the chest storage)
		}
		else if(str_comp(pBlockInfo->m_Functionality.m_aType, "sign") == 0)
		{
			// TODO(MineTee): show the sign text (needs the sign storage)
		}
		else if(str_comp(pBlockInfo->m_Functionality.m_aType, "craft-table") == 0)
		{
			pChar->m_ActiveBlockId = BlockID;
			SendCellsData(ClientID, CELLS_CRAFT_TABLE);
			Actived = true;
		}
		else if(str_comp(pBlockInfo->m_Functionality.m_aType, "bed") == 0)
		{
			const vec2 NewHomePos = vec2(FinishPos.x, FinishPos.y - 32.0f - 16.0f);
			if(m_aBedPos[ClientID] != NewHomePos)
			{
				m_aBedPos[ClientID] = NewHomePos;
				GameServer()->SendChatTarget(ClientID, "Home changed successfully!");
			}
		}
	}

	if(!Actived)
		pChar->m_ActiveBlockId = -1;
}

void CGameControllerMineTee::OnClientMoveCell(int ClientID, int From, int To, unsigned char Qty)
{
	CCharacter *pChar = GameServer()->GetPlayerChar(ClientID);
	if(!pChar || pChar->m_ActiveBlockId == -1 || Qty == 0 || From == To)
		return;

	int CellsType = CELLS_NONE;
	if(pChar->m_ActiveBlockId > 0)
	{
		const int x = pChar->m_ActiveBlockId % GameServer()->Collision()->GetWidth();
		const int y = pChar->m_ActiveBlockId / GameServer()->Collision()->GetWidth();
		const vec2 BlockPos = vec2(x * 32.0f + 16.0f, y * 32.0f + 16.0f);

		const int MTTIndex = GameServer()->Collision()->GetMineTeeTileIndexAt(BlockPos);
		CBlockManager::CBlockInfo *pBlockInfo = GameServer()->BlockManager()->GetBlockInfo(MTTIndex);
		if(!pBlockInfo)
		{
			SendCellsData(ClientID, CELLS_NONE);
			return;
		}

		if(str_comp(pBlockInfo->m_Functionality.m_aType, "craft-table") == 0)
			CellsType = CELLS_CRAFT_TABLE;
		else if(str_comp(pBlockInfo->m_Functionality.m_aType, "chest") == 0)
			CellsType = CELLS_CHEST;
	}
	else if(pChar->m_ActiveBlockId == -2)
		CellsType = CELLS_INVENTORY;

	if(CellsType == CELLS_CHEST)
	{
		// TODO(MineTee): chest storage not ported yet
		SendCellsData(ClientID, CellsType);
		return;
	}

	CPlayer *pPlayer = pChar->GetPlayer();
	CCellData *pCellFrom = nullptr;
	CCellData *pCellTo = nullptr;
	bool IsFromCraftRes = false;
	bool IsToCraftZone = false;
	bool IsFromCraftZone = false;

	// get From & To
	if(From < NUM_CELLS_LINE)
		pCellFrom = &pChar->m_FastInventory[From];
	else
	{
		if(CellsType == CELLS_INVENTORY || CellsType == CELLS_CRAFT_TABLE)
		{
			if(From >= NUM_CELLS_LINE * 4)
			{
				IsFromCraftZone = true;
				const int FromID = From - NUM_CELLS_LINE * 4;
				if(FromID == NUM_CELLS_LINE)
					IsFromCraftRes = true;
				pCellFrom = &pPlayer->m_aCraft[FromID];
			}
			else
				pCellFrom = &pPlayer->m_aInventory[From - NUM_CELLS_LINE];
		}
	}

	if(To != -1)
	{
		if(To < NUM_CELLS_LINE)
			pCellTo = &pChar->m_FastInventory[To];
		else
		{
			if(CellsType == CELLS_INVENTORY || CellsType == CELLS_CRAFT_TABLE)
			{
				if(To >= NUM_CELLS_LINE * 4)
				{
					IsToCraftZone = true;
					const int ToID = To - NUM_CELLS_LINE * 4;
					if(ToID == NUM_CELLS_LINE)
					{
						SendCellsData(ClientID, CellsType);
						return;
					}
					pCellTo = &pPlayer->m_aCraft[ToID];
				}
				else
					pCellTo = &pPlayer->m_aInventory[To - NUM_CELLS_LINE];
			}
		}
	}

	// can't move from craft result to craft zone
	if(IsFromCraftRes && IsToCraftZone)
	{
		SendCellsData(ClientID, CellsType);
		return;
	}

	// do movement
	if(pCellFrom && pCellTo)
	{
		if(pCellFrom->m_ItemId < NUM_WEAPONS)
		{
			if(IsFromCraftRes && pCellTo->m_ItemId != 0) // crafted weapons only can move to empty cells
			{
				SendCellsData(ClientID, CellsType);
				return;
			}

			const CCellData TempCell = *pCellTo;
			*pCellTo = *pCellFrom;
			*pCellFrom = TempCell;
		}
		else
		{
			if(pCellTo->m_ItemId == pCellFrom->m_ItemId || pCellTo->m_ItemId == 0)
			{
				const int NewAmount = pCellTo->m_Amount + Qty;
				if(NewAmount > 255)
				{
					CPickup *pPickup = new CPickup(&GameServer()->m_World, POWERUP_DROPITEM, pCellFrom->m_ItemId, 0, 0, 0);
					pPickup->m_Pos = pChar->m_Pos;
					pPickup->m_Pos.y -= 18.0f;
					pPickup->m_Vel = vec2(((rand() % 2) == 0 ? 1 : -1) * (rand() % 10), -5.0f);
					pPickup->m_Amount = NewAmount - 255;
					pPickup->m_Owner = ClientID;
				}
				pCellTo->m_ItemId = pCellFrom->m_ItemId;
				pCellTo->m_Amount = (unsigned char)std::min(255, (int)pCellTo->m_Amount + Qty);
				pCellFrom->m_Amount -= Qty;
				if(pCellFrom->m_Amount == 0)
				{
					pCellFrom->m_ItemId = 0;
					pCellFrom->m_Amount = 0;
				}
			}
			else if(pCellFrom->m_Amount == Qty)
			{
				const CCellData TempCell = *pCellTo;
				*pCellTo = *pCellFrom;
				*pCellFrom = TempCell;
			}
			else
			{
				SendCellsData(ClientID, CellsType);
				return;
			}
		}

		if(IsFromCraftRes)
		{
			for(int i = 0; i < NUM_CELLS_LINE; i++)
			{
				if(pPlayer->m_aCraftRecipe[i].m_ItemId == 0)
					continue;

				if(pPlayer->m_aCraftRecipe[i].m_ItemId == pPlayer->m_aCraft[i].m_ItemId)
				{
					pPlayer->m_aCraft[i].m_Amount = (unsigned char)std::max(0, (int)pPlayer->m_aCraft[i].m_Amount - (int)pPlayer->m_aCraftRecipe[i].m_Amount);
					if(pPlayer->m_aCraft[i].m_Amount == 0)
						pPlayer->m_aCraft[i].m_ItemId = 0;
				}
			}
		}
	}
	else if(pCellFrom && !pCellTo && !IsFromCraftRes && pCellFrom->m_ItemId != 0) // drop item
	{
		CPickup *pPickup = new CPickup(&GameServer()->m_World, POWERUP_DROPITEM, pCellFrom->m_ItemId, 0, 0, 0);
		pPickup->m_Pos = pChar->m_Pos;
		pPickup->m_Pos.y -= 18.0f;
		pPickup->m_Vel = vec2(((rand() % 2) == 0 ? 1 : -1) * (rand() % 10), -5.0f);
		pPickup->m_Amount = pCellFrom->m_Amount;
		pPickup->m_Owner = ClientID;

		pCellFrom->m_ItemId = 0;
		pCellFrom->m_Amount = 0;
	}

	// check craft
	if(IsToCraftZone || IsFromCraftZone)
		CheckCraft(ClientID);

	SendCellsData(ClientID, CellsType);
	pChar->m_NeedSendFastInventory = true;
}

void CGameControllerMineTee::SendCellsData(int ClientID, int CellsType)
{
	CCharacter *pChar = GameServer()->GetPlayerChar(ClientID);
	if(!pChar)
		return;

	CPlayer *pPlayer = pChar->GetPlayer();

	CCellData aCells[NUM_CELLS_LINE * 5 + 1];
	int NumCells = 0;
	if(CellsType == CELLS_CHEST)
	{
		// TODO(MineTee): send the chest storage (needs the chest storage)
		NumCells = 0;
	}
	else // CELLS_INVENTORY, CELLS_NONE and CELLS_CRAFT_TABLE
	{
		NumCells = NUM_CELLS_LINE * 5 + 1;
		mem_copy(aCells, pChar->m_FastInventory, sizeof(CCellData) * NUM_CELLS_LINE);
		mem_copy(aCells + NUM_CELLS_LINE, pPlayer->m_aInventory, sizeof(CCellData) * NUM_CELLS_LINE * 3);
		mem_copy(aCells + NUM_CELLS_LINE * 4, pPlayer->m_aCraft, sizeof(CCellData) * (NUM_CELLS_LINE + 1));
	}

	if(NumCells > 0)
		GameServer()->SendCellData(ClientID, aCells, NumCells, CellsType);
}

void CGameControllerMineTee::CheckCraft(int ClientID)
{
	CCharacter *pChar = GameServer()->GetPlayerChar(ClientID);
	if(!pChar)
		return;

	CPlayer *pPlayer = pChar->GetPlayer();

	bool DoCraft = false;
	for(int q = 0; q < CBlockManager::MAX_BLOCKS; q++)
	{
		mem_zero(pPlayer->m_aCraftRecipe, sizeof(CCellData) * NUM_CELLS_LINE);

		CBlockManager::CBlockInfo *pBlockInfo = GameServer()->BlockManager()->GetBlockInfo(q);
		if(!pBlockInfo)
			continue;

		bool NoCrafts = false;
		for(int i = 0; i < NUM_CELLS_LINE; i++)
		{
			if(pBlockInfo->m_vCraft[i].empty())
			{
				NoCrafts = true;
				break;
			}

			std::map<int, unsigned char>::iterator it = pBlockInfo->m_vCraft[i].begin();
			while(it != pBlockInfo->m_vCraft[i].end())
			{
				if(it->first > 0 && pPlayer->m_aCraft[i].m_ItemId == 0)
				{
					pPlayer->m_aCraftRecipe[i].m_ItemId = it->first + NUM_WEAPONS;
					pPlayer->m_aCraftRecipe[i].m_Amount = it->second;
				}
				else if(it->first + NUM_WEAPONS == pPlayer->m_aCraft[i].m_ItemId
					&& it->second <= pPlayer->m_aCraft[i].m_Amount)
				{
					pPlayer->m_aCraftRecipe[i].m_ItemId = it->first + NUM_WEAPONS;
					pPlayer->m_aCraftRecipe[i].m_Amount = it->second;
					break;
				}

				++it;
			}
		}

		if(NoCrafts)
			continue;

		bool Crafted = true;
		for(int i = 0; i < NUM_CELLS_LINE; i++)
		{
			if(pPlayer->m_aCraftRecipe[i].m_ItemId != pPlayer->m_aCraft[i].m_ItemId)
			{
				Crafted = false;
				break;
			}
		}

		// q=0, omit Air
		if(Crafted && q != 0)
		{
			pPlayer->m_aCraft[NUM_CELLS_LINE].m_ItemId = q + NUM_WEAPONS;
			pPlayer->m_aCraft[NUM_CELLS_LINE].m_Amount = pBlockInfo->m_CraftNum;
			DoCraft = true;
			break;
		}
		else
		{
			mem_zero(pPlayer->m_aCraftRecipe, sizeof(CCellData) * NUM_CELLS_LINE);
			pPlayer->m_aCraft[NUM_CELLS_LINE].m_ItemId = 0;
			pPlayer->m_aCraft[NUM_CELLS_LINE].m_Amount = 0;
			if(q == 0)
				break;
		}
	}

	if(!DoCraft)
	{
		// weapon recipes (item ids of the ingredients are block ids,
		// NUM_WEAPONS is added when comparing them with the craft grid)
		static const CCellData s_WeaponsRecipes[NUM_WEAPONS][NUM_CELLS_LINE] =
		{
			{ {0,0}, {0,0}, {0,0}, {0,0}, {0,0}, {0,0}, {0,0}, {0,0}, {0,0} }, // WEAPON_NONE
			{ {4,1}, {4,1}, {4,1}, {0,0}, {40,1}, {0,0}, {0,0}, {40,1}, {0,0} }, // WEAPON_HAMMER
			{ {212,4}, {212,4}, {212,4}, {0,0}, {4,2}, {0,0}, {4,2}, {0,0}, {0,0} }, // WEAPON_GUN
			{ {212,8}, {212,8}, {212,8}, {0,0}, {4,2}, {212,8}, {4,2}, {0,0}, {0,0} }, // WEAPON_SHOTGUN
			{ {212,4}, {212,4}, {212,4}, {212,4}, {212,4}, {212,4}, {31,2}, {4,2}, {31,2} }, // WEAPON_GRENADE
			{ {213,4}, {213,4}, {213,4}, {0,0}, {212,1}, {0,0}, {212,1}, {0,0}, {0,0} }, // WEAPON_RIFLE
			{ {0,0}, {0,0}, {0,0}, {0,0}, {0,0}, {0,0}, {0,0}, {0,0}, {0,0} }, // WEAPON_LASER
			{ {0,0}, {0,0}, {0,0}, {0,0}, {0,0}, {0,0}, {0,0}, {0,0}, {0,0} }, // WEAPON_NINJA
			{ {1,2}, {1,2}, {1,2}, {0,0}, {40,1}, {0,0}, {0,0}, {40,1}, {0,0} }, // WEAPON_HAMMER_STONE
			{ {212,1}, {212,1}, {212,1}, {0,0}, {40,1}, {0,0}, {0,0}, {40,1}, {0,0} }, // WEAPON_HAMMER_IRON
		};
		static const int s_Amounts[NUM_WEAPONS] = { 0, 255, 200, 150, 25, 15, 0, 0, 255, 255 };

		for(int q = 0; q < NUM_WEAPONS; q++)
		{
			mem_zero(pPlayer->m_aCraftRecipe, sizeof(CCellData) * NUM_CELLS_LINE);
			for(int i = 0; i < NUM_CELLS_LINE; i++)
			{
				if(s_WeaponsRecipes[q][i].m_ItemId > 0 && pPlayer->m_aCraft[i].m_ItemId == 0)
				{
					pPlayer->m_aCraftRecipe[i].m_ItemId = s_WeaponsRecipes[q][i].m_ItemId + NUM_WEAPONS;
					pPlayer->m_aCraftRecipe[i].m_Amount = s_WeaponsRecipes[q][i].m_Amount;
				}
				else if(s_WeaponsRecipes[q][i].m_ItemId + NUM_WEAPONS == pPlayer->m_aCraft[i].m_ItemId
					&& s_WeaponsRecipes[q][i].m_Amount <= pPlayer->m_aCraft[i].m_Amount)
				{
					pPlayer->m_aCraftRecipe[i].m_ItemId = s_WeaponsRecipes[q][i].m_ItemId + NUM_WEAPONS;
					pPlayer->m_aCraftRecipe[i].m_Amount = s_WeaponsRecipes[q][i].m_Amount;
				}
			}

			bool Crafted = true;
			for(int i = 0; i < NUM_CELLS_LINE; i++)
			{
				if(pPlayer->m_aCraftRecipe[i].m_ItemId != pPlayer->m_aCraft[i].m_ItemId)
				{
					Crafted = false;
					break;
				}
			}

			if(Crafted)
			{
				pPlayer->m_aCraft[NUM_CELLS_LINE].m_ItemId = q;
				pPlayer->m_aCraft[NUM_CELLS_LINE].m_Amount = s_Amounts[q];
				break;
			}
			else
			{
				pPlayer->m_aCraft[NUM_CELLS_LINE].m_ItemId = 0;
				pPlayer->m_aCraft[NUM_CELLS_LINE].m_Amount = 0;
			}
		}
	}
}
//