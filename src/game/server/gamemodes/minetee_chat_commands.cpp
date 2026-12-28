/* (c) Alexandre Díaz. See licence.txt in the root of the distribution for more information. */
/* If you are missing that file, acquire a complete release at https://github.com/CytraL/MineTee */

#include "minetee.h"

#include <engine/shared/config.h>
#include <engine/shared/console.h>
#include <game/server/gamecontext.h>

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
	str_format(aBuf, sizeof(aBuf), "chests: %zu, signs: %zu, hotbar: id %u / id %u",
		pController->ChestCount(), pController->SignCount(),
		pController->ActiveBlocks()[0].m_ItemId, pController->ActiveBlocks()[1].m_ItemId);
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

	pController->SetActiveBlock(Slot, (unsigned char)BlockId);
	char aBuf[128];
	str_format(aBuf, sizeof(aBuf), "Hotbar slot %d now places block '%s' (id %d).", Slot,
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
