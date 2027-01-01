#include "test.h"
#include <gtest/gtest.h>

#include <engine/storage.h>
#include <game/server/minetee_persistence.h>
#include <game/server/entities/health.h>

#include <cstdlib>
#include <initializer_list>
#include <memory>
#include <vector>

namespace
{
std::vector<unsigned char> ReadBytes(IStorage *pStorage, const char *pPath)
{
	void *pData = nullptr;
	unsigned Size = 0;
	if(!pStorage->ReadFile(pPath, IStorage::TYPE_SAVE, &pData, &Size))
	{
		ADD_FAILURE() << "could not read test save file";
		return {};
	}
	std::vector<unsigned char> Result((const unsigned char *)pData, (const unsigned char *)pData + Size);
	free(pData);
	return Result;
}

bool WriteBytes(IStorage *pStorage, const char *pPath, const std::vector<unsigned char> &rBytes)
{
	IOHANDLE File = pStorage->OpenFile(pPath, IOFLAG_WRITE, IStorage::TYPE_SAVE);
	if(File == nullptr)
		return false;
	const unsigned Written = io_write(File, rBytes.data(), (unsigned)rBytes.size());
	const int CloseResult = io_close(File);
	return Written == rBytes.size() && CloseResult == 0;
}

template<typename T>
void AppendValue(std::vector<unsigned char> *pBytes, const T &Value)
{
	const unsigned char *pData = reinterpret_cast<const unsigned char *>(&Value);
	pBytes->insert(pBytes->end(), pData, pData + sizeof(Value));
}

void AppendBytes(std::vector<unsigned char> *pBytes, const void *pData, size_t Size)
{
	const unsigned char *pBegin = reinterpret_cast<const unsigned char *>(pData);
	pBytes->insert(pBytes->end(), pBegin, pBegin + Size);
}

// Byte layout written by the pre-persistence-port MineTee controller. This is
// deliberately independent of SaveMineteeWorld so the compatibility test can
// catch a layout change shared by both the writer and reader.
std::vector<unsigned char> LegacyV2FixtureBytes()
{
	std::vector<unsigned char> Bytes;
	const short Version = 2;
	const unsigned ItemCount = 3;
	AppendValue(&Bytes, Version);
	AppendValue(&Bytes, ItemCount);

	const unsigned ChestType = 1;
	const unsigned NumChests = 2;
	AppendValue(&Bytes, ChestType);
	AppendValue(&Bytes, NumChests);
	const int aChestIds[] = {3, 7};
	const char aOwners[][MINETEE_IDENT_SIZE] = {
		"owner-three",
		"owner-seven",
	};
	const CCellData aFirstItems[NUM_MT_CELLS_CHEST] = {
		{42, 7},
		{},
		{},
		{},
		{},
		{},
		{},
		{},
		{99, 255},
	};
	const CCellData aSecondItems[NUM_MT_CELLS_CHEST] = {
		{},
		{},
		{},
		{},
		{13, 2},
		{},
		{},
		{},
		{},
	};
	for(unsigned Chest = 0; Chest < NumChests; ++Chest)
	{
		const unsigned NumItems = NUM_MT_CELLS_CHEST;
		AppendValue(&Bytes, aChestIds[Chest]);
		AppendValue(&Bytes, NumItems);
		AppendBytes(&Bytes, aOwners[Chest], MINETEE_IDENT_SIZE);
		AppendBytes(&Bytes, Chest == 0 ? aFirstItems : aSecondItems, sizeof(aFirstItems));
	}

	const unsigned SignType = 2;
	const unsigned NumSigns = 1;
	AppendValue(&Bytes, SignType);
	AppendValue(&Bytes, NumSigns);
	const int SignId = 5;
	char aText[MAX_INPUT_SIZE] = "saved sign";
	char aOwner[MINETEE_IDENT_SIZE] = "sign-owner";
	AppendValue(&Bytes, SignId);
	AppendBytes(&Bytes, aText, sizeof(aText));
	AppendBytes(&Bytes, aOwner, sizeof(aOwner));

	const unsigned SpawnType = 3;
	const unsigned NumSpawnRegs = 1;
	AppendValue(&Bytes, SpawnType);
	AppendValue(&Bytes, NumSpawnRegs);
	const vec2 MapSpawn(123.5f, -45.25f);
	AppendValue(&Bytes, MapSpawn);
	return Bytes;
}

CMineteeWorldData MakeWorld()
{
	CMineteeWorldData World;
	CChest &FirstChest = World.m_Chests[3];
	str_copy(FirstChest.m_aOwner, "owner-three", sizeof(FirstChest.m_aOwner));
	FirstChest.m_apItems[0].m_ItemId = 42;
	FirstChest.m_apItems[0].m_Amount = 7;
	FirstChest.m_apItems[8].m_ItemId = 99;
	FirstChest.m_apItems[8].m_Amount = 255;
	CChest &SecondChest = World.m_Chests[7];
	str_copy(SecondChest.m_aOwner, "owner-seven", sizeof(SecondChest.m_aOwner));
	SecondChest.m_apItems[4].m_ItemId = 13;
	SecondChest.m_apItems[4].m_Amount = 2;

	CSign Sign;
	str_copy(Sign.m_aText, "saved sign", sizeof(Sign.m_aText));
	str_copy(Sign.m_aOwner, "sign-owner", sizeof(Sign.m_aOwner));
	World.m_Signs[5] = Sign;
	World.m_MapSpawn = vec2(123.5f, -45.25f);
	return World;
}

class CMineteePersistenceTest : public ::testing::Test
{
protected:
	void SetUp() override
	{
		m_Info.m_DeleteTestStorageFilesOnSuccess = true;
		m_pStorage.reset(m_Info.CreateTestStorage());
		ASSERT_TRUE(m_pStorage);
	}

