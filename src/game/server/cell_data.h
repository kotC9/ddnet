/* (c) Alexandre Díaz. See licence.txt in the root of the distribution for more information. */
/* If you are missing that file, acquire a complete release at https://github.com/CytraL/MineTee */
#ifndef GAME_SERVER_CELL_DATA_H
#define GAME_SERVER_CELL_DATA_H

#include <algorithm>
#include <cstdint>

#include <game/generated/protocol.h>

// MineTee inventory model: every carried block or item lives in one cell.
// Item ids 1 through NUM_WEAPONS are one-based DDNet weapon cells (hammer=1),
// ids above NUM_WEAPONS are block ids from data/blocks.json shifted by
// NUM_WEAPONS. Cell id 0 means "empty".
struct CCellData
{
	unsigned char m_ItemId;
	unsigned char m_Amount;
};

// Add a complete stack to a cell array. The capacity check is done before any
// mutation, and a stack may span several existing or empty cells (255 each).
// false means that no cell was changed.
inline bool AddCellsToInventory(CCellData *pCells, int NumCells, int ItemId, int Amount)
{
	if(pCells == nullptr || NumCells <= 0 || ItemId <= 0 || ItemId > 255 || Amount <= 0)
		return false;

	int64_t Capacity = 0;
	for(int Cell = 0; Cell < NumCells; ++Cell)
	{
		if(pCells[Cell].m_ItemId == 0)
			Capacity += 255;
		else if(pCells[Cell].m_ItemId == ItemId)
			Capacity += 255 - (int)pCells[Cell].m_Amount;
	}
	if((int64_t)Amount > Capacity)
		return false;

	int Remaining = Amount;
	for(int Cell = 0; Cell < NumCells && Remaining > 0; ++Cell)
	{
		if(pCells[Cell].m_ItemId != ItemId)
			continue;
		const int Space = 255 - (int)pCells[Cell].m_Amount;
		const int Take = Remaining < Space ? Remaining : Space;
		pCells[Cell].m_Amount = (unsigned char)((int)pCells[Cell].m_Amount + Take);
		Remaining -= Take;
	}
	for(int Cell = 0; Cell < NumCells && Remaining > 0; ++Cell)
	{
		if(pCells[Cell].m_ItemId != 0)
			continue;
		const int Take = Remaining < 255 ? Remaining : 255;
		pCells[Cell].m_ItemId = (unsigned char)ItemId;
		pCells[Cell].m_Amount = (unsigned char)Take;
		Remaining -= Take;
	}
	return Remaining == 0;
}

// Cell views sent to the client in Sv_MtCells::m_CellType, same values as the
// MineTee CELLS_* protocol enum.
enum
{
	CELLS_MT_NONE = 0,
	CELLS_MT_CHEST,
	CELLS_MT_INVENTORY,
	CELLS_MT_CRAFT_TABLE,
};

// Cell grid layout used by the legacy Sv_MtCells / Cl_MtMoveCell messages.
// MineTee indexed its grid as 9 fast-bar cells, then 27 inventory cells, then
// 10 craft cells; the DDNet client has no fast bar (its hotbar is the weapon
// bar), so the same 46 slots index inventory first, chest second, craft last.
// NUM_MT_CELLS_CHEST is the legacy wire/v2-save width, not the storage limit of
// a merged chest. Extended chest messages use NUM_MT_CELLS_CHEST_MAX separately.
enum
{
	NUM_MT_CELLS_INVENTORY = 27,
	NUM_MT_CELLS_CHEST = 9,
	NUM_MT_CELLS_CHEST_MAX = 36,
	NUM_MT_CELLS_CRAFT = 10,
	MT_CELLS_TOTAL = NUM_MT_CELLS_INVENTORY + NUM_MT_CELLS_CHEST + NUM_MT_CELLS_CRAFT,
	MT_CELLS_TOTAL_EXTENDED = NUM_MT_CELLS_INVENTORY + NUM_MT_CELLS_CHEST_MAX + NUM_MT_CELLS_CRAFT,
	MT_CELLS_INVENTORY_BASE = 0,
	MT_CELLS_CHEST_BASE = NUM_MT_CELLS_INVENTORY,
	MT_CELLS_CRAFT_BASE = NUM_MT_CELLS_INVENTORY + NUM_MT_CELLS_CHEST,
	MT_CELLS_CRAFT_BASE_EXTENDED = NUM_MT_CELLS_INVENTORY + NUM_MT_CELLS_CHEST_MAX,
};

// Translate between the legacy 46-slot wire grid and the internal/extended
// grid. Extended chest cells have no legacy representation and return -1.
// The caller handles To == -1 (throw to the ground) before translating it.
inline int MtCellIndexToExtended(int LegacyIndex)
{
	if(LegacyIndex < 0 || LegacyIndex >= MT_CELLS_TOTAL)
		return -1;
	if(LegacyIndex < MT_CELLS_CRAFT_BASE)
		return LegacyIndex;
	return MT_CELLS_CRAFT_BASE_EXTENDED + LegacyIndex - MT_CELLS_CRAFT_BASE;
}

