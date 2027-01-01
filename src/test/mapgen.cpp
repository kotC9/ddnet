#include "test.h"
#include <gtest/gtest.h>
#include <cstdlib>
#include <memory>
#include <vector>

#include <engine/kernel.h>
#include <engine/shared/datafile.h>
#include <engine/shared/map.h>
#include <engine/storage.h>
#include <game/block_manager.h>
#include <game/collision.h>
#include <game/gamecore.h> // IntsToStr
#include <game/layers.h>
#include <game/mapitems.h>
#include <game/minetee_light.h>
#include <game/server/mapgen.h>

// MineTee: verify the map file written by CDataFileWriter::CreateEmptyMineTeeMap
TEST(MapGen, EmptyMineTeeMap)
{
	auto pStorage = std::unique_ptr<IStorage>(CreateLocalStorage());
	CTestInfo Info;

	{
		CDataFileWriter Writer;
		ASSERT_TRUE(Writer.CreateEmptyMineTeeMap(pStorage.get(), Info.m_aFilename, 16, 8));
	}

	CDataFileReader Reader;
	ASSERT_TRUE(Reader.Open(pStorage.get(), Info.m_aFilename, IStorage::TYPE_ALL));

	// one external image named minetee
	int Start, Num;
	Reader.GetType(MAPITEMTYPE_IMAGE, &Start, &Num);
	ASSERT_EQ(Num, 1);
	const CMapItemImage *pImage = static_cast<const CMapItemImage *>(Reader.FindItem(MAPITEMTYPE_IMAGE, 0));
	ASSERT_NE(pImage, nullptr);
	EXPECT_EQ(pImage->m_External, 1);
	EXPECT_STREQ(Reader.GetDataString(pImage->m_ImageName), "minetee");

	// three groups: background quads, game world, light
	Reader.GetType(MAPITEMTYPE_GROUP, &Start, &Num);
	ASSERT_EQ(Num, 3);

	char aName[13];
	const CMapItemGroup *pGroup = static_cast<const CMapItemGroup *>(Reader.FindItem(MAPITEMTYPE_GROUP, 1));
	ASSERT_NE(pGroup, nullptr);
	IntsToStr(pGroup->m_aName, sizeof(pGroup->m_aName) / sizeof(int), aName);
	EXPECT_STREQ(aName, "Game");
	EXPECT_EQ(pGroup->m_NumLayers, 4);

	// all six layers with their MineTee names, tile layers at the right size
	Reader.GetType(MAPITEMTYPE_LAYER, &Start, &Num);
	ASSERT_EQ(Num, 6);
	const char *apExpectedNames[6] = {"Quads", "mt-bg", "Game", "mt-break", "mt-fg", "mt-light"};
	for(int i = 0; i < 6; i++)
	{
		int Type, ID;
		const CMapItemLayer *pLayer = static_cast<const CMapItemLayer *>(Reader.GetItem(Start + i, &Type, &ID));
		ASSERT_NE(pLayer, nullptr);
		if(i == 0)
		{
			ASSERT_EQ(pLayer->m_Type, LAYERTYPE_QUADS);
		}
		else
		{
			ASSERT_EQ(pLayer->m_Type, LAYERTYPE_TILES);
			const CMapItemLayerTilemap *pTilemap = reinterpret_cast<const CMapItemLayerTilemap *>(pLayer);
			IntsToStr(pTilemap->m_aName, sizeof(pTilemap->m_aName) / sizeof(int), aName);
			EXPECT_STREQ(aName, apExpectedNames[i]);
			EXPECT_EQ(pTilemap->m_Width, 16);
			EXPECT_EQ(pTilemap->m_Height, 8);
			EXPECT_EQ(Reader.GetDataSize(pTilemap->m_Data), 16 * 8 * (int)sizeof(CTile));
			// the tiles are all air
			const CTile *pTiles = static_cast<const CTile *>(Reader.GetData(pTilemap->m_Data));
			bool Empty = true;
			for(int t = 0; t < 16 * 8; t++)
				Empty = Empty && pTiles[t].m_Index == 0;
			EXPECT_TRUE(Empty);
		}
	}

	// the game layer carries the game flag, the MineTee layers do not
	const CMapItemLayer *pGameLayer = static_cast<const CMapItemLayer *>(Reader.GetItem(Start + 2));
	ASSERT_EQ(pGameLayer->m_Type, LAYERTYPE_TILES);
	EXPECT_TRUE(reinterpret_cast<const CMapItemLayerTilemap *>(pGameLayer)->m_Flags & TILESLAYERFLAG_GAME);

	Reader.Close();

	if(!HasFailure())
		pStorage->RemoveFile(Info.m_aFilename, IStorage::TYPE_SAVE);
}

