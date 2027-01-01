/* (c) Alexandre Díaz. See licence.txt in the root of the distribution for more information. */
/* If you are missing that file, acquire a complete release at https://github.com/CytraL/MineTee */
#ifndef GAME_SERVER_CELL_DATA_H
#define GAME_SERVER_CELL_DATA_H

#include <algorithm>
#include <cstdint>

#include <game/generated/protocol.h>

// MineTee's original content has nine weapon ids (0..8). DDNet has six weapon
// sprites, so the two additional hammers use the first two cell ids above the
// legacy block range. The legacy block encoding remains NUM_WEAPONS + blockId;
// block ids 242 and 243 are reserved by these two weapon cells and are rejected
// by IsValidBlockId. This keeps existing saves and old-client cell messages
// unchanged while making every representable cell id unambiguous.
inline constexpr int MT_EXTENDED_WEAPON_CELL_STONE = 248;
inline constexpr int MT_EXTENDED_WEAPON_CELL_IRON = 249;
inline constexpr int MT_ORIGINAL_NUM_WEAPONS = 9;
inline constexpr int MT_ORIGINAL_WEAPON_HAMMER_STONE = 7;
inline constexpr int MT_ORIGINAL_WEAPON_HAMMER_IRON = 8;

inline bool IsExtendedWeaponCell(int ItemId)
{
	return ItemId == MT_EXTENDED_WEAPON_CELL_STONE || ItemId == MT_EXTENDED_WEAPON_CELL_IRON;
}

inline bool IsWeaponCell(int ItemId)
{
	return ItemId > 0 && (ItemId <= NUM_WEAPONS || IsExtendedWeaponCell(ItemId));
}

inline bool IsBlockCell(int ItemId)
{
	if(ItemId <= NUM_WEAPONS || IsExtendedWeaponCell(ItemId))
		return false;
	const int BlockId = ItemId - NUM_WEAPONS;
	return BlockId > 0 && BlockId <= 255 - NUM_WEAPONS;
}

inline bool IsValidBlockId(int BlockId)
{
	return BlockId > 0 && BlockId <= 255 - NUM_WEAPONS && IsBlockCell(NUM_WEAPONS + BlockId);
}

// Translate an internal cell to MineTee's original snapshot/kill-message
// numbering. Ordinary DDNet weapon ids are already in their wire format.
inline int MtWireWeaponFromCell(int ItemId)
{
	if(ItemId == MT_EXTENDED_WEAPON_CELL_STONE)
		return MT_ORIGINAL_WEAPON_HAMMER_STONE;
	if(ItemId == MT_EXTENDED_WEAPON_CELL_IRON)
		return MT_ORIGINAL_WEAPON_HAMMER_IRON;
	if(IsBlockCell(ItemId))
		return ItemId - NUM_WEAPONS + MT_ORIGINAL_NUM_WEAPONS;
	return ItemId;
}

// DDNet prediction, ghosts and HUD arrays have six weapon slots. Extended
// MineTee wire ids use the hammer as their rendering/prediction fallback.
inline int MtPredictionWeaponFromWire(int Weapon)
{
	return Weapon >= 0 && Weapon < NUM_WEAPONS ? Weapon : WEAPON_HAMMER;
}

// MineTee inventory model: every carried block or item lives in one cell.
// Item ids 1 through NUM_WEAPONS are one-based DDNet weapon cells (hammer=1),
// ids above NUM_WEAPONS are block ids from data/blocks.json shifted by
// NUM_WEAPONS, except for the two extended hammer cells above. Cell id 0 means
// "empty".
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

// Select the placement cell on the server using the same rules as the client
// hotbar mirror. Returns a one-based active block, or 0 when placement is not
// possible. Keeping this decision at the mutation site avoids trusting a
// client-provided slot while preserving legacy ActiveBlock fallback.
inline int SelectPlacementCell(const CCellData *pInventory, int Wanted)
{
	if(pInventory == nullptr)
		return 0;
	if(Wanted >= 1 && Wanted <= NUM_MT_CELLS_HOTBAR)
	{
		const CCellData &Cell = pInventory[Wanted - 1];
		return Cell.m_Amount > 0 && IsBlockCell(Cell.m_ItemId) ? Wanted : 0;
	}
	for(int Cell = 0; Cell < NUM_MT_CELLS_HOTBAR; ++Cell)
	{
		if(pInventory[Cell].m_Amount > 0 && IsBlockCell(pInventory[Cell].m_ItemId))
			return Cell + 1;
	}
	return 0;
}

