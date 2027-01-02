#include <base/log.h>
#include <base/system.h>

#include <algorithm>

#include "mapgen.h"
#include "mapstructures.h"

#include <engine/map.h>
#include <engine/shared/datafile.h>
#include <engine/storage.h>
#include <game/layers.h>
#include <game/mapitems.h>

namespace
{
// Private data-block metadata; it does not alter map items or network messages.
constexpr unsigned char GENERATION_COMPLETE_MARKER[] = {'M', 'T', 'G', 'E', 'N', 1, 0, 0, 0};

bool IsGenerationCompleteMarker(const void *pData, int Size)
{
	return pData != nullptr && Size == (int)sizeof(GENERATION_COMPLETE_MARKER) &&
	       mem_comp(pData, GENERATION_COMPLETE_MARKER, sizeof(GENERATION_COMPLETE_MARKER)) == 0;
}
} // namespace

CMapGen::CMapGen()
{
	m_pLayers = 0x0;
	m_pCollision = 0x0;
	m_pBlockManager = 0x0;
	m_pNoise = 0x0;
}
CMapGen::~CMapGen()
{
	if (m_pNoise)
		delete m_pNoise;
}

void CMapGen::Init(CLayers *pLayers, CCollision *pCollision, CBlockManager *pBlockManager)
{
	m_pLayers = pLayers;
	m_pCollision = pCollision;
	m_pBlockManager = pBlockManager;
}

void CMapGen::FillMap(int Seed)
{
	if (!m_pLayers->MineTeeLayer())
		return;

	dbg_msg("mapgen", "started map generation with seed=%d", Seed);

	if (m_pNoise)
		delete m_pNoise;
	m_pNoise = new CPerlinOctave(7, Seed);

	int64_t ProcessTime = 0;
	int64_t TotalTime = time_get();

	int MineTeeLayerSize = m_pLayers->MineTeeLayer()->m_Width*m_pLayers->MineTeeLayer()->m_Height;

	// clear map, but keep background, envelopes etc
	ProcessTime = time_get();
	for(int i = 0; i < MineTeeLayerSize; i++)
	{
		int x = i%m_pLayers->MineTeeLayer()->m_Width;
		ivec2 TilePos(x, (i-x)/m_pLayers->MineTeeLayer()->m_Width);
		
		// clear the different layers
		ModifTile(TilePos, m_pLayers->MineTeeLayerIndex(), 0);
		ModifTile(TilePos, m_pLayers->MineTeeFGLayerIndex(), 0);
		ModifTile(TilePos, m_pLayers->MineTeeBGLayerIndex(), 0);
	}
	dbg_msg("mapgen", "map sanitized in %.5fs", (float)(time_get()-ProcessTime)/time_freq());

	/* ~~~~~~~~~~~~~~~~~~~~~~~~~~ */
	/* ~~~ Generate the world ~~~ */
	/* ~~~~~~~~~~~~~~~~~~~~~~~~~~ */

	// terrain
	ProcessTime = time_get();
	GenerateBasicTerrain();
	GenerateBiomes(CBlockManager::SAND);
	dbg_msg("mapgen", "terrain generated in %.5fs", (float)(time_get()-ProcessTime)/time_freq());

	// tunnels
	ProcessTime = time_get();
	GenerateTunnels(m_pNoise->Perlin()->GetURandom(10,20));
	dbg_msg("mapgen", "tunnels generated in %.5fs", (float)(time_get()-ProcessTime)/time_freq());

	// ores
	ProcessTime = time_get();
	GenerateOre(CBlockManager::COAL_ORE, 200.0f, COAL_LEVEL, 50, 4);
	GenerateOre(CBlockManager::IRON_ORE, 320.0f, IRON_LEVEL, 30, 2);
	GenerateOre(CBlockManager::GOLD_ORE, 350.0f, GOLD_LEVEL, 15, 2);
	GenerateOre(CBlockManager::DIAMOND_ORE, 400.0f, DIAMOND_LEVEL, 10, 1);
	dbg_msg("mapgen", "ores generated in %.5fs", (float)(time_get()-ProcessTime)/time_freq());

	// caves
	ProcessTime = time_get();
	GenerateCaves(CBlockManager::AIR);
	GenerateCaves(CBlockManager::WATER_D);
	GenerateCaves(CBlockManager::LAVA_D);
	dbg_msg("mapgen", "caves generated in %.5fs", (float)(time_get()-ProcessTime)/time_freq());

	// Flat Zones
	ProcessTime = time_get();
	GenerateFlatZones();
	dbg_msg("mapgen", "flat zones generated in %.5fs", (float)(time_get()-ProcessTime)/time_freq());


	// Improve Environment
	ProcessTime = time_get();
	DoFallSteps();
	dbg_msg("mapgen", "environment processed in %.5fs", (float)(time_get()-ProcessTime)/time_freq());

	// Fluids
	ProcessTime = time_get();
	GenerateWater();
	DoWaterSteps();
	dbg_msg("mapgen", "fluids generated in %.5fs", (float)(time_get()-ProcessTime)/time_freq());

	// vegetation
	ProcessTime = time_get();
	GenerateFlowers();
	GenerateMushrooms();
	GenerateTrees();
	dbg_msg("mapgen", "vegetation generated in %.5fs", (float)(time_get()-ProcessTime)/time_freq());

	// Envirionment Decorations
	GenerateEnvDecorations(CBlockManager::SPIDER_WEB, 200.0f, ENV_DECO_SPIDER_WEB_LEVEL);

	// Spawn Bosses
	ProcessTime = time_get();
	GenerateBossZones();
	dbg_msg("mapgen", "Bosses spawned in %.5fs", (float)(time_get()-ProcessTime)/time_freq());


	// Chests
	ProcessTime = time_get();
	GenerateChests();
	dbg_msg("mapgen", "Chests generated in %.5fs", (float)(time_get()-ProcessTime)/time_freq());


	// misc
	dbg_msg("mapgen", "creating boarders...");
	GenerateBorder(); // as long as there are no infinite (chunked) maps

	// Performance
	dbg_msg("mapgen", "finalizing map...");
	GenerateSkip();

	dbg_msg("mapgen", "map successfully generated in %.5fs", (float)(time_get()-TotalTime)/time_freq());
}