TEST(MapGen, MineTeeLayerClassification)
{
	auto pStorage = std::unique_ptr<IStorage>(CreateLocalStorage());
	CTestInfo Info;
	{
		CDataFileWriter Writer;
		ASSERT_TRUE(Writer.CreateEmptyMineTeeMap(pStorage.get(), Info.m_aFilename, 16, 8));
	}

	CMap Map;
	ASSERT_TRUE(Map.GetReader()->Open(pStorage.get(), Info.m_aFilename, IStorage::TYPE_ALL));
	std::unique_ptr<IKernel> pKernel(IKernel::Create());
	ASSERT_TRUE(pKernel->RegisterInterface<IMap>(&Map, false));
	CLayers Layers;
	Layers.Init(pKernel.get());

	// The empty MineTee map has a background group, then Game(mt-bg, Game,
	// mt-break, mt-fg), and finally the mt-light group.
	EXPECT_FALSE(Layers.IsForegroundLayer(0, 0));
	EXPECT_FALSE(Layers.IsForegroundLayer(1, 0));
	EXPECT_FALSE(Layers.IsForegroundLayer(1, 1));
	EXPECT_TRUE(Layers.IsForegroundLayer(1, 2));
	EXPECT_TRUE(Layers.IsForegroundLayer(1, 3));
	EXPECT_TRUE(Layers.IsForegroundLayer(2, 0));

	Map.Unload();
	if(!HasFailure())
		pStorage->RemoveFile(Info.m_aFilename, IStorage::TYPE_SAVE);
}