inline int MtCellIndexToLegacy(int ExtendedIndex)
{
	if(ExtendedIndex < 0 || ExtendedIndex >= MT_CELLS_TOTAL_EXTENDED)
		return -1;
	if(ExtendedIndex < MT_CELLS_CHEST_BASE)
		return ExtendedIndex;
	if(ExtendedIndex < MT_CELLS_CRAFT_BASE_EXTENDED)
	{
		const int ChestIndex = ExtendedIndex - MT_CELLS_CHEST_BASE;
		return ChestIndex < NUM_MT_CELLS_CHEST ? MT_CELLS_CHEST_BASE + ChestIndex : -1;
	}
	return MT_CELLS_CRAFT_BASE + ExtendedIndex - MT_CELLS_CRAFT_BASE_EXTENDED;
}

// Apply one ordinary cell move to two cells, or remove part of a cell when
// pToCell is null (throw to the ground). Validation is completed before any
// mutation. A null destination does not create the drop itself; the server
// creates that entity before committing the simulated removal.
inline bool MoveCellData(CCellData *pFromCell, CCellData *pToCell, int Quantity)
{
	if(pFromCell == nullptr || pFromCell == pToCell || Quantity <= 0 ||
		pFromCell->m_ItemId == 0 || pFromCell->m_Amount == 0 || Quantity > pFromCell->m_Amount)
		return false;

	if(pToCell == nullptr)
	{
		pFromCell->m_Amount = (unsigned char)(pFromCell->m_Amount - Quantity);
		if(pFromCell->m_Amount == 0)
			pFromCell->m_ItemId = 0;
		return true;
	}

	if(pToCell->m_ItemId == 0)
	{
		pToCell->m_ItemId = pFromCell->m_ItemId;
		pToCell->m_Amount = (unsigned char)Quantity;
	}
	else if(pToCell->m_ItemId == pFromCell->m_ItemId)
	{
		const int Space = 255 - (int)pToCell->m_Amount;
		const int Moved = std::min(Quantity, Space);
		if(Moved <= 0)
			return false;
		pToCell->m_Amount = (unsigned char)(pToCell->m_Amount + Moved);
		pFromCell->m_Amount = (unsigned char)(pFromCell->m_Amount - Moved);
		if(pFromCell->m_Amount == 0)
			pFromCell->m_ItemId = 0;
		return true;
	}
	else
	{
		// MineTee swapped the two cells whole when the ids differ.
		const CCellData Temp = *pToCell;
		*pToCell = *pFromCell;
		*pFromCell = Temp;
		return true;
	}

	pFromCell->m_Amount = (unsigned char)(pFromCell->m_Amount - Quantity);
	if(pFromCell->m_Amount == 0)
		pFromCell->m_ItemId = 0;
	return true;
}

// Consume one matched recipe and remove its complete output cell. Validation is
// completed before the grid is changed, so a stale or malformed recipe cannot
// partially consume ingredients. Air recipe cells must match empty grid cells.
inline bool TakeCraftResult(CCellData *pCraft, const CCellData *pRecipe)
{
	if(pCraft == nullptr || pRecipe == nullptr)
		return false;
	const int ResultCell = NUM_MT_CELLS_CRAFT - 1;
	if(pCraft[ResultCell].m_ItemId == 0 || pCraft[ResultCell].m_Amount == 0)
		return false;

	bool HasIngredient = false;
	for(int Cell = 0; Cell < ResultCell; ++Cell)
	{
		const CCellData &Wanted = pRecipe[Cell];
		if(Wanted.m_ItemId == 0)
		{
			if(Wanted.m_Amount != 0 || pCraft[Cell].m_ItemId != 0 || pCraft[Cell].m_Amount != 0)
				return false;
			continue;
		}
		if(Wanted.m_Amount == 0 || pCraft[Cell].m_ItemId != Wanted.m_ItemId ||
			pCraft[Cell].m_Amount < Wanted.m_Amount)
			return false;
		HasIngredient = true;
	}
	if(!HasIngredient)
		return false;

	CCellData aCraft[NUM_MT_CELLS_CRAFT];
	for(int Cell = 0; Cell < NUM_MT_CELLS_CRAFT; ++Cell)
		aCraft[Cell] = pCraft[Cell];
	for(int Cell = 0; Cell < ResultCell; ++Cell)
	{
		if(pRecipe[Cell].m_ItemId == 0)
			continue;
		aCraft[Cell].m_Amount = (unsigned char)(aCraft[Cell].m_Amount - pRecipe[Cell].m_Amount);
		if(aCraft[Cell].m_Amount == 0)
			aCraft[Cell].m_ItemId = 0;
	}
	aCraft[ResultCell] = {};
	for(int Cell = 0; Cell < NUM_MT_CELLS_CRAFT; ++Cell)
		pCraft[Cell] = aCraft[Cell];
	return true;
}

