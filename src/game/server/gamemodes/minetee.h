/* Ported from MineTee (c) Alexandre Díaz. See licence.txt in the root of the distribution for more information. */
/* MineTee */
#ifndef GAME_SERVER_GAMEMODES_MINETEE_H
#define GAME_SERVER_GAMEMODES_MINETEE_H

#include <base/mem.h>
#include <engine/shared/network.h> // CCellData

#include <game/block_manager.h> // MineTee: CBlockInfo for the world simulation
#include <game/server/gamecontroller.h>

#include <map>

class CTile; // MineTee

// MineTee
enum
{
	MINETEE_USER_KEY_SIZE = 32, // size of the per-player block ownership key
	TYPE_CHESTS = 1, // minetee.dat record types
	TYPE_SIGNS,
	TYPE_MAP_SPAWN,
	TYPE_FOOD, // MineTee: legacy food levels of old v2 saves (no longer written)
};

enum // MineTee: the center tile and its 8 neighbors, used by the world simulation
{
	TILE_CENTER = 0,
	TILE_LEFT_TOP,
	TILE_TOP,
	TILE_RIGHT_TOP,
	TILE_LEFT,
	TILE_RIGHT,
	TILE_LEFT_BOTTOM,
	TILE_BOTTOM,
	TILE_RIGHT_BOTTOM,
	NUM_TILE_POS
};
//

class CChest // MineTee: content of a chest block
{
public:
	CChest()
	{
		m_apItems = nullptr;
		m_NumItems = 0;
		mem_zero(m_aOwnerKey, sizeof(m_aOwnerKey));
	}

	unsigned m_NumItems;
	unsigned char m_aOwnerKey[MINETEE_USER_KEY_SIZE];
	CCellData *m_apItems;

	void Resize(int NumItems)
	{
		if(!m_apItems)
			return;

		const size_t TotalSize = (size_t)NumItems * sizeof(CCellData);
		CCellData *pNewItems = (CCellData *)malloc(TotalSize);
		mem_zero(pNewItems, TotalSize);
		mem_copy(pNewItems, m_apItems, m_NumItems * sizeof(CCellData));
		free(m_apItems);
		m_apItems = pNewItems;
		m_NumItems = NumItems;
	}
};

class CSign // MineTee: text of a sign block
{
public:
	CSign(const unsigned char *pOwnerKey)
	{
		if(pOwnerKey)
			mem_copy(m_aOwnerKey, pOwnerKey, sizeof(m_aOwnerKey));
		else
			mem_zero(m_aOwnerKey, sizeof(m_aOwnerKey));
		mem_zero(m_aText, sizeof(m_aText));
	}

	char m_aText[MAX_INPUT_SIZE];
	unsigned char m_aOwnerKey[MINETEE_USER_KEY_SIZE];
};
//

class CGameControllerMineTee : public IGameController
{
public:
	CGameControllerMineTee(class CGameContext *pGameServer);
	~CGameControllerMineTee();

