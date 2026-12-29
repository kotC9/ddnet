/* (c) Alexandre Díaz. See licence.txt in the root of the distribution for more information. */
/* If you are missing that file, acquire a complete release at https://github.com/CytraL/MineTee */

#include "minetee.h"

#include <engine/shared/config.h>
#include <engine/shared/console.h>
#include <game/server/entities/character.h>
#include <game/server/gamecontext.h>
#include <game/server/player.h>

// MineTee chat / console commands, registered from CGameContext::Init through
// gamemodes/minetee_chat_commands.h. Kept out of game/ddracechat.h so DDNet's
// client command autocomplete (and its console checksum) does not change.

CGameControllerMineTee *CGameContext::MineTeeController(int ClientID)
{
	auto *pController = dynamic_cast<CGameControllerMineTee *>(m_pController);
	if(!pController)
	{
		if(ClientID >= 0)
			SendChatTarget(ClientID, "MineTee commands need sv_gametype minetee.");
		return nullptr;
	}
	if(ClientID < 0 || ClientID >= MAX_CLIENTS || !m_apPlayers[ClientID])
		return nullptr;
	return pController;
}

void CGameContext::ConText(IConsole::IResult *pResult, void *pUserData)
{
	CGameContext *pSelf = (CGameContext *)pUserData;
	const int ClientID = pResult->m_ClientID;
	CGameControllerMineTee *pController = pSelf->MineTeeController(ClientID);
	if(!pController)
		return;

	// reuse the chat hook: it handles the sign lookup, ownership and the feedback
	const char *pText = pResult->NumArguments() > 0 ? pResult->GetString(0) : "";
	char aCommand[MAX_INPUT_SIZE];
	str_format(aCommand, sizeof(aCommand), "/text %s", pText);
	pController->OnPlayerChat(ClientID, 0, aCommand);
}

void CGameContext::ConMineTee(IConsole::IResult *pResult, void *pUserData)
{
	CGameContext *pSelf = (CGameContext *)pUserData;
	const int ClientID = pResult->m_ClientID;
	CGameControllerMineTee *pController = pSelf->MineTeeController(ClientID);
	if(!pController)
		return;

	char aBuf[256];
	str_format(aBuf, sizeof(aBuf), "MineTee world '%s' %dx%d tiles", pSelf->Server()->GetMapName(),
		pSelf->Collision()->GetWidth(), pSelf->Collision()->GetHeight());
	pSelf->SendChatTarget(ClientID, aBuf);
	unsigned char aHotbarIds[2] = {0, 0};
	if(ClientID >= 0 && ClientID < MAX_CLIENTS && pSelf->m_apPlayers[ClientID])
	{
		for(int i = 0; i < 2; i++)
		{
			const unsigned char ItemId = pSelf->m_apPlayers[ClientID]->m_aInventory[i].m_ItemId;
			aHotbarIds[i] = ItemId >= NUM_WEAPONS ? ItemId - NUM_WEAPONS : 0;
		}
	}
	str_format(aBuf, sizeof(aBuf), "chests: %zu, signs: %zu, hotbar: id %u / id %u",
		pController->ChestCount(), pController->SignCount(), aHotbarIds[0], aHotbarIds[1]);
	pSelf->SendChatTarget(ClientID, aBuf);
	str_format(aBuf, sizeof(aBuf), "world save: worlds/%s/minetee.dat (mt_savemap), help: /minetee",
		pSelf->Server()->GetMapName());
	pSelf->SendChatTarget(ClientID, aBuf);
}

void CGameContext::ConSetBlock(IConsole::IResult *pResult, void *pUserData)
{
	CGameContext *pSelf = (CGameContext *)pUserData;
	const int ClientID = pResult->m_ClientID;
	CGameControllerMineTee *pController = pSelf->MineTeeController(ClientID);
	if(!pController)
		return;

	const int Slot = pResult->GetInteger(0);
	if(Slot < 0 || Slot >= CGameControllerMineTee::NUM_ACTIVE_BLOCKS)
	{
		pSelf->SendChatTarget(ClientID, "Hotbar slot must be 0 or 1.");
		return;
	}

	const int BlockId = pResult->GetInteger(1);
	const CBlockManager::CBlockInfo *pBlockInfo = pSelf->BlockManager()->GetBlockInfo(BlockId);
	if(!pBlockInfo || pBlockInfo->m_OnPut == -1)
	{
		pSelf->SendChatTarget(ClientID, "Unknown or unplaceable block id (see blocks.json).");
		return;
	}

	if(!pController->SetHotbarItem(ClientID, Slot, BlockId, 64))
	{
		pSelf->SendChatTarget(ClientID, "Cannot set that hotbar slot.");
		return;
	}
	char aBuf[128];
	str_format(aBuf, sizeof(aBuf), "Hotbar slot %d now holds block '%s' (id %d) x64.", Slot,
		pBlockInfo->m_aName, BlockId);
	pSelf->SendChatTarget(ClientID, aBuf);
}

