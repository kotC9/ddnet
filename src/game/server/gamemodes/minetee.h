/* (c) Alexandre Díaz. See licence.txt in the root of the distribution for more information. */
/* If you are missing that file, acquire a complete release at https://github.com/CytraL/MineTee */
#ifndef GAME_SERVER_GAMEMODES_MINETEE_H
#define GAME_SERVER_GAMEMODES_MINETEE_H

#include <game/block_manager.h>
#include <game/layers.h>
#include <game/mapitems.h>
#include <game/server/gamecontroller.h>
#include <game/server/noise.h>

#include <map>
#include <vector>

// Chunk types inside worlds/<map>/minetee.dat, see SaveData / LoadData. Version 2
// replaced the MineTee 0.7 RSA client key ownership (MINETEE_USER_KEY_SIZE bytes)
// with the 64 byte auth / address identity string, so old saves are rejected.
enum
{
	TYPE_CHESTS = 1,
	TYPE_SIGNS,
	TYPE_MAP_SPAWN,
	MINETEE_SAVE_VERSION = 2,
	MINETEE_IDENT_SIZE = 64,
};

// One inventory / chest slot: an item id below NUM_WEAPONS is a weapon, otherwise
// it is a block id (the 0.7 MineTee id space, matching blocks.json order).
struct CCellData
{
	unsigned char m_ItemId;
	unsigned char m_Amount;
};

class CChest
{
public:
	std::vector<CCellData> m_vItems;
	char m_aOwner[MINETEE_IDENT_SIZE] = {0};

	void Clear()
	{
		m_vItems.clear();
		m_aOwner[0] = '\0';
	}
};

class CSign
{
public:
	char m_aText[MAX_INPUT_SIZE] = {0};
	char m_aOwner[MINETEE_IDENT_SIZE] = {0};
};

// MineTee game controller: world simulation ticks (fluids, gravity, mutations,
// vegetation, ovens, wear) around every player, block-aware spawn selection and
// environmental interaction with the mt-break layer.
class CGameControllerMineTee : public IGameController
{
public:
	// Neighbor layout used by the world ticks: center first, then the 3x3
	// neighborhood starting at the top-left corner and going clockwise-ish.
	enum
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

	CGameControllerMineTee(class CGameContext *pGameServer);
	~CGameControllerMineTee() override;

	void Tick() override;
	void GenerateMapSpawn() override;

	// Weapon hits on mt-break blocks (hammer / gun / grenade / laser / explosions)
	bool TakeBlockDamage(vec2 WorldPos, int ClientID, int Weapon, int Damage) override;
	// Hotbar block placement driven by Cl_MtInput
	void OnClientPutBlock(int ClientID, ivec2 TilePos, int ActiveBlock) override;
	void OnPlayerPutBlock(int ClientID, ivec2 TilePos, int BlockID) override;
	bool OnPlayerChat(int ClientID, int Team, const char *pText) override;
	void SaveData() override;
	void LoadData() override;

	bool CanSpawn(int Team, vec2 *pOutPos, int DDTeam) override;
	bool CanJoinTeam(int Team, int NotThisID) override;
	void OnCharacterSpawn(class CCharacter *pChr) override;
	int OnCharacterDeath(class CCharacter *pVictim, class CPlayer *pKiller, int Weapon) override;

	// Whether the tile may be touched by block placement/destruction.
	bool CheckBlockPosition(ivec2 MapPos);

	// Seconds since round start and whether the sun is up (MineTee's
	// day_night_duration tune parameter is fixed to its 300 s default here).
	void GetServerTime(bool *pIsDay, int64_t *pTime) const;

	// Write a block into the mt-break layer, keeping the DDNet game layer and
	// all clients in sync. Reserved == -1 uses the block's default health.
	void ModifTile(ivec2 MapPos, int TileIndex, int Reserved = -1);

	// Hotbar slots selectable through Cl_MtInput (slot -> block id), default dirt and stone.
	enum
	{
		NUM_ACTIVE_BLOCKS = 2
	};

	// Hotbar slot (0-based) holding the block id used for Cl_MtInput placement.
	void SetActiveBlock(int Slot, unsigned char BlockId);
	const CCellData *ActiveBlocks() const { return m_aActiveBlocks; }