bool CMapGen::IsGenerationComplete() const
{
	if(m_pLayers == nullptr || m_pLayers->Map() == nullptr)
		return false;
	IMap *pMap = m_pLayers->Map();
	for(int Index = 0; Index < pMap->NumData(); ++Index)
	{
		if(IsGenerationCompleteMarker(pMap->GetData(Index), pMap->GetDataSize(Index)))
			return true;
	}
	return false;
}

// MineTee: ported part of MineTee's CGameContext::OnSendMap, which re-serialized the
// in-memory map right before handing it to the client downloader. The server engine
// captured the map file before FillMap() ran, so write the filled datafile here and
// let the caller swap it into the engine with CServer::SetMapDownloadData.
bool CMapGen::WriteFilledMap(IStorage *pStorage, const char *pFileName, void **ppData, int *pSize) const
{
	IMap *pMap = m_pLayers->Map();
	if(!pMap)
		return false;

	// scoped so the writer's destructor closes the file before it is read back.
	// The caller atomically renames this temporary file over the real map.
	{
		CDataFileWriter Writer;
		if(!Writer.Open(pStorage, pFileName, IStorage::TYPE_SAVE))
			return false;

		// copy all items; the tile arrays they point at are the generated ones
		for(int Index = 0; Index < pMap->NumItems(); Index++)
		{
			int Type, ID;
			void *pItem = pMap->GetItem(Index, &Type, &ID);
			if(!pItem || Type == ITEMTYPE_EX)
				continue; // extended items are written again by the writer
			int Size = pMap->GetItemSize(Index);
			if(Size > 0)
				Writer.AddItem(Type, ID, Size, pItem);
		}

		// copy all data blocks, tile layers included
		for(int i = 0; i < pMap->NumData(); i++)
		{
			int Size = pMap->GetDataSize(i);
			void *pData = pMap->GetData(i);
			if(IsGenerationCompleteMarker(pData, Size))
				continue; // write one current marker below
			if(!pData || Size <= 0)
				Writer.AddData(0, nullptr);
			else if(Writer.AddData(Size, pData) == -1)
				return false;
		}
		if(Writer.AddData(sizeof(GENERATION_COMPLETE_MARKER), GENERATION_COMPLETE_MARKER) == -1)
			return false;

		Writer.Finish();
	}

	unsigned OutSize = 0;
	void *pOut = nullptr;
	if(!pStorage->ReadFile(pFileName, IStorage::TYPE_SAVE, &pOut, &OutSize) || !pOut)
		return false;
	*ppData = pOut; // malloc'ed, ownership moves to the caller
	*pSize = (int)OutSize;
	return true;
}

void CMapGen::GenerateFlatZones()
{
	const int DirtLevel = PercOf(DIRT_LEVEL, m_pLayers->MineTeeLayer()->m_Height);
	const float frequency = 64.0f / (float)m_pLayers->MineTeeLayer()->m_Width;

	for (int TilePosX = 1; TilePosX < m_pLayers->MineTeeLayer()->m_Width-1; TilePosX++)
	{
		const float N = m_pNoise->Noise((float)TilePosX * frequency);
		if (N > 0.1f)
		{
			for (int e=TilePosX-10; e<TilePosX+10; e++)
			{
				int TilePosY;
				for (TilePosY=1; TilePosY<DirtLevel; TilePosY++)
					ModifTile(ivec2(e, TilePosY), m_pLayers->MineTeeLayerIndex(), CBlockManager::AIR);

				if (m_pCollision->MineTeeTileIndexAt(vec2(e*32.0f, (TilePosY+1)*32.0f)) == CBlockManager::DIRT)
					ModifTile(ivec2(e, TilePosY), m_pLayers->MineTeeLayerIndex(), CBlockManager::GRASS);
			}
		}
	}
}

