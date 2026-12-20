/* Ported from MineTee (c) Alexandre Díaz. See licence.txt in the root of the distribution for more information. */
/* MineTee */
#include "minetee.h"

#include <base/io.h>
#include <base/log.h>
#include <base/math.h>
#include <base/mem.h>
#include <base/str.h>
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
#include <cstdlib>

CGameControllerMineTee::CGameControllerMineTee(CGameContext *pGameServer) :
	IGameController(pGameServer)
{
	m_pGameType = "MineTee";

	// MineTee
	m_MapSpawn = vec2(0.0f, 0.0f);
	mem_zero(m_aBedPos, sizeof(m_aBedPos));
	m_AutoSaveTimer = time_get();
	for(int i = 0; i < MAX_CLIENTS; i++)
	{
		m_aFood[i] = MINETEE_FOOD_MAX;
		m_aLastFoodTick[i] = 0;
		m_aLastStarveTick[i] = 0;
	}
	LoadData();
	//
}

CGameControllerMineTee::~CGameControllerMineTee()
{
	for(auto &Chest : m_lpChests) // MineTee
	{
		free(Chest.second->m_apItems);
		free(Chest.second);
	}
}

// MineTee: hunger system tuning
constexpr int s_FoodLossInterval = 5; // seconds between food loss
constexpr int s_StarveInterval = 2; // seconds between starvation damage ticks
constexpr float s_HomeRadius = 96.0f; // distance to the bed that counts as "at home"

// MineTee: food value of an inventory item when eaten at home (0 = not food)
static int MineTeeFoodValue(int ItemID)
{
	if(ItemID >= NUM_WEAPONS)
	{
		switch(ItemID - NUM_WEAPONS)
		{
			case CBlockManager::MUSHROOM_RED:
				return 15;
			case CBlockManager::MUSHROOM_BROWN:
				return 10;
		}
	}
	return 0;
}

// MineTee
void CGameControllerMineTee::Tick()
{
	IGameController::Tick();

	UpdateFood();

	// periodically save the world so player builds persist (the world file
	// is always owned by this server, not just after generation)
	if(g_Config.m_SvMapAutoSave > 0 && time_get() - m_AutoSaveTimer >= g_Config.m_SvMapAutoSave * time_freq())
	{
		m_AutoSaveTimer = time_get();
		GameServer()->SaveWorld();
		SaveData(); // MineTee: persist chest/sign/map-spawn data
	}
}

void CGameControllerMineTee::SendFood(int ClientID)
{
	if(ClientID < 0 || ClientID >= MAX_CLIENTS)
		return;

	CMsgPacker Msg(NETMSGTYPE_SV_FOOD);
	Msg.AddInt(ClientID);
	Msg.AddInt(m_aFood[ClientID]);
	Server()->SendMsg(&Msg, MSGFLAG_VITAL, ClientID);
}

void CGameControllerMineTee::UpdateFood()
{
	const int NowTick = Server()->Tick();
	const int TickSpeed = Server()->TickSpeed();

	for(int ClientID = 0; ClientID < MAX_CLIENTS; ClientID++)
	{
		CCharacter *pChar = GameServer()->GetPlayerChar(ClientID);
		if(!pChar || !pChar->IsAlive())
			continue;

		// the food level slowly drops over time
		if(NowTick - m_aLastFoodTick[ClientID] >= TickSpeed * s_FoodLossInterval)
		{
			m_aLastFoodTick[ClientID] = NowTick;
			if(m_aFood[ClientID] > 0)
			{
				m_aFood[ClientID]--;
				SendFood(ClientID);
				if(m_aFood[ClientID] == 0)
					GameServer()->SendChatTarget(ClientID, "You are starving! Eat something (only at home) or you will lose health.");
			}
		}

		// with no food left, health starts to drain
		if(m_aFood[ClientID] == 0 && NowTick - m_aLastStarveTick[ClientID] >= TickSpeed * s_StarveInterval)
		{
			m_aLastStarveTick[ClientID] = NowTick;
			pChar->TakeDamage(vec2(0.0f, -1.0f), 1, ClientID, WEAPON_WORLD);
		}
	}
}

