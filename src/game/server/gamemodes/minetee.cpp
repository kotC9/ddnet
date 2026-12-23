/* Ported from MineTee (c) Alexandre Díaz. See licence.txt in the root of the distribution for more information. */
/* MineTee */
#include "minetee.h"

#include <base/io.h>
#include <base/log.h>
#include <base/math.h>
#include <base/mem.h>
#include <base/str.h>
#include <base/time.h>
#include <engine/console.h>
#include <engine/shared/config.h>
#include <engine/storage.h>
#include <game/version.h> // MineTee: MINETEE_VERSION for the /info and welcome messages

#include <game/server/entities/character.h>
#include <game/server/entities/bots/animal.h> // MineTee: g_MineTeeAnimalTicks debug counter
#include <game/server/entities/bots/pet.h> // MineTee: /pet command
#include <game/server/entities/pickup.h>
#include <game/server/gamecontext.h>
#include <game/server/player.h>

#include <generated/protocol.h>

#include <game/block_manager.h>
#include <game/layers.h>
#include <game/mapitems.h>
#include <game/server/mapgen.h> // MineTee: TUNNEL_LEVEL/PercOf for the bot spawn area

#include <algorithm>
#include <cstdlib>
#include <cstdlib>

// MineTee: temporary debug aid - dump the MineTee tile layer (index+HP per tile) to a file
static void ConMtDump(IConsole::IResult *pResult, void *pUserData)
{
	static_cast<CGameControllerMineTee *>(pUserData)->MtDump();
}

// MineTee: temporary debug aid - list all pickup entities
static void ConMtPick(IConsole::IResult *pResult, void *pUserData)
{
	static_cast<CGameControllerMineTee *>(pUserData)->MtPick();
}

// MineTee: temporary debug aid - print player positions and inventory
static void ConMtPos(IConsole::IResult *pResult, void *pUserData)
{
	static_cast<CGameControllerMineTee *>(pUserData)->MtPos();
}

// MineTee: temporary debug aid, runs the bot spawn search and reports why it fails
static void ConMtBotDebug(IConsole::IResult *pResult, void *pUserData)
{
	static_cast<CGameControllerMineTee *>(pUserData)->MtBotDebug();
}

// MineTee: temporary debug aid - give an item to a player. "mt_give <cid> <id> <amount>"
static void ConMtGive(IConsole::IResult *pResult, void *pUserData)
{
	CGameControllerMineTee *pSelf = static_cast<CGameControllerMineTee *>(pUserData);
	if(pResult->NumArguments() < 3)
	{
		log_info("minetee", "usage: mt_give <cid> <itemid> <amount>");
		return;
	}
	int Cid = pResult->GetInteger(0);
	int ItemId = pResult->GetInteger(1);
	int Amount = pResult->GetInteger(2);
	pSelf->MtGive(Cid, ItemId, Amount);
}

// MineTee - kill a player. "mt_kill <cid> [killer]"
static void ConMtKill(IConsole::IResult *pResult, void *pUserData)
{
	if(pResult->NumArguments() < 1)
	{
		log_info("minetee", "usage: mt_kill <cid> [killer]");
		return;
	}
	static_cast<CGameControllerMineTee *>(pUserData)->MtKill(pResult->GetInteger(0), pResult->NumArguments() >= 2 ? pResult->GetInteger(1) : -1);
}

// MineTee - teleport a player. "mt_tp <cid> <x> <y>"
static void ConMtTp(IConsole::IResult *pResult, void *pUserData)
{
	if(pResult->NumArguments() < 3)
	{
		log_info("minetee", "usage: mt_tp <cid> <x> <y>");
		return;
	}
	static_cast<CGameControllerMineTee *>(pUserData)->MtTp(pResult->GetInteger(0), pResult->GetInteger(1), pResult->GetInteger(2));
}

// MineTee - set the day/night phase. "mt_time day", "mt_time night" or
// "mt_time <seconds>" (0..299) shifts the round start tick so both the
// server logic and the client lighting follow at once.
static void ConMtTime(IConsole::IResult *pResult, void *pUserData)
{
	CGameControllerMineTee *pSelf = static_cast<CGameControllerMineTee *>(pUserData);
	if(pResult->NumArguments() < 1)
	{
		log_info("minetee", "usage: mt_time [day|night|seconds(0..299)]");
		return;
	}
	const char *pArg = pResult->GetString(0);
	int TimeOfDay;
	if(!str_comp_nocase(pArg, "day"))
		TimeOfDay = 10;
	else if(!str_comp_nocase(pArg, "night"))
		TimeOfDay = 160;
	else
		TimeOfDay = atoi(pArg);
	pSelf->SetTimeOfDay(TimeOfDay);
}

// MineTee - spawn a boss dune near the given player (debug aid, saved
// worlds generated before boss tiles existed have no boss spawn tile).
static void ConMtBoss(IConsole::IResult *pResult, void *pUserData)
{
	CGameControllerMineTee *pSelf = static_cast<CGameControllerMineTee *>(pUserData);
	int Cid = 0;
	if(pResult->NumArguments() >= 1)
		Cid = pResult->GetInteger(0);
	pSelf->MtBoss(Cid);
}

// MineTee: read or set a single tile (debug aid for water/environment tests).
// "mt_tile <x> <y>" prints the tile index, "mt_tile <x> <y> <index>" sets it.
static void ConMtTile(IConsole::IResult *pResult, void *pUserData)
{
	static_cast<CGameControllerMineTee *>(pUserData)->MtTile(pResult->GetInteger(0), pResult->GetInteger(1), pResult->NumArguments() >= 3 ? pResult->GetInteger(2) : -1);
}

// MineTee: dump a character's fast inventory and combat state (debug aid).
static void ConMtInv(IConsole::IResult *pResult, void *pUserData)
{
	static_cast<CGameControllerMineTee *>(pUserData)->MtInv(pResult->GetInteger(0));
}
//

