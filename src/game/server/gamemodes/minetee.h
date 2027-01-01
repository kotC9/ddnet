/* (c) Alexandre Díaz. See licence.txt in the root of the distribution for more information. */
/* If you are missing that file, acquire a complete release at https://github.com/CytraL/MineTee */
#ifndef GAME_SERVER_GAMEMODES_MINETEE_H
#define GAME_SERVER_GAMEMODES_MINETEE_H

#include <base/system.h>

#include <game/block_manager.h>
#include <game/layers.h>
#include <game/mapitems.h>
#include <game/server/gamecontroller.h>
#include <game/server/minetee_persistence.h>
#include <game/server/noise.h>

#include <map>
#include <vector>

// MineTee game controller: world simulation ticks (fluids, gravity, mutations,
// vegetation, ovens, wear) around every player, block-aware spawn selection and
// environmental interaction with the mt-break layer.
class CMineteeItem;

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
	vec2 MapSpawn() const { return m_MapSpawn; }

	// Weapon hits on mt-break blocks (hammer / gun / grenade / laser / explosions)
	bool TakeBlockDamage(vec2 WorldPos, int ClientID, int Weapon, int Damage) override;
	// Hotbar block placement driven by Cl_MtInput
	void OnClientPutBlock(int ClientID, ivec2 TilePos, int ActiveBlock) override;
	void OnPlayerPutBlock(int ClientID, ivec2 TilePos, int BlockID) override;
	bool OnFunctionalBlock(int BlockID, ivec2 TilePos) override;
	// Inventory / chest cell views (Sv_MtCells), driven by the Cl_MtInput use bit,
	// Cl_MtMoveCell and Cl_MtDropItem
	void OnClientActiveBlock(int ClientID, ivec2 TilePos) override;
	void OnClientOpenInventory(int ClientID) override;
	void OnClientMoveCell(int ClientID, int From, int To, int Qty) override;
	void OnClientMoveChestCell(int ClientID, int From, int To, int Qty) override;
	void OnClientDropItem(int ClientID, int Slot) override;
	void OnClientCellsRelease(int ClientID) override;
	void SendCellsData(int ClientID, int CellsType) override;
	// MineTee CheckCraft: match m_aCraft against blocks.json recipes and show the
	// result in the output cell; m_aCraftRecipe remembers what to consume on take
	void CheckCraft(int ClientID);
	// chat-command helpers (/recipe /craft): consume a blocks.json recipe straight
	// out of the 27-cell inventory, mirroring the grid rules (one item per cell)
	static bool RecipeMatchesInventory(const CBlockManager::CBlockInfo *pRecipe, const CPlayer *pPlayer,
		int aCellIdx[NUM_MT_CELLS_CRAFT - 1], int aCellAmt[NUM_MT_CELLS_CRAFT - 1]);
	bool CraftRecipeFromInventory(int ClientID, int BlockId);
	bool CraftWeaponRecipeFromInventory(int ClientID, int CellId);
	bool OnPlayerChat(int ClientID, int Team, const char *pText) override;
	bool OnEntity(int Index, int x, int y, int Layer, int Flags, bool Initial, int Number) override;
	bool SaveData() override;
	void LoadData() override;

	bool CanSpawn(int Team, vec2 *pOutPos, int DDTeam) override;
	bool CanSpawnBot(int Team, vec2 *pOutPos, int BotType, int BotSubType) override;
	bool CanJoinTeam(int Team, int NotThisID) override;
	void OnCharacterSpawn(class CCharacter *pChr) override;
	int OnCharacterDeath(class CCharacter *pVictim, class CPlayer *pKiller, int Weapon) override;

	// Whether the tile may be touched by block placement/destruction.
	bool CheckBlockPosition(ivec2 MapPos);

	// Seconds since round start and whether the sun is up (MineTee's
	// day_night_duration tune parameter is fixed to its 300 s default here).
	void GetServerTime(bool *pIsDay, int64_t *pTime) const;

	// Move the day/night clock so Seconds have elapsed since round start (test
	// helper behind the mt_settime console command).
	void SetServerTime(int64_t Seconds);

	// Ambient mt-light darkness 0..4 from the day/night ramp, or -1 when the map
	// has no mt-light layer. Pushed to clients as Sv_MtLight by the game context.
	int GetMtLightLevel() override;

	// Write a block into the mt-break layer, keeping the DDNet game layer and
	// all clients in sync. Reserved == -1 uses the block's default health.
	// False means that neither the tile nor the clients were changed.
	bool ModifTile(ivec2 MapPos, int TileIndex, int Reserved = -1);
	// Run one environment/mutation pass at a tile for deterministic integration
	// tests. The live world tick uses the same implementation and snapshot.
	void EnvironTickAt(int TileX, int TileY);
	void GenerateTreeAt(int TileX, int TileY);

	// Fast-bar slots backed by the first inventory cells (Cl_MtInput picks one).
	enum
	{
		NUM_ACTIVE_BLOCKS = NUM_MT_CELLS_HOTBAR
	};

	// Hotbar slot (0-based) holding the block id used for Cl_MtInput placement.
	// The fast bar is backed by the first NUM_ACTIVE_BLOCKS inventory cells.
	bool SetHotbarItem(int ClientID, int Slot, int BlockId, unsigned char Amount);
	// MineTee: spend one item of a tool stack (hammer cell id == weapon + 1)
	bool ConsumeSwingStack(int ClientID, int CellItemId) override;

	// Push every client's 27-cell inventory as the Sv_MtCells inventory view,
	// the feed for the DDNet client's HUD hotbar; only sends on change.
	void SyncInventoryCells();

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

	// Register a chest owned by ClientID (-1 for world generation) at the tile.
	// NumItems is the logical capacity from blocks.json; pCellData optionally
	// supplies the initial contents and may be null for an empty placed chest.
	// Returns false without changing the registry for invalid or duplicate input.
	bool CreateChestSingle(int ClientID, ivec2 TilePos, int NumItems, const CCellData *pCellData);

	// Tiles around a player that the world ticks scan, false when the player
	// or its character is gone.
	bool GetPlayerArea(int ClientID, int *pStartX, int *pEndX, int *pStartY, int *pEndY);

	// Same area around a raw world position, used by the bot spawn light check.
	bool GetPlayerArea(vec2 Pos, int *pStartX, int *pEndX, int *pStartY, int *pEndY);

	// Recompute the mt-light overlay around a world position using the current
	// day/night ambient level; feeds the animal spawn light check.
	void UpdateLayerLights(vec2 Pos);

	// Remove a block and commit all of its drops and functional records. False
	// means the source tile and its records were left unchanged.
	bool OnPlayerDestroyBlock(int ClientID, ivec2 TilePos);

	// The outermost destruction or explosion owns a snapshot. Nested operations
	// join the active transaction instead of committing or rolling it back.
	bool IsBlockTransactionActive() const { return m_BlockTransactionActive; }
	bool BeginBlockTransaction();
	void CommitBlockTransaction();
	void RollbackBlockTransaction();

	// Test-only allocation failure injection: -1 disables it, 0 fails the next
	// drop, and a positive value fails after that many successful allocations.
	void SetDropFailureAfter(int Count) { m_TestDropFailureAfter = Count; }
	void SetNextTileFailure(int ClientID, ivec2 TilePos, int ActiveBlock);
	bool SetCookFailure(int BlockId);
	void RestoreCookFailure();
	void CookNow();