	CTestInfo m_Info;
	std::unique_ptr<IStorage> m_pStorage;
};
}

TEST_F(CMineteePersistenceTest, SaveReloadAndSaveAgain)
{
	const CMineteeWorldData Source = MakeWorld();
	ASSERT_TRUE(SaveMineteeWorld(m_pStorage.get(), "minetee.dat", Source.m_Chests, Source.m_ChestAliases, Source.m_Signs,
		Source.m_MapSpawn, 16));

	CMineteeWorldData Loaded;
	Loaded.m_Chests[1] = CChest(); // a successful load replaces, rather than merges, old state
	ASSERT_TRUE(LoadMineteeWorld(m_pStorage.get(), "minetee.dat", 16, &Loaded));
	ASSERT_EQ(Loaded.m_Chests.size(), Source.m_Chests.size());
	ASSERT_EQ(Loaded.m_Signs.size(), Source.m_Signs.size());
	for(const auto &It : Source.m_Chests)
	{
		const auto LoadedIt = Loaded.m_Chests.find(It.first);
		ASSERT_NE(LoadedIt, Loaded.m_Chests.end());
		EXPECT_STREQ(LoadedIt->second.m_aOwner, It.second.m_aOwner);
		for(unsigned Cell = 0; Cell < It.second.m_NumItems; ++Cell)
		{
			EXPECT_EQ(LoadedIt->second.m_apItems[Cell].m_ItemId, It.second.m_apItems[Cell].m_ItemId);
			EXPECT_EQ(LoadedIt->second.m_apItems[Cell].m_Amount, It.second.m_apItems[Cell].m_Amount);
		}
	}
	ASSERT_EQ(Loaded.m_Signs.count(5), 1U);
	EXPECT_STREQ(Loaded.m_Signs[5].m_aText, "saved sign");
	EXPECT_STREQ(Loaded.m_Signs[5].m_aOwner, "sign-owner");
	EXPECT_FLOAT_EQ(Loaded.m_MapSpawn.x, Source.m_MapSpawn.x);
	EXPECT_FLOAT_EQ(Loaded.m_MapSpawn.y, Source.m_MapSpawn.y);

	// A second save/reload must not duplicate records or lose cell positions.
	ASSERT_TRUE(SaveMineteeWorld(m_pStorage.get(), "minetee.dat", Loaded.m_Chests, Loaded.m_ChestAliases, Loaded.m_Signs,
		Loaded.m_MapSpawn, 16));
	CMineteeWorldData Reloaded;
	ASSERT_TRUE(LoadMineteeWorld(m_pStorage.get(), "minetee.dat", 16, &Reloaded));
	EXPECT_EQ(Reloaded.m_Chests.size(), Source.m_Chests.size());
	EXPECT_EQ(Reloaded.m_Signs.size(), Source.m_Signs.size());
	EXPECT_FLOAT_EQ(Reloaded.m_MapSpawn.x, Source.m_MapSpawn.x);
	EXPECT_FLOAT_EQ(Reloaded.m_MapSpawn.y, Source.m_MapSpawn.y);
	EXPECT_EQ(Reloaded.m_ChestAliases.size(), Source.m_ChestAliases.size());

	// Legacy saves stay in v2 and a save/load/save cycle is byte-identical.
	const std::vector<unsigned char> LegacyBytes = ReadBytes(m_pStorage.get(), "minetee.dat");
	ASSERT_GE(LegacyBytes.size(), sizeof(short));
	short SavedVersion = 0;
	mem_copy(&SavedVersion, LegacyBytes.data(), sizeof(SavedVersion));
	EXPECT_EQ(SavedVersion, MINETEE_SAVE_VERSION);
	ASSERT_TRUE(SaveMineteeWorld(m_pStorage.get(), "minetee.dat", Loaded.m_Chests, Loaded.m_ChestAliases,
		Loaded.m_Signs, Loaded.m_MapSpawn, 16));
	EXPECT_EQ(ReadBytes(m_pStorage.get(), "minetee.dat"), LegacyBytes);
}