void CMapGen::GenerateBasicTerrain()
{
	const int DirtLevel = PercOf(DIRT_LEVEL, m_pLayers->MineTeeLayer()->m_Height);
	const int StoneLevel = PercOf(STONE_LEVEL, m_pLayers->MineTeeLayer()->m_Height);
	const int ToleranceLevel = PercOf(LEVEL_TOLERANCE, m_pLayers->MineTeeLayer()->m_Height);

	// generate the surface, 1d noise
	int TilePosY;
	for(int TilePosX = 0; TilePosX < m_pLayers->MineTeeLayer()->m_Width; TilePosX++)
	{
		float frequency = 10.0f / (float)m_pLayers->MineTeeLayer()->m_Width;
		TilePosY = m_pNoise->Noise((float) TilePosX * frequency) * (m_pLayers->MineTeeLayer()->m_Height) + DirtLevel;
		TilePosY = std::max(TilePosY, 1);

		ModifTile(ivec2(TilePosX, TilePosY), m_pLayers->MineTeeLayerIndex(), (TilePosY >= DirtLevel)?CBlockManager::GRASS:CBlockManager::DIRT_SNOW);
		
		// fill the tiles under the defined tile
		const int startTilePos = TilePosY+1;
		int TempTileY = startTilePos;
		while(TempTileY < m_pLayers->MineTeeLayer()->m_Height)
		{
			ModifTile(ivec2(TilePosX, TempTileY), m_pLayers->MineTeeLayerIndex(), CBlockManager::DIRT);
			if (TempTileY-startTilePos > 4) // Background
				ModifTile(ivec2(TilePosX, TempTileY), m_pLayers->MineTeeBGLayerIndex(), CBlockManager::DIRT);
			TempTileY++;
		}
	}

	// fill the underground with stones
	for(int TilePosX = 0; TilePosX < m_pLayers->MineTeeLayer()->m_Width; TilePosX++)
	{
		TilePosY -= (m_pNoise->Perlin()->GetURandom(0,3))-1;
		
		if(TilePosY - StoneLevel < ToleranceLevel*-1)
			TilePosY++;
		else if(TilePosY - StoneLevel > ToleranceLevel)
			TilePosY--;

		ModifTile(ivec2(TilePosX, TilePosY), m_pLayers->MineTeeLayerIndex(), CBlockManager::STONE);
		
		// fill the tiles under the random tile
		const int startTilePos = TilePosY+1;
		int TempTileY = startTilePos;
		while(TempTileY < m_pLayers->MineTeeLayer()->m_Height)
		{
			ModifTile(ivec2(TilePosX, TempTileY), m_pLayers->MineTeeLayerIndex(), CBlockManager::STONE);
			if (TempTileY-startTilePos > 4) // Background
				ModifTile(ivec2(TilePosX, TempTileY), m_pLayers->MineTeeBGLayerIndex(), CBlockManager::STONE);
			TempTileY++;
		}
	}
}

void CMapGen::GenerateOre(int Type, float F, int RawLevel, int Radius, int ClusterSize)
{
	const int Level = PercOf(RawLevel, m_pLayers->MineTeeLayer()->m_Height);
	const int MaxOreLevel = Level+Radius;
	const float frequency = F / (float)m_pLayers->MineTeeLayer()->m_Width;
	for(int x = 0; x < m_pLayers->MineTeeLayer()->m_Width; x++)
	{
		for(int y = Level; y < MaxOreLevel; y++)
		{
			float noise = m_pNoise->Noise((float)x * frequency, (float)y * frequency);

			if(noise > 0.85f)
			{
				// place the "entry point"-tile
				ModifTile(ivec2(x, y), m_pLayers->MineTeeLayerIndex(), Type);

				// generate a cluster
				int CS = ClusterSize + m_pNoise->Perlin()->GetURandom(0,4);

				for(int cx = x-CS/2; cx < x+CS/2; cx++)
				{
					for(int cy = y-CS/2; cy < y+CS/2; cy++)
					{
						if(!m_pNoise->Perlin()->GetURandom(0,3))
							ModifTile(ivec2(cx, cy), m_pLayers->MineTeeLayerIndex(), Type);
					}
				}
			}
		}
	}
}

void CMapGen::GenerateCaves(int FillBlock)
{
	const int StoneLevel = PercOf(STONE_LEVEL, m_pLayers->MineTeeLayer()->m_Height);

	// cut in the caves with a 2d perlin noise
	const float frequency = 32.0f / (float)m_pLayers->MineTeeLayer()->m_Width;
	for(int x = 0; x < m_pLayers->MineTeeLayer()->m_Width; x++)
	{
		for(int y = StoneLevel; y < m_pLayers->MineTeeLayer()->m_Height; y++)
		{
			float noise = m_pNoise->Noise((float)x * frequency, (float)y * frequency);
	
			if(noise > 0.4f)
				ModifTile(ivec2(x, y), m_pLayers->MineTeeLayerIndex(), FillBlock);
		}
	}
}

