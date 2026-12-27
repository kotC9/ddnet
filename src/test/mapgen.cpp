#include "test.h"
#include <gtest/gtest.h>
#include <memory>

#include <engine/shared/datafile.h>
#include <engine/storage.h>
#include <game/gamecore.h> // IntsToStr
#include <game/mapitems.h>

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
