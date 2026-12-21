/* (c) Alexandre Díaz. See licence.txt in the root of the distribution for more information. */
/* If you are missing that file, acquire a complete release at teeworlds.com.                */
#ifndef GAME_CLIENT_COMPONENTS_MODALCELL_H
#define GAME_CLIENT_COMPONENTS_MODALCELL_H

#include <base/vmath.h>

#include <game/client/component.h>
#include <game/client/ui_rect.h>

// MineTee: the modal inventory/chest/crafting-table window. The cell data it
// shows is sent by the server via Sv_CellData and stored in the game client;
// moves are sent back with Cl_Cells.
class CModalCell : public CComponent
{
	static constexpr int NUM_CELLS_LINE = 9; // same as the generated NUM_CELLS_LINE (int avoids enum/float conversion warnings)

	bool m_Active;

	vec2 m_SelectorMouse;
	bool m_MousePressed;
	int m_MousePressedKey;
	int m_SelectedCell;
	int m_SelectedQty;

	void RenderChest(CUIRect MainView);
	void RenderInventory(CUIRect MainView);
	void RenderCraftTable(CUIRect MainView);

	void DrawToolTipItemName(int ItemID);
	void DoMoveCell(int From, int To, int Qty);

	// MineTee: draw an inventory item (weapon sprite or block tile). Shared
	// with the world pickup renderer in items.cpp.
public:
	void RenderItem(int ItemID, vec2 Pos, float Scale);
	void RenderTile(int Index, vec2 Pos, float Scale, float Alpha = 1.0f);
private:

	// MineTee test aid: scripted press/release drag sequence
	void RunTestDrag();
	int m_TestStep = -1;
	int m_TestFrames = 0;
	vec2 m_TestA;
	vec2 m_TestB;

public:
	CModalCell();

	// MineTee: set the modal cursor position directly (testing aid, used when
	// the platform does not deliver relative mouse motion)
	void SetSelectorMouse(float X, float Y) { m_SelectorMouse = vec2(X, Y); }
	void StartTestDrag(float X1, float Y1, float X2, float Y2);

	int Sizeof() const override { return sizeof(*this); }

	void OnReset() override;
	void OnRender() override;
	void OnRelease() override;
	bool OnCursorMove(float x, float y, IInput::ECursorType CursorType) override;
	bool OnInput(const IInput::CEvent &Event) override;
};

#endif