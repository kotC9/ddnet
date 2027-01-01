/* (c) Alexandre Díaz. See licence.txt in the root of the distribution for more information. */
/* If you are missing that file, acquire a complete release at https://github.com/CytraL/MineTee */
#ifndef GAME_SERVER_MINETEE_PERSISTENCE_H
#define GAME_SERVER_MINETEE_PERSISTENCE_H

#include <base/system.h>
#include <base/vmath.h>

#include <engine/shared/protocol.h>
#include <game/server/cell_data.h>

#include <map>

class IStorage;

// Chunk types inside worlds/<map>/minetee.dat, see SaveData / LoadData. Version 1
// stores native legacy chest/sign structs and is migrated on the next save.
// Version 2 replaced the MineTee 0.7 RSA client key ownership (32 bytes) with
// the 64 byte auth / address identity string.
// Version 3 adds logical chest capacities above the legacy nine cells and a
// separate merged-chest alias table. Version 2 remains the on-disk format for
// saves whose chests all fit in the legacy layout.
enum
{
	TYPE_CHESTS = 1,
	TYPE_SIGNS,
	TYPE_MAP_SPAWN,
	TYPE_CHEST_ALIASES,
	MINETEE_SAVE_VERSION = 2,
	MINETEE_SAVE_VERSION_EXTENDED = 3,
	MINETEE_IDENT_SIZE = 64,
};

class CChest
{
public:
	// The first m_NumItems cells are logical contents. The remaining cells are
	// zeroed and are never serialized. Nine cells is the legacy v2/wire layout;
	// normal MineTee chests use 18 and merged chests use 36.
	CCellData m_apItems[NUM_MT_CELLS_CHEST_MAX] = {};
	unsigned m_NumItems = NUM_MT_CELLS_CHEST;
	char m_aOwner[MINETEE_IDENT_SIZE] = {0};

	void Clear()
	{
		mem_zero(m_apItems, sizeof(m_apItems));
		m_NumItems = NUM_MT_CELLS_CHEST;
		m_aOwner[0] = '\0';
	}
};

class CSign
{
public:
	char m_aText[MAX_INPUT_SIZE] = {0};
	char m_aOwner[MINETEE_IDENT_SIZE] = {0};
};

// Fully parsed world data. LoadMineteeWorld does not modify this structure when
// the input file is missing, unsupported, damaged, or truncated.
struct CMineteeWorldData
{
	// Canonical chest records only. m_ChestAliases maps a merged chest's other
	// tile ids to the tile id of its canonical record.
	std::map<int, CChest> m_Chests;
	std::map<int, int> m_ChestAliases;
	std::map<int, CSign> m_Signs;
	vec2 m_MapSpawn = vec2(0.0f, 0.0f);
};

// Save the world-data format. Version 2 is retained when every chest has at
// most nine cells and there are no aliases; larger chests or aliases use v3.
// The parent directory of pFilePath must already exist. The existing file is
// replaced atomically only after a complete write.
bool SaveMineteeWorld(IStorage *pStorage, const char *pFilePath,
	const std::map<int, CChest> &rChests, const std::map<int, int> &rChestAliases,
	const std::map<int, CSign> &rSigns, vec2 MapSpawn, unsigned NumTiles);

// Read and validate a v1, v2 or v3 world-data file. V1 owner keys are discarded
// because they cannot be mapped to account identities; cells, signs and spawn migrate.
// On success, pWorldData receives
// the complete parsed world; on failure it is left unchanged.
bool LoadMineteeWorld(IStorage *pStorage, const char *pFilePath, unsigned NumTiles, CMineteeWorldData *pWorldData);

// Whether an autosave is due. Seconds <= 0 disables autosave.
bool MineteeAutoSaveDue(int64_t Now, int64_t LastSave, int Seconds);

#endif // GAME_SERVER_MINETEE_PERSISTENCE_H
