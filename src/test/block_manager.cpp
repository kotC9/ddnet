#include <gtest/gtest.h>

#include <engine/storage.h>

#include <game/block_manager.h>
#include <game/minetee_render.h>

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

TEST(BlockManagerTest, MineTeeAspectRightOnly)
{
	CBlockManager Manager;
	CBlockManager::CBlockInfo *pInfo = Manager.GetBlockInfo(CBlockManager::STONE);
	ASSERT_NE(pInfo, nullptr);
	pInfo->m_Aspect[0] = 0.1f;
	pInfo->m_Aspect[1] = 0.2f;
	pInfo->m_Aspect[2] = 0.3f;
	pInfo->m_Aspect[3] = 0.4f;

	CTile aTiles[9] = {};
	aTiles[4].m_Index = CBlockManager::STONE;
	aTiles[5].m_Index = CBlockManager::STONE;
	EXPECT_FLOAT_EQ(MtTileAspectRotation(aTiles, 3, 3, 1, 1, &Manager), 0.4f);
}

TEST(BlockManagerTest, MineTeeAspectBottomOnly)
{
	CBlockManager Manager;
	CBlockManager::CBlockInfo *pInfo = Manager.GetBlockInfo(CBlockManager::STONE);
	ASSERT_NE(pInfo, nullptr);
	pInfo->m_Aspect[0] = 0.1f;
	pInfo->m_Aspect[1] = 0.2f;
	pInfo->m_Aspect[2] = 0.3f;
	pInfo->m_Aspect[3] = 0.4f;

	CTile aTiles[9] = {};
	aTiles[4].m_Index = CBlockManager::STONE;
	aTiles[7].m_Index = CBlockManager::STONE;
	EXPECT_FLOAT_EQ(MtTileAspectRotation(aTiles, 3, 3, 1, 1, &Manager), 0.3f);
}

TEST(BlockManagerTest, CookOutputValidation)
{
	CBlockManager::CBlockInfo Info;
	Info.Reset();
	EXPECT_FALSE(Info.HasValidCookOutput());

	// Empty, zero-amount, and out-of-range outputs are not cookable. A mixed
	// recipe must also be rejected as a whole: accepting its valid entries while
	// skipping the others would consume the input without all configured drops.
	Info.m_vOnCook[0] = 1;
	Info.m_vOnCook[1] = 0;
	Info.m_vOnCook[CBlockManager::MAX_BLOCKS] = 1;
	EXPECT_FALSE(Info.HasValidCookOutput());

	Info.m_vOnCook[2] = 1;
	EXPECT_FALSE(Info.HasValidCookOutput());

	Info.m_vOnCook.erase(0);
	Info.m_vOnCook.erase(1);
	Info.m_vOnCook.erase(CBlockManager::MAX_BLOCKS);
	EXPECT_TRUE(Info.HasValidCookOutput());
}

TEST(BlockManagerTest, RecipeAmountsDoNotWrap)
{
	char aJson[] =
		"["
		"{\"name\":\"AIR\"},"
		"{\"name\":\"COOK\",\"onCook\":{\"2\":256}},"
		"{\"name\":\"BREAK\",\"onBreak\":{\"2\":256}},"
		"{\"name\":\"CRAFT\",\"craftNum\":256,\"craft\":["
		"{\"2\":256},{\"0\":0},{\"0\":0},{\"0\":0},{\"0\":0},{\"0\":0},{\"0\":0},{\"0\":0},{\"0\":0}]}"
		"]";
	CBlockManager Manager;
	ASSERT_TRUE(Manager.Init(aJson, str_length(aJson)));

	// Keep the parsed value wide so validation, rather than a cast, rejects it.
	EXPECT_EQ(Manager.GetBlockInfo(1)->m_vOnCook[2], 256);
	EXPECT_FALSE(Manager.GetBlockInfo(1)->HasValidCookOutput());
	EXPECT_EQ(Manager.GetBlockInfo(2)->m_vOnBreak[2], 256);
	EXPECT_FALSE(Manager.GetBlockInfo(2)->HasValidBreakOutput());
	EXPECT_EQ(Manager.GetBlockInfo(3)->m_vCraft[0][2], 256);
	EXPECT_EQ(Manager.GetBlockInfo(3)->m_CraftNum, 256);
	EXPECT_FALSE(Manager.GetBlockInfo(3)->HasValidCraftOutput());
}

TEST(BlockManagerTest, RejectMalformedRecipeNumbers)
{
	char aTooLarge[] = "[{\"name\":\"A\",\"onCook\":{\"2\":2147483648}}]";
	char aFraction[] = "[{\"name\":\"A\",\"onCook\":{\"2\":1.5}}]";
	char aBadKey[] = "[{\"name\":\"A\",\"onCook\":{\"2junk\":1}}]";
	CBlockManager Manager;
	EXPECT_FALSE(Manager.Init(aTooLarge, str_length(aTooLarge)));
	EXPECT_FALSE(Manager.Init(aFraction, str_length(aFraction)));
	EXPECT_FALSE(Manager.Init(aBadKey, str_length(aBadKey)));
}

