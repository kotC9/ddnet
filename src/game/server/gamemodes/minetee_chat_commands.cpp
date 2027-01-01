/* (c) Alexandre Díaz. See licence.txt in the root of the distribution for more information. */
/* If you are missing that file, acquire a complete release at https://github.com/CytraL/MineTee */

#include "minetee.h"

#include <engine/shared/config.h>
#include <engine/shared/console.h>
#include <game/server/entities/character.h>
#include <game/server/entities/minetee_item.h>
#include <game/server/entities/pet.h>
#include <game/server/entities/projectile.h>
#include <game/server/gamecontext.h>
#include <game/server/player.h>

#include <algorithm>
#include <vector>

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

void CGameContext::ConPet(IConsole::IResult *pResult, void *pUserData)
{
	CGameContext *pSelf = (CGameContext *)pUserData;
	const int ClientID = pResult->m_ClientID;
	CGameControllerMineTee *pController = pSelf->MineTeeController(ClientID);
	if(!pController)
		return;
	char aCommand[MAX_INPUT_SIZE];
	const char *pText = pResult->NumArguments() > 0 ? pResult->GetString(0) : "";
	str_format(aCommand, sizeof(aCommand), "/pet %s", pText);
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
		pSelf->SendChatTarget(ClientID, "Hotbar slot must be between 0 and 8.");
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

	const bool WorldSaved = pSelf->GetController()->SaveData();
	const bool MapSaved = pSelf->SaveMap();
	if(WorldSaved && MapSaved)
	{
		if(pResult->m_ClientID >= 0)
			pSelf->SendChatTarget(pResult->m_ClientID, "MineTee world saved.");
	}
	else if(pResult->m_ClientID >= 0)
	{
		pSelf->SendChatTarget(pResult->m_ClientID, "MineTee world save failed.");
	}
}

void CGameContext::ConMtReloadBlocks(IConsole::IResult *pResult, void *pUserData)
{
	CGameContext *pSelf = (CGameContext *)pUserData;
	if(!dynamic_cast<CGameControllerMineTee *>(pSelf->GetController()))
		return;
	const bool Success = pSelf->ReloadBlocks();
	dbg_msg("minetee_test", "reloadblocks: %s", Success ? "definitions reloaded" : "reload failed; previous definitions retained");
	if(pResult->m_ClientID >= 0)
		pSelf->SendChatTarget(pResult->m_ClientID, Success ? "Block definitions reloaded." : "Block reload failed; previous definitions retained.");
}