void CGameContext::ConMtSaveMap(IConsole::IResult *pResult, void *pUserData)
{
	CGameContext *pSelf = (CGameContext *)pUserData;
	if(!pSelf->GetController())
		return;

	pSelf->GetController()->SaveData();
	if(pResult->m_ClientID >= 0)
		pSelf->SendChatTarget(pResult->m_ClientID, "MineTee world saved.");
}

// test helper: print the mt-break tiles around the caller so tooling can pick
// placement targets that have the solid ground the placement ray needs
void CGameContext::ConMtDumpArea(IConsole::IResult *pResult, void *pUserData)
{
	CGameContext *pSelf = (CGameContext *)pUserData;
	if(pResult->m_ClientID < 0 || !pSelf->m_apPlayers[pResult->m_ClientID])
		return;
	CCharacter *pChr = pSelf->m_apPlayers[pResult->m_ClientID]->GetCharacter();
	if(!pChr)
	{
		pSelf->SendChatTarget(pResult->m_ClientID, "dumparea needs an alive character.");
		return;
	}

	const int Radius = pResult->NumArguments() ? pResult->GetInteger(0) : 4;
	const int Ctx = pChr->m_Pos.x / 32;
	const int Cty = pChr->m_Pos.y / 32;
	char aLine[512];
	for(int Y = Cty - Radius; Y <= Cty + Radius; Y++)
	{
		str_format(aLine, sizeof(aLine), "row %d:", Y);
		for(int X = Ctx - Radius; X <= Ctx + Radius; X++)
		{
			const int Index = pSelf->Collision()->MineTeeTileIndexAt(vec2(X * 32.0f + 16.0f, Y * 32.0f + 16.0f));
			const char *pName = ".";
			if(Index > 0)
			{
				const CBlockManager::CBlockInfo *pInfo = pSelf->BlockManager()->GetBlockInfo(Index);
				if(pInfo && pInfo->m_aName[0])
					pName = pInfo->m_aName;
				else
					pName = "?";
			}
			str_append(aLine, " ", sizeof(aLine));
			str_append(aLine, pName, sizeof(aLine));
		}
		pSelf->SendChatTarget(pResult->m_ClientID, aLine);
	}
}

// test helper: report the ambient day/night darkness and the mt-light tile value
// at the caller's position, mirrors what CanSpawnBot's light check reads
void CGameContext::ConMtLightLevel(IConsole::IResult *pResult, void *pUserData)
{
	CGameContext *pSelf = (CGameContext *)pUserData;
	if(pResult->m_ClientID < 0 || !pSelf->m_apPlayers[pResult->m_ClientID])
		return;
	CCharacter *pChr = pSelf->m_apPlayers[pResult->m_ClientID]->GetCharacter();
	if(!pChr)
	{
		pSelf->SendChatTarget(pResult->m_ClientID, "lightlevel needs an alive character.");
		return;
	}

	CGameControllerMineTee *pController = pSelf->MineTeeController(pResult->m_ClientID);
	bool IsDay = false;
	int64_t Time = 0;
	if(pController)
		pController->GetServerTime(&IsDay, &Time);

	const CMapItemLayerTilemap *pLightMap = pSelf->Layers()->MineTeeLightsLayer();
	CTile *pLights = pSelf->Layers()->MineTeeLightsTiles();
	int TileLight = -1;
	if(pLightMap && pLights)
		TileLight = pLights[(int)(pChr->m_Pos.y / 32) * pLightMap->m_Width + (int)(pChr->m_Pos.x / 32)].m_Index;

	char aBuf[128];
	str_format(aBuf, sizeof(aBuf), "mt-light: level=%d tile=%d day=%s time=%llds",
		pSelf->GetController()->GetMtLightLevel(), TileLight, IsDay ? "yes" : "no", (long long)Time);
	pSelf->SendChatTarget(pResult->m_ClientID, aBuf);
}