void CGameControllerMineTee::DoEat(int ClientID)
{
	CCharacter *pChar = GameServer()->GetPlayerChar(ClientID);
	if(!pChar)
		return;

	// eating is only possible at home, next to the player's bed
	const vec2 HomePos = m_aBedPos[ClientID];
	if(HomePos == vec2(0.0f, 0.0f) || length(pChar->m_Pos - HomePos) > s_HomeRadius)
	{
		GameServer()->SendChatTarget(ClientID, "You can only eat at home (near your bed)!");
		return;
	}

	if(m_aFood[ClientID] >= MINETEE_FOOD_MAX)
	{
		GameServer()->SendChatTarget(ClientID, "You are not hungry.");
		return;
	}

	// eat food items from the fast inventory and the backpack until full
	CPlayer *pPlayer = pChar->GetPlayer();
	int Eaten = 0;
	int FoodGained = 0;

	CCellData *aCells[2] = {pChar->m_FastInventory, pPlayer->m_aInventory};
	const int aCellCounts[2] = {NUM_CELLS_LINE, CPlayer::NUM_INVENTORY_CELLS};
	for(int c = 0; c < 2; c++)
	{
		for(int i = 0; i < aCellCounts[c]; i++)
		{
			CCellData *pCell = &aCells[c][i];
			const int FoodValue = MineTeeFoodValue(pCell->m_ItemId);
			if(FoodValue <= 0 || pCell->m_Amount == 0 || m_aFood[ClientID] >= MINETEE_FOOD_MAX)
				continue;

			--pCell->m_Amount;
			if(pCell->m_Amount == 0)
				pCell->m_ItemId = 0;
			Eaten++;
			FoodGained += FoodValue;
			m_aFood[ClientID] = std::min(MINETEE_FOOD_MAX, m_aFood[ClientID] + FoodValue);
		}
	}

	if(Eaten == 0)
	{
		GameServer()->SendChatTarget(ClientID, "You have no food in your inventory.");
		return;
	}

	SendFood(ClientID);
	pChar->m_NeedSendFastInventory = true;
	SendCellsData(ClientID, CELLS_NONE); // refresh the open inventory UI

	char aBuf[64];
	str_format(aBuf, sizeof(aBuf), "You ate %d food. Food level: %d/%d.", FoodGained, m_aFood[ClientID], MINETEE_FOOD_MAX);
	GameServer()->SendChatTarget(ClientID, aBuf);
}

void CGameControllerMineTee::OnCharacterSpawn(class CCharacter *pChr)
{
	IGameController::OnCharacterSpawn(pChr);

	// MineTee: starter weapons in the inventory (like the original MineTee);
	// the hammer gets 255 durability like the original server and the gun 10
	// rounds. The hammer cell becomes the active one, so the player can dig
	// right away.
	pChr->GiveItem(WEAPON_HAMMER, 255);
	pChr->GiveItem(WEAPON_GUN, 10);
	CCellData *pHammerCell = pChr->InInventory(WEAPON_HAMMER);
	if(pHammerCell && pHammerCell >= pChr->m_FastInventory && pHammerCell < pChr->m_FastInventory + NUM_CELLS_LINE)
		pChr->SetInventoryItem((int)(pHammerCell - pChr->m_FastInventory));

	// MineTee: sync the food level and restart the hunger timers
	const int ClientID = pChr->GetPlayer()->GetCid();
	if(ClientID >= 0 && ClientID < MAX_CLIENTS)
	{
		m_aLastFoodTick[ClientID] = Server()->Tick();
		m_aLastStarveTick[ClientID] = Server()->Tick();
		SendFood(ClientID);
	}
}