void CGameContext::ConMtGen(IConsole::IResult *pResult, void *pUserData)
{
	CGameContext *pSelf = (CGameContext *)pUserData;
	if(!dynamic_cast<CGameControllerMineTee *>(pSelf->GetController()) || !pSelf->Layers()->MineTeeLayer())
		return;
	const int Seed = pSelf->Config()->m_SvMapGenerationSeed;
	pSelf->m_MapGen.FillMap(Seed);
	if(!pSelf->SaveMap())
	{
		dbg_msg("minetee_test", "gen seed=%d: map save failed; reload not queued", Seed);
		if(pResult->m_ClientID >= 0)
			pSelf->SendChatTarget(pResult->m_ClientID, "MineTee generation failed to save the map.");
		return;
	}
	// Reload through the normal map lifecycle so collision, download data and
	// connected clients all observe the same newly generated world.
	pSelf->Console()->ExecuteLine("reload");
	dbg_msg("minetee_test", "gen seed=%d: map saved; reload queued", Seed);
	if(pResult->m_ClientID >= 0)
		pSelf->SendChatTarget(pResult->m_ClientID, "MineTee world generated and saved; map reload queued.");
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
	CPlayer *pPlayer = pSelf->m_apPlayers[pResult->m_ClientID];
	CCharacter *pChr = pPlayer->GetCharacter();

	// stay inside the map, a warp into the void would only drop the character out
	// of the world and force a respawn somewhere else
	const int TileX = pResult->GetInteger(0);
	const int TileY = pResult->GetInteger(1);
	if(TileX < 0 || TileY < 0 || TileX >= pSelf->Collision()->GetWidth() || TileY >= pSelf->Collision()->GetHeight())
	{
		pSelf->SendChatTarget(pResult->m_ClientID, "Warp target outside the map.");
		return;
	}

	// A scripted warp is also the deterministic respawn fixture: ForceSpawn
	// uses the normal character/controller spawn path when the player is dead.
	if(!pChr)
		pChr = pPlayer->ForceSpawn(vec2(TileX * 32.0f + 16.0f, TileY * 32.0f + 16.0f));
	if(!pChr)
	{
		pSelf->SendChatTarget(pResult->m_ClientID, "warp could not spawn a character.");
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

// Deterministic world-operation helpers for integration tests. They use the
// same controller entry points as weapons and world ticks, not a parallel
// implementation of the mutation rules.
void CGameContext::ConMtPlace(IConsole::IResult *pResult, void *pUserData)
{
	CGameContext *pSelf = (CGameContext *)pUserData;
	auto *pController = dynamic_cast<CGameControllerMineTee *>(pSelf->GetController());
	if(!pController)
		return;
	const ivec2 TilePos(pResult->GetInteger(0), pResult->GetInteger(1));
	const int BlockId = pResult->GetInteger(2);
	const CBlockManager::CBlockInfo *pBlockInfo = pSelf->BlockManager()->GetBlockInfo(BlockId);
	const bool Raw = pResult->NumArguments() >= 4 && pResult->GetInteger(3) != 0;
	bool Placed = false;
	if(pBlockInfo && (Raw || pBlockInfo->m_OnPut != -1))
	{
		if(Raw)
		{
			// Raw setup can create a protected fixture without changing the
			// production placement guard. The operation under test still uses
			// the controller's normal destruction and explosion paths.
			Placed = pSelf->Collision()->ModifTile(TilePos, pSelf->Layers()->MineTeeGroupIndex(),
				pSelf->Layers()->MineTeeLayerIndex(), BlockId, 0, pBlockInfo->m_Health);
			if(Placed)
				pSelf->SendTileModif(-1, TilePos, pSelf->Layers()->MineTeeGroupIndex(),
					pSelf->Layers()->MineTeeLayerIndex(), BlockId, 0, pBlockInfo->m_Health);
		}
		else
			Placed = pController->ModifTile(TilePos, BlockId, pBlockInfo->m_Health);
	}
	if(!Placed)
	{
		dbg_msg("minetee_test", "place (%d,%d) block=%d: refused", TilePos.x, TilePos.y, BlockId);
		return;
	}
	pController->OnPlayerPutBlock(-1, TilePos, BlockId);
	dbg_msg("minetee_test", "place (%d,%d) block=%d: ok", TilePos.x, TilePos.y, BlockId);
}

void CGameContext::ConMtMutate(IConsole::IResult *pResult, void *pUserData)
{
	CGameContext *pSelf = (CGameContext *)pUserData;
	auto *pController = dynamic_cast<CGameControllerMineTee *>(pSelf->GetController());
	if(!pController)
		return;
	const int TileX = pResult->GetInteger(0);
	const int TileY = pResult->GetInteger(1);
	pController->EnvironTickAt(TileX, TileY);
	dbg_msg("minetee_test", "mutate (%d,%d): completed", TileX, TileY);
}

void CGameContext::ConMtTree(IConsole::IResult *pResult, void *pUserData)
{
	CGameContext *pSelf = (CGameContext *)pUserData;
	auto *pController = dynamic_cast<CGameControllerMineTee *>(pSelf->GetController());
	if(!pController)
		return;
	const int TileX = pResult->GetInteger(0);
	const int TileY = pResult->GetInteger(1);
	pController->GenerateTreeAt(TileX, TileY);
	dbg_msg("minetee_test", "tree (%d,%d): completed", TileX, TileY);
}

void CGameContext::ConMtDamage(IConsole::IResult *pResult, void *pUserData)
{
	CGameContext *pSelf = (CGameContext *)pUserData;
	auto *pController = dynamic_cast<CGameControllerMineTee *>(pSelf->GetController());
	if(!pController)
		return;
	const int TileX = pResult->GetInteger(0);
	const int TileY = pResult->GetInteger(1);
	const int Damage = pResult->GetInteger(2);
	const vec2 Pos(TileX * 32.0f + 16.0f, TileY * 32.0f + 16.0f);
	const bool Damaged = pController->TakeBlockDamage(Pos, -1, WEAPON_HAMMER, Damage);
	dbg_msg("minetee_test", "damage (%d,%d) amount=%d: %s", TileX, TileY, Damage, Damaged ? "ok" : "refused");
}

void CGameContext::ConMtDestroy(IConsole::IResult *pResult, void *pUserData)
{
	CGameContext *pSelf = (CGameContext *)pUserData;
	auto *pController = dynamic_cast<CGameControllerMineTee *>(pSelf->GetController());
	if(!pController)
		return;
	const ivec2 TilePos(pResult->GetInteger(0), pResult->GetInteger(1));
	const bool Destroyed = pController->OnPlayerDestroyBlock(-1, TilePos);
	dbg_msg("minetee_test", "destroy (%d,%d): %s", TilePos.x, TilePos.y, Destroyed ? "ok" : "refused");
}

void CGameContext::ConMtExplode(IConsole::IResult *pResult, void *pUserData)
{
	CGameContext *pSelf = (CGameContext *)pUserData;
	auto *pController = dynamic_cast<CGameControllerMineTee *>(pSelf->GetController());
	if(!pController)
		return;
	const int TileX = pResult->GetInteger(0);
	const int TileY = pResult->GetInteger(1);
	const int Weapon = pResult->NumArguments() >= 3 ? pResult->GetInteger(2) : WEAPON_GRENADE;
	const vec2 Pos(TileX * 32.0f + 16.0f, TileY * 32.0f + 16.0f);
	const bool Exploded = pSelf->CreateExplosion(Pos, -1, Weapon, false, -1);
	dbg_msg("minetee_test", "explode (%d,%d) weapon=%d: %s", TileX, TileY, Weapon, Exploded ? "ok" : "refused");
}

void CGameContext::ConMtInspect(IConsole::IResult *pResult, void *pUserData)
{
	CGameContext *pSelf = (CGameContext *)pUserData;
	const int TileX = pResult->GetInteger(0);
	const int TileY = pResult->GetInteger(1);
	const vec2 Pos(TileX * 32.0f + 16.0f, TileY * 32.0f + 16.0f);
	const CTile *pTile = pSelf->Collision()->MineTeeTileAt(Pos);
	if(!pTile)
	{
		dbg_msg("minetee_test", "inspect (%d,%d): outside map", TileX, TileY);
		return;
	}
	auto *pController = dynamic_cast<CGameControllerMineTee *>(pSelf->GetController());
	int NumDrops = 0;
	for(CEntity *pEntity = pSelf->m_World.FindFirst(CGameWorld::ENTTYPE_PICKUP); pEntity; pEntity = pEntity->TypeNext())
	{
		if(dynamic_cast<CMineteeItem *>(pEntity))
			++NumDrops;
	}
	dbg_msg("minetee_test", "inspect (%d,%d): index=%d reserved=%d chests=%zu signs=%zu drops=%d",
		TileX, TileY, pTile->m_Index, pTile->m_Reserved,
		pController ? pController->ChestCount() : 0, pController ? pController->SignCount() : 0, NumDrops);
	for(CEntity *pEntity = pSelf->m_World.FindFirst(CGameWorld::ENTTYPE_PICKUP); pEntity; pEntity = pEntity->TypeNext())
	{
		auto *pItem = dynamic_cast<CMineteeItem *>(pEntity);
		if(!pItem)
			continue;
		dbg_msg("minetee_test", "drop type=%d subtype=%d amount=%d owner=%d vel=(%g,%g) pos=(%g,%g)",
			pItem->m_Type, pItem->m_Subtype, pItem->m_Amount, pItem->m_Owner,
			pItem->m_Vel.x, pItem->m_Vel.y, pItem->m_Pos.x, pItem->m_Pos.y);
	}
}

void CGameContext::ConMtSpawnInfo(IConsole::IResult *pResult, void *pUserData)
{
	CGameContext *pSelf = (CGameContext *)pUserData;
	auto *pController = dynamic_cast<CGameControllerMineTee *>(pSelf->GetController());
	if(!pController)
		return;
	dbg_msg("minetee_test", "spawn: pos=(%g,%g)", pController->MapSpawn().x, pController->MapSpawn().y);
}

void CGameContext::ConMtKill(IConsole::IResult *pResult, void *pUserData)
{
	CGameContext *pSelf = (CGameContext *)pUserData;
	const int Target = pResult->GetInteger(0);
	if(Target < 0 || Target >= MAX_CLIENTS || !pSelf->m_apPlayers[Target])
	{
		dbg_msg("minetee_test", "kill target=%d: refused", Target);
		return;
	}
	if(pResult->NumArguments() >= 4)
	{
		const int SubType = pResult->GetInteger(3);
		const int BotType = pSelf->m_apPlayers[Target]->GetBotType();
		const int NumSubTypes = BotType == BOT_MONSTER ? NUM_MONSTERS : (BotType == BOT_PET ? NUM_PETS : NUM_ANIMALS);
		if(SubType < 0 || SubType >= NumSubTypes)
		{
			dbg_msg("minetee_test", "kill target=%d: invalid bot subtype", Target);
			return;
		}
		pSelf->m_apPlayers[Target]->SetBotSubType(SubType);
		pSelf->UpdateBotInfo(Target);
	}
	CCharacter *pCharacter = pSelf->m_apPlayers[Target]->GetCharacter();
	if(!pCharacter)
	{
		// Bot players are created at startup but their characters are spawned
		// lazily near a real player. Force a deterministic fixture before the
		// non-cancellable Die call so animal death drops can be tested too.
		pCharacter = pSelf->m_apPlayers[Target]->ForceSpawn(vec2(214.0f * 32.0f + 16.0f, 18.0f * 32.0f + 16.0f));
	}
	if(!pCharacter)
	{
		dbg_msg("minetee_test", "kill target=%d: no character", Target);
		return;
	}

	int Killer = pResult->NumArguments() >= 2 ? pResult->GetInteger(1) : -1;
	if(Killer < 0)
	{
		// With one headless client, use another bot as the attacker. This keeps
		// the normal player-caused death path deterministic without a second UI.
		for(int Client = MAX_CLIENTS - 1; Client >= 0; --Client)
		{
			if(Client != Target && pSelf->m_apPlayers[Client] && pSelf->m_apPlayers[Client]->IsBot())
			{
				Killer = Client;
				break;
			}
		}
	}
	const int Weapon = pResult->NumArguments() >= 3 ? pResult->GetInteger(2) : WEAPON_GRENADE;
	if(Killer < 0 || Killer >= MAX_CLIENTS || !pSelf->m_apPlayers[Killer])
	{
		dbg_msg("minetee_test", "kill target=%d: no killer", Target);
		return;
	}
	dbg_msg("minetee_test", "kill target=%d bot=%d type=%d subtype=%d killer=%d weapon=%d",
		Target, pSelf->m_apPlayers[Target]->IsBot(), pSelf->m_apPlayers[Target]->GetBotType(),
		pSelf->m_apPlayers[Target]->GetBotSubType(), Killer, Weapon);
	pCharacter->Die(Killer, Weapon);
	dbg_msg("minetee_test", "kill target=%d killer=%d weapon=%d: completed", Target, Killer, Weapon);
}

void CGameContext::ConMtTestShotgun(IConsole::IResult *pResult, void *pUserData)
{
	CGameContext *pSelf = (CGameContext *)pUserData;
	if(pResult->NumArguments() != 2)
		return;
	const int ShooterId = pResult->GetInteger(0);
	const int TargetId = pResult->GetInteger(1);
	if(ShooterId == TargetId || ShooterId < 0 || TargetId < 0 ||
		ShooterId >= MAX_CLIENTS || TargetId >= MAX_CLIENTS ||
		!pSelf->m_apPlayers[ShooterId] || !pSelf->m_apPlayers[TargetId])
	{
		dbg_msg("minetee_test", "shotgun: invalid shooter/target");
		return;
	}
	CCharacter *pShooter = pSelf->m_apPlayers[ShooterId]->GetCharacter();
	CCharacter *pTarget = pSelf->m_apPlayers[TargetId]->GetCharacter();
	if(!pShooter || !pTarget || !pShooter->IsAlive() || !pTarget->IsAlive())
	{
		dbg_msg("minetee_test", "shotgun: characters are not alive");
		return;
	}

	// Put the target exactly at the common pellet spawn point. The test then
	// ticks only projectiles created by this shot, independently of map terrain.
	const vec2 Direction(1.0f, 0.0f);
	const vec2 TargetPos = pShooter->m_Pos + Direction * pShooter->GetProximityRadius() * 0.75f;
	pTarget->m_Pos = TargetPos;
	CCharacterCore TargetCore = pTarget->GetCore();
	TargetCore.m_Pos = TargetPos;
	TargetCore.m_Vel = vec2(0.0f, 0.0f);
	pTarget->SetCore(TargetCore);
	pTarget->SetHealth(10);

	pSelf->m_apPlayers[ShooterId]->m_aInventory[0] = {WEAPON_SHOTGUN + 1, 1};
	pShooter->SetInventoryItem(0);
	pShooter->ResetInput();
	std::vector<int> vOldProjectileIds;
	for(CEntity *pEntity = pSelf->m_World.FindFirst(CGameWorld::ENTTYPE_PROJECTILE); pEntity; pEntity = pEntity->TypeNext())
		vOldProjectileIds.push_back(pEntity->GetID());
	CNetObj_PlayerInput Input = {};
	Input.m_TargetX = 64;
	pShooter->OnDirectInput(&Input);
	Input.m_Fire = 1;
	pShooter->OnDirectInput(&Input);

	int NumCreated = 0;
	for(CEntity *pEntity = pSelf->m_World.FindFirst(CGameWorld::ENTTYPE_PROJECTILE); pEntity; pEntity = pEntity->TypeNext())
	{
		if(std::find(vOldProjectileIds.begin(), vOldProjectileIds.end(), pEntity->GetID()) != vOldProjectileIds.end())
			continue;
		++NumCreated;
		static_cast<CProjectile *>(pEntity)->Tick();
	}
	const CCharacterCore TargetCoreAfter = pTarget->GetCore();
	dbg_msg("minetee_test", "shotgun shooter=%d target=%d created=%d health=%d velocity=(%g,%g)",
		ShooterId, TargetId, NumCreated, pTarget->Health(), TargetCoreAfter.m_Vel.x, TargetCoreAfter.m_Vel.y);
}

void CGameContext::ConMtDropFailAfter(IConsole::IResult *pResult, void *pUserData)
{
	CGameContext *pSelf = (CGameContext *)pUserData;
	auto *pController = dynamic_cast<CGameControllerMineTee *>(pSelf->GetController());
	if(!pController)
		return;
	const int Count = pResult->GetInteger(0);
	pController->SetDropFailureAfter(Count < -1 ? -1 : Count);
	dbg_msg("minetee_test", "drop allocation failure after=%d", Count);
}

void CGameContext::ConMtPutFail(IConsole::IResult *pResult, void *pUserData)
{
	CGameContext *pSelf = (CGameContext *)pUserData;
	auto *pController = dynamic_cast<CGameControllerMineTee *>(pSelf->GetController());
	if(!pController)
		return;
	const int Client = pResult->GetInteger(0);
	const ivec2 TilePos(pResult->GetInteger(1), pResult->GetInteger(2));
	const int ActiveBlock = pResult->GetInteger(3);
	if(Client < 0 || Client >= MAX_CLIENTS || !pSelf->m_apPlayers[Client] ||
		ActiveBlock < 1 || ActiveBlock > CGameControllerMineTee::NUM_ACTIVE_BLOCKS)
	{
		dbg_msg("minetee_test", "put failure fixture: refused");
		return;
	}
	pController->SetNextTileFailure(Client, TilePos, ActiveBlock);
	dbg_msg("minetee_test", "put failure fixture client=%d pos=(%d,%d) active=%d",
		Client, TilePos.x, TilePos.y, ActiveBlock);
}

void CGameContext::ConMtCookInvalid(IConsole::IResult *pResult, void *pUserData)
{
	CGameContext *pSelf = (CGameContext *)pUserData;
	auto *pController = dynamic_cast<CGameControllerMineTee *>(pSelf->GetController());
	if(!pController)
		return;
	const int BlockId = pResult->GetInteger(0);
	const bool Installed = pController->SetCookFailure(BlockId);
	dbg_msg("minetee_test", "cook failure fixture block=%d: %s", BlockId, Installed ? "installed" : "refused");
	if(Installed)
		pController->CookNow();
}

void CGameContext::ConMtCookRestore(IConsole::IResult *pResult, void *pUserData)
{
	CGameContext *pSelf = (CGameContext *)pUserData;
	auto *pController = dynamic_cast<CGameControllerMineTee *>(pSelf->GetController());
	if(!pController)
		return;
	pController->RestoreCookFailure();
	pController->CookNow();
	dbg_msg("minetee_test", "cook failure fixture restored");
}

void CGameContext::ConMtPetInfo(IConsole::IResult *pResult, void *pUserData)
{
	CGameContext *pSelf = (CGameContext *)pUserData;
	const int Client = pResult->GetInteger(0);
	if(Client < 0 || Client >= MAX_CLIENTS || !pSelf->m_apPlayers[Client])
	{
		dbg_msg("minetee_test", "pet-info owner=%d: refused", Client);
		return;
	}
	CPet *pPet = pSelf->m_apPlayers[Client]->GetPet();
	if(!pPet)
	{
		dbg_msg("minetee_test", "pet-info owner=%d: none", Client);
		return;
	}
	dbg_msg("minetee_test", "pet-info owner=%d: slot=%d subtype=%d skin=%s",
		Client, pPet->GetPlayer()->GetCID(), pPet->GetPlayer()->GetBotSubType(),
		pPet->GetPlayer()->m_TeeInfos.m_aSkinName);
}

void CGameContext::ConMtInventory(IConsole::IResult *pResult, void *pUserData)
{
	CGameContext *pSelf = (CGameContext *)pUserData;
	const int Client = pResult->GetInteger(0);
	if(Client < 0 || Client >= MAX_CLIENTS || !pSelf->m_apPlayers[Client])
	{
		dbg_msg("minetee_test", "inventory client=%d: refused", Client);
		return;
	}
	const CPlayer *pPlayer = pSelf->m_apPlayers[Client];
	for(int Cell = 0; Cell < NUM_MT_CELLS_INVENTORY; ++Cell)
	{
		const CCellData &Data = pPlayer->m_aInventory[Cell];
		if(Data.m_ItemId != 0 || Data.m_Amount != 0)
			dbg_msg("minetee_test", "inventory client=%d cell=%d id=%d amount=%d", Client, Cell, Data.m_ItemId, Data.m_Amount);
	}
}

// B3 crafting UI for clients without a drag-and-drop window: /recipe lists the
// blocks.json recipes (or one recipe in detail), /craft runs a recipe straight
// out of the inventory. The drag-and-drop path stays the craft-table window.
static const char *WeaponCellName(int CellId)
{
	static const char *s_apNames[] = {"Hammer", "Gun", "Shotgun", "Grenade", "Laser", "Ninja"};
	if(CellId >= 1 && CellId <= NUM_WEAPONS)
		return s_apNames[CellId - 1];
	if(CellId == MT_EXTENDED_WEAPON_CELL_STONE)
		return "Hammer Stone";
	if(CellId == MT_EXTENDED_WEAPON_CELL_IRON)
		return "Hammer Iron";
	return "?";
}

void CGameContext::ConMtRecipe(IConsole::IResult *pResult, void *pUserData)
{
	CGameContext *pSelf = (CGameContext *)pUserData;
	CBlockManager *pBlocks = pSelf->BlockManager();
	char aBuf[512];

	if(pResult->NumArguments() == 1)
	{
		const char *pIdText = pResult->GetString(0);
		const char *pCellText = str_startswith(pIdText, "cell:");
		const bool WeaponArgument = pCellText != nullptr;
		const int BlockId = WeaponArgument ? str_toint(pCellText) : pResult->GetInteger(0);
		if(WeaponArgument)
		{
			CCellData aRecipe[NUM_MT_CELLS_CRAFT - 1];
			CCellData Result;
			if(!IsWeaponCell(BlockId) || !GetWeaponRecipe(BlockId, aRecipe, &Result))
			{
				pSelf->SendChatTarget(pResult->m_ClientID, "That weapon has no craft recipe.");
				return;
			}
			str_format(aBuf, sizeof(aBuf), "recipe for cell %d=%s x%d, cells:", BlockId, WeaponCellName(BlockId), Result.m_Amount);
			pSelf->SendChatTarget(pResult->m_ClientID, aBuf);
			for(int Cell = 0; Cell < NUM_MT_CELLS_CRAFT - 1; ++Cell)
			{
				if(aRecipe[Cell].m_ItemId == 0)
					continue;
				str_format(aBuf, sizeof(aBuf), " cell %d: %d x%d", Cell, aRecipe[Cell].m_ItemId, aRecipe[Cell].m_Amount);
				pSelf->SendChatTarget(pResult->m_ClientID, aBuf);
			}
			return;
		}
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
	for(int CellId : {1, 2, 3, 4, 5, MT_EXTENDED_WEAPON_CELL_STONE, MT_EXTENDED_WEAPON_CELL_IRON})
	{
		CCellData aRecipe[NUM_MT_CELLS_CRAFT - 1];
		CCellData Result;
		if(!GetWeaponRecipe(CellId, aRecipe, &Result))
			continue;
		++Num;
		str_format(aBuf, sizeof(aBuf), "#cell:%d %s x%d", CellId, WeaponCellName(CellId), Result.m_Amount);
		pSelf->SendChatTarget(pResult->m_ClientID, aBuf);
	}
	str_format(aBuf, sizeof(aBuf), "%d craftable recipes, /recipe <id> for one, /craft <id> to make it.", Num);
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

	const char *pIdText = pResult->GetString(0);
	const char *pCellText = str_startswith(pIdText, "cell:");
	const bool WeaponArgument = pCellText != nullptr;
	const int BlockId = WeaponArgument ? str_toint(pCellText) : pResult->GetInteger(0);
	char aBuf[128];
	const bool ExtendedWeapon = WeaponArgument;
	const bool Crafted = ExtendedWeapon && IsWeaponCell(BlockId) ?
							 pController->CraftWeaponRecipeFromInventory(pResult->m_ClientID, BlockId) :
							 (!ExtendedWeapon && pController->CraftRecipeFromInventory(pResult->m_ClientID, BlockId));
	if(Crafted)
	{
		if(ExtendedWeapon)
			str_format(aBuf, sizeof(aBuf), "Crafted %d=%s.", BlockId, WeaponCellName(BlockId));
		else
		{
			const CBlockManager::CBlockInfo *pInfo = pSelf->BlockManager()->GetBlockInfo(BlockId);
			str_format(aBuf, sizeof(aBuf), "Crafted %d=%s.", BlockId, pInfo && pInfo->m_aName[0] ? pInfo->m_aName : "?");
		}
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
	if(!pBlockInfo || !IsValidBlockId(BlockId))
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

// Deterministic fixture helper for weapon cells, whose one-based ids cannot be
// represented by ConMtGive's block-id argument without ambiguity.
void CGameContext::ConMtGiveCell(IConsole::IResult *pResult, void *pUserData)
{
	CGameContext *pSelf = (CGameContext *)pUserData;
	CGameControllerMineTee *pController = dynamic_cast<CGameControllerMineTee *>(pSelf->GetController());
	if(!pController || pResult->NumArguments() != 3)
		return;

	const int Target = pResult->GetInteger(0);
	const int CellId = pResult->GetInteger(1);
	int Amount = pResult->GetInteger(2);
	if(Target < 0 || Target >= MAX_CLIENTS || !pSelf->m_apPlayers[Target] || !pSelf->m_apPlayers[Target]->GetCharacter())
	{
		pSelf->SendChatTarget(Target, "No player with that id.");
		return;
	}
	if(CellId <= 0 || CellId > 255 ||
		(!IsWeaponCell(CellId) &&
			(!IsBlockCell(CellId) || !pSelf->BlockManager()->GetBlockInfo(CellId - NUM_WEAPONS))))
	{
		pSelf->SendChatTarget(Target, "Unknown weapon or block cell id.");
		return;
	}

	Amount = clamp(Amount, 1, 255);
	CPlayer *pPlayer = pSelf->m_apPlayers[Target];
	if(!pPlayer->AddInventoryCells(CellId, Amount))
	{
		pSelf->SendChatTarget(Target, "Your inventory has no room for that cell.");
		return;
	}
	pController->SendCellsData(Target, CELLS_MT_NONE);
	char aBuf[256];
	str_format(aBuf, sizeof(aBuf), "Gave you %d x cell %d, now carrying %d.", Amount, CellId, pPlayer->CountInventoryCells(CellId));
	pSelf->SendChatTarget(Target, aBuf);
}
