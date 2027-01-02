/* MineTee: map generator, ported from MineTee's game/server/mapgen.h */
#ifndef DDNET_GAME_SERVER_MAPGEN_H
#define DDNET_GAME_SERVER_MAPGEN_H

#include <game/block_manager.h>
#include <game/collision.h>
#include <game/layers.h>

#include "noise.h"

// MineTee: boss types, from MineTee's engine/server.h
enum
{
	BOT_BOSS_DUNE = 0,
	// BOT_BOSS_GREYFOX,
	// BOT_BOSS_PEDOBEAR,
	// BOT_BOSS_ZOMBIE,
	NUM_BOSSES,
};

enum
{
	SNOW_LEVEL = 0,
	DIRT_LEVEL = 20,
	STONE_LEVEL = 40,
	LAVA_LEVEL = 70,
	TUNNEL_LEVEL = 25,

	ENV_DECO_SPIDER_WEB_LEVEL = 75,

	CHESTS_LEVEL = 70,

	BIOME_LEVEL = 10,

	WATER_LEVEL = 25,

	COAL_LEVEL = 50,
	IRON_LEVEL = 60,
	GOLD_LEVEL = 55,
	DIAMOND_LEVEL = 70,

	VEGETATION_LEVEL_MIN = 10,
	VEGETATION_LEVEL_MAX = 40,

	LEVEL_TOLERANCE = 10,
	BOSS_LEVEL = 75
};

class CMapGenBiome
{
public:
	CMapGenBiome(int type, float freq, float amp, int baseTile, int groundTile) :
		m_Freq(freq),
		m_Amp(amp),
		m_BaseTile(baseTile),
		m_GroundTile(groundTile),
		m_TreeType(type)
	{
	}

	const float m_Freq;
	const float m_Amp;
	const int m_BaseTile;
	const int m_GroundTile;
	const int m_TreeType;
};

class CMapGen
{
	class CLayers *m_pLayers;
	class CCollision *m_pCollision;
	class CBlockManager *m_pBlockManager;
	class CPerlinOctave *m_pNoise;

	void GenerateBasicTerrain();
	void GenerateOre(int Type, float F, int RawLevel, int Radius, int ClusterSize);
	void GenerateCaves(int FillBlock);
	void GenerateWater();
	void GenerateFlowers();
	void GenerateMushrooms();
	void GenerateTrees();
	void GenerateTunnels(int Num);
	void GenerateBorder();
	void GenerateSkip();
	void GenerateBossZones();
	void GenerateBiomes(int FillBlock);
	void GenerateEnvDecorations(int FillBlock, float F, int RawLevel);
	void GenerateFlatZones();

	void GenerateChests();

	void DoFallSteps();
	void DoWaterSteps();

	void CreateStructure(int StructureID, ivec2 Pos);
	bool ModifTile(ivec2 Pos, int Layer, int BlockId, bool Limited = true);

public:
	CMapGen();
	~CMapGen();

	void GenerateTree(ivec2 Pos, int BlockID);

	void FillMap(int Seed);
	// MineTee: serialize the generated world, i.e. the tile arrays the map reader holds
	// in memory, to a temporary datafile. The caller atomically renames it over the
	// real map and sends the returned malloc'ed copy to clients (ppData/pSize).
	bool WriteFilledMap(class IStorage *pStorage, const char *pFileName, void **ppData, int *pSize) const;
	// Whether this map was saved after generation, even if its tiles are all air.
	bool IsGenerationComplete() const;
	void Init(CLayers *pLayers, CCollision *pCollision, CBlockManager *pBlockManager);
	class CPerlinOctave *GetNoise() { return m_pNoise; }
};

inline int PercOf(int Prc, int Total) { return Prc * Total * 0.01f; }

#endif // DDNET_GAME_SERVER_MAPGEN_H