int CGameControllerMineTee::OnCharacterDeath(class CCharacter *pVictim, class CPlayer *pKiller, int Weapon)
{
	const int ModeSpecial = IGameController::OnCharacterDeath(pVictim, pKiller, Weapon);

	// MineTee: killing another player feeds the killer
	const int VictimCID = pVictim->GetPlayer()->GetCid();
	const int KillerCID = pKiller ? pKiller->GetCid() : -1;
	if(KillerCID >= 0 && KillerCID < MAX_CLIENTS && KillerCID != VictimCID && Weapon != WEAPON_GAME)
	{
		const int FoodGain = 4 * (NUM_WEAPONS - 1);
		m_aFood[KillerCID] = std::min(MINETEE_FOOD_MAX, m_aFood[KillerCID] + FoodGain);
		SendFood(KillerCID);

		char aBuf[64];
		str_format(aBuf, sizeof(aBuf), "You gained %d food!", FoodGain);
		GameServer()->SendChatTarget(KillerCID, aBuf);
	}

	return ModeSpecial;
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

	// MineTee: the generated world has no team spawns, everyone spawns at the
	// map spawn point found during world generation
	if(m_MapSpawn.x != 0.0f || m_MapSpawn.y != 0.0f)
	{
		*pOutPos = m_MapSpawn;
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

	// MineTee: create the chest/sign storage of functional blocks
	CBlockManager::CBlockInfo *pBlockInfo = GameServer()->BlockManager()->GetBlockInfo(BlockID);
	if(pBlockInfo && str_comp(pBlockInfo->m_Functionality.m_aType, "chest") == 0)
		CreateChestSingle(ClientID, TilePos, pBlockInfo->m_Functionality.m_NormalItems);
	else if(pBlockInfo && str_comp(pBlockInfo->m_Functionality.m_aType, "sign") == 0)
	{
		const int SignID = TilePos.y * GameServer()->Collision()->GetWidth() + TilePos.x;
		m_lpSigns.insert(std::make_pair(SignID, CSign(GameServer()->MineTeeClientKey(ClientID))));
	}
	//
}

void CGameControllerMineTee::OnPlayerDestroyBlock(int ClientID, ivec2 TilePos)
{
	log_info("minetee", "destroy block at %d,%d", TilePos.x, TilePos.y);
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

	// MineTee: drop the content of destroyed chests and remove destroyed signs
	if(str_comp(pBlockInfo->m_Functionality.m_aType, "chest") == 0)
	{
		const int ChestID = TilePos.y * GameServer()->Collision()->GetWidth() + TilePos.x;
		auto it = m_lpChests.find(ChestID);
		if(it != m_lpChests.end())
		{
			CChest *pChest = it->second;
			for(unsigned i = 0; i < pChest->m_NumItems; i++)
			{
				if(pChest->m_apItems[i].m_ItemId == 0)
					continue;

				CPickup *pPickup = new CPickup(&GameServer()->m_World, POWERUP_DROPITEM, pChest->m_apItems[i].m_ItemId, 0, 0, 0);
				pPickup->m_Pos = WorldTilePos;
				pPickup->m_Pos.y -= 18.0f;
				pPickup->m_Vel = vec2(((rand() % 2) == 0 ? 1 : -1) * (rand() % 10), -5.0f);
				pPickup->m_Amount = pChest->m_apItems[i].m_Amount;
				pPickup->m_Owner = ClientID;
			}
			m_lpChests.erase(it);
			free(pChest->m_apItems);
			free(pChest);
		}
	}
	else if(str_comp(pBlockInfo->m_Functionality.m_aType, "sign") == 0)
	{
		const int SignID = TilePos.y * GameServer()->Collision()->GetWidth() + TilePos.x;
		m_lpSigns.erase(SignID);
	}
	//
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
				str_format(aBuf, sizeof(aBuf), "'%s' is using this...", Server()->ClientName(pCompChar->GetPlayer()->GetCid())); // MineTee
				GameServer()->SendChatTarget(ClientID, aBuf);
				pChar->m_ActiveBlockId = -1;
				return;
			}
		}

		if(str_comp(pBlockInfo->m_Functionality.m_aType, "chest") == 0)
		{
			auto it = m_lpChests.find(BlockID); // MineTee
			if(it != m_lpChests.end())
			{
				const int NumChestItems = (int)it->second->m_NumItems;
				CCellData *pCellsData = (CCellData *)malloc(sizeof(CCellData) * (NumChestItems + NUM_CELLS_LINE));
				mem_copy(pCellsData, pChar->m_FastInventory, sizeof(CCellData) * NUM_CELLS_LINE);
				mem_copy(pCellsData + NUM_CELLS_LINE, it->second->m_apItems, sizeof(CCellData) * NumChestItems);
				GameServer()->SendCellData(ClientID, pCellsData, NumChestItems + NUM_CELLS_LINE, CELLS_CHEST);
				free(pCellsData);
				pChar->m_ActiveBlockId = BlockID;
				Actived = true;
			}
		}
		else if(str_comp(pBlockInfo->m_Functionality.m_aType, "sign") == 0)
		{
			auto it = m_lpSigns.find(BlockID); // MineTee
			if(it != m_lpSigns.end())
				GameServer()->SendChatTarget(ClientID, it->second.m_aText[0] != 0 ? it->second.m_aText : "EMPTY!");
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
		else if(CellsType == CELLS_CHEST) // MineTee
		{
			auto it = m_lpChests.find(pChar->m_ActiveBlockId);
			if(it != m_lpChests.end() && From - NUM_CELLS_LINE < (int)it->second->m_NumItems)
				pCellFrom = &it->second->m_apItems[From - NUM_CELLS_LINE];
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
			else if(CellsType == CELLS_CHEST) // MineTee
			{
				auto it = m_lpChests.find(pChar->m_ActiveBlockId);
				if(it != m_lpChests.end() && To - NUM_CELLS_LINE < (int)it->second->m_NumItems)
					pCellTo = &it->second->m_apItems[To - NUM_CELLS_LINE];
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
		auto it = m_lpChests.find(pChar->m_ActiveBlockId); // MineTee
		if(it != m_lpChests.end())
		{
			const int NumChestItems = (int)std::min<unsigned>(it->second->m_NumItems, (unsigned)(NUM_CELLS_LINE * 4));
			NumCells = NUM_CELLS_LINE + NumChestItems;
			mem_copy(aCells, pChar->m_FastInventory, sizeof(CCellData) * NUM_CELLS_LINE);
			mem_copy(aCells + NUM_CELLS_LINE, it->second->m_apItems, sizeof(CCellData) * NumChestItems);
		}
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

// MineTee
void CGameControllerMineTee::CreateChestSingle(int ClientID, ivec2 TilePos, int NumTiles, CCellData *pCellData)
{
	const int ChestID = TilePos.y * GameServer()->Collision()->GetWidth() + TilePos.x;

	CChest *pChest = (CChest *)malloc(sizeof(CChest));
	if(ClientID != -1)
		mem_copy(pChest->m_aOwnerKey, GameServer()->MineTeeClientKey(ClientID), sizeof(pChest->m_aOwnerKey));
	pChest->m_NumItems = NumTiles;
	if(NumTiles > 0)
	{
		pChest->m_apItems = (CCellData *)malloc(sizeof(CCellData) * NumTiles);
		mem_zero(pChest->m_apItems, sizeof(CCellData) * NumTiles);
		if(pCellData)
			mem_copy(pChest->m_apItems, pCellData, sizeof(CCellData) * NumTiles);
	}
	else
		pChest->m_apItems = nullptr;

	m_lpChests.insert(std::make_pair(ChestID, pChest));
}

bool CGameControllerMineTee::OnFunctionalBlock(int BlockID, ivec2 TilePos)
{
	// fill the chests placed by the map generator with random loot; blocks
	// that already have storage (player-placed or loaded from minetee.dat)
	// are kept untouched.
	CBlockManager::CBlockInfo *pBlockInfo = GameServer()->BlockManager()->GetBlockInfo(BlockID);
	if(!pBlockInfo || str_comp(pBlockInfo->m_Functionality.m_aType, "chest") != 0)
		return false;

	const int ChestID = TilePos.y * GameServer()->Collision()->GetWidth() + TilePos.x;
	if(m_lpChests.find(ChestID) != m_lpChests.end())
		return false;

	const int NumItems = pBlockInfo->m_Functionality.m_NormalItems;
	if(NumItems <= 0)
		return false;

	CCellData *pCellData = (CCellData *)malloc(sizeof(CCellData) * NumItems);
	for(int i = 0; i < NumItems; i++)
	{
		pCellData[i].m_ItemId = 0;
		pCellData[i].m_Amount = 0;

		if(rand() % 10)
			continue;

		pCellData[i].m_Amount = (unsigned char)(rand() % 125);
		if(!pCellData[i].m_Amount)
			continue;

		int ItemID = 0;
		CBlockManager::CBlockInfo *pNBlockInfo = nullptr;
		do
		{
			ItemID = (rand() % (CBlockManager::MAX_BLOCKS + NUM_WEAPONS - 1)) + 1;
			pCellData[i].m_ItemId = (unsigned char)ItemID;
			pNBlockInfo = ItemID >= NUM_WEAPONS ? GameServer()->BlockManager()->GetBlockInfo(ItemID - NUM_WEAPONS) : nullptr;
		}
		while(ItemID >= NUM_WEAPONS && pNBlockInfo
			  && (str_find(pNBlockInfo->m_aName, "NOT USED") || GameServer()->BlockManager()->IsFluid(ItemID - NUM_WEAPONS)));
	}

	CreateChestSingle(-1, TilePos, NumItems, pCellData);
	free(pCellData);
	return true;
}

bool CGameControllerMineTee::OnChat(int ClientId, int Team, const char *pMsg)
{
	// MineTee: "/eat" eats food from the inventory (only possible at home)
	char aBuf[128];
	str_copy(aBuf, pMsg, sizeof(aBuf));
	char *pCmd = strtok(aBuf, " \n\t");
	if(pCmd && str_comp_nocase(pCmd, "/eat") == 0)
	{
		DoEat(ClientId);
		return false; // the command was handled, don't run it as a console command
	}

	// MineTee test aid: "/starve [food]" sets the food of every player
	// (default 0, which starts the starvation loop immediately) so effects
	// like the tombstone and the mining tests can run in a stable state
	if(pCmd && str_comp_nocase(pCmd, "/starve") == 0)
	{
		char *pArg = strtok(nullptr, " \n\t");
		int Food = pArg ? atoi(pArg) : 0;
		Food = std::clamp(Food, 0, MINETEE_FOOD_MAX);
		for(int i = 0; i < MAX_CLIENTS; i++)
		{
			m_aFood[i] = Food;
			m_aLastStarveTick[i] = Server()->Tick();
			SendFood(i);
		}
		return false;
	}

	// MineTee test aid: "/tp <tiles>" teleports the player <tiles> tiles to the
	// right of the map spawn, on top of the first solid tile, outside the
	// protected spawn zone, so the mining tests can run
	if(pCmd && str_comp_nocase(pCmd, "/tp") == 0)
	{
		CCharacter *pChar = GameServer()->GetPlayerChar(ClientId);
		if(pChar)
		{
			char *pArg = strtok(nullptr, " \n\t");
			const int Tiles = pArg ? atoi(pArg) : 40;
			// find the first solid tile in the column and stand on top of it
			const int Tx = (int)((m_MapSpawn.x + Tiles * 32.0f) / 32.0f);
			int Ty = (int)(m_MapSpawn.y / 32.0f);
			const int Height = GameServer()->Layers()->MineTeeLayer()->m_Height;
			while(Ty < Height && !GameServer()->Collision()->IsSolid(Tx * 32 + 16, Ty * 32 + 16, true))
				Ty++;
			if(Ty >= Height)
				Ty = (int)(m_MapSpawn.y / 32.0f);
			vec2 Pos(Tx * 32.0f + 16.0f, Ty * 32.0f - 29.0f);
			CCharacterCore NewCore = pChar->GetCore();
			NewCore.m_Pos = Pos;
			NewCore.m_Vel = vec2(0.0f, 0.0f);
			pChar->SetCore(NewCore);
			log_info("minetee", "tp player %d to %f,%f", ClientId, Pos.x, Pos.y);
		}
		return false;
	}

	// "/text <text>" changes the text of the sign the player is looking at.
	if(!pCmd || str_comp_nocase(pCmd, "/text") != 0)
		return true;

	CCharacter *pChar = GameServer()->GetPlayerChar(ClientId);
	if(!pChar)
		return false;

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

	if(!Collide)
	{
		GameServer()->SendChatTarget(ClientId, "Any block near to change text on it :/");
		return false;
	}

	const int MTTIndex = GameServer()->Collision()->GetMineTeeTileIndexAt(FinishPos);
	CBlockManager::CBlockInfo *pBlockInfo = GameServer()->BlockManager()->GetBlockInfo(MTTIndex);
	if(!pBlockInfo || pBlockInfo->m_Functionality.m_aType[0] == 0)
	{
		pChar->m_ActiveBlockId = -1;
		return false;
	}

	if(str_comp(pBlockInfo->m_Functionality.m_aType, "sign") != 0)
		return true;

	const int SignID = ((int)FinishPos.y / 32) * GameServer()->Collision()->GetWidth() + ((int)FinishPos.x / 32);
	auto it = m_lpSigns.find(SignID);
	if(it == m_lpSigns.end())
		return true;

	if(mem_comp(it->second.m_aOwnerKey, GameServer()->MineTeeClientKey(ClientId), sizeof(it->second.m_aOwnerKey)) == 0)
	{
		// the text starts after the "/text " prefix
		const char *pNewText = str_length(pMsg) > 6 ? pMsg + 6 : "";
		str_copy(it->second.m_aText, pNewText, sizeof(it->second.m_aText));
		GameServer()->SendChatTarget(ClientId, "Sign text changed successfully!");
	}
	else
		GameServer()->SendChatTarget(ClientId, "You aren't the owner of this sign!");

	return false;
}

void CGameControllerMineTee::LoadData()
{
	char aBuf[IO_MAX_PATH_LENGTH];
	str_format(aBuf, sizeof(aBuf), "worlds/%s/minetee.dat", g_Config.m_SvMap);

	IOHANDLE File = GameServer()->Storage()->OpenFile(aBuf, IOFLAG_READ, IStorage::TYPE_SAVE);
	if(!File)
		return;

	// file version
	short Version = 0;
	io_read(File, &Version, sizeof(short));
	if(Version < 1 || Version > 2) // MineTee: version 2 added the food levels
	{
		io_close(File);
		return;
	}

	unsigned ItemCount = 0;
	io_read(File, &ItemCount, sizeof(unsigned));

	for(unsigned q = 0; q < ItemCount; q++)
	{
		unsigned ItemType = 0;
		unsigned NumRegs = 0;
		io_read(File, &ItemType, sizeof(unsigned));
		io_read(File, &NumRegs, sizeof(unsigned));

		if(NumRegs == 0)
			continue;

		if(ItemType == TYPE_CHESTS)
		{
			for(unsigned i = 0; i < NumRegs; i++)
			{
				int ChestID = 0;
				io_read(File, &ChestID, sizeof(int)); // get ID

				CChest *pStoredChest = (CChest *)malloc(sizeof(CChest));
				io_read(File, pStoredChest, sizeof(CChest)); // get base chest
				if(pStoredChest->m_NumItems > 0)
				{
					pStoredChest->m_apItems = (CCellData *)malloc(sizeof(CCellData) * pStoredChest->m_NumItems);
					mem_zero(pStoredChest->m_apItems, sizeof(CCellData) * pStoredChest->m_NumItems);
					io_read(File, pStoredChest->m_apItems, sizeof(CCellData) * pStoredChest->m_NumItems); // get items
				}
				else
					pStoredChest->m_apItems = nullptr;

				m_lpChests.insert(std::make_pair(ChestID, pStoredChest));
			}
		}
		else if(ItemType == TYPE_SIGNS)
		{
			for(unsigned i = 0; i < NumRegs; i++)
			{
				int SignID = 0;
				CSign StoredSign(nullptr);
				io_read(File, &SignID, sizeof(int)); // get ID
				io_read(File, &StoredSign, sizeof(CSign)); // get base sign
				m_lpSigns.insert(std::make_pair(SignID, StoredSign));
			}
		}
		else if(ItemType == TYPE_MAP_SPAWN)
			io_read(File, &m_MapSpawn, sizeof(vec2)); // get map spawn
		else if(ItemType == TYPE_FOOD) // MineTee: persisted food levels
			io_read(File, m_aFood, sizeof(m_aFood));
	}

	io_close(File);
}

void CGameControllerMineTee::SaveData()
{
	char aBuf[IO_MAX_PATH_LENGTH];
	str_format(aBuf, sizeof(aBuf), "worlds/%s/minetee.dat", g_Config.m_SvMap);

	IOHANDLE File = GameServer()->Storage()->OpenFile(aBuf, IOFLAG_WRITE, IStorage::TYPE_SAVE);
	if(!File)
		return;

	// save file version
	short Version = 2; // MineTee: version 2 stores the food levels
	io_write(File, &Version, sizeof(short));

	// save item count (patched at the end, when the real count is known)
	unsigned ItemCount = 0;
	const int64_t ItemCountOffset = io_tell(File);
	io_write(File, &ItemCount, sizeof(unsigned));

	// save chests
	ItemCount = 1;
	unsigned ItemType = TYPE_CHESTS;
	io_write(File, &ItemType, sizeof(unsigned));
	unsigned NumRegs = (unsigned)m_lpChests.size();
	io_write(File, &NumRegs, sizeof(unsigned));
	for(auto it = m_lpChests.begin(); it != m_lpChests.end(); ++it)
	{
		io_write(File, &it->first, sizeof(int)); // the ID
		io_write(File, it->second, sizeof(CChest)); // the base info
		if(it->second->m_NumItems > 0)
			io_write(File, it->second->m_apItems, sizeof(CCellData) * it->second->m_NumItems); // chest items
	}

	// save signs
	++ItemCount;
	ItemType = TYPE_SIGNS;
	io_write(File, &ItemType, sizeof(unsigned));
	NumRegs = (unsigned)m_lpSigns.size();
	io_write(File, &NumRegs, sizeof(unsigned));
	for(auto it = m_lpSigns.begin(); it != m_lpSigns.end(); ++it)
	{
		io_write(File, &it->first, sizeof(int)); // the ID
		io_write(File, &it->second, sizeof(CSign)); // the base sign
	}

	// save map spawn
	++ItemCount;
	ItemType = TYPE_MAP_SPAWN;
	io_write(File, &ItemType, sizeof(unsigned));
	NumRegs = 1;
	io_write(File, &NumRegs, sizeof(unsigned));
	io_write(File, &m_MapSpawn, sizeof(vec2)); // the map spawn

	// save food levels (MineTee)
	++ItemCount;
	ItemType = TYPE_FOOD;
	io_write(File, &ItemType, sizeof(unsigned));
	NumRegs = 1;
	io_write(File, &NumRegs, sizeof(unsigned));
	io_write(File, m_aFood, sizeof(m_aFood));

	// now the item count is known, write it
	io_seek(File, ItemCountOffset, EIoSeekOrigin::START);
	io_write(File, &ItemCount, sizeof(unsigned));

	io_close(File);
}
//