TEST(MapGen, TileModificationChangeDetection)
{
	auto pStorage = std::unique_ptr<IStorage>(CreateLocalStorage());
	CTestInfo Info;
	{
		CDataFileWriter Writer;
		ASSERT_TRUE(Writer.CreateEmptyMineTeeMap(pStorage.get(), Info.m_aFilename, 16, 8));
	}

	CMap Map;
	ASSERT_TRUE(Map.GetReader()->Open(pStorage.get(), Info.m_aFilename, IStorage::TYPE_ALL));
	std::unique_ptr<IKernel> pKernel(IKernel::Create());
	ASSERT_TRUE(pKernel->RegisterInterface<IMap>(&Map, false));
	CLayers Layers;
	Layers.Init(pKernel.get());

	void *pBlockData = nullptr;
	unsigned BlockDataSize = 0;
	ASSERT_TRUE(pStorage->ReadFile("data/blocks.json", IStorage::TYPE_ALL, &pBlockData, &BlockDataSize));
	CBlockManager BlockManager;
	const bool BlocksLoaded = BlockManager.Init((const char *)pBlockData, BlockDataSize);
	free(pBlockData);
	ASSERT_TRUE(BlocksLoaded);

	{
		CCollision Collision;
		Collision.Init(&Layers, &BlockManager);
		bool Changed = false;
		const ivec2 Pos(2, 2);
		EXPECT_TRUE(Collision.ModifTile(Pos, Layers.MineTeeBGGroupIndex(), Layers.MineTeeBGLayerIndex(),
			CBlockManager::STONE, 0, 0, true, true, &Changed));
		EXPECT_TRUE(Changed);
		EXPECT_TRUE(Collision.ModifTile(Pos, Layers.MineTeeBGGroupIndex(), Layers.MineTeeBGLayerIndex(),
			CBlockManager::STONE, 0, 0, true, true, &Changed));
		EXPECT_FALSE(Changed);
		EXPECT_TRUE(Collision.ModifTile(Pos, Layers.MineTeeBGGroupIndex(), Layers.MineTeeBGLayerIndex(),
			CBlockManager::AIR, 0, 0, true, true, &Changed));
		EXPECT_TRUE(Changed);
		EXPECT_TRUE(Collision.ModifTile(Pos, Layers.MineTeeBGGroupIndex(), Layers.MineTeeBGLayerIndex(),
			CBlockManager::AIR, 0, 0, true, true, &Changed));
		EXPECT_FALSE(Changed);

		EXPECT_TRUE(Collision.UpdateLayerLights(0, 0, 16 * 32.0f, 8 * 32.0f, 2, nullptr));
		EXPECT_FALSE(Collision.UpdateLayerLights(0, 0, 16 * 32.0f, 8 * 32.0f, 2, nullptr));
		EXPECT_TRUE(Collision.UpdateLayerLights(0, 0, 16 * 32.0f, 8 * 32.0f, 3, nullptr));

		EXPECT_TRUE(Collision.UpdateLayerLights(0, 0, 16 * 32.0f, 8 * 32.0f, 4, nullptr));
		std::vector<vec2> vTorches{vec2(10 * 32.0f + 16.0f, 4 * 32.0f + 16.0f)};
		EXPECT_TRUE(Collision.UpdateLayerLights(0, 0, 16 * 32.0f, 8 * 32.0f, 4, &vTorches));
		EXPECT_FALSE(Collision.UpdateLayerLights(0, 0, 16 * 32.0f, 8 * 32.0f, 4, &vTorches));
		auto LightAt = [&Layers](int x, int y) {
			return Layers.MineTeeLightsTiles()[x + y * 16].m_Index;
		};
		EXPECT_EQ(LightAt(10, 4), 0);
		EXPECT_LT(LightAt(11, 4), 202);
		EXPECT_EQ(LightAt(0, 0), 202);

		vTorches.emplace_back(13 * 32.0f + 16.0f, 4 * 32.0f + 16.0f);
		EXPECT_TRUE(Collision.UpdateLayerLights(0, 0, 16 * 32.0f, 8 * 32.0f, 4, &vTorches));
		EXPECT_EQ(LightAt(10, 4), 0);
		EXPECT_EQ(LightAt(13, 4), 0);

		vTorches = {vec2(16.0f, 16.0f)};
		EXPECT_TRUE(Collision.UpdateLayerLights(0, 0, 16 * 32.0f, 8 * 32.0f, 4, &vTorches));
		EXPECT_EQ(LightAt(0, 0), 0);
		EXPECT_EQ(LightAt(10, 4), 202);
		vTorches.clear();
		EXPECT_TRUE(Collision.UpdateLayerLights(0, 0, 16 * 32.0f, 8 * 32.0f, 4, &vTorches));
		EXPECT_EQ(LightAt(0, 0), 202);
	}

	Map.Unload();
	if(!HasFailure())
		pStorage->RemoveFile(Info.m_aFilename, IStorage::TYPE_SAVE);
}