void CMapGen::GenerateBiomes(int FillBlock)
{
	const int StoneLevel = PercOf(DIRT_LEVEL, m_pLayers->MineTeeLayer()->m_Height);

	// cut in the caves with a 2d perlin noise
	const float frequency = 32.0f / (float)m_pLayers->MineTeeLayer()->m_Width;
	for(int x = 0; x < m_pLayers->MineTeeLayer()->m_Width; x++)
	{
		for(int y = StoneLevel; y < m_pLayers->MineTeeLayer()->m_Height; y++)
		{
			float noise = m_pNoise->Noise((float)x * frequency, (float)y * frequency);

			if(noise > 0.4f)
				ModifTile(ivec2(x, y), m_pLayers->MineTeeLayerIndex(), FillBlock);
		}
	}
}

void CMapGen::GenerateTunnels(int Num)
{
	const int TunnelLevel = PercOf(TUNNEL_LEVEL, m_pLayers->MineTeeLayer()->m_Height);

	int TilePosY, Level, Freq, TunnelSize, StartX, EndX;
	for (int r=0; r<Num; ++r)
	{
		Level = TunnelLevel + m_pNoise->Perlin()->GetURandom(0,m_pLayers->MineTeeLayer()->m_Height);
		Freq = m_pNoise->Perlin()->GetURandom(2,10);
		TunnelSize = m_pNoise->Perlin()->GetURandom(2,2);
		StartX = m_pNoise->Perlin()->GetURandom(0,m_pLayers->MineTeeLayer()->m_Width);
		EndX = std::min(m_pLayers->MineTeeLayer()->m_Width, m_pNoise->Perlin()->GetURandom(0,m_pLayers->MineTeeLayer()->m_Width)+StartX);
		for(int TilePosX = StartX; TilePosX < EndX; TilePosX++)
		{
			float frequency = Freq / (float)m_pLayers->MineTeeLayer()->m_Width;
			TilePosY = m_pNoise->Noise((float)TilePosX * frequency) * (m_pLayers->MineTeeLayer()->m_Height) + Level;
			if (TilePosY < m_pLayers->MineTeeLayer()->m_Height-1)
				for (int i=-TunnelSize; i<=TunnelSize; i++)
					ModifTile(ivec2(TilePosX, TilePosY+i), m_pLayers->MineTeeLayerIndex(), CBlockManager::AIR);
		}
	}
}

void CMapGen::GenerateWater()
{
	const int WaterLevel = PercOf(WATER_LEVEL, m_pLayers->MineTeeLayer()->m_Height);
	const float frequency = 128.0f / (float)m_pLayers->MineTeeLayer()->m_Width;
	for(int x = 0; x < m_pLayers->MineTeeLayer()->m_Width; x++)
	{
		const float N = m_pNoise->Noise((float)x * frequency);
		if (N > 0.1f)
		{
			for (int e=x-10; e<x+10; e++)
			{
				for(int y = WaterLevel; m_pCollision->MineTeeTileIndexAt(vec2(e*32, y*32)) == CBlockManager::AIR; y++)
					ModifTile(ivec2(e, y), m_pLayers->MineTeeLayerIndex(), y==WaterLevel?CBlockManager::WATER_A:CBlockManager::WATER_D);
			}
		}
	}
}

void CMapGen::GenerateFlowers()
{
	const int aFlowers[] = {CBlockManager::ROSE, CBlockManager::DAISY, CBlockManager::BROWN_TREE_SAPLING, CBlockManager::GRASS_A};
	const int aMaxFieldsSize[] = { 3, 3, 1, 30 };
	for(int x = 1; x < m_pLayers->MineTeeLayer()->m_Width-1; x++)
	{
		int rnd = m_pNoise->Perlin()->GetURandom(0,(sizeof(aFlowers)/sizeof(int))-1);
		int FieldSize = m_pNoise->Perlin()->GetURandom(1,aMaxFieldsSize[rnd]);
		if(!m_pNoise->Perlin()->GetURandom(0,32))
		{
			for(int f = x; f - x <= FieldSize; f++)
			{
				int y = 0;
				while(m_pCollision->MineTeeTileIndexAt(vec2(f*32, (y+1)*32)) != CBlockManager::GRASS && y < m_pLayers->MineTeeLayer()->m_Height-1)
					++y;

				if(m_pCollision->MineTeeTileIndexAt(vec2(f*32, y*32)) != CBlockManager::AIR)
					continue;

				ModifTile(ivec2(f, y), m_pLayers->MineTeeLayerIndex(), aFlowers[rnd]);
			}

			x += FieldSize;
		}
	}
}

void CMapGen::GenerateMushrooms()
{
	for(int x = 1; x < m_pLayers->MineTeeLayer()->m_Width-1; x++)
	{
		int FieldSize = m_pNoise->Perlin()->GetURandom(5,8);
		if(!m_pNoise->Perlin()->GetURandom(0,256))
		{
			for(int f = x; f - x <= FieldSize; f++)
			{
				int y = 0;
				while(m_pCollision->MineTeeTileIndexAt(vec2(f*32, (y+1)*32)) != CBlockManager::GRASS
						&& m_pCollision->MineTeeTileIndexAt(vec2(f*32, y*32)) != CBlockManager::AIR
						&& y < m_pLayers->MineTeeLayer()->m_Height)
				{
					++y;
				}

				if(y >= m_pLayers->MineTeeLayer()->m_Height)
					break;

				if(m_pCollision->MineTeeTileIndexAt(vec2(f*32, y*32)) != CBlockManager::AIR)
					continue;

				ModifTile(ivec2(f, y), m_pLayers->MineTeeLayerIndex(), CBlockManager::MUSHROOM_RED + m_pNoise->Perlin()->GetURandom(0,2));
			}

			x += FieldSize;
		}
	}
}