// Match an inventory against one concrete 3x3 recipe. The caller validates
// block ids before using this helper; air cells consume no inventory amount.
inline bool MatchInventoryRecipe(const CCellData *pRecipe, const CCellData *pInventory,
	int NumInventory, int *pCellIdx, int *pCellAmt)
{
	if(pRecipe == nullptr || pInventory == nullptr || pCellIdx == nullptr || pCellAmt == nullptr ||
		NumInventory <= 0 || NumInventory > NUM_MT_CELLS_INVENTORY)
		return false;

	int aRemain[NUM_MT_CELLS_INVENTORY];
	for(int Cell = 0; Cell < NumInventory; ++Cell)
		aRemain[Cell] = pInventory[Cell].m_ItemId == 0 ? 0 : (int)pInventory[Cell].m_Amount;

	for(int GridCell = 0; GridCell < NUM_MT_CELLS_CRAFT - 1; ++GridCell)
	{
		pCellIdx[GridCell] = -1;
		pCellAmt[GridCell] = 0;
	}

	// A stack may feed several recipe positions, but each position must come
	// from one stack. First-fit is not sufficient when requirements have
	// different sizes, so search the small (at most 9 x 27) assignment space.
	// Keep grid order so an already-valid first-fit assignment stays unchanged.
	int aGridOrder[NUM_MT_CELLS_CRAFT - 1];
	int NumConcrete = 0;
	for(int GridCell = 0; GridCell < NUM_MT_CELLS_CRAFT - 1; ++GridCell)
	{
		if(pRecipe[GridCell].m_ItemId != 0)
			aGridOrder[NumConcrete++] = GridCell;
	}
	auto Match = [&](auto &&Self, int Position) -> bool {
		if(Position == NumConcrete)
			return true;
		const int GridCell = aGridOrder[Position];
		const CCellData &Wanted = pRecipe[GridCell];
		for(int Cell = 0; Cell < NumInventory; ++Cell)
		{
			if(pInventory[Cell].m_ItemId != Wanted.m_ItemId || aRemain[Cell] < Wanted.m_Amount)
				continue;
			// Cells with identical remaining capacities are interchangeable for
			// all remaining positions. Trying both only permutes the assignment.
			bool Equivalent = false;
			for(int Previous = 0; Previous < Cell; ++Previous)
			{
				if(pInventory[Previous].m_ItemId == Wanted.m_ItemId &&
					aRemain[Previous] == aRemain[Cell])
				{
					Equivalent = true;
					break;
				}
			}
			if(Equivalent)
				continue;

			aRemain[Cell] -= Wanted.m_Amount;
			pCellIdx[GridCell] = Cell;
			pCellAmt[GridCell] = Wanted.m_Amount;
			if(Self(Self, Position + 1))
				return true;
			aRemain[Cell] += Wanted.m_Amount;
			pCellIdx[GridCell] = -1;
			pCellAmt[GridCell] = 0;
		}
		return false;
	};
	if(Match(Match, 0))
		return true;

	for(int GridCell = 0; GridCell < NUM_MT_CELLS_CRAFT - 1; ++GridCell)
	{
		pCellIdx[GridCell] = -1;
		pCellAmt[GridCell] = 0;
	}
	return false;
}