// Take a complete craft result into inventory as one transaction. Both the
// recipe consumption and the complete output insertion are simulated first;
// failure leaves the inventory and craft grid byte-for-byte unchanged.
inline bool TakeCraftResultToInventory(CCellData *pInventory, CCellData *pCraft, const CCellData *pRecipe)
{
	if(pInventory == nullptr || pCraft == nullptr || pRecipe == nullptr)
		return false;
	const int ResultCell = NUM_MT_CELLS_CRAFT - 1;
	const int ItemId = pCraft[ResultCell].m_ItemId;
	const int Amount = pCraft[ResultCell].m_Amount;

	CCellData aInventory[NUM_MT_CELLS_INVENTORY];
	CCellData aCraft[NUM_MT_CELLS_CRAFT];
	for(int Cell = 0; Cell < NUM_MT_CELLS_INVENTORY; ++Cell)
		aInventory[Cell] = pInventory[Cell];
	for(int Cell = 0; Cell < NUM_MT_CELLS_CRAFT; ++Cell)
		aCraft[Cell] = pCraft[Cell];
	if(!TakeCraftResult(aCraft, pRecipe) ||
		!AddCellsToInventory(aInventory, NUM_MT_CELLS_INVENTORY, ItemId, Amount))
		return false;

	for(int Cell = 0; Cell < NUM_MT_CELLS_INVENTORY; ++Cell)
		pInventory[Cell] = aInventory[Cell];
	for(int Cell = 0; Cell < NUM_MT_CELLS_CRAFT; ++Cell)
		pCraft[Cell] = aCraft[Cell];
	return true;
}

// The HUD hotbar mirrors the first row of the inventory, MineTee's 9 fast-bar
// cells, pushed to the client in the first cells of Sv_MtCells.
enum
{
	NUM_MT_CELLS_HOTBAR = 9,
};

// Match MineTee's portable hard-coded weapon recipes against a 3x3 craft grid.
// The table uses DDNet's six weapon rows; original stone/iron hammer rows have
// no DDNet weapon representation and ninja deliberately has no output. Block
// ingredient ids are shifted by NUM_WEAPONS, while output ids are one-based
// weapon cells. On failure both outputs are cleared.
inline bool MatchWeaponRecipe(const CCellData *pCraft, CCellData *pRecipe, CCellData *pResult)
{
	static_assert(NUM_WEAPONS == 6, "MineTee weapon recipes require DDNet's six weapons");
	if(pCraft == nullptr || pRecipe == nullptr || pResult == nullptr)
		return false;

	static const CCellData aRecipes[NUM_WEAPONS][NUM_MT_CELLS_CRAFT - 1] = {
		{{4, 1}, {4, 1}, {4, 1}, {0, 0}, {40, 1}, {0, 0}, {0, 0}, {40, 1}, {0, 0}},
		{{212, 4}, {212, 4}, {212, 4}, {0, 0}, {4, 2}, {0, 0}, {4, 2}, {0, 0}, {0, 0}},
		{{212, 8}, {212, 8}, {212, 8}, {0, 0}, {4, 2}, {212, 8}, {4, 2}, {0, 0}, {0, 0}},
		{{212, 4}, {212, 4}, {212, 4}, {212, 4}, {212, 4}, {212, 4}, {31, 2}, {4, 2}, {31, 2}},
		{{213, 4}, {213, 4}, {213, 4}, {0, 0}, {212, 1}, {0, 0}, {212, 1}, {0, 0}, {0, 0}},
		{{0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0}},
	};
	static const unsigned char aAmounts[NUM_WEAPONS] = {255, 200, 150, 25, 15, 0};

	for(int Cell = 0; Cell < NUM_MT_CELLS_CRAFT - 1; ++Cell)
		pRecipe[Cell] = {};
	*pResult = {};
	for(int Weapon = WEAPON_HAMMER; Weapon < NUM_WEAPONS; ++Weapon)
	{
		if(aAmounts[Weapon] == 0)
			continue;

		CCellData aCandidate[NUM_MT_CELLS_CRAFT - 1] = {};
		bool Crafted = true;
		for(int Cell = 0; Cell < NUM_MT_CELLS_CRAFT - 1; ++Cell)
		{
			const CCellData &Wanted = aRecipes[Weapon][Cell];
			if(Wanted.m_ItemId == 0)
			{
				if(pCraft[Cell].m_ItemId != 0 || pCraft[Cell].m_Amount != 0)
				{
					Crafted = false;
					break;
				}
				continue;
			}

			const int ItemId = NUM_WEAPONS + Wanted.m_ItemId;
			if(ItemId > 255 || pCraft[Cell].m_ItemId != ItemId || pCraft[Cell].m_Amount < Wanted.m_Amount)
			{
				Crafted = false;
				break;
			}
			aCandidate[Cell] = {(unsigned char)ItemId, Wanted.m_Amount};
		}
		if(!Crafted)
			continue;

		for(int Cell = 0; Cell < NUM_MT_CELLS_CRAFT - 1; ++Cell)
			pRecipe[Cell] = aCandidate[Cell];
		pResult->m_ItemId = (unsigned char)(Weapon + 1);
		pResult->m_Amount = aAmounts[Weapon];
		return true;
	}
	return false;
}

#endif // GAME_SERVER_CELL_DATA_H
