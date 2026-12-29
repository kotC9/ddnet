/* (c) Alexandre Díaz. See licence.txt in the root of the distribution for more information. */
/* If you are missing that file, acquire a complete release at https://github.com/CytraL/MineTee */
#ifndef GAME_SERVER_CELL_DATA_H
#define GAME_SERVER_CELL_DATA_H

// MineTee inventory model: every carried block or item lives in one cell.
// Item ids below NUM_WEAPONS are weapons (DDNet weapon numbering; such cells
// stay unused because MineTee's hard-coded weapon recipes are not ported),
// ids NUM_WEAPONS and up are block ids from data/blocks.json shifted by
// NUM_WEAPONS. Cell id 0 means "empty", so weapon ids must stay shifted too.
struct CCellData
{
	unsigned char m_ItemId;
	unsigned char m_Amount;
};

// Cell views sent to the client in Sv_MtCells::m_CellType, same values as the
// MineTee CELLS_* protocol enum.
enum
{
	CELLS_MT_NONE = 0,
	CELLS_MT_CHEST,
	CELLS_MT_INVENTORY,
	CELLS_MT_CRAFT_TABLE,
};

// Cell grid layout used by Sv_MtCells / Cl_MtMoveCell. MineTee indexed its
// grid as 9 fast-bar cells, then 27 inventory cells, then 10 craft cells; the
// DDNet client has no fast bar (its hotbar is the weapon bar), so the same
// 46 slots index inventory first, chest second, craft last.
enum
{
	NUM_MT_CELLS_INVENTORY = 27,
	NUM_MT_CELLS_CHEST = 9,
	NUM_MT_CELLS_CRAFT = 10,
	MT_CELLS_TOTAL = NUM_MT_CELLS_INVENTORY + NUM_MT_CELLS_CHEST + NUM_MT_CELLS_CRAFT,
	MT_CELLS_INVENTORY_BASE = 0,
	MT_CELLS_CHEST_BASE = NUM_MT_CELLS_INVENTORY,
	MT_CELLS_CRAFT_BASE = NUM_MT_CELLS_INVENTORY + NUM_MT_CELLS_CHEST,
};

// The HUD hotbar mirrors the first row of the inventory, MineTee's 9 fast-bar
// cells, pushed to the client in the first cells of Sv_MtCells.
enum
{
	NUM_MT_CELLS_HOTBAR = 9,
};

#endif // GAME_SERVER_CELL_DATA_H
