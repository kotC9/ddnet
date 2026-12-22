/* MineTee: procedural map generation.
 * Ported from the original MineTee (gitlab.com/Tardo/MineTee) to ddnet.
 */

#ifndef GAME_SERVER_MAPGEN_H
#define GAME_SERVER_MAPGEN_H

#include <base/math.h>
#include <base/vmath.h>

#include <engine/shared/noise.h>

class CLayers;
class CCollision;
class CBlockManager;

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
	CMapGenBiome(int Type, float Freq, float Amp, int BaseTile, int GroundTile)
	: m_TreeType(Type),
	  m_Freq(Freq),
	  m_Amp(Amp),
	  m_BaseTile(BaseTile),
	  m_GroundTile(GroundTile)
	{
	}

	const int m_TreeType;
	const float m_Freq;
	const float m_Amp;
	const int m_BaseTile;
	const int m_GroundTile;
};

class CMapGen
{
	CLayers *m_pLayers;
	CCollision *m_pCollision;
	CBlockManager *m_pBlockManager;
	CPerlinOctave *m_pNoise;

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
	void ModifTile(ivec2 Pos, int Layer, int BlockId, bool Limited = true);

public:
	CMapGen();
	~CMapGen();

	void GenerateTree(ivec2 Pos, int BlockID);

	void FillMap(int Seed);
	void Init(CLayers *pLayers, CCollision *pCollision, CBlockManager *pBlockManager);
	CPerlinOctave *GetNoise() { return m_pNoise; }
	void InitNoise(int Seed); // MineTee: create the noise generator without regenerating the map
};

inline int PercOf(int Prc, int Total) { return Prc * Total * 0.01f; }

#endif