private:
	// Ambient darkness 0..4 for the current point of the day/night cycle.
	int ComputeLightLevel() const;

	bool CalculateTileCount(unsigned *pNumTiles) const;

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

	// CELLS_MT_* view of the tile a character is looking at, false when the tile
	// holds neither a chest nor a craft table.
	bool CellTypeOfTile(int TileId, int *pCellsType);
	int CanonicalChestTile(int TileId) const;
	// Merge the chest records affected by a mutation before its tiles change.
	// Returns false when the requested capacity cannot hold every logical cell.
	bool MergeChestMutation(int TileId, const ivec2 *pPositions, const std::vector<int> &rArrayF, int NewCells);
	void OnClientMoveCellExtended(int ClientID, int From, int To, int Qty);
	class CMineteeItem *CreateItemDrop(int Type, int Subtype, int Amount, vec2 Pos, int Owner, bool Throw);
	void DeleteItemDrop(class CMineteeItem *pItem);
	// Register the functional state of an already placed block. The placement
	// caller uses the result to roll back the tile if registration fails.
	bool RegisterPlacedBlock(int ClientID, ivec2 TilePos, int BlockID);

	void EnvirionmentTick(CTile *pTempTiles, const int *pTileIndex, int x, int y, const CBlockManager::CBlockInfo *pBlockInfo);
	void DestructionTick(CTile *pTempTiles, const int *pTileIndex, int x, int y, const CBlockManager::CBlockInfo *pBlockInfo);
	void VegetationTick(CTile *pTempTiles, const int *pTileIndex, int x, int y, const CBlockManager::CBlockInfo *pBlockInfo);
	void CookTick(CTile *pTempTiles, const int *pTileIndex, int x, int y, const CBlockManager::CBlockInfo *pBlockInfo);
	void WearTick(CTile *pTempTiles, const int *pTileIndex, int x, int y, const CBlockManager::CBlockInfo *pBlockInfo);

	vec2 m_MapSpawn;

	// MineTee: dune boss spawn point from the generated game layer (phase B8)
	vec2 m_BossSpawnPos;
	// the boss stays dead until the next map load, like the original
	bool m_BossEverSpawned;

	// Per-tile remaining health of mt-break blocks, indexed like the tile layer
	// (y * width + x), zero for empty or undamaged tiles.
	std::vector<unsigned char> m_vBlockHp;

	// Chests and signs by tile id (y * width + x of the mt-break layer).
	// m_lpChests contains canonical records only; merged tile ids are aliases.
	std::map<int, CChest> m_lpChests;
	std::map<int, int> m_ChestAliases;
	std::map<int, CSign> m_lpSigns;
	// An existing but rejected save must not be overwritten by an automatic or
	// shutdown save. The operator has to repair or remove it explicitly.
	bool m_WorldDataLoadFailed;

	// Current TakeBlockDamage recursion depth, see MAX_BLOCK_DAMAGE_DEPTH.
	int m_BlockDamageDepth;
	// One deferred block damage when the recursion cap is hit (a TNT chain keeps
	// one pending hit and runs it on the next tick).
	bool m_BlockDamageQueued;
	vec2 m_vBlockDamagePos;
	int m_BlockDamageClientID;
	int m_BlockDamageWeapon;
	int m_BlockDamageAmount;

	// Outermost destruction transaction. Tile snapshots include m_Skip changes
	// made by CCollision::RegenerateSkip, not just the explicitly targeted tile.
	bool m_BlockTransactionActive;
	std::vector<CTile> m_vMineTeeTilesBeforeDamage;
	std::vector<CTile> m_vGameTilesBeforeDamage;
	std::vector<unsigned char> m_vBlockHpBeforeDamage;
	std::map<int, CChest> m_ChestsBeforeDamage;
	std::map<int, int> m_ChestAliasesBeforeDamage;
	std::map<int, CSign> m_SignsBeforeDamage;
	bool m_BlockDamageQueuedBeforeDamage;
	vec2 m_vBlockDamagePosBeforeDamage;
	int m_BlockDamageClientIDBeforeDamage;
	int m_BlockDamageWeaponBeforeDamage;
	int m_BlockDamageAmountBeforeDamage;
	std::vector<CMineteeItem *> m_vTransactionDrops;
	int m_TestDropFailureAfter;
	bool m_TestTileFailure;
	int m_TestPutClient;
	ivec2 m_TestPutPos;
	int m_TestPutActiveBlock;
	int m_TestCookBlock;
	std::map<int, int> m_TestCookBackup;

	// Tick of the last accepted Cl_MtInput placement, one per client (rate limiting).
	int m_aLastPutTick[MAX_CLIENTS];

	// Tick of the last accepted Cl_MtInput use bit, one per client (rate limiting).
	int m_aLastUseTick[MAX_CLIENTS];

	// Inventory contents last pushed to each client for the HUD hotbar; the
	// controller re-sends Sv_MtCells as soon as a cell changes.
	struct SMtSentInventory
	{
		unsigned char m_aItemIds[NUM_MT_CELLS_INVENTORY];
		unsigned char m_aAmounts[NUM_MT_CELLS_INVENTORY];
		bool m_Valid;
	};
	SMtSentInventory m_aSentInventory[MAX_CLIENTS];

	// Tick of the last run of each world tick.
	int m_TimeVegetal;
	int m_TimeEnv;
	int m_TimeDestruction;
	int m_TimeWear;
	int m_TimeCook;

	// Wall-clock time of the last save attempt. Manual saves re-arm this timer too.
	int64_t m_AutoSaveTimer;

	// Re-seeded whenever sv_map_generation_seed changes, used by GenerateTree.
	CPerlinOctave *m_pNoise;
};
#endif // GAME_SERVER_GAMEMODES_MINETEE_H