TEST_F(CMineteePersistenceTest, LoadsAndPreservesExistingV2Fixture)
{
	const std::vector<unsigned char> Fixture = LegacyV2FixtureBytes();
	ASSERT_TRUE(WriteBytes(m_pStorage.get(), "minetee.dat", Fixture));

	CMineteeWorldData Loaded;
	ASSERT_TRUE(LoadMineteeWorld(m_pStorage.get(), "minetee.dat", 16, &Loaded));
	ASSERT_EQ(Loaded.m_Chests.size(), 2U);
	ASSERT_EQ(Loaded.m_Signs.size(), 1U);
	ASSERT_TRUE(Loaded.m_ChestAliases.empty());
	EXPECT_EQ(Loaded.m_Chests[3].m_NumItems, (unsigned)NUM_MT_CELLS_CHEST);
	EXPECT_STREQ(Loaded.m_Chests[3].m_aOwner, "owner-three");
	EXPECT_EQ(Loaded.m_Chests[3].m_apItems[0].m_ItemId, 42);
	EXPECT_EQ(Loaded.m_Chests[3].m_apItems[0].m_Amount, 7);
	EXPECT_EQ(Loaded.m_Chests[3].m_apItems[8].m_ItemId, 99);
	EXPECT_EQ(Loaded.m_Chests[3].m_apItems[8].m_Amount, 255);
	EXPECT_STREQ(Loaded.m_Chests[7].m_aOwner, "owner-seven");
	EXPECT_EQ(Loaded.m_Chests[7].m_apItems[4].m_ItemId, 13);
	EXPECT_EQ(Loaded.m_Chests[7].m_apItems[4].m_Amount, 2);
	EXPECT_STREQ(Loaded.m_Signs[5].m_aText, "saved sign");
	EXPECT_FLOAT_EQ(Loaded.m_MapSpawn.x, 123.5f);
	EXPECT_FLOAT_EQ(Loaded.m_MapSpawn.y, -45.25f);

	// Saving a loaded legacy world must retain the exact original v2 bytes.
	ASSERT_TRUE(SaveMineteeWorld(m_pStorage.get(), "minetee.dat", Loaded.m_Chests, Loaded.m_ChestAliases,
		Loaded.m_Signs, Loaded.m_MapSpawn, 16));
	EXPECT_EQ(ReadBytes(m_pStorage.get(), "minetee.dat"), Fixture);
}

TEST_F(CMineteePersistenceTest, ExtendedChestCapacitiesAndAliases)
{
	CMineteeWorldData Source = MakeWorld();
	CChest &Merged = Source.m_Chests[3];
	Merged.m_NumItems = NUM_MT_CELLS_CHEST_MAX;
	Merged.m_apItems[17] = {(unsigned char)77, (unsigned char)23};
	Merged.m_apItems[35] = {(unsigned char)88, (unsigned char)255};
	Source.m_ChestAliases[4] = 3;
	Source.m_ChestAliases[5] = 3;

	ASSERT_TRUE(SaveMineteeWorld(m_pStorage.get(), "minetee.dat", Source.m_Chests, Source.m_ChestAliases,
		Source.m_Signs, Source.m_MapSpawn, 16));
	const std::vector<unsigned char> Bytes = ReadBytes(m_pStorage.get(), "minetee.dat");
	ASSERT_GE(Bytes.size(), sizeof(short));
	short SavedVersion = 0;
	mem_copy(&SavedVersion, Bytes.data(), sizeof(SavedVersion));
	EXPECT_EQ(SavedVersion, MINETEE_SAVE_VERSION_EXTENDED);

	CMineteeWorldData Loaded;
	ASSERT_TRUE(LoadMineteeWorld(m_pStorage.get(), "minetee.dat", 16, &Loaded));
	ASSERT_EQ(Loaded.m_Chests.size(), 2U); // aliases do not duplicate chest records
	ASSERT_EQ(Loaded.m_ChestAliases.size(), 2U);
	EXPECT_EQ(Loaded.m_ChestAliases[4], 3);
	EXPECT_EQ(Loaded.m_ChestAliases[5], 3);
	const CChest &LoadedMerged = Loaded.m_Chests[3];
	EXPECT_EQ(LoadedMerged.m_NumItems, (unsigned)NUM_MT_CELLS_CHEST_MAX);
	EXPECT_EQ(LoadedMerged.m_apItems[17].m_ItemId, 77);
	EXPECT_EQ(LoadedMerged.m_apItems[17].m_Amount, 23);
	EXPECT_EQ(LoadedMerged.m_apItems[35].m_ItemId, 88);
	EXPECT_EQ(LoadedMerged.m_apItems[35].m_Amount, 255);

	// A second save must retain the same canonical records and aliases.
	ASSERT_TRUE(SaveMineteeWorld(m_pStorage.get(), "minetee.dat", Loaded.m_Chests, Loaded.m_ChestAliases,
		Loaded.m_Signs, Loaded.m_MapSpawn, 16));
	CMineteeWorldData Reloaded;
	ASSERT_TRUE(LoadMineteeWorld(m_pStorage.get(), "minetee.dat", 16, &Reloaded));
	EXPECT_EQ(Reloaded.m_Chests.size(), 2U);
	EXPECT_EQ(Reloaded.m_ChestAliases, Loaded.m_ChestAliases);
	EXPECT_EQ(Reloaded.m_Chests[3].m_NumItems, (unsigned)NUM_MT_CELLS_CHEST_MAX);
	EXPECT_EQ(Reloaded.m_Chests[3].m_apItems[35].m_Amount, 255);
}

TEST_F(CMineteePersistenceTest, RejectsVersionOneWithoutChangingWorld)
{
	const CMineteeWorldData Source = MakeWorld();
	ASSERT_TRUE(SaveMineteeWorld(m_pStorage.get(), "minetee.dat", Source.m_Chests, Source.m_ChestAliases, Source.m_Signs,
		Source.m_MapSpawn, 16));
	std::vector<unsigned char> Bytes = ReadBytes(m_pStorage.get(), "minetee.dat");
	ASSERT_GE(Bytes.size(), sizeof(short));
	const short VersionOne = 1;
	mem_copy(Bytes.data(), &VersionOne, sizeof(VersionOne));
	ASSERT_TRUE(WriteBytes(m_pStorage.get(), "minetee.dat", Bytes));

	CMineteeWorldData Loaded = MakeWorld();
	const size_t OldChestCount = Loaded.m_Chests.size();
	const vec2 OldSpawn = Loaded.m_MapSpawn;
	EXPECT_FALSE(LoadMineteeWorld(m_pStorage.get(), "minetee.dat", 16, &Loaded));
	EXPECT_EQ(Loaded.m_Chests.size(), OldChestCount);
	EXPECT_FLOAT_EQ(Loaded.m_MapSpawn.x, OldSpawn.x);
	EXPECT_FLOAT_EQ(Loaded.m_MapSpawn.y, OldSpawn.y);
}