// Return one of MineTee's original hard-coded weapon recipes. Cell ids 1..6
// retain DDNet's one-based weapon numbering; 248/249 are the non-colliding
// stone/iron hammer cells. Ninja has no output and is deliberately not craftable.
inline bool GetWeaponRecipe(int CellId, CCellData *pRecipe, CCellData *pResult)
{
	static_assert(NUM_WEAPONS == 6, "MineTee weapon recipes require DDNet's six weapons");
	if(pRecipe == nullptr || pResult == nullptr)
		return false;
	for(int Cell = 0; Cell < NUM_MT_CELLS_CRAFT - 1; ++Cell)
		pRecipe[Cell] = {};
	*pResult = {};

	static const CCellData aRecipes[8][NUM_MT_CELLS_CRAFT - 1] = {
		{{4, 1}, {4, 1}, {4, 1}, {0, 0}, {40, 1}, {0, 0}, {0, 0}, {40, 1}, {0, 0}},
		{{212, 4}, {212, 4}, {212, 4}, {0, 0}, {4, 2}, {0, 0}, {4, 2}, {0, 0}, {0, 0}},
		{{212, 8}, {212, 8}, {212, 8}, {0, 0}, {4, 2}, {212, 8}, {4, 2}, {0, 0}, {0, 0}},
		{{212, 4}, {212, 4}, {212, 4}, {212, 4}, {212, 4}, {212, 4}, {31, 2}, {4, 2}, {31, 2}},
		{{213, 4}, {213, 4}, {213, 4}, {0, 0}, {212, 1}, {0, 0}, {212, 1}, {0, 0}, {0, 0}},
		{{0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0}},
		{{1, 2}, {1, 2}, {1, 2}, {0, 0}, {40, 1}, {0, 0}, {0, 0}, {40, 1}, {0, 0}},
		{{212, 1}, {212, 1}, {212, 1}, {0, 0}, {40, 1}, {0, 0}, {0, 0}, {40, 1}, {0, 0}},
	};
	static const unsigned char aAmounts[8] = {255, 200, 150, 25, 15, 0, 255, 255};

	int Row = -1;
	if(CellId >= 1 && CellId <= NUM_WEAPONS)
		Row = CellId - 1;
	else if(CellId == MT_EXTENDED_WEAPON_CELL_STONE)
		Row = 6;
	else if(CellId == MT_EXTENDED_WEAPON_CELL_IRON)
		Row = 7;
	if(Row < 0 || aAmounts[Row] == 0)
		return false;

	for(int Cell = 0; Cell < NUM_MT_CELLS_CRAFT - 1; ++Cell)
	{
		const CCellData &Wanted = aRecipes[Row][Cell];
		if(Wanted.m_ItemId == 0)
			continue;
		if(!IsValidBlockId(Wanted.m_ItemId))
		{
			for(int Clear = 0; Clear < NUM_MT_CELLS_CRAFT - 1; ++Clear)
				pRecipe[Clear] = {};
			return false;
		}
		pRecipe[Cell] = {(unsigned char)(NUM_WEAPONS + Wanted.m_ItemId), Wanted.m_Amount};
	}
	pResult->m_ItemId = (unsigned char)CellId;
	pResult->m_Amount = aAmounts[Row];
	return true;
}

// Match MineTee's portable hard-coded weapon recipes against a 3x3 craft grid.
// On failure both outputs are cleared.
inline bool MatchWeaponRecipe(const CCellData *pCraft, CCellData *pRecipe, CCellData *pResult)
{
	if(pCraft == nullptr || pRecipe == nullptr || pResult == nullptr)
		return false;
	for(int Cell = 0; Cell < NUM_MT_CELLS_CRAFT - 1; ++Cell)
		pRecipe[Cell] = {};
	*pResult = {};

	static const int aCellIds[] = {1, 2, 3, 4, 5, MT_EXTENDED_WEAPON_CELL_STONE, MT_EXTENDED_WEAPON_CELL_IRON};
	for(int CellId : aCellIds)
	{
		CCellData aCandidate[NUM_MT_CELLS_CRAFT - 1];
		CCellData CandidateResult;
		if(!GetWeaponRecipe(CellId, aCandidate, &CandidateResult))
			continue;
		bool Crafted = true;
		for(int Cell = 0; Cell < NUM_MT_CELLS_CRAFT - 1; ++Cell)
		{
			const CCellData &Wanted = aCandidate[Cell];
			if(Wanted.m_ItemId == 0)
			{
				if(pCraft[Cell].m_ItemId != 0 || pCraft[Cell].m_Amount != 0)
				{
					Crafted = false;
					break;
				}
			}
			else if(pCraft[Cell].m_ItemId != Wanted.m_ItemId || pCraft[Cell].m_Amount < Wanted.m_Amount)
			{
				Crafted = false;
				break;
			}
		}
		if(!Crafted)
			continue;
		for(int Cell = 0; Cell < NUM_MT_CELLS_CRAFT - 1; ++Cell)
			pRecipe[Cell] = aCandidate[Cell];
		*pResult = CandidateResult;
		return true;
	}
	return false;
}

#endif // GAME_SERVER_CELL_DATA_H