	// MineTee
	virtual bool CanSpawn(int Team, vec2 *pOutPos, int ClientId, int BotType = -1, int BotSubType = -1) override; // MineTee: bot spawn types
	virtual bool CheckBlockPosition(ivec2 MapPos) override;
	virtual bool OnFunctionalBlock(int BlockID, ivec2 TilePos) override;
	virtual void OnPlayerPutBlock(int ClientID, ivec2 TilePos, int BlockID, int BlockFlags, int Reserved) override;
	virtual void OnPlayerDestroyBlock(int ClientID, ivec2 TilePos) override;
	virtual bool TakeBlockDamage(vec2 WorldPos, int WeaponItemID, int Dmg, int Owner) override;
	virtual void OnClientActiveBlock(int ClientID) override;
	virtual bool OnEntity(int Index, int x, int y, int Layer, int Flags, bool Initial, int Number = 0) override; // MineTee: boss spawn tile
	virtual void OnClientMoveCell(int ClientID, int From, int To, unsigned char Qty) override;
	virtual void SendCellsData(int ClientID, int CellsType) override;
	virtual bool OnChat(int ClientId, int Team, const char *pMsg) override;
	virtual void OnCharacterSpawn(class CCharacter *pChr) override; // MineTee: starter inventory
	virtual int OnCharacterDeath(class CCharacter *pVictim, class CPlayer *pKiller, int Weapon) override; // MineTee: drop blocks on death
	virtual void Tick() override;
	void MtDump(); // MineTee: temporary debug aid, dumps the tile layer to a file
	void MtPick(); // MineTee: temporary debug aid, lists all pickup entities
	void MtBotDebug(); // MineTee: temporary debug aid, tests bot spawn generation
	int m_DebugSpawnFail; // MineTee: failure reason of the last GenerateRandomSpawn call
	void MtPos(); // MineTee: temporary debug aid, prints player positions and inventory state
	void MtTp(int Cid, int X, int Y); // MineTee: temporary debug aid, teleports a player
	void MtKill(int Cid, int Killer = -1); // MineTee: temporary debug aid, kills a player (optionally by another player)
	void MtGive(int Cid, int ItemId, int Amount); // MineTee: temporary debug aid, gives an item
	void MtBoss(int Cid); // MineTee: temporary debug aid, spawns a boss at a player's position
	void MtTile(int X, int Y, int Index); // MineTee: temporary debug aid, reads or sets a tile (Index -1 = read)
	void MtInv(int Cid); // MineTee: temporary debug aid, dumps a character's inventory and combat state
	void SetTimeOfDay(int Seconds); // MineTee: sets the day/night phase (mt_time command)
	void GenerateMapSpawn(); // MineTee: find a safe spawn position in the generated world
	bool IsMineTeeDay() const; // MineTee: day/night check following the client light cycle
	//

private:
	void ModifTile(ivec2 MapPos, int TileIndex, int Reserved = -1);
	void CheckCraft(int ClientID);
	void CreateChestSingle(int ClientID, ivec2 TilePos, int NumTiles, CCellData *pCellData = nullptr); // MineTee
	void LoadData(); // MineTee: read worlds/<map>/minetee.dat
	void SaveData(); // MineTee: write worlds/<map>/minetee.dat
	vec2 m_MapSpawn; // MineTee: position protected from block placement
	vec2 m_aBedPos[MAX_CLIENTS]; // MineTee: home position of each player (set by beds)
	int64_t m_AutoSaveTimer; // MineTee: time of the last world auto save
	std::map<int, CChest *> m_lpChests; // MineTee: chest storage, keyed by y * width + x
	std::map<int, CSign> m_lpSigns; // MineTee: sign storage, keyed by y * width + x

	// MineTee: world simulation. Timers hold the tick of the last run of each
	// periodic task, mirroring the original MineTee scheduler.
	int m_TimeVegetal;
	int m_TimeEnv;
	int m_TimeDestruction;
	int m_TimeWear;
	int m_TimeCook;
	bool GetPlayerArea(int ClientID, int *pStartX, int *pEndX, int *pStartY, int *pEndY);
	void GetPlayerArea(vec2 Pos, int *pStartX, int *pEndX, int *pStartY, int *pEndY); // MineTee: chunk around a world position
	void UpdateLayerLights(vec2 Pos); // MineTee: refresh the server light tiles around a position
	void GenerateRandomSpawn(CSpawnEval *pEval, int BotType); // MineTee: find a spawn position for animals/monsters
	void EnvirionmentTick(CTile *pTempTiles, const int *pTileIndex, int x, int y, const CBlockManager::CBlockInfo *pBlockInfo);
	void DestructionTick(CTile *pTempTiles, const int *pTileIndex, int x, int y, const CBlockManager::CBlockInfo *pBlockInfo);
	void VegetationTick(CTile *pTempTiles, const int *pTileIndex, int x, int y, const CBlockManager::CBlockInfo *pBlockInfo);
	void CookTick(CTile *pTempTiles, const int *pTileIndex, int x, int y, const CBlockManager::CBlockInfo *pBlockInfo);
	void WearTick(int x, int y, const CBlockManager::CBlockInfo *pBlockInfo);
	void GenerateTree(ivec2 Pos);
	//
};

#endif