void CMapGen::GenerateTrees()
{
	int BlockTreeID = CBlockManager::WOOD_BROWN;
	bool InUse = false;
	int LastTreeX = 0;
	const int BlocksTree[2] = { CBlockManager::WOOD_BROWN, CBlockManager::WOOD_BIRCH};
	const int TreesLevelMin = PercOf(VEGETATION_LEVEL_MIN, m_pLayers->MineTeeLayer()->m_Height);
	const int TreesLevelMax = PercOf(VEGETATION_LEVEL_MAX, m_pLayers->MineTeeLayer()->m_Height);

	for(int x = 10; x < m_pLayers->MineTeeLayer()->m_Width-10; x++)
	{
		// trees like to spawn in groups
		if (!InUse && !m_pNoise->Perlin()->GetURandom(0,8))
		{
			LastTreeX = x;
			InUse = true;
			BlockTreeID = BlocksTree[m_pNoise->Perlin()->GetURandom(0,1)];
		}

		if (InUse)
		{
			if (x-LastTreeX >= 24)
			{
				InUse = false;
				continue;
			}

			int TempTileY = TreesLevelMin;
			while(m_pCollision->MineTeeTileIndexAt(vec2(x*32, (TempTileY+1)*32)) != CBlockManager::GRASS
					&& m_pCollision->MineTeeTileIndexAt(vec2(x*32, (TempTileY+1)*32)) != CBlockManager::SAND
					&& TempTileY < TreesLevelMax)
			{
				++TempTileY;
			}

			if(TempTileY >= TreesLevelMax || m_pCollision->MineTeeTileIndexAt(vec2(x*32, TempTileY*32)) != CBlockManager::AIR)
				continue;

			const int TileBase = m_pCollision->MineTeeTileIndexAt(vec2(x*32, (TempTileY+1)*32));
			const ivec2 TileMapPos = {x, TempTileY};
			if (TileBase == CBlockManager::GRASS)
				GenerateTree(TileMapPos, BlockTreeID);
			else if (TempTileY > 4 && TileBase == CBlockManager::SAND)
			{
				if (m_pCollision->IsBlockNear(CBlockManager::WATER_A, TileMapPos, 3)
						|| m_pCollision->IsBlockNear(CBlockManager::WATER_B, TileMapPos, 3)
						|| m_pCollision->IsBlockNear(CBlockManager::WATER_C, TileMapPos, 3)
						|| m_pCollision->IsBlockNear(CBlockManager::WATER_D, TileMapPos, 3))
				{
					for (int i=0; i>-4; i--)
						ModifTile(ivec2(x, TempTileY+i), m_pLayers->MineTeeLayerIndex(), CBlockManager::SUGAR_CANE);
				}
				else
				{
					for (int i=0; i>-4; i--)
						ModifTile(ivec2(x, TempTileY+i), m_pLayers->MineTeeLayerIndex(), CBlockManager::CACTUS);
				}
			}

			x += m_pNoise->Perlin()->GetURandom(3,8);
		}

	}
}

void CMapGen::GenerateTree(ivec2 Pos, int BlockID)
{
	// plant the tree \o/
	int TreeHeight = m_pNoise->Perlin()->GetURandom(4,5);
	for(int h = 0; h <= TreeHeight; h++)
		ModifTile(ivec2(Pos.x, Pos.y-h), m_pLayers->MineTeeLayerIndex(), BlockID);

	// add the leafs
	for(int l = 0; l <= TreeHeight/2.5f; l++)
		ModifTile(ivec2(Pos.x, Pos.y - TreeHeight - l), m_pLayers->MineTeeLayerIndex(), CBlockManager::LEAFS);

	int TreeWidth = TreeHeight/1.2f;
	if(!(TreeWidth%2)) // odd numbers please
		TreeWidth++;
	for(int h = 0; h <= TreeHeight/2; h++)
	{
		for(int w = 0; w < TreeWidth; w++)
		{
			if(m_pCollision->MineTeeTileIndexAt(vec2((Pos.x-(w-(TreeWidth/2)))*32, (Pos.y-(TreeHeight-(TreeHeight/2.5f)+h))*32)) != CBlockManager::AIR)
				continue;

			ModifTile(ivec2(Pos.x-(w-(TreeWidth/2)), Pos.y-(TreeHeight-(TreeHeight/2.5f)+h)), m_pLayers->MineTeeLayerIndex(), CBlockManager::LEAFS);
		}
	}
}