// test helper: shift the day/night clock, e.g. mt_settime 160 jumps into the night
void CGameContext::ConMtSetTime(IConsole::IResult *pResult, void *pUserData)
{
	CGameContext *pSelf = (CGameContext *)pUserData;
	if(pResult->NumArguments() != 1)
		return;
	auto *pController = dynamic_cast<CGameControllerMineTee *>(pSelf->m_pController);
	if(!pController)
		return;
	pController->SetServerTime(pResult->GetInteger(0));
	if(pResult->m_ClientID >= 0)
		pSelf->SendChatTarget(pResult->m_ClientID, "mt clock shifted.");
}

// test helper: move the calling character to a tile center, used by scripts to
// leave the world spawn protection zone without modelling a walker
void CGameContext::ConMtWarp(IConsole::IResult *pResult, void *pUserData)
{
	CGameContext *pSelf = (CGameContext *)pUserData;
	if(pResult->m_ClientID < 0 || !pSelf->m_apPlayers[pResult->m_ClientID])
		return;
	CCharacter *pChr = pSelf->m_apPlayers[pResult->m_ClientID]->GetCharacter();
	if(!pChr)
	{
		pSelf->SendChatTarget(pResult->m_ClientID, "warp needs an alive character.");
		return;
	}

	// stay inside the map, a warp into the void would only drop the character out
	// of the world and force a respawn somewhere else
	const int TileX = pResult->GetInteger(0);
	const int TileY = pResult->GetInteger(1);
	if(TileX < 0 || TileY < 0 || TileX >= pSelf->Collision()->GetWidth() || TileY >= pSelf->Collision()->GetHeight())
	{
		pSelf->SendChatTarget(pResult->m_ClientID, "Warp target outside the map.");
		return;
	}

	CCharacterCore Core = pChr->GetCore();
	Core.m_Pos = vec2(TileX * 32.0f + 16.0f, TileY * 32.0f + 16.0f);
	Core.m_Vel = vec2(0.0f, 0.0f);
	pChr->SetCore(Core);

	char aBuf[128];
	str_format(aBuf, sizeof(aBuf), "Warped to tile (%d,%d).", TileX, TileY);
	pSelf->SendChatTarget(pResult->m_ClientID, aBuf);
}

// B3 crafting UI for clients without a drag-and-drop window: /recipe lists the
// blocks.json recipes (or one recipe in detail), /craft runs a recipe straight
// out of the inventory. The drag-and-drop path stays the craft-table window.
void CGameContext::ConMtRecipe(IConsole::IResult *pResult, void *pUserData)
{
	CGameContext *pSelf = (CGameContext *)pUserData;
	CBlockManager *pBlocks = pSelf->BlockManager();
	char aBuf[512];

	if(pResult->NumArguments() == 1)
	{
		const int BlockId = pResult->GetInteger(0);
		const CBlockManager::CBlockInfo *pInfo = pBlocks->GetBlockInfo(BlockId);
		if(!pInfo || BlockId <= 0)
		{
			pSelf->SendChatTarget(pResult->m_ClientID, "No such block id.");
			return;
		}
		bool Recipes = false;
		for(int i = 0; i < NUM_MT_CELLS_CRAFT - 1 && !Recipes; i++)
			Recipes = !pInfo->m_vCraft[i].empty();
		if(!Recipes)
		{
			pSelf->SendChatTarget(pResult->m_ClientID, "That block has no craft recipe.");
			return;
		}
		str_format(aBuf, sizeof(aBuf), "recipe for %d=%s x%d, cells:", BlockId, pInfo->m_aName, pInfo->m_CraftNum);
		pSelf->SendChatTarget(pResult->m_ClientID, aBuf);
		for(int i = 0; i < NUM_MT_CELLS_CRAFT - 1; i++)
		{
			if(pInfo->m_vCraft[i].empty())
				continue;
			str_format(aBuf, sizeof(aBuf), " cell %d:", i);
			for(const auto &Craft : pInfo->m_vCraft[i])
			{
				const CBlockManager::CBlockInfo *pWant = pBlocks->GetBlockInfo(Craft.first);
				str_format(aBuf + str_length(aBuf), sizeof(aBuf) - str_length(aBuf), " %d=%s x%d", Craft.first,
					pWant && pWant->m_aName[0] ? pWant->m_aName : "?", Craft.second);
			}
			pSelf->SendChatTarget(pResult->m_ClientID, aBuf);
		}
		return;
	}

	int Num = 0;
	for(int q = 1; q < CBlockManager::MAX_BLOCKS; q++)
	{
		const CBlockManager::CBlockInfo *pInfo = pBlocks->GetBlockInfo(q);
		if(!pInfo)
			continue;
		bool Recipes = false;
		for(int i = 0; i < NUM_MT_CELLS_CRAFT - 1 && !Recipes; i++)
			Recipes = !pInfo->m_vCraft[i].empty();
		if(!Recipes)
			continue;
		++Num;
		str_format(aBuf, sizeof(aBuf), "#%d %s x%d", q, pInfo->m_aName, pInfo->m_CraftNum);
		pSelf->SendChatTarget(pResult->m_ClientID, aBuf);
	}
	str_format(aBuf, sizeof(aBuf), "%d craftable blocks, /recipe <id> for one, /craft <id> to make it.", Num);
	pSelf->SendChatTarget(pResult->m_ClientID, aBuf);
}