TEST_F(CMineteePersistenceTest, RejectsInvalidCountsWithoutChangingWorld)
{
	const CMineteeWorldData Source = MakeWorld();
	ASSERT_TRUE(SaveMineteeWorld(m_pStorage.get(), "minetee.dat", Source.m_Chests, Source.m_ChestAliases, Source.m_Signs,
		Source.m_MapSpawn, 16));
	const std::vector<unsigned char> ValidBytes = ReadBytes(m_pStorage.get(), "minetee.dat");

	// The first chest record count follows version, item count, and chunk type.
	const size_t NumRecordsOffset = sizeof(short) + 2 * sizeof(unsigned);
	ASSERT_GE(ValidBytes.size(), NumRecordsOffset + sizeof(unsigned));
	std::vector<unsigned char> Bytes = ValidBytes;
	const unsigned TooManyRecords = 17;
	mem_copy(Bytes.data() + NumRecordsOffset, &TooManyRecords, sizeof(TooManyRecords));
	ASSERT_TRUE(WriteBytes(m_pStorage.get(), "minetee.dat", Bytes));
	CMineteeWorldData Loaded = MakeWorld();
	const size_t OldChestCount = Loaded.m_Chests.size();
	EXPECT_FALSE(LoadMineteeWorld(m_pStorage.get(), "minetee.dat", 16, &Loaded));
	EXPECT_EQ(Loaded.m_Chests.size(), OldChestCount);

	// The first chest record has an invalid item count (the grid has 9 cells).
	Bytes = ValidBytes;
	const size_t NumItemsOffset = NumRecordsOffset + sizeof(unsigned) + sizeof(int);
	ASSERT_GE(Bytes.size(), NumItemsOffset + sizeof(unsigned));
	const unsigned TooManyItems = NUM_MT_CELLS_CHEST + 1;
	mem_copy(Bytes.data() + NumItemsOffset, &TooManyItems, sizeof(TooManyItems));
	ASSERT_TRUE(WriteBytes(m_pStorage.get(), "minetee.dat", Bytes));
	EXPECT_FALSE(LoadMineteeWorld(m_pStorage.get(), "minetee.dat", 16, &Loaded));
	EXPECT_EQ(Loaded.m_Chests.size(), OldChestCount);
}

TEST_F(CMineteePersistenceTest, RejectsTruncatedFilesWithoutChangingWorld)
{
	const CMineteeWorldData Source = MakeWorld();
	ASSERT_TRUE(SaveMineteeWorld(m_pStorage.get(), "minetee.dat", Source.m_Chests, Source.m_ChestAliases, Source.m_Signs,
		Source.m_MapSpawn, 16));
	const std::vector<unsigned char> ValidBytes = ReadBytes(m_pStorage.get(), "minetee.dat");
	ASSERT_GT(ValidBytes.size(), 20U);

	CMineteeWorldData Loaded = MakeWorld();
	const size_t OldChestCount = Loaded.m_Chests.size();
	const vec2 OldSpawn = Loaded.m_MapSpawn;
	const size_t Lengths[] = {0, 1, 2, 5, 6, 10, ValidBytes.size() - 1};
	for(const size_t Length : Lengths)
	{
		const std::vector<unsigned char> Truncated(ValidBytes.begin(), ValidBytes.begin() + Length);
		ASSERT_TRUE(WriteBytes(m_pStorage.get(), "minetee.dat", Truncated));
		EXPECT_FALSE(LoadMineteeWorld(m_pStorage.get(), "minetee.dat", 16, &Loaded));
		EXPECT_EQ(Loaded.m_Chests.size(), OldChestCount);
		EXPECT_FLOAT_EQ(Loaded.m_MapSpawn.x, OldSpawn.x);
		EXPECT_FLOAT_EQ(Loaded.m_MapSpawn.y, OldSpawn.y);
	}
}

TEST_F(CMineteePersistenceTest, InvalidSaveDoesNotReplacePreviousFile)
{
	const CMineteeWorldData Source = MakeWorld();
	ASSERT_TRUE(SaveMineteeWorld(m_pStorage.get(), "minetee.dat", Source.m_Chests, Source.m_ChestAliases, Source.m_Signs,
		Source.m_MapSpawn, 16));
	CMineteeWorldData Invalid = Source;
	Invalid.m_Chests[-1] = CChest();
	EXPECT_FALSE(SaveMineteeWorld(m_pStorage.get(), "minetee.dat", Invalid.m_Chests, Invalid.m_ChestAliases, Invalid.m_Signs,
		Invalid.m_MapSpawn, 16));

	CMineteeWorldData Loaded;
	ASSERT_TRUE(LoadMineteeWorld(m_pStorage.get(), "minetee.dat", 16, &Loaded));
	EXPECT_EQ(Loaded.m_Chests.size(), Source.m_Chests.size());
	EXPECT_EQ(Loaded.m_Signs.size(), Source.m_Signs.size());
	EXPECT_FLOAT_EQ(Loaded.m_MapSpawn.x, Source.m_MapSpawn.x);
	EXPECT_FLOAT_EQ(Loaded.m_MapSpawn.y, Source.m_MapSpawn.y);
}