CGameControllerMineTee::CGameControllerMineTee(CGameContext *pGameServer) :
	IGameController(pGameServer)
{
	m_pGameType = "MineTee";
	GameServer()->Console()->Register("mt_dump", "", CFGFLAG_SERVER, ConMtDump, this, "Dump the MineTee tile layer to a file (debug aid)");
	GameServer()->Console()->Register("mt_pick", "", CFGFLAG_SERVER, ConMtPick, this, "List all pickup entities (debug aid)");
	GameServer()->Console()->Register("mt_pos", "", CFGFLAG_SERVER, ConMtPos, this, "Print player positions and inventory (debug aid)");
	GameServer()->Console()->Register("mt_botdebug", "", CFGFLAG_SERVER, ConMtBotDebug, this, "Test bot spawn generation and report failure reasons (debug aid)");
	GameServer()->Console()->Register("mt_give", "i[cid] i[id] i[amount]", CFGFLAG_SERVER, ConMtGive, this, "Give an item to a player (debug aid)");
	GameServer()->Console()->Register("mt_tp", "i[cid] i[x] i[y]", CFGFLAG_SERVER, ConMtTp, this, "Teleport a player to the given position (debug aid)");
	GameServer()->Console()->Register("mt_kill", "i[cid] ?i[killer]", CFGFLAG_SERVER, ConMtKill, this, "Kill a player, optionally by another player (debug aid)");
	GameServer()->Console()->Register("mt_time", "s[day|night|seconds]", CFGFLAG_SERVER, ConMtTime, this, "Set the day/night phase: day, night or seconds (0..299)");
	GameServer()->Console()->Register("mt_boss", "?i[cid]", CFGFLAG_SERVER, ConMtBoss, this, "Spawn a boss dune near a player (debug aid)");
	GameServer()->Console()->Register("mt_tile", "i[x] i[y] ?i[index]", CFGFLAG_SERVER, ConMtTile, this, "Read or set a tile (debug aid)");
	GameServer()->Console()->Register("mt_inv", "i[cid]", CFGFLAG_SERVER, ConMtInv, this, "Dump a character's inventory and combat state (debug aid)");

	// MineTee
	m_MapSpawn = vec2(0.0f, 0.0f);
	mem_zero(m_aBedPos, sizeof(m_aBedPos));
	m_AutoSaveTimer = time_get();
	m_TimeVegetal = 0;
	m_TimeEnv = 0;
	m_TimeDestruction = 0;
	m_TimeWear = 0;
	m_TimeCook = 0;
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

// MineTee
// MineTee: temporary debug aid, dumps the MineTee tile layer to a text file
void CGameControllerMineTee::MtDump()
{
	const CLayers *pLayers = GameServer()->Layers();
	CMapItemLayerTilemap *pLayer = (CMapItemLayerTilemap *)pLayers->MineTeeLayer();
	if(!pLayer)
		return;

	// MineTee: dump the main layer plus the background/foreground paint layers
	auto DumpLayer = [this](CMapItemLayerTilemap *pTMap, const char *pSuffix)
	{
		if(!pTMap)
			return;
		const CTile *pTiles = (const CTile *)GameServer()->Map()->GetData(pTMap->m_Data);
		if(!pTiles)
			return;

		char aPath[IO_MAX_PATH_LENGTH];
		str_format(aPath, sizeof(aPath), "worlds/%s/mttest2%s.txt", g_Config.m_SvMap, pSuffix);
		IOHANDLE File = GameServer()->Storage()->OpenFile(aPath, IOFLAG_WRITE, IStorage::TYPE_SAVE);
		if(!File)
			return;

		char aBuf[64];
		for(int y = 0; y < pTMap->m_Height; y++)
		{
			for(int x = 0; x < pTMap->m_Width; x++)
			{
				const CTile &Tile = pTiles[y * pTMap->m_Width + x];
				str_format(aBuf, sizeof(aBuf), "%d %d ", Tile.m_Index, (int)Tile.m_MustBe0);
				io_write(File, aBuf, str_length(aBuf));
			}
			io_write(File, "\n", 1);
		}
		io_close(File);
		log_info("minetee", "dumped %dx%d layer to %s", pTMap->m_Width, pTMap->m_Height, aPath);
	};

	DumpLayer(pLayer, "_dump");
	DumpLayer((CMapItemLayerTilemap *)pLayers->MineTeeBGLayer(), "_bg_dump");
	DumpLayer((CMapItemLayerTilemap *)pLayers->MineTeeFGLayer(), "_fg_dump");
}

// MineTee: temporary debug aid, lists all pickup entities
void CGameControllerMineTee::MtPick()
{
	CEntity *apEnts[512];
	const int Num = GameServer()->m_World.FindEntities(vec2(0.0f, 0.0f), 1000000.0f, apEnts, 512, CGameWorld::ENTTYPE_PICKUP);
	log_info("minetee", "%d pickups in world", Num);
	for(int i = 0; i < Num; i++)
	{
		CPickup *pPickup = static_cast<CPickup *>(apEnts[i]);
		log_info("minetee", "pickup %d: type=%d subtype=%d amount=%d pos=%.1f,%.1f destroytick=%d curtick=%d",
			i, pPickup->Type(), pPickup->Subtype(), pPickup->m_Amount, pPickup->m_Pos.x, pPickup->m_Pos.y, pPickup->m_DestroyTick, Server()->Tick());
	}
}

// MineTee: sets the day/night phase by shifting the round start tick, so
// both the server logic and the client lighting follow at once.
void CGameControllerMineTee::SetTimeOfDay(int Seconds)
{
	const int DayNightDuration = 300;
	Seconds = ((Seconds % DayNightDuration) + DayNightDuration) % DayNightDuration;
	m_RoundStartTick = Server()->Tick() - Seconds * Server()->TickSpeed();
	log_info("minetee", "time set to %d seconds into the day/night cycle", Seconds);
}

// MineTee: temporary debug aid, prints position, health and inventory of all players
void CGameControllerMineTee::MtTp(int Cid, int X, int Y)
{
	CCharacter *pChar = GameServer()->GetPlayerChar(Cid);
	if(pChar && pChar->IsAlive())
	{
		pChar->SetPosition(vec2((float)X, (float)Y));
		log_info("minetee", "teleported player %d to %d,%d", Cid, X, Y);
	}
	else
		log_info("minetee", "no alive player with cid %d", Cid);
}

void CGameControllerMineTee::MtKill(int Cid, int Killer)
{
	CCharacter *pChar = GameServer()->GetPlayerChar(Cid);
	if(pChar && pChar->IsAlive())
	{
		if(Killer < 0)
			Killer = Cid; // like the original suicide, the victim is its own killer
		const vec2 DeathPos = pChar->m_Pos;
		pChar->TakeDamage(vec2(0.0f, -1.0f), 100, Killer, WEAPON_NINJA);
		log_info("minetee", "killed player %d (killer %d) at %.0f,%.0f", Cid, Killer, DeathPos.x, DeathPos.y);
	}
	else
		log_info("minetee", "no alive player with cid %d", Cid);
}

void CGameControllerMineTee::MtGive(int Cid, int ItemId, int Amount)
{
	CCharacter *pChar = GameServer()->GetPlayerChar(Cid);
	if(pChar)
	{
		if(pChar->GiveItem(ItemId, Amount))
			log_info("minetee", "gave item %d x%d to cid %d", ItemId, Amount, Cid);
		else
			log_info("minetee", "failed to give item %d to cid %d", ItemId, Cid);
	}
	else
		log_info("minetee", "no alive player with cid %d", Cid);
}

void CGameControllerMineTee::MtBoss(int Cid)
{
	CCharacter *pChar = GameServer()->GetPlayerChar(Cid);
	if(!pChar)
	{
		log_info("minetee", "mt_boss: no alive player with cid %d", Cid);
		return;
	}
	CCharacter *pBoss = GameServer()->SpawnBoss(pChar->m_Pos + vec2(0.0f, -64.0f), BOT_BOSS_DUNE);
	if(pBoss)
		log_info("minetee", "mt_boss: spawned boss dune near cid %d", Cid);
	else
		log_info("minetee", "mt_boss: no free boss slot");
}

void CGameControllerMineTee::MtTile(int X, int Y, int Index)
{
	if(Index >= 0)
	{
		ModifTile(ivec2(X, Y), Index);
		log_info("minetee", "mt_tile: set (%d, %d) to %d", X, Y, Index);
		return;
	}

	CTile *pTile = GameServer()->Collision()->GetMineTeeTileAt(vec2(X * 32.0f, Y * 32.0f));
	if(pTile)
		log_info("minetee", "mt_tile: (%d, %d) = %d", X, Y, pTile->m_Index);
	else
		log_info("minetee", "mt_tile: (%d, %d) out of bounds", X, Y);
}

void CGameControllerMineTee::MtInv(int Cid)
{
	CCharacter *pChar = GameServer()->GetPlayerChar(Cid);
	if(!pChar)
	{
		log_info("minetee", "mt_inv: no player with cid %d", Cid);
		return;
	}

	const CCharacterCore Core = pChar->GetCore();
	log_info("minetee", "mt_inv: cid %d alive=%d bot=%d type=%d sub=%d active_weapon=%d jumps=%d active_item=%d",
		Cid, (int)pChar->IsAlive(), (int)pChar->GetPlayer()->IsBot(), pChar->GetPlayer()->GetBotType(), pChar->GetPlayer()->GetBotSubType(),
		Core.m_ActiveWeapon, Core.m_Jumps, pChar->m_ActiveInventoryItem);

	for(int i = 0; i < NUM_CELLS_LINE; i++)
	{
		if(pChar->m_FastInventory[i].m_ItemId != 0)
			log_info("minetee", "mt_inv: cell %d item=%d amount=%d", i, pChar->m_FastInventory[i].m_ItemId, pChar->m_FastInventory[i].m_Amount);
	}
}

// MineTee: the map generator writes the boss spawn tile into the base game
// layer; turning it into a live boss follows the original OnEntity handler.
bool CGameControllerMineTee::OnEntity(int Index, int x, int y, int Layer, int Flags, bool Initial, int Number)
{
	if(Index == ENTITY_SPAWN_BOSS_DUNE)
	{
		GameServer()->SpawnBoss(vec2(x * 32.0f + 16.0f, y * 32.0f + 16.0f), BOT_BOSS_DUNE);
		return true;
	}
	return IGameController::OnEntity(Index, x, y, Layer, Flags, Initial, Number);
}

void CGameControllerMineTee::MtPos()
{
	for(int ClientId = 0; ClientId < MAX_CLIENTS; ClientId++)
	{
		CPlayer *pPlayer = GameServer()->m_apPlayers[ClientId];
		if(!pPlayer)
			continue;
		CCharacter *pChar = pPlayer->GetCharacter();
		if(!pChar)
		{
			log_info("minetee", "player %d: dead", ClientId);
			continue;
		}
		char aBuf[512];
		int Len = 0;
		for(int i = 0; i < NUM_CELLS_LINE; i++)
		{
			if(pChar->m_FastInventory[i].m_ItemId == 0)
				continue;
			Len += str_format(aBuf + Len, sizeof(aBuf) - Len, "%d:(id%d x%d) ", i, pChar->m_FastInventory[i].m_ItemId, pChar->m_FastInventory[i].m_Amount);
		}
		const CCharacterCore &Core = *pChar->Core();
		log_info("minetee", "player %d pos=%.1f,%.1f vel=%.1f,%.1f health=%d active=%d paused=%d grounded=%d inwater=%d tile=%d botdir=%d hook=%d hookpos=%.1f,%.1f hooked=%d items: %s",
			ClientId, Core.m_Pos.x, Core.m_Pos.y, Core.m_Vel.x, Core.m_Vel.y, pChar->Health(), pChar->GetActiveInventoryItem(),
			pChar->IsPaused() ? 1 : 0, pChar->IsGrounded() ? 1 : 0, pChar->m_InWater ? 1 : 0,
			GameServer()->Collision()->GetMineTeeTileIndexAt(pChar->m_Pos),
			pPlayer->IsBot() ? static_cast<CAnimal *>(pChar)->m_BotDir : 0,
			Core.m_HookState, Core.m_HookPos.x, Core.m_HookPos.y, Core.HookedPlayer(), aBuf); // MineTee: hook fields in mt_pos
	}
}

// MineTee: temporary debug aid, runs the bot spawn search and reports why it fails
void CGameControllerMineTee::MtBotDebug()
{
	for(int Type = BOT_ANIMAL; Type <= BOT_MONSTER; Type++)
	{
		int aReasons[7] = {0};
		for(int i = 0; i < 500; i++)
		{
			CSpawnEval Eval;
			GenerateRandomSpawn(&Eval, Type);
			aReasons[std::clamp(m_DebugSpawnFail, 0, 6)]++;
		}
		log_info("minetee", "botdebug type=%d: ok=%d noarea=%d outzone=%d pos=%d noise=%d entity=%d light=%d",
			Type, aReasons[0], aReasons[1], aReasons[2], aReasons[3], aReasons[4], aReasons[5], aReasons[6]);
	}
	log_info("minetee", "botdebug: tilelights=%s day=%s animalticks=%d",
		GameServer()->Layers()->TileLights() ? "present" : "NULL", IsMineTeeDay() ? "yes" : "no", g_MineTeeAnimalTicks); // MineTee: debug

	// MineTee: count alive bots per type
	int aAlive[4] = {0};
	for(int i = 0; i < MAX_CLIENTS; i++)
	{
		CPlayer *pPlayer = GameServer()->m_apPlayers[i];
		if(!pPlayer || !pPlayer->IsBot() || !pPlayer->GetCharacter())
			continue;
		aAlive[std::clamp(pPlayer->GetBotType(), 0, 3)]++;
		const CCharacterCore &Core = *pPlayer->GetCharacter()->Core();
		log_info("minetee", "botdebug bot %d type=%d subtype=%d pos=%.0f,%.0f health=%d",
			i, pPlayer->GetBotType(), pPlayer->GetBotSubType(), Core.m_Pos.x, Core.m_Pos.y, pPlayer->GetCharacter()->Health()); // MineTee: debug
	}
	log_info("minetee", "botdebug alive: animals=%d monsters=%d pets=%d boss=%d", aAlive[0], aAlive[1], aAlive[2], aAlive[3]);
}

// MineTee: day/night check following the client light cycle (300 second
// cycle, first half is day, matching CMapLayers::UpdateMineTeeLights).
bool CGameControllerMineTee::IsMineTeeDay() const
{
	const int DayNightDuration = 300;
	int TimeOfDay = ((Server()->Tick() - m_RoundStartTick) / Server()->TickSpeed()) % DayNightDuration;
	if(TimeOfDay < 0)
		TimeOfDay += DayNightDuration;
	return TimeOfDay < DayNightDuration / 2;
}

bool CGameControllerMineTee::GetPlayerArea(int ClientID, int *pStartX, int *pEndX, int *pStartY, int *pEndY)
{
	const int PlayerRadius = 24; // in tiles
	*pStartX = *pEndX = *pStartY = *pEndY = 0;
	if(ClientID < 0 || ClientID >= MAX_CLIENTS || !GameServer()->GetPlayerChar(ClientID))
		return false;

	const vec2 ClientWorldPos = GameServer()->GetPlayerChar(ClientID)->m_Pos;
	const ivec2 ClientMapPos(ClientWorldPos.x / 32, ClientWorldPos.y / 32);

	*pStartX = std::max(ClientMapPos.x - PlayerRadius, 1);
	*pEndX = std::min(ClientMapPos.x + PlayerRadius, GameServer()->Collision()->GetWidth() - 2);
	*pStartY = std::max(ClientMapPos.y - PlayerRadius, 1);
	*pEndY = std::min(ClientMapPos.y + PlayerRadius, GameServer()->Collision()->GetHeight() - 2);
	return true;
}

void CGameControllerMineTee::EnvirionmentTick(CTile *pTempTiles, const int *pTileIndex, int x, int y, const CBlockManager::CBlockInfo *pBlockInfo)
{
	CMapItemLayerTilemap *pTmap = GameServer()->Layers()->MineTeeLayer();
	CTile *pTiles = (CTile *)GameServer()->Layers()->Map()->GetData(pTmap->m_Data);
	const ivec2 Positions[NUM_TILE_POS] = {ivec2(x, y), ivec2(x - 1, y - 1), ivec2(x, y - 1), ivec2(x + 1, y - 1), ivec2(x - 1, y), ivec2(x + 1, y), ivec2(x - 1, y + 1), ivec2(x, y + 1), ivec2(x + 1, y + 1)};
	const int Index[NUM_TILE_POS] = {
		y * pTmap->m_Width + x,
		(y - 1) * pTmap->m_Width + (x - 1),
		(y - 1) * pTmap->m_Width + x,
		(y - 1) * pTmap->m_Width + (x + 1),
		y * pTmap->m_Width + (x - 1),
		y * pTmap->m_Width + (x + 1),
		(y + 1) * pTmap->m_Width + (x - 1),
		(y + 1) * pTmap->m_Width + x,
		(y + 1) * pTmap->m_Width + (x + 1)
	};
	int FluidType = 0;
	const bool IsFluidBlock = GameServer()->BlockManager()->IsFluid(pTileIndex[TILE_CENTER], &FluidType);

	// fluids
	if(IsFluidBlock)
	{
		const CBlockManager::CBlockInfo *pBlockBottomInfo = GameServer()->BlockManager()->GetBlockInfo(pTileIndex[TILE_BOTTOM]);

		// fall
		if(pTileIndex[TILE_BOTTOM] == 0 || (pBlockBottomInfo && !pBlockBottomInfo->m_PlayerCollide) ||
			(pTileIndex[TILE_BOTTOM] >= CBlockManager::WATER_A && pTileIndex[TILE_BOTTOM] < CBlockManager::WATER_C) ||
			(pTileIndex[TILE_BOTTOM] >= CBlockManager::LAVA_A && pTileIndex[TILE_BOTTOM] < CBlockManager::LAVA_C))
		{
			const int TileIndexTemp = (FluidType == CBlockManager::FLUID_WATER) ? CBlockManager::WATER_C : CBlockManager::LAVA_C;
			ModifTile(ivec2(x, y + 1), TileIndexTemp);
		}
		// create obsidian?
		else if((FluidType == CBlockManager::FLUID_LAVA && pTileIndex[TILE_BOTTOM] >= CBlockManager::WATER_A && pTileIndex[TILE_BOTTOM] <= CBlockManager::WATER_D) ||
				(FluidType == CBlockManager::FLUID_WATER && pTileIndex[TILE_BOTTOM] >= CBlockManager::LAVA_A && pTileIndex[TILE_BOTTOM] <= CBlockManager::LAVA_D))
		{
			ModifTile(ivec2(x, y + 1), CBlockManager::OBSIDIAN_A);
		}

		// spread to right (only non-surface fluid levels spread horizontally)
		if(pTileIndex[TILE_RIGHT] == 0 && pTileIndex[TILE_BOTTOM] != 0 &&
			!GameServer()->BlockManager()->IsFluid(pTileIndex[TILE_BOTTOM]) &&
			!GameServer()->BlockManager()->IsFluid(pTileIndex[TILE_RIGHT_BOTTOM]) &&
			!GameServer()->BlockManager()->IsFluid(pTileIndex[TILE_RIGHT_TOP]) &&
			pTileIndex[TILE_CENTER] - 1 != CBlockManager::WATER_A - 1 && pTileIndex[TILE_CENTER] - 1 != CBlockManager::LAVA_A - 1)
		{
			ModifTile(ivec2(x + 1, y), pTiles[Index[TILE_CENTER]].m_Index - 1);
		}
		// spread to left
		if(pTileIndex[TILE_LEFT] == 0 && pTileIndex[TILE_BOTTOM] != 0 &&
			!GameServer()->BlockManager()->IsFluid(pTileIndex[TILE_BOTTOM]) &&
			!GameServer()->BlockManager()->IsFluid(pTileIndex[TILE_LEFT_BOTTOM]) &&
			!GameServer()->BlockManager()->IsFluid(pTileIndex[TILE_LEFT_TOP]) &&
			pTileIndex[TILE_CENTER] - 1 != CBlockManager::WATER_A - 1 && pTileIndex[TILE_CENTER] - 1 != CBlockManager::LAVA_A - 1)
		{
			ModifTile(ivec2(x - 1, y), pTiles[Index[TILE_CENTER]].m_Index - 1);
		}

		// fix the tile hierarchy: a fluid below the surface upgrades this tile
		int FluidTypeTop = 0;
		const bool IsFluidTop = GameServer()->BlockManager()->IsFluid(pTileIndex[TILE_TOP], &FluidTypeTop);
		if(IsFluidTop && pTileIndex[TILE_CENTER] < CBlockManager::WATER_C)
		{
			ModifTile(ivec2(x, y), FluidTypeTop == CBlockManager::FLUID_WATER ? CBlockManager::WATER_C : CBlockManager::LAVA_C);
		}
	}

	// mutations (pairs of neighbor requirement / result patterns)
	for(size_t i = 0; i + 1 < pBlockInfo->m_vMutations.size(); i += 2)
	{
		const std::vector<int> &Array = pBlockInfo->m_vMutations[i];
		const std::vector<int> &ArrayF = pBlockInfo->m_vMutations[i + 1];
		if(Array.size() != NUM_TILE_POS - 1 || ArrayF.size() != NUM_TILE_POS)
			continue;

		bool MutationCheck = true;
		for(size_t e = 0; e < Array.size(); e++)
		{
			const int MutaBlockID = Array[e];
			if(MutaBlockID == -2)
				continue;
			else if((MutaBlockID == -1 && !pTileIndex[TILE_LEFT_TOP + e]) ||
					(MutaBlockID != -1 && pTileIndex[TILE_LEFT_TOP + e] != MutaBlockID))
			{
				MutationCheck = false;
				break;
			}
		}

		if(!MutationCheck)
			continue;

		const bool IsChestBlock = (str_comp_nocase(pBlockInfo->m_Functionality.m_aType, "chest") == 0);

		if(IsChestBlock)
		{
			auto it = m_lpChests.find(y * GameServer()->Collision()->GetWidth() + x);
			if(it != m_lpChests.end())
				it->second->Resize(pBlockInfo->m_Functionality.m_MutatedItems);
		}

		for(int e = 0; e < NUM_TILE_POS; e++)
		{
			if(ArrayF[e] == -1)
				continue;

			// special case: when a chest mutates into a bigger chest, merge the
			// content of the adjacent chest part into the stored one
			if(IsChestBlock && (Positions[e].x != x || Positions[e].y != y))
			{
				const int CurChestID = Positions[e].y * GameServer()->Collision()->GetWidth() + Positions[e].x;
				auto StoredIt = m_lpChests.find(y * GameServer()->Collision()->GetWidth() + x);
				auto RemovedIt = m_lpChests.find(CurChestID);
				if(RemovedIt != m_lpChests.end() && StoredIt != m_lpChests.end() && RemovedIt->second != StoredIt->second)
				{
					CChest *pChest = RemovedIt->second;
					mem_copy(StoredIt->second->m_apItems + NUM_CELLS_LINE * 2, RemovedIt->second->m_apItems, NUM_CELLS_LINE * 2 * sizeof(CCellData));
					free(pChest->m_apItems);
					free(pChest);
					RemovedIt->second = StoredIt->second;
				}
			}

			ModifTile(Positions[e], ArrayF[e]);
		}

		break;
	}

	// check what block is on top
	if(y > 0)
	{
		// on sun (grass grows into plants when exposed to the sky)
		if(pBlockInfo->m_OnSun != -1 && (pBlockInfo->m_RandomActions == 0 || !(rand() % pBlockInfo->m_RandomActions)))
		{
			bool found = false;
			for(int o = y - 1; o >= 0; o--)
			{
				const int TileIndexTemp = o * pTmap->m_Width + x;
				if(pTempTiles[TileIndexTemp].m_Index != 0)
				{
					found = true;
					break;
				}
			}

			if(!found)
			{
				if(!pBlockInfo->m_RandomActions)
					ModifTile(ivec2(x, y), pBlockInfo->m_OnSun);
				else if(!(rand() % pBlockInfo->m_RandomActions))
					ModifTile(ivec2(x, y), pBlockInfo->m_OnSun);
			}
		}
		// turn on the oven when coal touches one side
		else if(pTileIndex[TILE_CENTER] == CBlockManager::OVEN_OFF &&
				(pTileIndex[TILE_TOP] == CBlockManager::COAL || pTileIndex[TILE_LEFT] == CBlockManager::COAL || pTileIndex[TILE_RIGHT] == CBlockManager::COAL))
		{
			ivec2 CoalPos;
			if(pTileIndex[TILE_TOP] == CBlockManager::COAL)
				CoalPos = ivec2(x, y - 1);
			else if(pTileIndex[TILE_LEFT] == CBlockManager::COAL)
				CoalPos = ivec2(x - 1, y);
			else
				CoalPos = ivec2(x + 1, y);

			ModifTile(ivec2(x, y), CBlockManager::OVEN_ON);
			ModifTile(CoalPos, 0);
			OnPlayerDestroyBlock(-1, CoalPos); // consume the coal
		}
	}

	// gravity (sand and similar blocks fall)
	if(pBlockInfo->m_Gravity && (pTileIndex[TILE_BOTTOM] == 0 || GameServer()->BlockManager()->IsFluid(pTileIndex[TILE_BOTTOM])))
	{
		ModifTile(ivec2(x, y + 1), pTileIndex[TILE_CENTER], pTiles[Index[TILE_CENTER]].m_MustBe0);
		ModifTile(ivec2(x, y), 0);
	}

	// damage (fire and similar blocks hurt nearby characters)
	if(pBlockInfo->m_Damage)
	{
		for(int e = 0; e < MAX_CLIENTS; e++)
		{
			CCharacter *pChar = GameServer()->GetPlayerChar(e);
			if(!pChar || !pChar->IsAlive())
				continue;

			if(distance(pChar->m_Pos, vec2((x << 5) + 16.0f, (y << 5) + 16.0f)) <= 36.0f)
				pChar->TakeDamage(vec2(0.0f, 0.0f), 1, e, WEAPON_WORLD);
		}
	}
}

void CGameControllerMineTee::DestructionTick(CTile *pTempTiles, const int *pTileIndex, int x, int y, const CBlockManager::CBlockInfo *pBlockInfo)
{
	CMapItemLayerTilemap *pTmap = GameServer()->Layers()->MineTeeLayer();

	// place check: blocks that require specific neighbors break when they are gone
	if(pBlockInfo->m_vPlace.size() == NUM_TILE_POS - 1)
	{
		int CheckCount = 0;
		for(size_t i = 0; i < pBlockInfo->m_vPlace.size(); i++)
		{
			const std::vector<int> &Array = pBlockInfo->m_vPlace[i];

			bool PosCheck = false;
			for(size_t e = 0; e < Array.size(); e++)
			{
				const int PlaceBlockID = Array[e];
				if(PlaceBlockID == -2)
					PosCheck = true;
				else if((PlaceBlockID == -1 && pTileIndex[TILE_LEFT_TOP + i] != 0)
						|| (PlaceBlockID > -1 && pTileIndex[TILE_LEFT_TOP + i] == PlaceBlockID))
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
			OnPlayerDestroyBlock(-1, ivec2(x, y));
	}

	// cut fluids: a fluid source without neighboring fluids evaporates
	if((pTileIndex[TILE_CENTER] == CBlockManager::WATER_C || pTileIndex[TILE_CENTER] == CBlockManager::LAVA_C) &&
			!GameServer()->BlockManager()->IsFluid(pTileIndex[TILE_TOP]) &&
			!GameServer()->BlockManager()->IsFluid(pTileIndex[TILE_LEFT]) &&
			!GameServer()->BlockManager()->IsFluid(pTileIndex[TILE_RIGHT]))
	{
		ModifTile(ivec2(x, y), 0);
	}

	// remove 'dead' blocks (health exhausted)
	const int TileIndexTemp = y * pTmap->m_Width + x;
	if(pTileIndex[TILE_CENTER] && pTempTiles[TileIndexTemp].m_MustBe0 == 0 && pBlockInfo->m_Health != 0)
		OnPlayerDestroyBlock(-1, ivec2(x, y));
}

void CGameControllerMineTee::VegetationTick(CTile *pTempTiles, const int *pTileIndex, int x, int y, const CBlockManager::CBlockInfo *pBlockInfo)
{
	CMapItemLayerTilemap *pTmap = GameServer()->Layers()->MineTeeLayer();

	if(IsMineTeeDay())
	{
		const bool HasWaterNear = (GameServer()->Collision()->IsBlockNear(CBlockManager::WATER_A, ivec2(x, y), 3)
									|| GameServer()->Collision()->IsBlockNear(CBlockManager::WATER_B, ivec2(x, y), 3)
									|| GameServer()->Collision()->IsBlockNear(CBlockManager::WATER_C, ivec2(x, y), 3)
									|| GameServer()->Collision()->IsBlockNear(CBlockManager::WATER_D, ivec2(x, y), 3));

		// growing (sugar cane needs water nearby)
		if(HasWaterNear)
		{
			if(pTileIndex[TILE_CENTER] == CBlockManager::SUGAR_CANE &&
				(pTileIndex[TILE_BOTTOM] == CBlockManager::SAND || pTileIndex[TILE_BOTTOM] == CBlockManager::GROUND_CULTIVATION_WET) &&
				pTileIndex[TILE_TOP] == 0)
			{
				int tam = 0;
				bool canC = false;
				for(int u = 1; u <= 5; u++)
				{
					const int TileIndexTemp = (y + u) * pTmap->m_Width + x;
					if(pTempTiles[TileIndexTemp].m_Index == CBlockManager::SUGAR_CANE)
						tam++;
					else
					{
						if(pTempTiles[TileIndexTemp].m_Index == CBlockManager::GROUND_CULTIVATION_WET)
							canC = true;
						break;
					}
				}

				if(!(rand() % 10) && canC && tam < 5)
					ModifTile(ivec2(x, y - 1), CBlockManager::SUGAR_CANE);
			}
		}

		// growing (cactus does not need water)
		if(pTileIndex[TILE_CENTER] == CBlockManager::CACTUS &&
			(pTileIndex[TILE_BOTTOM] == CBlockManager::CACTUS || pTileIndex[TILE_BOTTOM] == CBlockManager::SAND) &&
			pTileIndex[TILE_TOP] == 0)
		{
			int tam = 0;
			bool canC = false;
			for(int u = 1; u <= 5; u++)
			{
				const int TileIndexTemp = (y + u) * pTmap->m_Width + x;
				if(pTempTiles[TileIndexTemp].m_Index == CBlockManager::CACTUS)
					tam++;
				else
				{
					if(pTempTiles[TileIndexTemp].m_Index == CBlockManager::SAND)
						canC = true;
					break;
				}
			}

			if(!(rand() % 10) && canC && tam < 8)
				ModifTile(ivec2(x, y - 1), CBlockManager::CACTUS);
		}
		else if(pTileIndex[TILE_CENTER] >= CBlockManager::GRASS_A && pTileIndex[TILE_CENTER] < CBlockManager::GRASS_G && !(rand() % 1))
		{
			int nindex = pTileIndex[TILE_CENTER] + 1;
			if(pTileIndex[TILE_BOTTOM] != CBlockManager::GROUND_CULTIVATION_WET && nindex > CBlockManager::GRASS_D)
				nindex = CBlockManager::GRASS_D;

			ModifTile(ivec2(x, y), nindex);
		}

		// creation
		if(!(rand() % 100) && pTileIndex[TILE_CENTER] == CBlockManager::SAND && pTileIndex[TILE_TOP] == 0)
		{
			if(HasWaterNear)
			{
				ModifTile(ivec2(x, y - 1), CBlockManager::SUGAR_CANE);
			}
			else
			{
				bool found = false;
				for(int i = -4; i < 5; i++)
				{
					const int TileIndexTemp = (y - 1) * pTmap->m_Width + (x + i);
					if(pTempTiles[TileIndexTemp].m_Index == CBlockManager::CACTUS)
					{
						found = true;
						break;
					}
				}

				if(!found)
					ModifTile(ivec2(x, y - 1), CBlockManager::CACTUS);
			}
		}
		else if(!(rand() % 100) && pTileIndex[TILE_CENTER] == CBlockManager::GRASS_D && pTileIndex[TILE_RIGHT] == 0)
			ModifTile(ivec2(x + 1, y), CBlockManager::GRASS_A);
		else if(!(rand() % 100) && (pTileIndex[TILE_CENTER] == CBlockManager::BROWN_TREE_SAPLING || pTileIndex[TILE_CENTER] == CBlockManager::BIRCH_TREE_SAPLING))
			GenerateTree(ivec2(x, y));
	}

	// dead ground dries up and turns back into dirt
	if(pTileIndex[TILE_CENTER] == CBlockManager::GROUND_CULTIVATION_WET && pTileIndex[TILE_TOP] == 0)
		ModifTile(ivec2(x, y), CBlockManager::GROUND_CULTIVATION_DRY);
	else if(pTileIndex[TILE_CENTER] == CBlockManager::GROUND_CULTIVATION_DRY && pTileIndex[TILE_TOP] == 0)
		ModifTile(ivec2(x, y), CBlockManager::DIRT);
}

void CGameControllerMineTee::CookTick(CTile *pTempTiles, const int *pTileIndex, int x, int y, const CBlockManager::CBlockInfo *pBlockInfo)
{
	// MineTee: skip ovens with an empty top tile - re-clearing air would inflate
	// the skip chain behind it on every Cook cycle (same overshoot as above)
	if(pTileIndex[TILE_CENTER] == CBlockManager::OVEN_ON && pTileIndex[TILE_TOP] != 0)
	{
		CBlockManager::CBlockInfo *pCookedBlock = GameServer()->BlockManager()->GetBlockInfo(pTileIndex[TILE_TOP]);
		if(pCookedBlock)
		{
			for(std::map<int, unsigned char>::iterator it = pCookedBlock->m_vOnCook.begin(); it != pCookedBlock->m_vOnCook.end(); ++it)
			{
				CPickup *pPickup = new CPickup(&GameServer()->m_World, POWERUP_BLOCK, it->first, 0, 0, 0);
				pPickup->m_Pos = vec2((x << 5) + 8.0f, ((y - 1) << 5) + 8.0f);
				pPickup->m_Amount = it->second;
			}
		}

		ModifTile(ivec2(x, y - 1), 0);
	}
}

void CGameControllerMineTee::WearTick(int x, int y, const CBlockManager::CBlockInfo *pBlockInfo)
{
	if(!pBlockInfo->m_RandomActions)
		ModifTile(ivec2(x, y), pBlockInfo->m_OnWear);
	else if(!(rand() % pBlockInfo->m_RandomActions))
		ModifTile(ivec2(x, y), pBlockInfo->m_OnWear);
}

void CGameControllerMineTee::GenerateTree(ivec2 Pos)
{
	// plant the trunk (the original uses its perlin noise for the height,
	// plain randomness gives the same 4-5 tile range)
	const int TreeHeight = 4 + rand() % 2;
	for(int h = 0; h <= TreeHeight; h++)
		ModifTile(ivec2(Pos.x, Pos.y - h), CBlockManager::WOOD_BROWN);

	// add the leafs above the trunk
	for(int l = 0; l <= TreeHeight / 2.5f; l++)
		ModifTile(ivec2(Pos.x, Pos.y - TreeHeight - l), CBlockManager::LEAFS);

	// add the leaf crown around the top of the trunk
	int TreeWidth = TreeHeight / 1.2f;
	if(!(TreeWidth % 2)) // odd numbers please
		TreeWidth++;
	for(int h = 0; h <= TreeHeight / 2; h++)
	{
		for(int w = 0; w < TreeWidth; w++)
		{
			if(GameServer()->Collision()->GetMineTeeTileIndexAt(vec2((Pos.x - (w - (TreeWidth / 2))) * 32, (Pos.y - (TreeHeight - (TreeHeight / 2.5f) + h)) * 32)) != CBlockManager::AIR)
				continue;

			ModifTile(ivec2(Pos.x - (w - (TreeWidth / 2)), Pos.y - (TreeHeight - (TreeHeight / 2.5f) + h)), CBlockManager::LEAFS);
		}
	}
}
//

void CGameControllerMineTee::Tick()
{
	IGameController::Tick();

	// MineTee: world simulation. The periodic tasks run over the area around
	// every player, mirroring the original MineTee scheduler: vegetation every
	// 60s, environment every 0.75s, destruction every 0.5s, cooking every 5s
	// and wear every 75s.
	{
		bool Vegetal = false, Envirionment = false, Destruction = false, Cook = false, Wear = false;
		const int CurTick = Server()->Tick();
		if(CurTick - m_TimeVegetal > Server()->TickSpeed() * 60.0f)
		{
			Vegetal = true;
			m_TimeVegetal = CurTick;
		}
		if(CurTick - m_TimeEnv > Server()->TickSpeed() * 0.75f)
		{
			Envirionment = true;
			m_TimeEnv = CurTick;
		}
		if(CurTick - m_TimeDestruction > Server()->TickSpeed() * 0.5f)
		{
			Destruction = true;
			m_TimeDestruction = CurTick;
		}
		if(CurTick - m_TimeCook > Server()->TickSpeed() * 5.0f)
		{
			Cook = true;
			m_TimeCook = CurTick;
		}
		if(CurTick - m_TimeWear > Server()->TickSpeed() * 75.0f)
		{
			Wear = true;
			m_TimeWear = CurTick;
		}

		if(Vegetal || Envirionment || Destruction || Cook || Wear)
		{
			CMapItemLayerTilemap *pTmap = GameServer()->Layers()->MineTeeLayer();
			if(pTmap)
			{
				CTile *pTiles = (CTile *)GameServer()->Layers()->Map()->GetData(pTmap->m_Data);
				CTile *pTempTiles = (CTile *)malloc(sizeof(CTile) * pTmap->m_Width * pTmap->m_Height);
				mem_copy(pTempTiles, pTiles, sizeof(CTile) * pTmap->m_Width * pTmap->m_Height);

				for(int q = 0; q < MAX_CLIENTS; q++)
				{
					int StartX, EndX, StartY, EndY;
					if(!GetPlayerArea(q, &StartX, &EndX, &StartY, &EndY))
						continue;

					CCharacter *pChar = GameServer()->GetPlayerChar(q);
					// stuck inside a block: take damage every 5 seconds
					if(pChar && pChar->IsAlive() && CurTick - pChar->m_TimeStuck > 5 * Server()->TickSpeed()
					   && GameServer()->Collision()->TestBox(pChar->GetCore().m_Pos, vec2(28.0f, 28.0f)))
					{
						pChar->TakeDamage(vec2(0.0f, 0.0f), 1, q, WEAPON_GAME);
						pChar->m_TimeStuck = (float)CurTick;
					}

					for(int y = StartY; y < EndY; y++)
					{
						for(int x = StartX; x < EndX; x++)
						{
							const int Index[NUM_TILE_POS] = {
								y * pTmap->m_Width + x,
								(y - 1) * pTmap->m_Width + (x - 1),
								(y - 1) * pTmap->m_Width + x,
								(y - 1) * pTmap->m_Width + (x + 1),
								y * pTmap->m_Width + (x - 1),
								y * pTmap->m_Width + (x + 1),
								(y + 1) * pTmap->m_Width + (x - 1),
								(y + 1) * pTmap->m_Width + x,
								(y + 1) * pTmap->m_Width + (x + 1)
							};
							const int TileIndex[NUM_TILE_POS] = {
								pTempTiles[Index[0]].m_Index,
								pTempTiles[Index[1]].m_Index,
								pTempTiles[Index[2]].m_Index,
								pTempTiles[Index[3]].m_Index,
								pTempTiles[Index[4]].m_Index,
								pTempTiles[Index[5]].m_Index,
								pTempTiles[Index[6]].m_Index,
								pTempTiles[Index[7]].m_Index,
								pTempTiles[Index[8]].m_Index
							};

							const CBlockManager::CBlockInfo *pBlockInfo = GameServer()->BlockManager()->GetBlockInfo(TileIndex[TILE_CENTER]);
							if(TileIndex[TILE_CENTER] != pTiles[Index[TILE_CENTER]].m_Index || !pBlockInfo)
							{
								// the tile changed during this tick (or has no block info), skip the empty run after it
								x += pTiles[Index[TILE_CENTER]].m_Skip;
								continue;
							}

							if(Envirionment)
								EnvirionmentTick(pTempTiles, TileIndex, x, y, pBlockInfo);

							if(Destruction)
								DestructionTick(pTempTiles, TileIndex, x, y, pBlockInfo);

							if(Vegetal)
								VegetationTick(pTempTiles, TileIndex, x, y, pBlockInfo);

							if(Cook && y > 0)
								CookTick(pTempTiles, TileIndex, x, y, pBlockInfo);

							if(Wear && pBlockInfo->m_OnWear != -1)
								WearTick(x, y, pBlockInfo);

							x += pTiles[Index[TILE_CENTER]].m_Skip;
						}
					}
				}

				free(pTempTiles);
			}
		}
	}
	//

	// periodically save the world so player builds persist (the world file
	// is always owned by this server, not just after generation)
	if(g_Config.m_SvMapAutoSave > 0 && time_get() - m_AutoSaveTimer >= g_Config.m_SvMapAutoSave * time_freq())
	{
		m_AutoSaveTimer = time_get();
		GameServer()->SaveWorld();
		SaveData(); // MineTee: persist chest/sign/map-spawn data
	}
}

void CGameControllerMineTee::OnCharacterSpawn(class CCharacter *pChr)
{
	IGameController::OnCharacterSpawn(pChr); // MineTee: ddnet base already gives +10 health

	// MineTee: spawn kit like the original MineTee. The original gives
	// humans +10 health (baseline 0) plus a hammer (255) and a torch;
	// monsters extra health plus a signature item; other bots +5. The
	// ddnet base controller already added 10 health, so only the
	// increments above that baseline are applied here.
	if(pChr->GetPlayer()->IsBot())
	{
		if(pChr->GetPlayer()->GetBotType() == BOT_MONSTER)
		{
			switch(pChr->GetPlayer()->GetBotSubType())
			{
			case BOT_MONSTER_TEEPER:
				pChr->GiveItem(NUM_WEAPONS + CBlockManager::TNT, 1);
				break;

			case BOT_MONSTER_ZOMBITEE:
			case BOT_MONSTER_EYE:
				pChr->IncreaseHealth(5); // 15 total, like the original
				pChr->GiveItem(WEAPON_HAMMER, 255);
				break;

			case BOT_MONSTER_SKELETEE:
				pChr->IncreaseHealth(10); // 20 total, like the original
				pChr->GiveItem(WEAPON_GRENADE, 255);
				break;
			}
		}
		else
		{
			// animals/pets/bosses: 5 total health like the original. The
			// ddnet base controller already added 10, so remove 5 here.
			pChr->IncreaseHealth(-5);
		}
	}
	else
	{
		// humans: hammer (255 durability) + torch, no pistol like the original
		if(!pChr->InInventory(WEAPON_HAMMER))
			pChr->GiveItem(WEAPON_HAMMER, 255);
		if(!pChr->InInventory(NUM_WEAPONS + CBlockManager::TORCH))
			pChr->GiveItem(NUM_WEAPONS + CBlockManager::TORCH, 1);
	}

	// like the original, the hammer cell becomes the active one (slot 0 fallback)
	CCellData *pHammerCell = pChr->InInventory(WEAPON_HAMMER);
	if(pHammerCell && pHammerCell >= pChr->m_FastInventory && pHammerCell < pChr->m_FastInventory + NUM_CELLS_LINE)
		pChr->SetInventoryItem((int)(pHammerCell - pChr->m_FastInventory));
	else
		pChr->SetInventoryItem(0);
}

// MineTee: port of the original OnCharacterDeath. When killed by another
// player with a weapon, all blocks in the fast inventory are dropped into
// the world. Bots additionally drop their signature loot (cow meat and
// leather, pig meat, gunpowder, bone) and the return value feeds the
// death message mode, exactly like the original.
int CGameControllerMineTee::OnCharacterDeath(class CCharacter *pVictim, class CPlayer *pKiller, int Weapon)
{
	if(pVictim->GetPlayer() != pKiller && Weapon > WEAPON_WORLD)
	{
		for(int i = 0; i < NUM_CELLS_LINE; i++)
		{
			const int Index = pVictim->m_FastInventory[i].m_ItemId;
			if(Index != 0 && Index >= NUM_WEAPONS)
			{
				CPickup *pPickup = new CPickup(&GameServer()->m_World, POWERUP_DROPITEM, Index, 0, 0, 0);
				pPickup->m_Pos = pVictim->m_Pos;
				pPickup->m_Pos.y -= 18.0f;
				pPickup->m_Vel = vec2(((rand() % 2) == 0 ? 1 : -1) * (float)(rand() % 10), -5.0f);
				pPickup->m_Amount = pVictim->m_FastInventory[i].m_Amount;
				pPickup->m_Owner = pVictim->GetPlayer()->GetCid();
			}
		}
	}

	if(pVictim->GetPlayer() == pKiller)
		return 1;

	if(pVictim->GetPlayer()->GetBotType() == BOT_ANIMAL)
	{
		if(pVictim->GetPlayer()->GetBotSubType() == BOT_ANIMAL_COW)
		{
			CPickup *pPickup = new CPickup(&GameServer()->m_World, POWERUP_FOOD, FOOD_COW, 0, 0, 0);
			pPickup->m_Pos = pVictim->m_Pos;
			pPickup = new CPickup(&GameServer()->m_World, POWERUP_BLOCK, CBlockManager::COW_LEATHER, 0, 0, 0);
			pPickup->m_Pos = pVictim->m_Pos;
			return 0;
		}
		else if(pVictim->GetPlayer()->GetBotSubType() == BOT_ANIMAL_PIG)
		{
			CPickup *pPickup = new CPickup(&GameServer()->m_World, POWERUP_FOOD, FOOD_PIG, 0, 0, 0);
			pPickup->m_Pos = pVictim->m_Pos;
			return 0;
		}
	}
	else if(pVictim->GetPlayer()->GetBotType() == BOT_MONSTER)
	{
		if(pVictim->GetPlayer()->GetBotSubType() == BOT_MONSTER_TEEPER)
		{
			CPickup *pPickup = new CPickup(&GameServer()->m_World, POWERUP_BLOCK, CBlockManager::GUNPOWDER, 0, 0, 0);
			pPickup->m_Pos = pVictim->m_Pos;
			return 0;
		}
		else if(pVictim->GetPlayer()->GetBotSubType() == BOT_MONSTER_SKELETEE)
		{
			CPickup *pPickup = new CPickup(&GameServer()->m_World, POWERUP_BLOCK, CBlockManager::BONE, 0, 0, 0);
			pPickup->m_Pos = pVictim->m_Pos;
			return 0;
		}
	}

	return 1;
}
//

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
bool CGameControllerMineTee::CanSpawn(int Team, vec2 *pOutPos, int ClientId, int BotType, int BotSubType)
{
	// MineTee: animals and monsters pick a random spawn around the players,
	// this has to run before the bed/map spawn checks below
	if(BotType != -1)
	{
		CSpawnEval Eval;

		if((g_Config.m_SvMonsters == 0 && BotType == BOT_MONSTER) ||
			(g_Config.m_SvAnimals == 0 && BotType == BOT_ANIMAL))
			return false;

		// MineTee: cap how many animals/monsters may be alive at the same time.
		// The original rejected spawns within 1200px of every character, which
		// (given the ~1088px wide player area) almost fully suppressed spawns;
		// this port only rejects within 576px, so without a cap the area around
		// the player floods with respawns every few seconds.
		{
			int AliveAnimals = 0;
			int AliveMonsters = 0;
			for(int i = MAX_CLIENTS - MAX_BOTS; i < MAX_CLIENTS; i++)
			{
				CPlayer *pBotPlayer = GameServer()->m_apPlayers[i];
				if(!pBotPlayer || !pBotPlayer->GetCharacter() || !pBotPlayer->GetCharacter()->IsAlive())
					continue;
				if(pBotPlayer->GetBotType() == BOT_ANIMAL)
					AliveAnimals++;
				else if(pBotPlayer->GetBotType() == BOT_MONSTER)
					AliveMonsters++;
			}
			if(BotType == BOT_ANIMAL && AliveAnimals >= 8)
				return false;
			if(BotType == BOT_MONSTER && AliveMonsters >= 12)
				return false;
		}
		//

		GenerateRandomSpawn(&Eval, BotType);

		// eyes only spawn above the tunnel level
		const int EyeSpawnLevel = PercOf(TUNNEL_LEVEL, GameServer()->Layers()->MineTeeLayer()->m_Height);
		if(BotType == BOT_MONSTER && BotSubType == BOT_MONSTER_EYE && Eval.m_Pos.y < EyeSpawnLevel)
			Eval.m_Got = false;

		*pOutPos = Eval.m_Pos;
		return Eval.m_Got;
	}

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

	return IGameController::CanSpawn(Team, pOutPos, ClientId, BotType, BotSubType);
}

// MineTee: find a spawn position for an animal or a monster. Bots only spawn
// inside (an enlarged) area around a human player, animals on the surface and
// monsters anywhere. The position must be quiet (noise check), free of other
// characters and have the right light level.
void CGameControllerMineTee::GenerateRandomSpawn(CSpawnEval *pEval, int BotType)
{
	vec2 P;
	m_DebugSpawnFail = 0; // MineTee: debug

	for(int q = 0; q < g_Config.m_SvMaxClients; q++)
	{
		int StartX, StartY, EndX, EndY;
		if(!GetPlayerArea(q, &StartX, &EndX, &StartY, &EndY)) // the bot only spawns inside the player area
			continue;

		// increase the area so bots can spawn outside the player vision
		StartX = std::max(1, StartX - 10);
		EndX = std::min(GameServer()->Collision()->GetWidth(), EndX + 10);
		StartY = std::max(1, StartY - 10);
		EndY = std::min(GameServer()->Collision()->GetHeight(), EndY + 10);

		if(EndX <= 0 || EndY <= 0 ||
			StartX >= GameServer()->Collision()->GetWidth() || StartY >= GameServer()->Collision()->GetHeight()) // totally out of the game zone
		{
			m_DebugSpawnFail = 2; // MineTee: debug
			pEval->m_Got = false;
			return;
		}

		if(BotType != BOT_ANIMAL) // enemies can spawn underground or outside
		{
			P = vec2(rand() % (EndX - StartX + 1) + StartX, rand() % (EndY - StartY + 1) + StartY);
			P = vec2(P.x * 32.0f + 16.0f, P.y * 32.0f + 16.0f);

			const int TileIndex = GameServer()->Collision()->GetMineTeeTileIndexAt(P);
			if(GameServer()->Collision()->CheckPoint(P, true) || !GameServer()->Collision()->CheckPoint(vec2(P.x, P.y + 32.0f), true) || GameServer()->BlockManager()->IsFluid(TileIndex))
			{
				m_DebugSpawnFail = 3; // MineTee: debug
				pEval->m_Got = false;
				return;
			}
		}
		else // animals only spawn on the outside
		{
			bool Found = false;

			P = vec2(rand() % (EndX - StartX + 1) + StartX, 0);
			P = vec2(P.x * 32.0f + 16.0f, 16.0f);
			const int TotalH = GameServer()->Collision()->GetHeight() * 32;
			for(int i = (int)P.y; i < TotalH - 32; i += 32)
			{
				const int TileIndex = GameServer()->Collision()->GetMineTeeTileIndexAt(vec2(P.x, (float)(i - 32)));
				if(GameServer()->Collision()->CheckPoint(vec2(P.x, (float)i), true) && !GameServer()->BlockManager()->IsFluid(TileIndex))
				{
					P.y = (float)(i - 32);
					Found = true;
					break;
				}
			}

			if(!Found)
			{
				m_DebugSpawnFail = 3; // MineTee: debug
				pEval->m_Got = false;
				return;
			}
		}

		float S = EvaluateSpawnPos(pEval, P, -1);
		if(!pEval->m_Got || pEval->m_Score > S)
		{
			pEval->m_Got = true;
			pEval->m_Score = S;
			P.y -= 8.0f; // be secure that not spawn stuck
			pEval->m_Pos = P;
		}

		// check position
		const float frequency = 64.0f / (float)GameServer()->Layers()->MineTeeLayer()->m_Width;
		const ivec2 MapPos(ivec2(P.x / 32, P.y / 32));
		const double noise = GameServer()->m_MapGen.GetNoise()->Noise((double)MapPos.x * frequency, (double)MapPos.y * frequency);
		if(noise < 0.3)
		{
			pEval->m_Got = false;
			m_DebugSpawnFail = 4; // MineTee: debug
		}

		if(pEval->m_Got)
		{
			// other bots/players near?
			// MineTee: the original rejects everything within 1200px, but the
			// spawn area only reaches ~1088px around the player (24+10 tiles),
			// so on flat ground no animal could ever spawn while a player stood
			// on the surface; monsters standing underground shadowed the whole
			// surface too. 576px keeps spawns off characters and mostly out of
			// the player view while creatures deeper than 600px stop blocking.
			CEntity *aEnts[MAX_BOTS];
			int Num = GameServer()->m_World.FindEntities(P, 576.0f, aEnts, MAX_BOTS, CGameWorld::ENTTYPE_CHARACTER);
			if(Num)
			{
				m_DebugSpawnFail = 5; // MineTee: debug
				pEval->m_Got = false;
				return;
			}

			// good light?
			UpdateLayerLights(P);
			CTile *pMTLTiles = GameServer()->Layers()->TileLights();
			const int TileLightIndex = (int)(P.y / 32) * GameServer()->Layers()->MineTeeLights()->m_Width + (int)(P.x / 32);
			if(TileLightIndex < 0 || TileLightIndex >= GameServer()->Layers()->MineTeeLights()->m_Width * GameServer()->Layers()->MineTeeLights()->m_Height)
				pEval->m_Got = false;
			else if(BotType == BOT_ANIMAL && pMTLTiles[TileLightIndex].m_Index != 0)
				pEval->m_Got = false; // animals need daylight
			else if(BotType != BOT_ANIMAL && pMTLTiles[TileLightIndex].m_Index != 202)
				pEval->m_Got = false; // monsters need darkness
			if(!pEval->m_Got)
				m_DebugSpawnFail = 6; // MineTee: debug
		}
	}

	if(pEval->m_Got)
		m_DebugSpawnFail = 0; // MineTee: debug
	else if(m_DebugSpawnFail == 0)
		m_DebugSpawnFail = 1; // MineTee: debug: no player area found
}

// MineTee: chunk of tiles (24 tiles in each direction) around a world position
void CGameControllerMineTee::GetPlayerArea(vec2 Pos, int *pStartX, int *pEndX, int *pStartY, int *pEndY)
{
	const int MapChunkSize = 24;
	*pStartX = *pEndX = *pStartY = *pEndY = 0;
	const ivec2 ClientMapPos(Pos.x / 32, Pos.y / 32);

	*pStartX = std::max(ClientMapPos.x - MapChunkSize, 1);
	*pEndX = std::min(ClientMapPos.x + MapChunkSize, GameServer()->Collision()->GetWidth() - 2);
	*pStartY = std::max(ClientMapPos.y - MapChunkSize, 1);
	*pEndY = std::min(ClientMapPos.y + MapChunkSize, GameServer()->Collision()->GetHeight() - 2);
}

// MineTee: recompute the light tiles around a position for the current day/night
// phase, mirroring CMapLayers::UpdateMineTeeLights on the client.
void CGameControllerMineTee::UpdateLayerLights(vec2 Pos)
{
	const bool IsDay = IsMineTeeDay();
	const int DayNightDuration = 300;
	int TimeOfDay = ((Server()->Tick() - m_RoundStartTick) / Server()->TickSpeed()) % DayNightDuration;
	if(TimeOfDay < 0)
		TimeOfDay += DayNightDuration;
	const float Tt = (float)TimeOfDay / (float)DayNightDuration;

	int LightLevel = 0;
	if(IsDay)
	{
		// day, with a short dawn transition after the day starts
		if(Tt < 0.01f)
			LightLevel = 4;
		else if(Tt < 0.02f)
			LightLevel = 3;
		else if(Tt < 0.03f)
			LightLevel = 2;
		else if(Tt < 0.04f)
			LightLevel = 1;
	}
	else
	{
		// night, with a short dusk transition after the night starts
		if(Tt < 0.51f)
			LightLevel = 0;
		else if(Tt < 0.52f)
			LightLevel = 1;
		else if(Tt < 0.53f)
			LightLevel = 2;
		else if(Tt < 0.54f)
			LightLevel = 3;
		else
			LightLevel = 4;
	}

	int ScreenX0, ScreenY0, ScreenX1, ScreenY1;
	GetPlayerArea(Pos, &ScreenX0, &ScreenX1, &ScreenY0, &ScreenY1);
	GameServer()->Collision()->UpdateLayerLights((float)ScreenX0 * 32.0f, (float)ScreenY0 * 32.0f, (float)ScreenX1 * 32.0f, (float)ScreenY1 * 32.0f, LightLevel);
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
	// MineTee: only clear the tile if it still holds a block. The oven-fuel path
	// (EnvirionmentTick) deletes the coal tile before calling this, so the tile is
	// already empty here. Deleting it a second time inflates the skip chain behind
	// it (RegenerateSkip's delete path adds to the neighbor's skip), which makes the
	// periodic tile scan jump over the following block - the lit oven itself - so its
	// Cook/Wear ticks stop running.
	if(TileIndex != 0)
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
			// MineTee: a mutated large chest has two map entries pointing at the same
			// CChest. Erase all remaining aliases (like the original) before freeing,
			// otherwise the other half drops the content a second time and the chest
			// memory is freed twice.
			auto Alias = m_lpChests.begin();
			while(Alias != m_lpChests.end())
			{
				if(Alias->second == pChest)
					Alias = m_lpChests.erase(Alias);
				else
					++Alias;
			}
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
	char aBuf[128];
	str_copy(aBuf, pMsg, sizeof(aBuf));
	char *pCmd = strtok(aBuf, " \n\t");

	// MineTee test aid: "/tp <tiles>" teleports the player <tiles> tiles to the
	// right of the map spawn, on top of the first solid tile, outside the
	// protected spawn zone, so the mining tests can run. "/tp <x> <y>" uses
	// absolute tile coordinates instead.
	if(pCmd && str_comp_nocase(pCmd, "/tp") == 0)
	{
		CCharacter *pChar = GameServer()->GetPlayerChar(ClientId);
		if(pChar)
		{
			char *pArg = strtok(nullptr, " \n\t");
			const int Tiles = pArg ? atoi(pArg) : 40;
			char *pArg2 = strtok(nullptr, " \n\t");
			int Tx;
			int Ty;
			if(pArg2)
			{
				// absolute tile coordinates
				Tx = Tiles;
				Ty = atoi(pArg2);
			}
			else
			{
				// find the first solid tile in the column and stand on top of it
				Tx = (int)((m_MapSpawn.x + Tiles * 32.0f) / 32.0f);
				Ty = (int)(m_MapSpawn.y / 32.0f);
				const int Height = GameServer()->Layers()->MineTeeLayer()->m_Height;
				while(Ty < Height && !GameServer()->Collision()->IsSolid(Tx * 32 + 16, Ty * 32 + 16, true))
					Ty++;
				if(Ty >= Height)
					Ty = (int)(m_MapSpawn.y / 32.0f);
			}
			vec2 Pos(Tx * 32.0f + 16.0f, Ty * 32.0f - 29.0f);
			CCharacterCore NewCore = pChar->GetCore();
			NewCore.m_Pos = Pos;
			NewCore.m_Vel = vec2(0.0f, 0.0f);
			pChar->SetCore(NewCore);
			log_info("minetee", "tp player %d to %f,%f", ClientId, Pos.x, Pos.y);
		}
		return false;
	}

	// MineTee: "/pet create|name|die|info" manages the player's pet
	if(pCmd && str_comp_nocase(pCmd, "/pet") == 0)
	{
		char *pSub = strtok(nullptr, " \n\t");
		if(!pSub)
		{
			GameServer()->SendChatTarget(ClientId, "--------------------------- --------- --------");
			GameServer()->SendChatTarget(ClientId, "AVAILABLE PET COMMANDS");
			GameServer()->SendChatTarget(ClientId, "======================================");
			GameServer()->SendChatTarget(ClientId, " ");
			GameServer()->SendChatTarget(ClientId, " - /pet create    > Create a new pet");
			GameServer()->SendChatTarget(ClientId, " - /pet name <n>  > Change the pet name");
			GameServer()->SendChatTarget(ClientId, " - /pet die       > Kill your pet");
			GameServer()->SendChatTarget(ClientId, " - /pet info      > Know your pet");
			return false;
		}

		if(str_comp_nocase(pSub, "create") == 0)
		{
			CCharacter *pChar = GameServer()->GetPlayerChar(ClientId);
			if(pChar)
			{
				const vec2 SpawnPos = pChar->m_Pos - vec2(CPet::ms_PhysSize * 1.25f, CPet::ms_PhysSize * 1.25f);
				if(GameServer()->SpawnPet(pChar->GetPlayer(), SpawnPos))
					GameServer()->SendChatTarget(ClientId, "Pet Created!");
			}
		}
		else if(str_comp_nocase(pSub, "name") == 0)
		{
			char *pName = strtok(nullptr, " \n\t");
			CPlayer *pPlayer = GameServer()->m_apPlayers[ClientId];
			if(pName && pPlayer && pPlayer->GetPet())
				Server()->SetClientName(pPlayer->GetPet()->GetPlayer()->GetCid(), pName);
		}
		else if(str_comp_nocase(pSub, "die") == 0)
		{
			CPlayer *pPlayer = GameServer()->m_apPlayers[ClientId];
			if(pPlayer && pPlayer->GetPet())
				pPlayer->GetPet()->Die(ClientId, WEAPON_GAME);
		}
		else if(str_comp_nocase(pSub, "info") == 0)
		{
			GameServer()->SendChatTarget(ClientId, "--------------------------- --------- --------");
			GameServer()->SendChatTarget(ClientId, "PET INFORMATION");
			GameServer()->SendChatTarget(ClientId, "======================================");
		}
		return false;
	}

	// MineTee: /help and /cmdlist list the commands, /info shows mod info.
	if(pCmd && (str_comp_nocase(pCmd, "/help") == 0 || str_comp_nocase(pCmd, "/cmdlist") == 0))
	{
		GameServer()->SendChatTarget(ClientId, "--------------------------- --------- --------");
		GameServer()->SendChatTarget(ClientId, "COMMANDS LIST");
		GameServer()->SendChatTarget(ClientId, "======================================");
		GameServer()->SendChatTarget(ClientId, " ");
		GameServer()->SendChatTarget(ClientId, " - /text <text>   > Change the text of the nearest sign.");
		GameServer()->SendChatTarget(ClientId, " - /tp <tiles>    > Teleport <tiles> tiles away from the spawn.");
		GameServer()->SendChatTarget(ClientId, " - /info          > View general info of this mod.");
		GameServer()->SendChatTarget(ClientId, " - /info about    > About of this mod.");
		GameServer()->SendChatTarget(ClientId, " - /info <cmd>    > Info about selected command.");
		GameServer()->SendChatTarget(ClientId, " ");
		return false;
	}

	if(pCmd && str_comp_nocase(pCmd, "/info") == 0)
	{
		char *pSub = strtok(nullptr, " \n\t");
		if(!pSub)
		{
			char aBuf[128];
			GameServer()->SendChatTarget(ClientId, "--------------------------- --------- --------");
			str_format(aBuf, sizeof(aBuf), "INFO *** [MineTee v%s] by unsigned char*", MINETEE_VERSION);
			GameServer()->SendChatTarget(ClientId, aBuf);
			GameServer()->SendChatTarget(ClientId, "======================================");
			GameServer()->SendChatTarget(ClientId, " ");
			GameServer()->SendChatTarget(ClientId, " Build, Destroy, Imagine, Discover....");
			GameServer()->SendChatTarget(ClientId, " ");
			return false;
		}

		if(str_comp_nocase(pSub, "about") == 0)
		{
			char aBuf[128];
			GameServer()->SendChatTarget(ClientId, "--------------------------- --------- --------");
			GameServer()->SendChatTarget(ClientId, "Author: unsigned char* & contributors");
			GameServer()->SendChatTarget(ClientId, "Github Repo: https://github.com/CytraL/MineTee");
			GameServer()->SendChatTarget(ClientId, "Special thanks to: xush, android272, H-M-H");
			str_format(aBuf, sizeof(aBuf), "MineTee v%s **", MINETEE_VERSION);
			GameServer()->SendChatTarget(ClientId, aBuf);
			str_format(aBuf, sizeof(aBuf), "Teeworlds Version: %s", GAME_VERSION);
			GameServer()->SendChatTarget(ClientId, aBuf);
			GameServer()->SendChatTarget(ClientId, " ");
			return false;
		}

		if(str_comp_nocase(pSub, "text") == 0)
		{
			GameServer()->SendChatTarget(ClientId, "--------------------------- --------- --------");
			GameServer()->SendChatTarget(ClientId, "/text <text>");
			GameServer()->SendChatTarget(ClientId, "--------------------------- --------- --------");
			GameServer()->SendChatTarget(ClientId, "Change the text of the near sign.");
			GameServer()->SendChatTarget(ClientId, "For use this command you need be near of a sign.");
			return false;
		}

		GameServer()->SendChatTarget(ClientId, "Oops!: Unknown command or item");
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
		else if(ItemType == TYPE_FOOD) // MineTee: legacy food levels in old v2 saves, skip them
		{
			int aLegacyFood[MAX_CLIENTS];
			io_read(File, aLegacyFood, sizeof(aLegacyFood));
		}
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
	short Version = 2; // MineTee: current minetee.dat format version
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

	// now the item count is known, write it
	io_seek(File, ItemCountOffset, EIoSeekOrigin::START);
	io_write(File, &ItemCount, sizeof(unsigned));

	io_close(File);
}
//