void CGameContext::ConMtCraft(IConsole::IResult *pResult, void *pUserData)
{
	CGameContext *pSelf = (CGameContext *)pUserData;
	if(pResult->NumArguments() != 1)
		return;

	CGameControllerMineTee *pController = pSelf->MineTeeController(pResult->m_ClientID);
	if(!pController)
		return;

	const int BlockId = pResult->GetInteger(0);
	char aBuf[128];
	if(pController->CraftRecipeFromInventory(pResult->m_ClientID, BlockId))
	{
		const CBlockManager::CBlockInfo *pInfo = pSelf->BlockManager()->GetBlockInfo(BlockId);
		str_format(aBuf, sizeof(aBuf), "Crafted %d=%s.", BlockId, pInfo && pInfo->m_aName[0] ? pInfo->m_aName : "?");
	}
	else
		str_format(aBuf, sizeof(aBuf), "Cannot craft %d: no recipe or no materials.", BlockId);
	pSelf->SendChatTarget(pResult->m_ClientID, aBuf);
}

// mt_give takes a client id, /give gives to the caller itself; both land here
void CGameContext::ConMtGive(IConsole::IResult *pResult, void *pUserData)
{
	CGameContext *pSelf = (CGameContext *)pUserData;
	CGameControllerMineTee *pController = dynamic_cast<CGameControllerMineTee *>(pSelf->GetController());
	if(!pController)
	{
		if(pResult->m_ClientID >= 0)
			pSelf->SendChatTarget(pResult->m_ClientID, "MineTee commands need sv_gametype minetee.");
		return;
	}

	const int Args = pResult->NumArguments();
	int Target = pResult->m_ClientID;
	int BlockArg = 0;
	int AmountArg = -1;
	if(Args == 3)
	{
		Target = pResult->GetInteger(0);
		BlockArg = 1;
		AmountArg = 2;
	}
	else if(Args == 2)
		AmountArg = 1; // chat '/give <block id> <amount>'
	if(Args < 1 || Args > 3)
	{
		if(pResult->m_ClientID >= 0)
			pSelf->SendChatTarget(pResult->m_ClientID, "Usage: /give <block id> [amount], mt_give <client id> <block id> <amount>.");
		return;
	}

	if(Target < 0 || Target >= MAX_CLIENTS || !pSelf->m_apPlayers[Target] || !pSelf->m_apPlayers[Target]->GetCharacter())
	{
		if(pResult->m_ClientID >= 0)
			pSelf->SendChatTarget(pResult->m_ClientID, "No player with that id.");
		return;
	}

	const int BlockId = pResult->GetInteger(BlockArg);
	const CBlockManager::CBlockInfo *pBlockInfo = pSelf->BlockManager()->GetBlockInfo(BlockId);
	if(!pBlockInfo)
	{
		pSelf->SendChatTarget(Target, "Unknown block id (see blocks.json).");
		return;
	}

	int Amount = AmountArg >= 0 ? pResult->GetInteger(AmountArg) : 1;
	Amount = clamp(Amount, 1, 255);

	CPlayer *pPlayer = pSelf->m_apPlayers[Target];
	// item cells are numbered like the inventory: below NUM_WEAPONS a weapon, a
	// block id sits NUM_WEAPONS higher (see cell_data.h)
	if(!pPlayer->AddInventoryCells(NUM_WEAPONS + BlockId, Amount))
	{
		pSelf->SendChatTarget(Target, "Your inventory has no room for that block.");
		return;
	}

	// refresh whatever cell view the target currently has open
	pController->SendCellsData(Target, CELLS_MT_NONE);

	char aBuf[256];
	str_format(aBuf, sizeof(aBuf), "Gave you %d x '%s' (id %d), now carrying %d.", Amount, pBlockInfo->m_aName,
		BlockId, pPlayer->CountInventoryCells(NUM_WEAPONS + BlockId));
	pSelf->SendChatTarget(Target, aBuf);
}
