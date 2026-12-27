/* (c) Alexandre Díaz. See licence.txt in the root of the distribution for more information. */
/* If you are missing that file, acquire a complete release at https://github.com/CytraL/MineTee */
#ifndef GAME_SERVER_GAMEMODES_MINETEE_H
#define GAME_SERVER_GAMEMODES_MINETEE_H

#include <game/block_manager.h>
#include <game/layers.h>
#include <game/mapitems.h>
#include <game/server/gamecontroller.h>
#include <game/server/noise.h>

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

	// Tiles around a player that the world ticks scan, false when the player
	// or its character is gone.
	bool GetPlayerArea(int ClientID, int *pStartX, int *pEndX, int *pStartY, int *pEndY);

	void OnPlayerDestroyBlock(int ClientID, ivec2 TilePos);

private:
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