void CMapGen::GenerateBorder()
{
	// draw a boarder all around the map
	for(int i = 0; i < m_pLayers->MineTeeLayer()->m_Width; i++)
	{
		// bottom border
		ModifTile(ivec2(i, m_pLayers->MineTeeLayer()->m_Height-1), m_pLayers->MineTeeLayerIndex(), CBlockManager::BEDROCK, false);
		ModifTile(ivec2(i, m_pLayers->MineTeeLayer()->m_Height-2), m_pLayers->MineTeeLayerIndex(), CBlockManager::BEDROCK, false);
	}

	for(int i = 0; i < m_pLayers->MineTeeLayer()->m_Height; i++)
	{
		// left border
		ModifTile(ivec2(0, i), m_pLayers->MineTeeLayerIndex(), CBlockManager::BEDROCK, false);
		ModifTile(ivec2(1, i), m_pLayers->MineTeeLayerIndex(), CBlockManager::BEDROCK, false);
		
		// right border
		ModifTile(ivec2(m_pLayers->MineTeeLayer()->m_Width-1, i), m_pLayers->MineTeeLayerIndex(), CBlockManager::BEDROCK, false);
		ModifTile(ivec2(m_pLayers->MineTeeLayer()->m_Width-2, i), m_pLayers->MineTeeLayerIndex(), CBlockManager::BEDROCK, false);
	}
}

void CMapGen::GenerateSkip()
{
	for(int g = 0; g < m_pLayers->NumGroups(); g++)
	{
		CMapItemGroup *pGroup = m_pLayers->GetGroup(g);

		for(int l = 0; l < pGroup->m_NumLayers; l++)
		{
			CMapItemLayer *pLayer = m_pLayers->GetLayer(pGroup->m_StartLayer+l);

			if(pLayer->m_Type == LAYERTYPE_TILES)
			{
				CMapItemLayerTilemap *pTmap = (CMapItemLayerTilemap *)pLayer;
				CTile *pTiles = (CTile *)m_pLayers->Map()->GetData(pTmap->m_Data);
				for(int y = 0; y < pTmap->m_Height; y++)
				{
					for(int x = 1; x < pTmap->m_Width;)
					{
						int sx;
						for(sx = 1; x+sx < pTmap->m_Width && sx < 255; sx++)
						{
							if(pTiles[y*pTmap->m_Width+x+sx].m_Index)
								break;
						}

						pTiles[y*pTmap->m_Width+x].m_Skip = sx-1;
						x += sx;
					}
				}
			}
		}
	}
}

void CMapGen::GenerateBossZones()
{
	const int BossLevel = PercOf(BOSS_LEVEL, m_pLayers->MineTeeLayer()->m_Height);

	ivec2 SpawnPos;
	for (int i=0; i<NUM_BOSSES; i++)
	{
		SpawnPos.x = m_pNoise->Perlin()->GetURandom(1,m_pLayers->MineTeeLayer()->m_Width-1);
		SpawnPos.y = m_pNoise->Perlin()->GetURandom(BossLevel, m_pLayers->MineTeeLayer()->m_Height-1);

		if (i == BOT_BOSS_DUNE)
			CreateStructure(STRUCTURE_SPAWN_BOSS_DUNE, SpawnPos);

		ModifTile(SpawnPos, m_pLayers->GameLayerIndex(), ENTITY_OFFSET+ENTITY_SPAWN_BOSS_DUNE+i);
	}
}

void CMapGen::GenerateChests()
{
	const int ChestLevel = PercOf(CHESTS_LEVEL, m_pLayers->MineTeeLayer()->m_Height);

	for(int x = 0; x < m_pLayers->MineTeeLayer()->m_Width; x++)
	{
		for(int y = ChestLevel; y < m_pLayers->MineTeeLayer()->m_Height; y++)
		{
			if (!m_pNoise->Perlin()->GetURandom(0, 100)
					&& m_pCollision->CheckPoint(x*32, (y+1)*32)
					&& m_pCollision->MineTeeTileIndexAt(vec2(x*32, y*32)) == CBlockManager::AIR
					&& m_pCollision->MineTeeTileIndexAt(vec2((x-1)*32, y*32)) != CBlockManager::CHEST
					&& m_pCollision->MineTeeTileIndexAt(vec2((x+1)*32, y*32)) != CBlockManager::CHEST
					&& m_pCollision->MineTeeTileIndexAt(vec2(x*32, (y-1)*32)) != CBlockManager::CHEST
					&& m_pCollision->MineTeeTileIndexAt(vec2(x*32, (y+1)*32)) != CBlockManager::CHEST)
			{
				ModifTile(ivec2(x, y), m_pLayers->MineTeeLayerIndex(), CBlockManager::CHEST);
			}
		}
	}
}