TEST(MineteeAutoSave, ScheduleAndDisable)
{
	const int64_t Frequency = time_freq();
	EXPECT_FALSE(MineteeAutoSaveDue(0, 0, 0));
	EXPECT_FALSE(MineteeAutoSaveDue(Frequency - 1, 0, 1));
	EXPECT_TRUE(MineteeAutoSaveDue(Frequency, 0, 1));
	EXPECT_FALSE(MineteeAutoSaveDue(Frequency + 1, Frequency + 1, 1));
	EXPECT_FALSE(MineteeAutoSaveDue(0, Frequency, 1));
}

TEST(MineteeCells, InventoryInsertionIsAtomicAndSpansCells)
{
	CCellData aCells[3] = {{7, 250}, {8, 1}, {}};
	const CCellData aBefore[3] = {{7, 250}, {8, 1}, {}};
	EXPECT_FALSE(AddCellsToInventory(aCells, 3, 7, 261));
	for(int Cell = 0; Cell < 3; ++Cell)
	{
		EXPECT_EQ(aCells[Cell].m_ItemId, aBefore[Cell].m_ItemId);
		EXPECT_EQ(aCells[Cell].m_Amount, aBefore[Cell].m_Amount);
	}

	// Five units fit in the existing stack and the remaining 255 use the empty
	// cell. The complete operation succeeds without losing either part.
	EXPECT_TRUE(AddCellsToInventory(aCells, 3, 7, 260));
	EXPECT_EQ(aCells[0].m_ItemId, 7);
	EXPECT_EQ(aCells[0].m_Amount, 255);
	EXPECT_EQ(aCells[1].m_ItemId, 8);
	EXPECT_EQ(aCells[1].m_Amount, 1);
	EXPECT_EQ(aCells[2].m_ItemId, 7);
	EXPECT_EQ(aCells[2].m_Amount, 255);

	const CCellData aFull[3] = {{7, 255}, {8, 255}, {9, 255}};
	CCellData aFullCopy[3];
	memcpy(aFullCopy, aFull, sizeof(aFullCopy));
	EXPECT_FALSE(AddCellsToInventory(aFullCopy, 3, 10, 1));
	EXPECT_EQ(mem_comp(aFullCopy, aFull, sizeof(aFull)), 0);
	EXPECT_FALSE(AddCellsToInventory(aCells, 3, 0, 1));
	EXPECT_FALSE(AddCellsToInventory(aCells, 3, 7, 0));
	EXPECT_FALSE(AddCellsToInventory(nullptr, 3, 7, 1));
}

TEST(MineteeCells, LegacyAndExtendedIndicesRoundTrip)
{
	for(int Legacy = 0; Legacy < MT_CELLS_TOTAL; ++Legacy)
	{
		const int Extended = MtCellIndexToExtended(Legacy);
		ASSERT_GE(Extended, 0);
		EXPECT_EQ(MtCellIndexToLegacy(Extended), Legacy);
	}
	EXPECT_EQ(MtCellIndexToExtended(-1), -1);
	EXPECT_EQ(MtCellIndexToExtended(MT_CELLS_TOTAL), -1);
	EXPECT_EQ(MtCellIndexToLegacy(MT_CELLS_CHEST_BASE + NUM_MT_CELLS_CHEST), -1);
	EXPECT_EQ(MtCellIndexToLegacy(MT_CELLS_CRAFT_BASE_EXTENDED), MT_CELLS_CRAFT_BASE);
	EXPECT_EQ(MtCellIndexToLegacy(MT_CELLS_TOTAL_EXTENDED - 1), MT_CELLS_TOTAL - 1);
	EXPECT_EQ(MtCellIndexToLegacy(MT_CELLS_TOTAL_EXTENDED), -1);
}