TEST(BlockManagerTest, ValidateBreakProbabilitiesAndPlaceholders)
{
	char aValid[] =
		"["
		"{\"name\":\"AIR\"},"
		"{\"name\":\"LEAF\",\"onBreak\":{\"2\":1,\"3\":1},\"probabilityOnBreak\":{\"2\":20,\"3\":50}},"
		"{\"name\":\"EMPTY\",\"onBreak\":{\"0\":0}},"
		"{\"name\":\"MIXED\",\"onBreak\":{\"0\":0,\"2\":1}}"
		"]";
	CBlockManager Manager;
	ASSERT_TRUE(Manager.Init(aValid, str_length(aValid)));
	EXPECT_TRUE(Manager.GetBlockInfo(1)->HasValidBreakOutput());
	EXPECT_EQ(Manager.GetBlockInfo(1)->m_vProbabilityOnBreak[2], 20U);
	EXPECT_EQ(Manager.GetBlockInfo(1)->m_vProbabilityOnBreak[3], 50U);
	EXPECT_TRUE(Manager.GetBlockInfo(2)->HasValidBreakOutput());
	EXPECT_TRUE(Manager.GetBlockInfo(3)->HasValidBreakOutput());

	// Every probability must have a positive denominator and a matching output.
	// These are configuration errors, not entries to skip during destruction.
	char aZero[] = "[{\"name\":\"AIR\"},{\"name\":\"BAD\",\"onBreak\":{\"2\":1},\"probabilityOnBreak\":{\"2\":0}}]";
	char aUnmatched[] = "[{\"name\":\"AIR\"},{\"name\":\"BAD\",\"onBreak\":{\"2\":1},\"probabilityOnBreak\":{\"3\":50}}]";
	char aBadKey[] = "[{\"name\":\"AIR\"},{\"name\":\"BAD\",\"onBreak\":{\"2\":1},\"probabilityOnBreak\":{\"2junk\":20}}]";
	char aFraction[] = "[{\"name\":\"AIR\"},{\"name\":\"BAD\",\"onBreak\":{\"2\":1},\"probabilityOnBreak\":{\"2\":1.5}}]";
	EXPECT_FALSE(Manager.Init(aZero, str_length(aZero)));
	EXPECT_FALSE(Manager.Init(aUnmatched, str_length(aUnmatched)));
	EXPECT_FALSE(Manager.Init(aBadKey, str_length(aBadKey)));
	EXPECT_FALSE(Manager.Init(aFraction, str_length(aFraction)));

	// Keep the runtime validation defensive even if a block table is built by
	// code rather than parsed from JSON.
	CBlockManager::CBlockInfo Info;
	Info.Reset();
	Info.m_vOnBreak[2] = 1;
	Info.m_vProbabilityOnBreak[2] = 0;
	EXPECT_FALSE(Info.HasValidBreakOutput());
	Info.m_vProbabilityOnBreak[2] = 1;
	Info.m_vProbabilityOnBreak[3] = 1;
	EXPECT_FALSE(Info.HasValidBreakOutput());

	CBlockManager::CBlockInfo InvalidPlaceholder;
	InvalidPlaceholder.Reset();
	InvalidPlaceholder.m_vOnBreak[0] = 1;
	EXPECT_FALSE(InvalidPlaceholder.HasValidBreakOutput());
}

TEST(BlockManagerTest, RejectInvalidInput)
{
	char aNotArray[] = "{\"name\": \"STONE\"}";
	char aEmptyName[] = "[{\"health\": 2}]";
	char aNotObject[] = "[\"STONE\"]";
	char aNegativeHealth[] = "[{\"name\":\"AIR\"},{\"name\":\"BEDROCK\",\"health\":-1}]";
	char aWrappingHealth[] = "[{\"name\":\"AIR\"},{\"name\":\"STONE\",\"health\":256}]";
	char aNegativeLight[] = "[{\"name\":\"AIR\"},{\"name\":\"TORCH\",\"lightSize\":-1}]";

	CBlockManager Manager;
	EXPECT_FALSE(Manager.Init(aNotArray, str_length(aNotArray)));
	EXPECT_FALSE(Manager.Init(aEmptyName, str_length(aEmptyName)));
	EXPECT_FALSE(Manager.Init(aNotObject, str_length(aNotObject)));
	EXPECT_FALSE(Manager.Init(aNegativeHealth, str_length(aNegativeHealth)));
	EXPECT_FALSE(Manager.Init(aWrappingHealth, str_length(aWrappingHealth)));
	EXPECT_FALSE(Manager.Init(aNegativeLight, str_length(aNegativeLight)));

	char aBoundaries[] = "[{\"name\":\"AIR\"},{\"name\":\"BEDROCK\",\"health\":0},{\"name\":\"STONE\",\"health\":255,\"lightSize\":5}]";
	ASSERT_TRUE(Manager.Init(aBoundaries, str_length(aBoundaries)));
	EXPECT_EQ(Manager.GetBlockInfo(1)->m_Health, 0);
	EXPECT_EQ(Manager.GetBlockInfo(2)->m_Health, 255);
	EXPECT_EQ(Manager.GetBlockInfo(2)->m_LightSize, 5);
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