void CMapGen::GenerateEnvDecorations(int FillBlock, float F, int RawLevel)
{
	const int Level = PercOf(RawLevel, m_pLayers->MineTeeLayer()->m_Height);

	for(int x = 0; x < m_pLayers->MineTeeLayer()->m_Width; x++)
	{
		for(int y = Level; y < m_pLayers->MineTeeLayer()->m_Height; y++)
		{
			if (m_pCollision->MineTeeTileIndexAt(vec2(x*32.0f, y*32.0f)) != CBlockManager::AIR)
				continue;

			float frequency = F / (float)m_pLayers->MineTeeLayer()->m_Width;
			float noise = m_pNoise->Noise((float)x * frequency, (float)y * frequency);

			if(noise > 0.65f)
			{
				// place the "entry point"-tile
				ModifTile(ivec2(x, y), m_pLayers->MineTeeLayerIndex(), FillBlock);

				// generate a cluster
				int CS = 5 + m_pNoise->Perlin()->GetURandom(0,4);

				for(int cx = x-CS/2; cx < x+CS/2; cx++)
				{
					for(int cy = y-CS/2; cy < y+CS/2; cy++)
					{
						if(!m_pNoise->Perlin()->GetURandom(0,3) && m_pCollision->MineTeeTileIndexAt(vec2(cx*32.0f, cy*32.0f)) == CBlockManager::AIR)
							ModifTile(ivec2(cx, cy), m_pLayers->MineTeeLayerIndex(), FillBlock);
					}
				}
			}
		}
	}
}

void CMapGen::CreateStructure(int StructureID, ivec2 Pos)
{
	const int M = NUM_STRUCTURE_TILES/2;
	ivec2 TilePos;
	int h=0;
	for (int i=0; i<NUM_STRUCTURE_TILES*NUM_STRUCTURE_TILES; i++)
	{
		if (i%NUM_STRUCTURE_TILES == 0)
			++h;

		TilePos.x = (Pos.x - M) + i%NUM_STRUCTURE_TILES;
		TilePos.y = (Pos.y - M) + h;

		ModifTile(TilePos, m_pLayers->MineTeeBGLayerIndex(), gs_MapStructures[StructureID][0][i]);
		ModifTile(TilePos, m_pLayers->MineTeeLayerIndex(), gs_MapStructures[StructureID][1][i]);
		ModifTile(TilePos, m_pLayers->MineTeeFGLayerIndex(), gs_MapStructures[StructureID][2][i]);
	}
}