TEST(MineteeCells, CraftResultConsumptionIsAtomic)
{
	CCellData aCraft[NUM_MT_CELLS_CRAFT] = {};
	CCellData aRecipe[NUM_MT_CELLS_CRAFT - 1] = {};
	aCraft[0] = {7, 2};
	aCraft[1] = {8, 3};
	aCraft[NUM_MT_CELLS_CRAFT - 1] = {9, 4};
	aRecipe[0] = {7, 1};
	aRecipe[1] = {8, 2};

	// The second ingredient is insufficient. The first valid ingredient must
	// not be consumed when the complete recipe is rejected.
	aRecipe[1].m_Amount = 4;
	CCellData aBefore[NUM_MT_CELLS_CRAFT];
	mem_copy(aBefore, aCraft, sizeof(aBefore));
	EXPECT_FALSE(TakeCraftResult(aCraft, aRecipe));
	EXPECT_EQ(mem_comp(aCraft, aBefore, sizeof(aCraft)), 0);

	// A malformed later cell invalidates the whole recipe before consumption.
	aRecipe[1] = {0, 1};
	mem_copy(aBefore, aCraft, sizeof(aBefore));
	EXPECT_FALSE(TakeCraftResult(aCraft, aRecipe));
	EXPECT_EQ(mem_comp(aCraft, aBefore, sizeof(aCraft)), 0);

	aRecipe[1] = {8, 2};
	ASSERT_TRUE(TakeCraftResult(aCraft, aRecipe));
	EXPECT_EQ(aCraft[0].m_ItemId, 7);
	EXPECT_EQ(aCraft[0].m_Amount, 1);
	EXPECT_EQ(aCraft[1].m_ItemId, 8);
	EXPECT_EQ(aCraft[1].m_Amount, 1);
	EXPECT_EQ(aCraft[NUM_MT_CELLS_CRAFT - 1].m_ItemId, 0);
	EXPECT_EQ(aCraft[NUM_MT_CELLS_CRAFT - 1].m_Amount, 0);

	// An empty or malformed recipe cannot turn a stale output into free items.
	CCellData aEmptyCraft[NUM_MT_CELLS_CRAFT] = {};
	CCellData aEmptyRecipe[NUM_MT_CELLS_CRAFT - 1] = {};
	aEmptyCraft[NUM_MT_CELLS_CRAFT - 1] = {9, 1};
	mem_copy(aBefore, aEmptyCraft, sizeof(aBefore));
	EXPECT_FALSE(TakeCraftResult(aEmptyCraft, aEmptyRecipe));
	EXPECT_EQ(mem_comp(aEmptyCraft, aBefore, sizeof(aEmptyCraft)), 0);

	aRecipe[0] = {0, 1};
	EXPECT_FALSE(TakeCraftResult(aCraft, aRecipe));
	EXPECT_FALSE(TakeCraftResult(nullptr, aRecipe));
	EXPECT_FALSE(TakeCraftResult(aCraft, nullptr));
}

TEST(MineteeCells, WeaponRecipesProduceHotbarCells)
{
	struct SIngredient
	{
		int m_Cell;
		int m_Block;
		int m_Amount;
	};
	auto CheckRecipe = [](std::initializer_list<SIngredient> Ingredients, int ExpectedCell, int ExpectedAmount) {
		CCellData aCraft[NUM_MT_CELLS_CRAFT] = {};
		for(const SIngredient &Ingredient : Ingredients)
			aCraft[Ingredient.m_Cell] = {(unsigned char)(NUM_WEAPONS + Ingredient.m_Block), (unsigned char)(Ingredient.m_Amount + 1)};

		CCellData aRecipe[NUM_MT_CELLS_CRAFT - 1];
		CCellData Result;
		ASSERT_TRUE(MatchWeaponRecipe(aCraft, aRecipe, &Result));
		EXPECT_EQ(Result.m_ItemId, ExpectedCell);
		EXPECT_EQ(Result.m_Amount, ExpectedAmount);
		aCraft[NUM_MT_CELLS_CRAFT - 1] = Result;

		CCellData aInventory[NUM_MT_CELLS_INVENTORY] = {};
		ASSERT_TRUE(TakeCraftResultToInventory(aInventory, aCraft, aRecipe));
		int OutputCell = -1;
		for(int Cell = 0; Cell < NUM_MT_CELLS_INVENTORY; ++Cell)
		{
			if(aInventory[Cell].m_ItemId == ExpectedCell)
			{
				OutputCell = Cell;
				break;
			}
		}
		ASSERT_GE(OutputCell, 0);
		EXPECT_EQ(aInventory[OutputCell].m_Amount, ExpectedAmount);
		for(const SIngredient &Ingredient : Ingredients)
			EXPECT_EQ(aCraft[Ingredient.m_Cell].m_Amount, 1);
	};

	CheckRecipe({{0, 4, 1}, {1, 4, 1}, {2, 4, 1}, {4, 40, 1}, {7, 40, 1}}, 1, 255);
	CheckRecipe({{0, 212, 4}, {1, 212, 4}, {2, 212, 4}, {4, 4, 2}, {6, 4, 2}}, 2, 200);
	CheckRecipe({{0, 212, 8}, {1, 212, 8}, {2, 212, 8}, {4, 4, 2}, {5, 212, 8}, {6, 4, 2}}, 3, 150);
	CheckRecipe({{0, 212, 4}, {1, 212, 4}, {2, 212, 4}, {3, 212, 4}, {4, 212, 4}, {5, 212, 4}, {6, 31, 2}, {7, 4, 2}, {8, 31, 2}}, 4, 25);
	CheckRecipe({{0, 213, 4}, {1, 213, 4}, {2, 213, 4}, {4, 212, 1}, {6, 212, 1}}, 5, 15);

	CCellData aEmptyCraft[NUM_MT_CELLS_CRAFT] = {};
	CCellData aEmptyRecipe[NUM_MT_CELLS_CRAFT - 1];
	CCellData EmptyResult = {1, 1};
	EXPECT_FALSE(MatchWeaponRecipe(aEmptyCraft, aEmptyRecipe, &EmptyResult));
	EXPECT_EQ(EmptyResult.m_ItemId, 0);
	EXPECT_EQ(EmptyResult.m_Amount, 0);
	EXPECT_EQ(NUM_WEAPONS, 6);
}

