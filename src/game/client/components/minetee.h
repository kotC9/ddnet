/* (c) Alexandre Díaz. See licence.txt in the root of the distribution for more information. */
/* If you are missing that file, acquire a complete release at https://github.com/CytraL/MineTee */
#ifndef GAME_CLIENT_COMPONENTS_MINETEE_H
#define GAME_CLIENT_COMPONENTS_MINETEE_H

#include <base/vmath.h>
#include <game/client/component.h>
#include <game/client/ui.h>
#include <game/server/cell_data.h>

// MineTee port of the client side of the block game: right-click block
// placement, the active_block (use) and open_inventory keys, and the modal
// cells window (inventory / chest / craft table) ported from MineTee's
// CModalCell. The HUD hotbar itself lives in CHud, fed by the same Sv_MtCells.
class CMinetee : public CComponent
{
	// Mirror of the whole server cell grid by global index (inventory, then
	// chest, then craft), so the window can show and drag zones that the open
	// view alone does not carry, e.g. the inventory rows under a chest. The
	// m_Open=0 inventory feeds keep the inventory rows fresh while a chest or
	// craft table window is open.
	unsigned char m_aCellItems[MT_CELLS_TOTAL_EXTENDED];
	unsigned char m_aCellAmounts[MT_CELLS_TOTAL_EXTENDED];
	// Number of logical cells in the open chest and whether the server has
	// supplied the extended chest view. Legacy messages are translated into
	// this extended internal grid, so the old 46-slot wire layout stays intact.
	int m_NumChestCells;
	bool m_ExtendedCells;
	// The inventory mirror has been fed at least once, placement checks it
	bool m_CellsValid;

	// Open cells window as the server last told us, CELLS_MT_NONE when closed.
	int m_WindowType;

	// Modal window state ported from MineTee's CModalCell. The cursor is
	// screen centered like CEmoticon's, because DDNet locks it to the tee at
	// the middle of the screen while in game.
	vec2 m_SelectorMouse;
	// Click latch: set when a window mouse press arrives, cleared once the
	// window render pass has looked at it, fast clicks are not lost
	bool m_MousePressed;
	int m_MousePressedKey;
	// Global grid index of the stack held by the cursor, -1 when none
	int m_SelectedCell;
	int m_SelectedQty;

	static void ConActiveBlock(IConsole::IResult *pResult, void *pUserData);
	static void ConOpenInventory(IConsole::IResult *pResult, void *pUserData);

	// Selected placement slot holding a block item, -1 when none.
	int FirstBlockSlot() const;
	// Replays the server's placement ray client-side and asks to place there.
	void PlaceBlock();
	void UseBlock();
	void ToggleInventory();
	void SendInput(int PutBlock, int WantedX, int WantedY, int UseBlock, int OpenInventory, int ActiveBlock);
	// Cell drag-and-drop, Cl_MtMoveCell; To == -1 throws to the ground
	bool SendMoveCell(int From, int To, int Qty);
	void DoMoveCell(int From, int To, int Qty);
	void CloseWindow();

	// Window drawing. Mouse is the absolute cursor position on the UI screen,
	// one cell = 40 UI units, like MineTee's 30 px cells on its 800x600 screen.
	void RenderBackground(const CUIRect &Screen, CUIRect *pBody, CUIRect *pPanel);
	void RenderCellZone(const CUIRect &Zone, int BaseIndex, int NumRows, int NumCols, const vec2 &Mouse);
	void RenderCellButton(CUIRect Button, int Index, const vec2 &Mouse);
	void DrawCellIcon(float X, float Y, float Size, int ItemID);
	void DrawCellAmount(float X, float Y, int Index);
	void DrawToolTipItemName(int ItemID, const vec2 &Mouse);

public:
	CMinetee();
	virtual int Sizeof() const override { return sizeof(*this); }
	int CellItem(int Index) const { return Index >= 0 && Index < MT_CELLS_TOTAL_EXTENDED ? m_aCellItems[Index] : 0; }

	virtual void OnConsoleInit() override;
	virtual void OnReset() override;
	virtual void OnMessage(int MsgType, void *pRawMsg) override;
	virtual void OnRender() override;
	virtual bool OnCursorMove(float x, float y, IInput::ECursorType CursorType) override;
	virtual bool OnInput(const IInput::CEvent &Event) override;
};

#endif