void CMapGen::DoFallSteps()
{
	for(int TilePosX = 0; TilePosX < m_pLayers->MineTeeLayer()->m_Width; TilePosX++)
	{
		for(int TilePosY = m_pLayers->MineTeeLayer()->m_Height-1; TilePosY >= 0; TilePosY--)
		{
			const int TileIndexCenter = m_pCollision->MineTeeTileIndexAt(vec2(TilePosX*32, TilePosY*32));
			const int TileIndexBottom = m_pCollision->MineTeeTileIndexAt(vec2(TilePosX*32, (TilePosY+1)*32));
			const CBlockManager::CBlockInfo *pBlockInfo = m_pBlockManager->GetBlockInfo(TileIndexCenter);

			// MineTee: MineTeeTileIndexAt yields -1 outside the playable area, teeworlds clamped it to a block id
			if(!pBlockInfo)
				continue;

			if (pBlockInfo->m_Gravity && (TileIndexBottom == 0 || m_pBlockManager->IsFluid(TileIndexBottom)))
			{
				int e=TilePosY+1;
				for (; e<m_pLayers->MineTeeLayer()->m_Height; e++)
				{
					const int TileIndex = m_pCollision->MineTeeTileIndexAt(vec2(TilePosX*32, e*32));
					if (TileIndex != 0 && !m_pBlockManager->IsFluid(TileIndex))
					{
						--e;
						break;
					}
				}

				if (e != TilePosY)
				{
					ModifTile(ivec2(TilePosX, e), m_pLayers->MineTeeLayerIndex(), TileIndexCenter);
					ModifTile(ivec2(TilePosX, TilePosY), m_pLayers->MineTeeLayerIndex(), 0);
				}
			}
		}
	}
}
void CMapGen::DoWaterSteps()
{
	for (int q=0; q<20; q++)
	{
		for(int TilePosX = 0; TilePosX < m_pLayers->MineTeeLayer()->m_Width; TilePosX++)
		{
			for(int TilePosY = 0; TilePosY < m_pLayers->MineTeeLayer()->m_Height; TilePosY++)
			{
				const int TileIndexCenter = m_pCollision->MineTeeTileIndexAt(vec2(TilePosX*32, TilePosY*32));
				int FluidType = 0;
				if (!m_pBlockManager->IsFluid(TileIndexCenter, &FluidType))
					continue;

				const int TileIndexBottom = m_pCollision->MineTeeTileIndexAt(vec2(TilePosX*32, (TilePosY+1)*32));
				const int TileIndexRight = m_pCollision->MineTeeTileIndexAt(vec2((TilePosX+1)*32, TilePosY*32));
				const int TileIndexRightTop = m_pCollision->MineTeeTileIndexAt(vec2((TilePosX+1)*32, (TilePosY-1)*32));
				const int TileIndexRightBottom = m_pCollision->MineTeeTileIndexAt(vec2((TilePosX+1)*32, (TilePosY+1)*32));
				const int TileIndexTop = m_pCollision->MineTeeTileIndexAt(vec2(TilePosX*32, (TilePosY-1)*32));
				const int TileIndexLeft = m_pCollision->MineTeeTileIndexAt(vec2((TilePosX-1)*32, TilePosY*32));
				const int TileIndexLeftTop = m_pCollision->MineTeeTileIndexAt(vec2((TilePosX-1)*32, (TilePosY-1)*32));
				const int TileIndexLeftBottom = m_pCollision->MineTeeTileIndexAt(vec2((TilePosX-1)*32, (TilePosY+1)*32));
				const CBlockManager::CBlockInfo *pBlockBottomInfo = m_pBlockManager->GetBlockInfo(TileIndexBottom);

				bool FluidHandled = false;
				auto MoveFluid = [&](ivec2 Destination, int NewIndex, int OldDestination) {
					if(!ModifTile(Destination, m_pLayers->MineTeeLayerIndex(), NewIndex))
						return false;
					if(ModifTile(ivec2(TilePosX, TilePosY), m_pLayers->MineTeeLayerIndex(), 0))
						return true;
					// The source is protected: restore the destination rather than
					// leaving two copies of the same fluid behind.
					ModifTile(Destination, m_pLayers->MineTeeLayerIndex(), OldDestination);
					return false;
				};
				// Fall: move the fluid and clear its source so the tile count is conserved.
				if (TileIndexBottom == 0 || (pBlockBottomInfo && !pBlockBottomInfo->m_PlayerCollide) ||
					(TileIndexBottom >= CBlockManager::WATER_A && TileIndexBottom < CBlockManager::WATER_C) ||
					(TileIndexBottom >= CBlockManager::LAVA_A && TileIndexBottom < CBlockManager::LAVA_C))
				{
					const int TileIndexTemp = (FluidType==CBlockManager::FLUID_WATER)?CBlockManager::WATER_C:CBlockManager::LAVA_C;
					FluidHandled = MoveFluid(ivec2(TilePosX, TilePosY+1), TileIndexTemp, TileIndexBottom);
				}
				// Create Obsidian? Do not also spread the source fluid.
				else if ((FluidType == CBlockManager::FLUID_LAVA && TileIndexBottom >= CBlockManager::WATER_A && TileIndexBottom <= CBlockManager::WATER_D) ||
						 (FluidType == CBlockManager::FLUID_WATER && TileIndexBottom >= CBlockManager::LAVA_A && TileIndexBottom <= CBlockManager::LAVA_D))
				{
					FluidHandled = ModifTile(ivec2(TilePosX, TilePosY+1), m_pLayers->MineTeeLayerIndex(), CBlockManager::OBSIDIAN_A);
				}

				if(!FluidHandled)
				{
					// Spread To Right
					if (TileIndexRight == 0 && TileIndexBottom != 0 &&
						!m_pBlockManager->IsFluid(TileIndexBottom) &&
						!m_pBlockManager->IsFluid(TileIndexRightBottom) &&
						!m_pBlockManager->IsFluid(TileIndexRightTop) &&
						TileIndexCenter-1 != CBlockManager::WATER_A-1 && TileIndexCenter-1 != CBlockManager::LAVA_A-1)
					{
						FluidHandled = MoveFluid(ivec2(TilePosX+1, TilePosY), TileIndexCenter-1, TileIndexRight);
					}
					// Spread To Left
					if (!FluidHandled && TileIndexLeft == 0 && TileIndexBottom != 0 &&
						!m_pBlockManager->IsFluid(TileIndexBottom) &&
						!m_pBlockManager->IsFluid(TileIndexLeftBottom) &&
						!m_pBlockManager->IsFluid(TileIndexLeftTop) &&
						TileIndexCenter-1 != CBlockManager::WATER_A-1 && TileIndexCenter-1 != CBlockManager::LAVA_A-1)
					{
						FluidHandled = MoveFluid(ivec2(TilePosX-1, TilePosY), TileIndexCenter-1, TileIndexLeft);
					}
				}

				if(!FluidHandled)
				{
					// Check for correct tiles FIXME
					int FluidTypeTop = 0;
					bool IsFluidTop = m_pBlockManager->IsFluid(TileIndexTop, &FluidTypeTop);
					if (IsFluidTop && TileIndexCenter < CBlockManager::WATER_C)
					{
						ModifTile(ivec2(TilePosX, TilePosY), m_pLayers->MineTeeLayerIndex(), FluidTypeTop==CBlockManager::FLUID_WATER?CBlockManager::WATER_C:CBlockManager::LAVA_C);
					}
				}
			}
		}
	}
}

inline bool CMapGen::ModifTile(ivec2 Pos, int Layer, int BlockId, bool limited)
{
	CBlockManager::CBlockInfo *pBlockInfo = m_pCollision->BlockManager()->GetBlockInfo(BlockId);
	return pBlockInfo && m_pCollision->ModifTile(Pos, m_pLayers->MineTeeGroupIndex(), Layer, BlockId, 0, pBlockInfo->m_Health, limited, false);
}