TEST(MineteeCells, WeaponRecipeFailuresAreAtomic)
{
	CCellData aCraft[NUM_MT_CELLS_CRAFT] = {};
	const int aCells[5] = {0, 1, 2, 4, 7};
	const int aBlocks[5] = {4, 4, 4, 40, 40};
	for(int Index = 0; Index < 5; ++Index)
		aCraft[aCells[Index]] = {(unsigned char)(NUM_WEAPONS + aBlocks[Index]), 1};
	aCraft[0].m_Amount = 0;
	CCellData aRecipe[NUM_MT_CELLS_CRAFT - 1];
	CCellData Result;
	EXPECT_FALSE(MatchWeaponRecipe(aCraft, aRecipe, &Result));
	EXPECT_EQ(Result.m_ItemId, 0);
	EXPECT_EQ(Result.m_Amount, 0);

	for(int Index = 0; Index < 5; ++Index)
		aCraft[aCells[Index]].m_Amount = 2;
	ASSERT_TRUE(MatchWeaponRecipe(aCraft, aRecipe, &Result));
	aCraft[NUM_MT_CELLS_CRAFT - 1] = Result;
	CCellData aInventory[NUM_MT_CELLS_INVENTORY];
	for(int Cell = 0; Cell < NUM_MT_CELLS_INVENTORY; ++Cell)
		aInventory[Cell] = {7, 255};
	CCellData aInventoryBefore[NUM_MT_CELLS_INVENTORY];
	CCellData aCraftBefore[NUM_MT_CELLS_CRAFT];
	mem_copy(aInventoryBefore, aInventory, sizeof(aInventoryBefore));
	mem_copy(aCraftBefore, aCraft, sizeof(aCraftBefore));
	EXPECT_FALSE(TakeCraftResultToInventory(aInventory, aCraft, aRecipe));
	EXPECT_EQ(mem_comp(aInventory, aInventoryBefore, sizeof(aInventory)), 0);
	EXPECT_EQ(mem_comp(aCraft, aCraftBefore, sizeof(aCraft)), 0);
}

TEST(MineteeCells, LegacyWireBoundariesRemainUnchanged)
{
	EXPECT_EQ(MT_CELLS_TOTAL, 46);
	EXPECT_EQ(MT_CELLS_INVENTORY_BASE, 0);
	EXPECT_EQ(MT_CELLS_CHEST_BASE, 27);
	EXPECT_EQ(MT_CELLS_CRAFT_BASE, 36);
	EXPECT_EQ(MT_CELLS_CRAFT_BASE_EXTENDED, 63);
	EXPECT_EQ(MT_CELLS_TOTAL_EXTENDED, 73);

	for(int Cell = 0; Cell < NUM_MT_CELLS_INVENTORY; ++Cell)
	{
		EXPECT_EQ(MtCellIndexToExtended(Cell), Cell);
		EXPECT_EQ(MtCellIndexToLegacy(Cell), Cell);
	}
	for(int Cell = 0; Cell < NUM_MT_CELLS_CHEST; ++Cell)
	{
		const int Legacy = MT_CELLS_CHEST_BASE + Cell;
		EXPECT_EQ(MtCellIndexToExtended(Legacy), Legacy);
		EXPECT_EQ(MtCellIndexToLegacy(Legacy), Legacy);
	}
	for(int Cell = 0; Cell < NUM_MT_CELLS_CRAFT; ++Cell)
	{
		const int Legacy = MT_CELLS_CRAFT_BASE + Cell;
		const int Extended = MT_CELLS_CRAFT_BASE_EXTENDED + Cell;
		EXPECT_EQ(MtCellIndexToExtended(Legacy), Extended);
		EXPECT_EQ(MtCellIndexToLegacy(Extended), Legacy);
	}

	// Only the first nine logical chest cells have a legacy representation.
	for(int Cell = NUM_MT_CELLS_CHEST; Cell < NUM_MT_CELLS_CHEST_MAX; ++Cell)
		EXPECT_EQ(MtCellIndexToLegacy(MT_CELLS_CHEST_BASE + Cell), -1);
	EXPECT_EQ(MtCellIndexToExtended(-1), -1);
	EXPECT_EQ(MtCellIndexToExtended(MT_CELLS_TOTAL), -1);
	EXPECT_EQ(MtCellIndexToLegacy(-1), -1);
	EXPECT_EQ(MtCellIndexToLegacy(MT_CELLS_TOTAL_EXTENDED), -1);
}

TEST(MineteeCells, MoveCellDataIsAtomicAndMatchesServerRules)
{
	CCellData Source = {7, 5};
	CCellData Destination = {};
	EXPECT_TRUE(MoveCellData(&Source, &Destination, 2));
	EXPECT_EQ(Source.m_ItemId, 7);
	EXPECT_EQ(Source.m_Amount, 3);
	EXPECT_EQ(Destination.m_ItemId, 7);
	EXPECT_EQ(Destination.m_Amount, 2);

	CCellData BeforeSource = Source;
	CCellData BeforeDestination = Destination;
	EXPECT_FALSE(MoveCellData(&Source, &Destination, 4));
	EXPECT_EQ(mem_comp(&Source, &BeforeSource, sizeof(Source)), 0);
	EXPECT_EQ(mem_comp(&Destination, &BeforeDestination, sizeof(Destination)), 0);
	EXPECT_FALSE(MoveCellData(&Source, &Source, 1));
	EXPECT_FALSE(MoveCellData(nullptr, &Destination, 1));
	EXPECT_FALSE(MoveCellData(&Source, &Destination, 0));

	CCellData Empty = {};
	EXPECT_FALSE(MoveCellData(&Empty, &Destination, 1));
	EXPECT_EQ(Empty.m_ItemId, 0);
	EXPECT_EQ(Empty.m_Amount, 0);

	// Throwing removes exactly the requested amount and never underflows.
	EXPECT_TRUE(MoveCellData(&Source, nullptr, 3));
	EXPECT_EQ(Source.m_ItemId, 0);
	EXPECT_EQ(Source.m_Amount, 0);

	Source = {7, 5};
	Destination = {7, 253};
	EXPECT_TRUE(MoveCellData(&Source, &Destination, 5));
	EXPECT_EQ(Source.m_Amount, 3);
	EXPECT_EQ(Destination.m_Amount, 255);
	BeforeSource = Source;
	BeforeDestination = Destination;
	EXPECT_FALSE(MoveCellData(&Source, &Destination, 1));
	EXPECT_EQ(mem_comp(&Source, &BeforeSource, sizeof(Source)), 0);
	EXPECT_EQ(mem_comp(&Destination, &BeforeDestination, sizeof(Destination)), 0);

	// Different item ids retain MineTee's whole-cell swap behavior.
	Source = {7, 5};
	Destination = {8, 9};
	EXPECT_TRUE(MoveCellData(&Source, &Destination, 2));
	EXPECT_EQ(Source.m_ItemId, 8);
	EXPECT_EQ(Source.m_Amount, 9);
	EXPECT_EQ(Destination.m_ItemId, 7);
	EXPECT_EQ(Destination.m_Amount, 5);
}

