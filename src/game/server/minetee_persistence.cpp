#include "minetee_persistence.h"

#include <engine/storage.h>

#include <cmath>
#include <limits>
#include <utility>

namespace
{
bool Read(IOHANDLE File, void *pData, unsigned Size)
{
	return io_read(File, pData, Size) == Size;
}

bool Write(IOHANDLE File, const void *pData, unsigned Size)
{
	return io_write(File, pData, Size) == Size;
}

bool ValidTileId(int TileId, unsigned NumTiles)
{
	return TileId >= 0 && (unsigned)TileId < NumTiles;
}

bool ValidChest(const CChest &Chest)
{
	if(Chest.m_NumItems > NUM_MT_CELLS_CHEST_MAX)
		return false;

	// A shorter logical view must not hide a stack which a save would discard.
	for(unsigned Cell = Chest.m_NumItems; Cell < NUM_MT_CELLS_CHEST_MAX; ++Cell)
	{
		if(Chest.m_apItems[Cell].m_ItemId != 0 || Chest.m_apItems[Cell].m_Amount != 0)
			return false;
	}
	return true;
}

// MineTee v1 wrote these native structs directly. The pointer is serialized but
// never dereferenced; its presence still determines the on-disk chest size.
struct CV1ChestDisk
{
	unsigned m_NumItems;
	unsigned char m_aOwnerKey[32];
	void *m_apItems;
};

struct CV1SignDisk
{
	char m_aText[MAX_INPUT_SIZE];
	unsigned char m_aOwnerKey[32];
};

bool ValidChestAliases(const std::map<int, CChest> &rChests,
	const std::map<int, int> &rChestAliases, unsigned NumTiles)
{
	for(const auto &It : rChestAliases)
	{
		const int AliasId = It.first;
		const int CanonicalId = It.second;
		const auto Canonical = rChests.find(CanonicalId);
		if(!ValidTileId(AliasId, NumTiles) || !ValidTileId(CanonicalId, NumTiles) ||
			AliasId == CanonicalId || rChests.count(AliasId) != 0 ||
			Canonical == rChests.end() || Canonical->second.m_NumItems <= NUM_MT_CELLS_CHEST)
		{
			return false;
		}
	}
	return true;
}

void RemoveTemporaryFile(IStorage *pStorage, const char *pFilePath)
{
	if(!pStorage->RemoveFile(pFilePath, IStorage::TYPE_SAVE))
		dbg_msg("minetee", "failed to remove temporary save file '%s'", pFilePath);
}
} // namespace

