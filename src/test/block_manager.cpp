#include <gtest/gtest.h>

#include <engine/storage.h>

#include <game/block_manager.h>

#include <base/system.h>

#include <cstdlib>
#include <memory>

TEST(BlockManagerTest, ParseBlocks)
{
	char aJson[] =
		"["
		"{\"name\": \"AIR\", \"onPut\": -1}, "
		"{\"name\": \"STONE\", \"health\": 20}, "
		"{\"name\": \"WATER IV\", \"lightSize\": 3, \"playerCollide\": false}, "
		"{\"name\": \"BROKEN\", \"health\": 2, }" // trailing comma is accepted by the vendored json-parser
		"]";

	CBlockManager Manager;
	ASSERT_TRUE(Manager.Init(aJson, str_length(aJson)));

	CBlockManager::CBlockInfo *pInfo = Manager.GetBlockInfo(CBlockManager::AIR);
	ASSERT_TRUE(pInfo != nullptr);
	EXPECT_STREQ(pInfo->m_aName, "AIR");
	EXPECT_EQ(pInfo->m_OnPut, -1);

	pInfo = Manager.GetBlockInfo(CBlockManager::STONE);
	ASSERT_TRUE(pInfo != nullptr);
	EXPECT_STREQ(pInfo->m_aName, "STONE");
	EXPECT_EQ(pInfo->m_Health, 20);
	EXPECT_EQ(pInfo->m_OnPut, CBlockManager::STONE); // defaults to the block itself

	pInfo = Manager.GetBlockInfo(3);
	ASSERT_TRUE(pInfo != nullptr);
	EXPECT_EQ(pInfo->m_Health, 2);

	EXPECT_EQ(Manager.GetBlockInfo(-1), nullptr);
	EXPECT_EQ(Manager.GetBlockInfo(CBlockManager::MAX_BLOCKS), nullptr);

	// Fluid classification is block-id range based, matching the MineTee block table.
	int Type = 0;
	EXPECT_TRUE(Manager.IsFluid(CBlockManager::WATER_A, &Type));
	EXPECT_EQ(Type, CBlockManager::FLUID_WATER);
	EXPECT_TRUE(Manager.IsFluid(CBlockManager::WATER_D, &Type));
	EXPECT_EQ(Type, CBlockManager::FLUID_WATER);
	EXPECT_TRUE(Manager.IsFluid(CBlockManager::LAVA_A, &Type));
	EXPECT_EQ(Type, CBlockManager::FLUID_LAVA);
	EXPECT_TRUE(Manager.IsFluid(CBlockManager::LAVA_D, &Type));
	EXPECT_EQ(Type, CBlockManager::FLUID_LAVA);
	EXPECT_FALSE(Manager.IsFluid(CBlockManager::STONE, &Type));
	EXPECT_EQ(Type, 0);
}

TEST(BlockManagerTest, RejectInvalidInput)
{
	char aNotArray[] = "{\"name\": \"STONE\"}";
	char aEmptyName[] = "[{\"health\": 2}]";
	char aNotObject[] = "[\"STONE\"]";

	CBlockManager Manager;
	EXPECT_FALSE(Manager.Init(aNotArray, str_length(aNotArray)));
	EXPECT_FALSE(Manager.Init(aEmptyName, str_length(aEmptyName)));
	EXPECT_FALSE(Manager.Init(aNotObject, str_length(aNotObject)));
}

TEST(BlockManagerTest, ParseShippedBlocksFile)
{
	std::unique_ptr<IStorage> pStorage(CreateLocalStorage());
	if(!pStorage)
	{
		dbg_msg("test", "skipping, no local storage available");
		return;
	}

	// The test runner is started from the build directory, where cmake copies data/.
	void *pData = nullptr;
	unsigned Size = 0;
	if(!pStorage->ReadFile("data/blocks.json", IStorage::TYPE_ALL, &pData, &Size))
	{
		dbg_msg("test", "skipping, data/blocks.json not found");
		return;
	}

	CBlockManager Manager;
	const bool Success = Manager.Init((const char *)pData, (int)Size);
	free(pData);
	ASSERT_TRUE(Success);

	// The block definitions are positional, keep them in sync with the enum.
	EXPECT_STREQ(Manager.GetBlockInfo(CBlockManager::AIR)->m_aName, "AIR");
	EXPECT_STREQ(Manager.GetBlockInfo(CBlockManager::STONE)->m_aName, "STONE");
	EXPECT_STREQ(Manager.GetBlockInfo(CBlockManager::GRASS)->m_aName, "GRASS");
	EXPECT_STREQ(Manager.GetBlockInfo(CBlockManager::CRAFTING_TABLE)->m_aName, "CRAFTING TABLE");
	EXPECT_STREQ(Manager.GetBlockInfo(CBlockManager::MAX_BLOCKS - 1)->m_aName, "NOT USED 255");

	EXPECT_EQ(Manager.GetBlockInfo(CBlockManager::STONE)->m_Health, 20);
	EXPECT_TRUE(Manager.GetBlockInfo(CBlockManager::TNT)->m_Explode);
	EXPECT_FALSE(Manager.GetBlockInfo(CBlockManager::SPIDER_WEB)->m_PlayerCollide);
	EXPECT_STREQ(Manager.GetBlockInfo(CBlockManager::CHEST)->m_Functionality.m_aType, "chest");
}