	// Registry sizes, for the /minetee info command.
	size_t ChestCount() const { return m_lpChests.size(); }
	size_t SignCount() const { return m_lpSigns.size(); }

	// Tile the /text command edits: the first non-empty mt-break tile at or in
	// front of the player along its aim direction, false when standing in air.
	bool GetSignTarget(int ClientID, ivec2 *pTilePos);

	// Owner identity stored with chests and signs. MineTee 0.7 used the RSA
	// client key; DDNet master has no ClientKey and the accounts phase is not
	// ported yet, so this is the auth login name or, failing that, the address.
	static void ClientIdentity(class CGameContext *pGameServer, int ClientID, char *pIdent, int Size);

	// Register an (empty) chest owned by ClientID (-1 for world generation) at the tile.
	void CreateChestSingle(int ClientID, ivec2 TilePos);

	// Tiles around a player that the world ticks scan, false when the player
	// or its character is gone.
	bool GetPlayerArea(int ClientID, int *pStartX, int *pEndX, int *pStartY, int *pEndY);

	void OnPlayerDestroyBlock(int ClientID, ivec2 TilePos);

private:
	// Depth cap for recursive TakeBlockDamage chains (TNT + fluid cascades) so a
	// large explosion cannot recurse deeper than the stack can carry.
	enum
	{
		MAX_BLOCK_DAMAGE_DEPTH = 8
	};

	// Length of a full day+night cycle in seconds (MineTee's DayNightDuration).
	enum
	{
		DAY_NIGHT_DURATION = 300
	};

	// Random columns scanned before the spawn search gives up. MineTee searched
	// forever, which hangs the server on a map whose columns offer no dry ground.
	enum
	{
		MAX_SPAWN_ATTEMPTS = 10000
	};

	void GenerateRandomSpawn(CSpawnEval *pEval);
	void GenerateTree(ivec2 Pos);

	void EnvirionmentTick(CTile *pTempTiles, const int *pTileIndex, int x, int y, const CBlockManager::CBlockInfo *pBlockInfo);
	void DestructionTick(CTile *pTempTiles, const int *pTileIndex, int x, int y, const CBlockManager::CBlockInfo *pBlockInfo);
	void VegetationTick(CTile *pTempTiles, const int *pTileIndex, int x, int y, const CBlockManager::CBlockInfo *pBlockInfo);
	void CookTick(CTile *pTempTiles, const int *pTileIndex, int x, int y, const CBlockManager::CBlockInfo *pBlockInfo);
	void WearTick(CTile *pTempTiles, const int *pTileIndex, int x, int y, const CBlockManager::CBlockInfo *pBlockInfo);

	vec2 m_MapSpawn;

	// Hotbar slots selectable through Cl_MtInput (slot -> block id), default dirt and stone.
	CCellData m_aActiveBlocks[NUM_ACTIVE_BLOCKS];

	// Per-tile remaining health of mt-break blocks, indexed like the tile layer
	// (y * width + x), zero for empty or undamaged tiles.
	std::vector<unsigned char> m_vBlockHp;

	// Chests and signs by tile id (y * width + x of the mt-break layer).
	std::map<int, CChest *> m_lpChests;
	std::map<int, CSign> m_lpSigns;

	// Current TakeBlockDamage recursion depth, see MAX_BLOCK_DAMAGE_DEPTH.
	int m_BlockDamageDepth;
	// One deferred block damage when the recursion cap is hit (a TNT chain keeps
	// one pending hit and runs it on the next tick).
	bool m_BlockDamageQueued;
	vec2 m_vBlockDamagePos;
	int m_BlockDamageClientID;
	int m_BlockDamageWeapon;
	int m_BlockDamageAmount;

	// Tick of the last accepted Cl_MtInput placement, one per client (rate limiting).
	int m_aLastPutTick[MAX_CLIENTS];

	// Tick of the last run of each world tick.
	int m_TimeVegetal;
	int m_TimeEnv;
	int m_TimeDestruction;
	int m_TimeWear;
	int m_TimeCook;

	// Re-seeded whenever sv_map_generation_seed changes, used by GenerateTree.
	CPerlinOctave *m_pNoise;
};
#endif // GAME_SERVER_GAMEMODES_MINETEE_H