bool SaveMineteeWorld(IStorage *pStorage, const char *pFilePath,
	const std::map<int, CChest> &rChests, const std::map<int, int> &rChestAliases,
	const std::map<int, CSign> &rSigns, vec2 MapSpawn, unsigned NumTiles)
{
	if(pStorage == nullptr || pFilePath == nullptr || NumTiles == 0 ||
		rChests.size() > std::numeric_limits<unsigned>::max() ||
		rChestAliases.size() > std::numeric_limits<unsigned>::max() ||
		rSigns.size() > std::numeric_limits<unsigned>::max())
	{
		return false;
	}
	for(const auto &It : rChests)
	{
		if(!ValidTileId(It.first, NumTiles) || !ValidChest(It.second))
			return false;
	}
	for(const auto &It : rSigns)
	{
		if(!ValidTileId(It.first, NumTiles))
			return false;
	}
	if(!ValidChestAliases(rChests, rChestAliases, NumTiles))
		return false;

	bool Extended = !rChestAliases.empty();
	for(const auto &It : rChests)
		Extended = Extended || It.second.m_NumItems > NUM_MT_CELLS_CHEST;
	const short Version = Extended ? MINETEE_SAVE_VERSION_EXTENDED : MINETEE_SAVE_VERSION;
	const unsigned ItemCount = Extended ? 4 : 3; // chests, [aliases], signs, and world spawn

	char aTempPath[IO_MAX_PATH_LENGTH];
	IStorage::FormatTmpPath(aTempPath, sizeof(aTempPath), pFilePath);
	IOHANDLE File = pStorage->OpenFile(aTempPath, IOFLAG_WRITE, IStorage::TYPE_SAVE);
	if(File == nullptr)
		return false;

	bool Success = Write(File, &Version, sizeof(Version)) &&
			       Write(File, &ItemCount, sizeof(ItemCount));

	unsigned ItemType = TYPE_CHESTS;
	unsigned NumRegs = (unsigned)rChests.size();
	Success = Success && Write(File, &ItemType, sizeof(ItemType)) &&
			  Write(File, &NumRegs, sizeof(NumRegs));
	for(auto It = rChests.begin(); Success && It != rChests.end(); ++It)
	{
		const int ChestId = It->first;
		const CChest &Chest = It->second;
		NumRegs = Chest.m_NumItems;
		Success = Write(File, &ChestId, sizeof(ChestId)) &&
				  Write(File, &NumRegs, sizeof(NumRegs)) &&
				  Write(File, Chest.m_aOwner, sizeof(Chest.m_aOwner)) &&
				  Write(File, Chest.m_apItems, NumRegs * (unsigned)sizeof(CCellData));
	}

	if(Extended)
	{
		ItemType = TYPE_CHEST_ALIASES;
		NumRegs = (unsigned)rChestAliases.size();
		Success = Success && Write(File, &ItemType, sizeof(ItemType)) &&
				  Write(File, &NumRegs, sizeof(NumRegs));
		for(auto It = rChestAliases.begin(); Success && It != rChestAliases.end(); ++It)
		{
			const int AliasId = It->first;
			const int CanonicalId = It->second;
			Success = Write(File, &AliasId, sizeof(AliasId)) &&
					  Write(File, &CanonicalId, sizeof(CanonicalId));
		}
	}

	if(Success)
	{
		ItemType = TYPE_SIGNS;
		NumRegs = (unsigned)rSigns.size();
		Success = Write(File, &ItemType, sizeof(ItemType)) &&
				  Write(File, &NumRegs, sizeof(NumRegs));
	}
	for(auto It = rSigns.begin(); Success && It != rSigns.end(); ++It)
	{
		const int SignId = It->first;
		const CSign &Sign = It->second;
		Success = Write(File, &SignId, sizeof(SignId)) &&
				  Write(File, Sign.m_aText, sizeof(Sign.m_aText)) &&
				  Write(File, Sign.m_aOwner, sizeof(Sign.m_aOwner));
	}

	if(Success)
	{
		ItemType = TYPE_MAP_SPAWN;
		NumRegs = 1;
		Success = Write(File, &ItemType, sizeof(ItemType)) &&
				  Write(File, &NumRegs, sizeof(NumRegs)) &&
				  Write(File, &MapSpawn, sizeof(MapSpawn));
	}

	if(Success && io_sync(File) != 0)
		Success = false;
	if(io_close(File) != 0)
		Success = false;
	if(!Success)
	{
		RemoveTemporaryFile(pStorage, aTempPath);
		return false;
	}
	if(!pStorage->RenameFile(aTempPath, pFilePath, IStorage::TYPE_SAVE))
	{
		RemoveTemporaryFile(pStorage, aTempPath);
		return false;
	}
	return true;
}