TEST(MineteeCells, CraftResultInventoryInsertionIsAtomic)
{
	CCellData aInventory[NUM_MT_CELLS_INVENTORY] = {};
	CCellData aCraft[NUM_MT_CELLS_CRAFT] = {};
	CCellData aRecipe[NUM_MT_CELLS_CRAFT - 1] = {};
	aCraft[0] = {7, 2};
	aCraft[NUM_MT_CELLS_CRAFT - 1] = {9, 10};
	aRecipe[0] = {7, 1};

	// A complete output may span an existing stack and empty cells.
	aInventory[0] = {9, 250};
	aInventory[1] = {8, 1};
	ASSERT_TRUE(TakeCraftResultToInventory(aInventory, aCraft, aRecipe));
	EXPECT_EQ(aInventory[0].m_ItemId, 9);
	EXPECT_EQ(aInventory[0].m_Amount, 255);
	EXPECT_EQ(aInventory[1].m_ItemId, 8);
	EXPECT_EQ(aInventory[1].m_Amount, 1);
	EXPECT_EQ(aInventory[2].m_ItemId, 9);
	EXPECT_EQ(aInventory[2].m_Amount, 5);
	EXPECT_EQ(aCraft[0].m_ItemId, 7);
	EXPECT_EQ(aCraft[0].m_Amount, 1);
	EXPECT_EQ(aCraft[NUM_MT_CELLS_CRAFT - 1].m_ItemId, 0);

	// If the complete result does not fit, neither inventory nor ingredients
	// change. This is the full-inventory crafting failure case.
	for(int Cell = 0; Cell < NUM_MT_CELLS_INVENTORY; ++Cell)
		aInventory[Cell] = {(unsigned char)(Cell + 1), 255};
	aCraft[0] = {7, 2};
	aCraft[NUM_MT_CELLS_CRAFT - 1] = {9, 10};
	CCellData aInventoryBefore[NUM_MT_CELLS_INVENTORY];
	CCellData aCraftBefore[NUM_MT_CELLS_CRAFT];
	mem_copy(aInventoryBefore, aInventory, sizeof(aInventoryBefore));
	mem_copy(aCraftBefore, aCraft, sizeof(aCraftBefore));
	EXPECT_FALSE(TakeCraftResultToInventory(aInventory, aCraft, aRecipe));
	EXPECT_EQ(mem_comp(aInventory, aInventoryBefore, sizeof(aInventory)), 0);
	EXPECT_EQ(mem_comp(aCraft, aCraftBefore, sizeof(aCraft)), 0);

	EXPECT_FALSE(TakeCraftResultToInventory(nullptr, aCraft, aRecipe));
	EXPECT_FALSE(TakeCraftResultToInventory(aInventory, nullptr, aRecipe));
	EXPECT_FALSE(TakeCraftResultToInventory(aInventory, aCraft, nullptr));
}

TEST(MineteeHealth, CowFoodTransactionHonoursBothBoundaries)
{
	int Health = 8;
	int Armor = 8;
	EXPECT_TRUE(ApplyHealthAndArmorTransaction(Health, Armor, 2, 1));
	EXPECT_EQ(Health, 10);
	EXPECT_EQ(Armor, 9);

	// If either pool is full, the other pool must not be changed either.
	Health = 10;
	Armor = 4;
	EXPECT_FALSE(ApplyHealthAndArmorTransaction(Health, Armor, 2, 1));
	EXPECT_EQ(Health, 10);
	EXPECT_EQ(Armor, 4);
	Health = 4;
	Armor = 10;
	EXPECT_FALSE(ApplyHealthAndArmorTransaction(Health, Armor, 2, 1));
	EXPECT_EQ(Health, 4);
	EXPECT_EQ(Armor, 10);

	// Large rewards clamp without signed overflow and still update both pools.
	Health = 9;
	Armor = 9;
	EXPECT_TRUE(ApplyHealthAndArmorTransaction(Health, Armor, 0x7fffffff, 0x7fffffff));
	EXPECT_EQ(Health, 10);
	EXPECT_EQ(Armor, 10);
	EXPECT_FALSE(ApplyHealthAndArmorTransaction(Health, Armor, 1, 1));
}