TEST(MapGen, FilledMapPersistsAcrossReload)
{
	auto pStorage = std::unique_ptr<IStorage>(CreateLocalStorage());
	CTestInfo Info;
	constexpr int Width = 300;
	constexpr int Height = 100;
	{
		CDataFileWriter Writer;
		ASSERT_TRUE(Writer.CreateEmptyMineTeeMap(pStorage.get(), Info.m_aFilename, Width, Height));
	}

	CMap Map;
	ASSERT_TRUE(Map.GetReader()->Open(pStorage.get(), Info.m_aFilename, IStorage::TYPE_ALL));
	std::unique_ptr<IKernel> pKernel(IKernel::Create());
	ASSERT_TRUE(pKernel->RegisterInterface<IMap>(&Map, false));
	CLayers Layers;
	Layers.Init(pKernel.get());

	void *pBlockData = nullptr;
	unsigned BlockDataSize = 0;
	ASSERT_TRUE(pStorage->ReadFile("data/blocks.json", IStorage::TYPE_ALL, &pBlockData, &BlockDataSize));
	CBlockManager BlockManager;
	const bool BlocksLoaded = BlockManager.Init((const char *)pBlockData, BlockDataSize);
	free(pBlockData);
	ASSERT_TRUE(BlocksLoaded);

	char aTempPath[IO_MAX_PATH_LENGTH];
	str_format(aTempPath, sizeof(aTempPath), "%s.generated.tmp", Info.m_aFilename);
	bool MapRenamed = false;
	{
		CCollision Collision;
		Collision.Init(&Layers, &BlockManager);
		CMapGen Generator;
		Generator.Init(&Layers, &Collision, &BlockManager);
		Generator.FillMap(17);

		void *pMapData = nullptr;
		int MapDataSize = 0;
		ASSERT_TRUE(Generator.WriteFilledMap(pStorage.get(), aTempPath, &pMapData, &MapDataSize));
		ASSERT_NE(pMapData, nullptr);
		ASSERT_GT(MapDataSize, 0);

		void *pDiskData = nullptr;
		unsigned DiskDataSize = 0;
		ASSERT_TRUE(pStorage->ReadFile(aTempPath, IStorage::TYPE_SAVE, &pDiskData, &DiskDataSize));
		ASSERT_EQ((unsigned)MapDataSize, DiskDataSize);
		EXPECT_EQ(mem_comp(pMapData, pDiskData, DiskDataSize), 0);
		free(pDiskData);
		free(pMapData);
		ASSERT_TRUE(pStorage->RenameFile(aTempPath, Info.m_aFilename, IStorage::TYPE_SAVE));
		MapRenamed = true;
	}

	Map.Unload();
	ASSERT_TRUE(Map.GetReader()->Open(pStorage.get(), Info.m_aFilename, IStorage::TYPE_ALL));
	CLayers ReloadedLayers;
	ReloadedLayers.Init(pKernel.get());
	const CMapItemLayerTilemap *pMineTeeLayer = ReloadedLayers.MineTeeLayer();
	ASSERT_NE(pMineTeeLayer, nullptr);
	const CTile *pTiles = static_cast<const CTile *>(Map.GetData(pMineTeeLayer->m_Data));
	ASSERT_NE(pTiles, nullptr);
	bool HasBlocks = false;
	for(int i = 0; i < pMineTeeLayer->m_Width * pMineTeeLayer->m_Height; i++)
		HasBlocks = HasBlocks || pTiles[i].m_Index != 0;
	EXPECT_TRUE(HasBlocks);

	Map.Unload();
	if(!HasFailure())
	{
		if(!MapRenamed)
			pStorage->RemoveFile(aTempPath, IStorage::TYPE_SAVE);
		pStorage->RemoveFile(Info.m_aFilename, IStorage::TYPE_SAVE);
	}
}

TEST(MineTeeLight, DayNightRampBoundaries)
{
	constexpr int Duration = 1000;
	EXPECT_EQ(MtLightLevel(true, 0.0f, Duration), 4);
	EXPECT_EQ(MtLightLevel(true, 9.0f, Duration), 4);
	EXPECT_EQ(MtLightLevel(true, 10.0f, Duration), 3);
	EXPECT_EQ(MtLightLevel(true, 20.0f, Duration), 2);
	EXPECT_EQ(MtLightLevel(true, 30.0f, Duration), 1);
	EXPECT_EQ(MtLightLevel(true, 40.0f, Duration), 0);
	EXPECT_EQ(MtLightLevel(true, 500.0f, Duration), 0);
	EXPECT_EQ(MtLightLevel(false, 500.0f, Duration), 0);
	EXPECT_EQ(MtLightLevel(false, 510.0f, Duration), 1);
	EXPECT_EQ(MtLightLevel(false, 520.0f, Duration), 2);
	EXPECT_EQ(MtLightLevel(false, 530.0f, Duration), 3);
	EXPECT_EQ(MtLightLevel(false, 540.0f, Duration), 4);
	EXPECT_EQ(MtLightLevel(false, 999.0f, Duration), 4);
}