bool LoadMineteeWorld(IStorage *pStorage, const char *pFilePath, unsigned NumTiles, CMineteeWorldData *pWorldData)
{
	if(pStorage == nullptr || pFilePath == nullptr || pWorldData == nullptr || NumTiles == 0)
		return false;

	IOHANDLE File = pStorage->OpenFile(pFilePath, IOFLAG_READ, IStorage::TYPE_SAVE);
	if(File == nullptr)
		return false;

	CMineteeWorldData Loaded;
	short Version = 0;
	bool Success = Read(File, &Version, sizeof(Version));
	if(Success && Version != 1 && Version != MINETEE_SAVE_VERSION && Version != MINETEE_SAVE_VERSION_EXTENDED)
	{
		dbg_msg("minetee", "'%s' uses unsupported save version %d (expected 1, %d or %d); world data ignored",
			pFilePath, Version, MINETEE_SAVE_VERSION, MINETEE_SAVE_VERSION_EXTENDED);
		Success = false;
	}

	unsigned ItemCount = 0;
	const unsigned ExpectedItemCount = Version == MINETEE_SAVE_VERSION_EXTENDED ? 4 : 3;
	if(Success)
		Success = Read(File, &ItemCount, sizeof(ItemCount)) && ItemCount == ExpectedItemCount;

	bool SeenChests = false;
	bool SeenChestAliases = false;
	bool SeenSigns = false;
	bool SeenSpawn = false;
	for(unsigned Chunk = 0; Success && Chunk < ItemCount; ++Chunk)
	{
		unsigned ItemType = 0;
		unsigned NumRegs = 0;
		if(!Read(File, &ItemType, sizeof(ItemType)) ||
			!Read(File, &NumRegs, sizeof(NumRegs)) || NumRegs > NumTiles)
		{
			Success = false;
			break;
		}

		if(ItemType == TYPE_CHESTS)
		{
			if(SeenChests)
			{
				Success = false;
				break;
			}
			SeenChests = true;
			const unsigned MaxItems = Version == MINETEE_SAVE_VERSION_EXTENDED ?
										  NUM_MT_CELLS_CHEST_MAX :
										  NUM_MT_CELLS_CHEST;
			for(unsigned Index = 0; Index < NumRegs; ++Index)
			{
				int ChestId = 0;
				CChest Chest;
				if(Version == 1)
				{
					CV1ChestDisk StoredChest = {};
					if(!Read(File, &ChestId, sizeof(ChestId)) ||
						!Read(File, &StoredChest, sizeof(StoredChest)) ||
						StoredChest.m_NumItems > NUM_MT_CELLS_CHEST_MAX ||
						!ValidTileId(ChestId, NumTiles))
					{
						Success = false;
						break;
					}
					Chest.m_NumItems = StoredChest.m_NumItems;
					// RSA owner keys have no account-backed string identity in this
					// port. Keep the world data, but do not invent an owner.
				}
				else
				{
					char aOwner[MINETEE_IDENT_SIZE] = {0};
					if(!Read(File, &ChestId, sizeof(ChestId)) ||
						!Read(File, &Chest.m_NumItems, sizeof(Chest.m_NumItems)) ||
						!Read(File, aOwner, sizeof(aOwner)) ||
						Chest.m_NumItems > MaxItems || !ValidTileId(ChestId, NumTiles) ||
						!mem_has_null(aOwner, sizeof(aOwner)))
					{
						Success = false;
						break;
					}
					str_copy(Chest.m_aOwner, aOwner, sizeof(Chest.m_aOwner));
				}
				if(!Read(File, Chest.m_apItems, Chest.m_NumItems * (unsigned)sizeof(CCellData)))
				{
					Success = false;
					break;
				}
				if(Version == 1)
				{
					for(unsigned Cell = 0; Cell < Chest.m_NumItems; ++Cell)
					{
						CCellData &Item = Chest.m_apItems[Cell];
						const int OriginalId = Item.m_ItemId;
						if(OriginalId == 0)
							continue;
						if(OriginalId <= MT_ORIGINAL_WEAPON_HAMMER_IRON)
						{
							if(OriginalId == MT_ORIGINAL_WEAPON_HAMMER_STONE)
								Item.m_ItemId = MT_EXTENDED_WEAPON_CELL_STONE;
							else if(OriginalId == MT_ORIGINAL_WEAPON_HAMMER_IRON)
								Item.m_ItemId = MT_EXTENDED_WEAPON_CELL_IRON;
						}
						else
						{
							// Original block cells are 9 + blockId, while the port uses
							// NUM_WEAPONS + blockId. Block id zero is not representable,
							// and original block ids 242/243 collide with the extended
							// hammer cells after the three-id shift.
							const int MigratedId = OriginalId - (MT_ORIGINAL_NUM_WEAPONS - NUM_WEAPONS);
							if(OriginalId <= MT_ORIGINAL_NUM_WEAPONS || !IsBlockCell(MigratedId))
							{
								Success = false;
								break;
							}
							Item.m_ItemId = (unsigned char)MigratedId;
						}
					}
					if(!Success)
						break;
				}
				if(!Loaded.m_Chests.emplace(ChestId, Chest).second)
				{
					Success = false;
					break;
				}
			}
		}
		else if(ItemType == TYPE_CHEST_ALIASES)
		{
			if(Version != MINETEE_SAVE_VERSION_EXTENDED || SeenChestAliases)
			{
				Success = false;
				break;
			}
			SeenChestAliases = true;
			for(unsigned Index = 0; Index < NumRegs; ++Index)
			{
				int AliasId = 0;
				int CanonicalId = 0;
				if(!Read(File, &AliasId, sizeof(AliasId)) ||
					!Read(File, &CanonicalId, sizeof(CanonicalId)) ||
					!ValidTileId(AliasId, NumTiles) || !ValidTileId(CanonicalId, NumTiles) ||
					AliasId == CanonicalId ||
					!Loaded.m_ChestAliases.emplace(AliasId, CanonicalId).second)
				{
					Success = false;
					break;
				}
			}
		}
		else if(ItemType == TYPE_SIGNS)
		{
			if(SeenSigns)
			{
				Success = false;
				break;
			}
			SeenSigns = true;
			for(unsigned Index = 0; Index < NumRegs; ++Index)
			{
				int SignId = 0;
				CSign Sign;
				if(Version == 1)
				{
					CV1SignDisk StoredSign = {};
					if(!Read(File, &SignId, sizeof(SignId)) ||
						!Read(File, &StoredSign, sizeof(StoredSign)) ||
						!ValidTileId(SignId, NumTiles) ||
						!mem_has_null(StoredSign.m_aText, sizeof(StoredSign.m_aText)))
					{
						Success = false;
						break;
					}
					mem_copy(Sign.m_aText, StoredSign.m_aText, sizeof(Sign.m_aText));
				}
				else
				{
					if(!Read(File, &SignId, sizeof(SignId)) ||
						!Read(File, Sign.m_aText, sizeof(Sign.m_aText)) ||
						!Read(File, Sign.m_aOwner, sizeof(Sign.m_aOwner)) ||
						!ValidTileId(SignId, NumTiles) ||
						!mem_has_null(Sign.m_aText, sizeof(Sign.m_aText)) ||
						!mem_has_null(Sign.m_aOwner, sizeof(Sign.m_aOwner)))
					{
						Success = false;
						break;
					}
				}
				if(!Loaded.m_Signs.emplace(SignId, Sign).second)
				{
					Success = false;
					break;
				}
			}
		}
		else if(ItemType == TYPE_MAP_SPAWN)
		{
			vec2 MapSpawn;
			if(SeenSpawn || NumRegs != 1 || !Read(File, &MapSpawn, sizeof(MapSpawn)) ||
				!std::isfinite(MapSpawn.x) || !std::isfinite(MapSpawn.y))
			{
				Success = false;
				break;
			}
			SeenSpawn = true;
			Loaded.m_MapSpawn = MapSpawn;
		}
		else
		{
			// Unknown records have no safe way to be skipped without their layout.
			Success = false;
			break;
		}
		if(!Success)
			break;
	}

	// A current file always contains exactly its three (v1/v2) or four (v3)
	// chunks. Requiring them prevents a truncated/partial file from clearing
	// valid world state.
	if(Success)
	{
		Success = SeenChests && SeenSigns && SeenSpawn &&
				  (Version == MINETEE_SAVE_VERSION_EXTENDED ? SeenChestAliases : !SeenChestAliases);
	}
	if(Success && !ValidChestAliases(Loaded.m_Chests, Loaded.m_ChestAliases, NumTiles))
		Success = false;
	if(Success)
	{
		char ExtraByte;
		Success = io_read(File, &ExtraByte, 1) == 0 && io_error(File) == 0;
	}
	if(io_close(File) != 0)
		Success = false;
	if(!Success)
		return false;

	*pWorldData = std::move(Loaded);
	return true;
}

bool MineteeAutoSaveDue(int64_t Now, int64_t LastSave, int Seconds)
{
	if(Seconds <= 0 || Now < LastSave)
		return false;

	const uint64_t Frequency = (uint64_t)time_freq();
	const uint64_t IntervalSeconds = (uint64_t)Seconds;
	if(Frequency == 0 || IntervalSeconds > std::numeric_limits<uint64_t>::max() / Frequency)
		return false;
	const uint64_t Elapsed = (uint64_t)Now - (uint64_t)LastSave;
	return Elapsed >= IntervalSeconds * Frequency;
}
