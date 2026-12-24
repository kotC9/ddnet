/* (c) Alexandre Díaz. See licence.txt in the root of the distribution for more information. */
/* If you are missing that file, acquire a complete release at teeworlds.com.                */
#include "modalcell.h"

#include <algorithm>

#include <base/color.h>
#include <base/log.h>
#include <base/math.h>
#include <base/str.h>

#include <engine/client.h>
#include <engine/graphics.h>
#include <engine/keys.h>
#include <engine/textrender.h>

#include <game/block_manager.h>
#include <game/client/components/mapimages.h>
#include <game/client/gameclient.h>
#include <game/client/render.h>
#include <game/client/ui.h>
#include <game/layers.h>

#include <generated/client_data.h>
#include <generated/protocol.h>

CModalCell::CModalCell()
{
	m_Active = false;
	m_SelectorMouse = vec2(0.0f, 0.0f);
	m_MousePressed = false;
	m_MousePressedKey = 0;
	m_SelectedCell = -1;
	m_SelectedQty = 0;
}

void CModalCell::OnReset()
{
	m_Active = false;
	m_SelectorMouse = vec2(0.0f, 0.0f);
	m_MousePressed = false;
	m_MousePressedKey = 0;
	m_SelectedCell = -1;
	m_SelectedQty = 0;
}

void CModalCell::OnRelease()
{
	m_Active = false;
	m_MousePressed = false;
	m_MousePressedKey = 0;
	m_SelectedCell = -1;
	m_SelectedQty = 0;
}

bool CModalCell::OnCursorMove(float x, float y, IInput::ECursorType CursorType)
{
	if(!m_Active)
		return false;

	Ui()->ConvertMouseMove(&x, &y, CursorType);
	m_SelectorMouse += vec2(x, y);
	return true;
}

bool CModalCell::OnInput(const IInput::CEvent &Event)
{
	if(!m_Active)
		return false;

	if(Event.m_Flags & IInput::FLAG_PRESS)
	{
		if(Event.m_Key == KEY_ESCAPE)
		{
			// drop the held stack outside the modal, then close the window and
			// tell the server to resume normal gameplay
			if(m_SelectedCell != -1)
			{
				GameClient()->SendMoveCell(m_SelectedCell, -1, m_SelectedQty);
				m_SelectedQty = 0;
				m_SelectedCell = -1;
			}

			// the cell data has to be cleared, otherwise the stale payload
			// would instantly re-open the modal on the next frame
			GameClient()->SetLatestCells(nullptr, 0, CELLS_NONE);
			GameClient()->SendClientRelease();
			m_Active = false;
		}
		else if(!m_MousePressed && (Event.m_Key == KEY_MOUSE_1 || Event.m_Key == KEY_MOUSE_2 || Event.m_Key == KEY_MOUSE_3))
		{
			m_MousePressed = true;
			m_MousePressedKey = Event.m_Key;
		}
	}
	else if(Event.m_Flags & IInput::FLAG_RELEASE)
	{
		if(m_MousePressed && Event.m_Key == m_MousePressedKey)
		{
			m_MousePressed = false;
			m_MousePressedKey = 0;
		}
	}

	return true;
}

void CModalCell::DoMoveCell(int From, int To, int Qty)
{
	log_info("mtc", "movecell %d->%d qty=%d", From, To, Qty);
	GameClient()->SendMoveCell(From, To, Qty);

	if(Qty == 0 || From == To)
		return;

	// Local feedback: the server re-sends the full cell list after every move,
	// so this only bridges the gap until the next Sv_CellData arrives.
	int NumCells = 0;
	int CellsType = CELLS_NONE;
	CCellData *pCells = const_cast<CCellData *>(GameClient()->GetLatestCells(&NumCells, &CellsType));
	if(!pCells || From < 0 || From >= NumCells)
		return;

	CCellData *pCellFrom = &pCells[From];
	if(To != -1 && To >= 0 && To < NumCells)
	{
		const CCellData Temp = *pCellFrom;
		*pCellFrom = pCells[To];
		pCells[To] = Temp;
	}
	else
	{
		pCellFrom->m_Amount = 0;
		pCellFrom->m_ItemId = 0;
	}
}

void CModalCell::StartTestDrag(float X1, float Y1, float X2, float Y2)
{
	m_TestA = vec2(X1, Y1);
	m_TestB = vec2(X2, Y2);
	m_TestStep = 0;
	m_TestFrames = 0;
	log_info("mtc", "start test drag %.0f,%.0f -> %.0f,%.0f", X1, Y1, X2, Y2);
}

// MineTee test aid: press on the first position, release, press on the second
// position, release. Each press is held for a few frames so the render passes
// observe the press edge and can pick the item up and drop it again.
void CModalCell::RunTestDrag()
{
	switch(m_TestStep)
	{
	case 0:
		m_SelectorMouse = m_TestA;
		m_MousePressed = true;
		m_MousePressedKey = KEY_MOUSE_1;
		m_TestFrames = 0;
		m_TestStep = 1;
		log_info("mtc", "test drag step0 press at %.0f,%.0f", m_TestA.x, m_TestA.y);
		break;
	case 1:
		if(++m_TestFrames > 4)
		{
			m_MousePressed = false;
			m_MousePressedKey = 0;
			m_TestStep = 2;
		}
		break;
	case 2:
		m_SelectorMouse = m_TestB;
		m_MousePressed = true;
		m_MousePressedKey = KEY_MOUSE_1;
		m_TestFrames = 0;
		m_TestStep = 3;
		log_info("mtc", "test drag step2 press at %.0f,%.0f selected=%d", m_TestB.x, m_TestB.y, m_SelectedCell);
		break;
	case 3:
		if(++m_TestFrames > 4)
		{
			m_MousePressed = false;
			m_MousePressedKey = 0;
			m_TestStep = -1;
		}
		break;
	}
}

void CModalCell::OnRender()
{
	if(Client()->State() != IClient::STATE_ONLINE && Client()->State() != IClient::STATE_DEMOPLAYBACK)
		return;

	int NumCells = 0;
	int CellsType = CELLS_NONE;
	const CCellData *pCells = GameClient()->GetLatestCells(&NumCells, &CellsType);

	m_Active = pCells != nullptr && CellsType != CELLS_NONE && !GameClient()->m_Snap.m_SpecInfo.m_Active;
	if(!m_Active)
		return;

	// MineTee test aid: scripted drag sequence for environments where the
	// platform does not deliver relative mouse motion (see the mt_drag command)
	if(m_TestStep >= 0)
		RunTestDrag();

	const CUIRect Screen = *Ui()->Screen();
	CUIRect MainView;
	Screen.Margin(180.0f, &MainView);

	Ui()->MapScreen();
	Graphics()->BlendNormal();
	Graphics()->TextureClear();

	// Mouse clamp
	m_SelectorMouse.x = std::clamp(m_SelectorMouse.x, 0.0f, Screen.w);
	m_SelectorMouse.y = std::clamp(m_SelectorMouse.y, 0.0f, Screen.h);

	if(CellsType == CELLS_CHEST)
		RenderChest(MainView);
	else if(CellsType == CELLS_INVENTORY)
		RenderInventory(MainView);
	else if(CellsType == CELLS_CRAFT_TABLE)
		RenderCraftTable(MainView);

	if(m_SelectedCell == -1)
	{
		// draw the cursor
		Graphics()->TextureSet(g_pData->m_aImages[IMAGE_CURSOR].m_Id);
		Graphics()->QuadsBegin();
		Graphics()->SetColor(1.0f, 1.0f, 1.0f, 1.0f);
		IGraphics::CQuadItem QuadItem(m_SelectorMouse.x, m_SelectorMouse.y, 24.0f, 24.0f);
		Graphics()->QuadsDrawTL(&QuadItem, 1);
		Graphics()->QuadsEnd();
	}
}

// TODO: rework mouse actions... more duplicated code in all 'renders'...
void CModalCell::RenderChest(CUIRect MainView)
{
	static bool m_LastMousePressed = false;

	int NumCells = 0;
	int CellsType = CELLS_NONE;
	const CCellData *pCells = GameClient()->GetLatestCells(&NumCells, &CellsType);
	if(!pCells)
		return;

	const int NumRows = (NumCells - NUM_CELLS_LINE) / NUM_CELLS_LINE; // One line for fast inventory (the first 9 cells)

	CUIRect OrgModal = MainView, Modal;
	OrgModal.h = (NumRows + 3.0f) * 30.0f + 5.0f;
	OrgModal.y = MainView.h / 2.0f;
	OrgModal.VMargin(120.0f, &OrgModal);
	// render background
	OrgModal.Draw(ColorRGBA(0.0f, 0.0f, 0.0f, 0.5f), IGraphics::CORNER_T, 10.0f);

	OrgModal.Margin(5.0f, &Modal);

	CUIRect Title;
	Modal.HSplitTop(30.0f, &Title, &Modal);
	TextRender()->TextColor(ColorRGBA(1.0f, 1.0f, 1.0f, 0.85f));
	TextRender()->Text(Title.x, Title.y, 28.0f, "CHEST");
	TextRender()->TextColor(ColorRGBA(1.0f, 1.0f, 1.0f, 1.0f));

	Modal.HSplitTop(10.0f, nullptr, &Modal);

	int CurItemID = -1;
	const float CellSize = Modal.w / NUM_CELLS_LINE;
	CUIRect Button, ButtonLine, OrgModalTT;

	for(int q = 0; q < 2; q++)
	{
		int InvIndex = NUM_CELLS_LINE;
		OrgModalTT = Modal;
		for(int y = 0; y < NumRows; y++)
		{
			OrgModalTT.HSplitTop(30.0f, &ButtonLine, &OrgModalTT);
			for(int x = 0; x < NUM_CELLS_LINE; x++)
			{
				CurItemID = pCells[InvIndex].m_ItemId;
				ButtonLine.VSplitLeft(CellSize, &Button, &ButtonLine);
				Button.Margin(3.0f, &Button);
				if(q == 0)
				{
					Button.Draw(ColorRGBA(1.0f, 1.0f, 1.0f, 0.5f), IGraphics::CORNER_NONE, 10.0f);

					if(m_SelectedCell != -1 && Button.Inside(m_SelectorMouse) && !m_LastMousePressed && m_MousePressed)
					{
						DoMoveCell(m_SelectedCell, InvIndex, m_SelectedQty);
						m_SelectedCell = -1;
						m_SelectedQty = 0;
						m_LastMousePressed = true;
					}

					if(CurItemID != 0 && (m_SelectedCell != InvIndex || pCells[InvIndex].m_Amount - m_SelectedQty > 0))
					{
						vec2 DPos = vec2(Button.x + (Button.w / 2 - 8.0f), Button.y + (Button.h / 2 - 8.0f));
						if(CurItemID >= NUM_WEAPONS)
							DPos = vec2(Button.x + (Button.w / 2 - 16.0f), Button.y + (Button.h / 2 - 12.0f));

						RenderItem(CurItemID, DPos, 16.0f);

						TextRender()->TextColor(ColorRGBA(1.0f, 1.0f, 1.0f, 0.85f));
						char aBuf[8];
						if(m_SelectedCell == InvIndex)
							str_format(aBuf, sizeof(aBuf), "x%d", pCells[InvIndex].m_Amount - m_SelectedQty);
						else
							str_format(aBuf, sizeof(aBuf), "x%d", pCells[InvIndex].m_Amount);
						TextRender()->Text(Button.x + 2.0f, Button.y, 8.0f, aBuf);
						TextRender()->TextColor(ColorRGBA(1.0f, 1.0f, 1.0f, 1.0f));

						if(m_SelectedCell == -1 && Button.Inside(m_SelectorMouse) && !m_LastMousePressed && m_MousePressed)
						{
							if(m_MousePressedKey == KEY_MOUSE_1)
								m_SelectedQty = pCells[InvIndex].m_Amount;
							else if(m_MousePressedKey == KEY_MOUSE_3)
								m_SelectedQty = pCells[InvIndex].m_Amount / 2;
							else
								m_SelectedQty = 1;

							if(m_SelectedQty > 0)
								m_SelectedCell = InvIndex;

							m_LastMousePressed = true;
						}
					}
				}
				else if(Button.Inside(m_SelectorMouse))
					DrawToolTipItemName(CurItemID);

				++InvIndex;
			}
		}
	}

	Modal = OrgModalTT;

	Modal.HSplitTop(15.0f, &ButtonLine, &Modal);
	Modal.HSplitTop(30.0f, &ButtonLine, &Modal);
	for(int q = 0; q < 2; q++)
	{
		CUIRect OrgButtonLine = ButtonLine;
		for(int x = 0; x < NUM_CELLS_LINE; x++)
		{
			CurItemID = pCells[x].m_ItemId;
			OrgButtonLine.VSplitLeft(CellSize, &Button, &OrgButtonLine);
			Button.Margin(3.0f, &Button);

			if(q == 0)
			{
				Button.Draw(ColorRGBA(1.0f, 1.0f, 1.0f, 0.5f), IGraphics::CORNER_NONE, 10.0f);

				if(m_SelectedCell != -1 && Button.Inside(m_SelectorMouse) && !m_LastMousePressed && m_MousePressed)
				{
					DoMoveCell(m_SelectedCell, x, m_SelectedQty);
					m_SelectedCell = -1;
					m_SelectedQty = 0;
					m_LastMousePressed = true;
				}

				if(CurItemID != 0 && (m_SelectedCell != x || pCells[x].m_Amount - m_SelectedQty > 0))
				{
					vec2 DPos = vec2(Button.x + (Button.w / 2 - 8.0f), Button.y + (Button.h / 2 - 8.0f));
					if(CurItemID >= NUM_WEAPONS)
						DPos = vec2(Button.x + (Button.w / 2 - 16.0f), Button.y + (Button.h / 2 - 12.0f));

					RenderItem(CurItemID, DPos, 16.0f);

					TextRender()->TextColor(ColorRGBA(1.0f, 1.0f, 1.0f, 0.85f));
					char aBuf[8];
					if(m_SelectedCell == x)
						str_format(aBuf, sizeof(aBuf), "x%d", pCells[x].m_Amount - m_SelectedQty);
					else
						str_format(aBuf, sizeof(aBuf), "x%d", pCells[x].m_Amount);
					TextRender()->Text(Button.x + 2.0f, Button.y, 8.0f, aBuf);
					TextRender()->TextColor(ColorRGBA(1.0f, 1.0f, 1.0f, 1.0f));

					if(m_SelectedCell == -1 && Button.Inside(m_SelectorMouse) && !m_LastMousePressed && m_MousePressed)
					{
						if(m_MousePressedKey == KEY_MOUSE_1)
							m_SelectedQty = pCells[x].m_Amount;
						else if(m_MousePressedKey == KEY_MOUSE_3)
							m_SelectedQty = pCells[x].m_Amount / 2;
						else
							m_SelectedQty = 1;

						if(m_SelectedQty > 0)
							m_SelectedCell = x;

						m_LastMousePressed = true;
					}
				}
			}
			else if(Button.Inside(m_SelectorMouse))
				DrawToolTipItemName(CurItemID);
		}
	}

	if(m_SelectedCell != -1)
	{
		if(!m_LastMousePressed && m_MousePressed && !OrgModal.Inside(m_SelectorMouse))
		{
			DoMoveCell(m_SelectedCell, -1, m_SelectedQty);
			m_SelectedCell = -1;
			m_SelectedQty = 0;
			m_LastMousePressed = true;
		}
		else
		{
			RenderItem(pCells[m_SelectedCell].m_ItemId, vec2(m_SelectorMouse.x - 12.0f, m_SelectorMouse.y - 12.0f), 16.0f);

			TextRender()->TextColor(ColorRGBA(1.0f, 1.0f, 1.0f, 0.85f));
			char aBuf[8];
			str_format(aBuf, sizeof(aBuf), "x%d", m_SelectedQty);
			TextRender()->Text(m_SelectorMouse.x - 12.0f, m_SelectorMouse.y - 12.0f, 8.0f, aBuf);
			TextRender()->TextColor(ColorRGBA(1.0f, 1.0f, 1.0f, 1.0f));
		}
	}

	if(!m_MousePressed)
		m_LastMousePressed = false;
}

void CModalCell::RenderInventory(CUIRect MainView)
{
	static bool m_LastMousePressed = false;
	int CurItemID = -1;

	int NumCells = 0;
	int CellsType = CELLS_NONE;
	const CCellData *pCells = GameClient()->GetLatestCells(&NumCells, &CellsType);
	if(!pCells)
		return;

	const int NumRows = (NumCells - (NUM_CELLS_LINE * 2 + 1)) / NUM_CELLS_LINE; // One line for fast inventory (the first 9 cells) + One line for craft (the last 9 cells) + One craft result (latest cell)

	CUIRect Button, ButtonLine;
	CUIRect OrgModal = MainView, Modal;
	OrgModal.h = (NumRows + 3.0f) * 30.0f + 5.0f + 80.0f;
	OrgModal.y = MainView.h / 2.0f;
	OrgModal.VMargin(120.0f, &OrgModal);
	// render background
	OrgModal.Draw(ColorRGBA(0.0f, 0.0f, 0.0f, 0.5f), IGraphics::CORNER_T, 10.0f);

	OrgModal.Margin(5.0f, &Modal);

	CUIRect Title;
	Modal.HSplitTop(30.0f, &Title, &Modal);
	TextRender()->TextColor(ColorRGBA(1.0f, 1.0f, 1.0f, 0.85f));
	TextRender()->Text(Title.x, Title.y, 28.0f, "INVENTORY");
	TextRender()->TextColor(ColorRGBA(1.0f, 1.0f, 1.0f, 1.0f));

	Modal.HSplitTop(10.0f, nullptr, &Modal);

	// Craft Zone
	CUIRect CraftZone, CraftTable, CraftResult;
	Modal.HSplitTop(80.0f, &CraftZone, &Modal);
	CraftZone.VSplitRight(150.0f, nullptr, &CraftZone);
	CraftZone.HMargin(10.0f, &CraftZone);
	CraftZone.VSplitMid(&CraftTable, &CraftResult);

	const float CraftCellSize = CraftTable.w / 2;

	for(int q = 0; q < 2; q++)
	{
		int StartInvIndex = NUM_CELLS_LINE * 4;
		CUIRect OrgCraftTable = CraftTable;
		for(int y = 0; y < 2; y++)
		{
			OrgCraftTable.HSplitTop(30.0f, &ButtonLine, &OrgCraftTable);
			for(int x = 0; x < 2; x++)
			{
				CurItemID = pCells[StartInvIndex].m_ItemId;
				ButtonLine.VSplitLeft(CraftCellSize, &Button, &ButtonLine);
				Button.Margin(1.0f, &Button);

				if(q == 0)
				{
					Button.Draw(ColorRGBA(1.0f, 1.0f, 1.0f, 0.5f), IGraphics::CORNER_NONE, 0.0f);

					if(m_SelectedCell != -1 && Button.Inside(m_SelectorMouse) && !m_LastMousePressed && m_MousePressed)
					{
						DoMoveCell(m_SelectedCell, StartInvIndex, m_SelectedQty);
						m_SelectedCell = -1;
						m_SelectedQty = 0;
						m_LastMousePressed = true;
					}

					if(CurItemID != 0 && (m_SelectedCell != StartInvIndex || pCells[StartInvIndex].m_Amount - m_SelectedQty > 0))
					{
						vec2 DPos = vec2(Button.x + (Button.w / 2 - 8.0f), Button.y + (Button.h / 2 - 8.0f));
						if(CurItemID >= NUM_WEAPONS)
							DPos = vec2(Button.x + (Button.w / 2 - 16.0f), Button.y + (Button.h / 2 - 8.0f));

						RenderItem(CurItemID, DPos, 16.0f);

						TextRender()->TextColor(ColorRGBA(1.0f, 1.0f, 1.0f, 0.85f));
						char aBuf[8];
						if(m_SelectedCell == StartInvIndex)
							str_format(aBuf, sizeof(aBuf), "x%d", pCells[StartInvIndex].m_Amount - m_SelectedQty);
						else
							str_format(aBuf, sizeof(aBuf), "x%d", pCells[StartInvIndex].m_Amount);
						TextRender()->Text(Button.x + 2.0f, Button.y, 8.0f, aBuf);
						TextRender()->TextColor(ColorRGBA(1.0f, 1.0f, 1.0f, 1.0f));

						if(m_SelectedCell == -1 && Button.Inside(m_SelectorMouse) && !m_LastMousePressed && m_MousePressed)
						{
							if(m_MousePressedKey == KEY_MOUSE_1)
								m_SelectedQty = pCells[StartInvIndex].m_Amount;
							else if(m_MousePressedKey == KEY_MOUSE_3)
								m_SelectedQty = pCells[StartInvIndex].m_Amount / 2;
							else
								m_SelectedQty = 1;

							if(m_SelectedQty > 0)
								m_SelectedCell = StartInvIndex;

							m_LastMousePressed = true;
						}
					}
				}
				else if(Button.Inside(m_SelectorMouse))
					DrawToolTipItemName(CurItemID);

				++StartInvIndex;
			}
			++StartInvIndex; // Do this because craft system works with a 3x3 table and inventory shows 2x2
		}
	}

	// Craft Result
	const int CraftResultIndex = NUM_CELLS_LINE * 5;
	CurItemID = pCells[CraftResultIndex].m_ItemId;
	CraftResult.Margin(15.0f, &Button);
	Button.Draw(ColorRGBA(1.0f, 1.0f, 1.0f, 0.5f), IGraphics::CORNER_NONE, 0.0f);

	if(CurItemID != 0 && (m_SelectedCell != CraftResultIndex || pCells[CraftResultIndex].m_Amount - m_SelectedQty > 0))
	{
		vec2 DPos = vec2(Button.x + (Button.w / 2 - 8.0f), Button.y + (Button.h / 2 - 8.0f));
		if(CurItemID >= NUM_WEAPONS)
			DPos = vec2(Button.x + (Button.w / 2 - 16.0f), Button.y + (Button.h / 2 - 12.0f));

		RenderItem(CurItemID, DPos, 16.0f);

		TextRender()->TextColor(ColorRGBA(1.0f, 1.0f, 1.0f, 0.85f));
		char aBuf[8];
		if(m_SelectedCell == CraftResultIndex)
			str_format(aBuf, sizeof(aBuf), "x%d", pCells[CraftResultIndex].m_Amount - m_SelectedQty);
		else
			str_format(aBuf, sizeof(aBuf), "x%d", pCells[CraftResultIndex].m_Amount);
		TextRender()->Text(Button.x + 2.0f, Button.y, 8.0f, aBuf);
		TextRender()->TextColor(ColorRGBA(1.0f, 1.0f, 1.0f, 1.0f));
	}

	if(Button.Inside(m_SelectorMouse))
	{
		if(m_SelectedCell == -1 && !m_LastMousePressed && m_MousePressed)
		{
			m_SelectedQty = pCells[CraftResultIndex].m_Amount;
			if(m_SelectedQty > 0)
				m_SelectedCell = CraftResultIndex;

			m_LastMousePressed = true;
		}

		DrawToolTipItemName(CurItemID);
	}

	Modal.Draw(ColorRGBA(0.0f, 0.0f, 0.0f, 0.5f), IGraphics::CORNER_NONE, 0.0f); // Cool? background :/

	// Inventory Zone
	CurItemID = -1;
	const float CellSize = Modal.w / NUM_CELLS_LINE;

	CUIRect ModalTemp;
	for(int q = 0; q < 2; q++) // Two pass (1. Render | 2. Show Info)
	{
		ModalTemp = Modal;
		int InvIndex = NUM_CELLS_LINE;
		for(int y = 0; y < NumRows; y++)
		{
			ModalTemp.HSplitTop(30.0f, &ButtonLine, &ModalTemp);
			for(int x = 0; x < NUM_CELLS_LINE; x++)
			{
				CurItemID = pCells[InvIndex].m_ItemId;
				ButtonLine.VSplitLeft(CellSize, &Button, &ButtonLine);
				Button.Margin(3.0f, &Button);

				if(q == 0)
				{
					Button.Draw(ColorRGBA(1.0f, 1.0f, 1.0f, 0.5f), IGraphics::CORNER_NONE, 0.0f);

					if(m_SelectedCell != -1 && Button.Inside(m_SelectorMouse) && !m_LastMousePressed && m_MousePressed)
					{
						DoMoveCell(m_SelectedCell, InvIndex, m_SelectedQty);
						m_SelectedCell = -1;
						m_SelectedQty = 0;
						m_LastMousePressed = true;
					}

					if(CurItemID != 0 && (m_SelectedCell != InvIndex || pCells[InvIndex].m_Amount - m_SelectedQty > 0))
					{
						vec2 DPos = vec2(Button.x + (Button.w / 2 - 8.0f), Button.y + (Button.h / 2 - 8.0f));
						if(CurItemID >= NUM_WEAPONS)
							DPos = vec2(Button.x + (Button.w / 2 - 16.0f), Button.y + (Button.h / 2 - 12.0f));

						RenderItem(CurItemID, DPos, 16.0f);

						TextRender()->TextColor(ColorRGBA(1.0f, 1.0f, 1.0f, 0.85f));
						char aBuf[8];
						if(m_SelectedCell == InvIndex)
							str_format(aBuf, sizeof(aBuf), "x%d", pCells[InvIndex].m_Amount - m_SelectedQty);
						else
							str_format(aBuf, sizeof(aBuf), "x%d", pCells[InvIndex].m_Amount);
						TextRender()->Text(Button.x + 2.0f, Button.y, 8.0f, aBuf);
						TextRender()->TextColor(ColorRGBA(1.0f, 1.0f, 1.0f, 1.0f));

						if(m_SelectedCell == -1 && Button.Inside(m_SelectorMouse) && !m_LastMousePressed && m_MousePressed)
						{
							if(m_MousePressedKey == KEY_MOUSE_1)
								m_SelectedQty = pCells[InvIndex].m_Amount;
							else if(m_MousePressedKey == KEY_MOUSE_3)
								m_SelectedQty = pCells[InvIndex].m_Amount / 2;
							else
								m_SelectedQty = 1;

							if(m_SelectedQty > 0)
								m_SelectedCell = InvIndex;

							m_LastMousePressed = true;
						}
					}
				}
				else if(Button.Inside(m_SelectorMouse))
					DrawToolTipItemName(CurItemID);
				++InvIndex;
			}
		}
	}
	Modal = ModalTemp;

	// Fast inventory zone
	Modal.HSplitTop(15.0f, &ButtonLine, &Modal);
	Modal.HSplitTop(30.0f, &ButtonLine, &Modal);
	for(int q = 0; q < 2; q++)
	{
		CUIRect OrgButtonLine = ButtonLine;
		for(int x = 0; x < NUM_CELLS_LINE; x++)
		{
			CurItemID = pCells[x].m_ItemId;
			OrgButtonLine.VSplitLeft(CellSize, &Button, &OrgButtonLine);
			Button.Margin(3.0f, &Button);

			if(q == 0)
			{
				Button.Draw(ColorRGBA(1.0f, 1.0f, 1.0f, 0.5f), IGraphics::CORNER_NONE, 10.0f);

				if(m_SelectedCell != -1 && Button.Inside(m_SelectorMouse) && !m_LastMousePressed && m_MousePressed)
				{
					DoMoveCell(m_SelectedCell, x, m_SelectedQty);
					m_SelectedCell = -1;
					m_SelectedQty = 0;
					m_LastMousePressed = true;
				}

				if(CurItemID != 0 && (m_SelectedCell != x || pCells[x].m_Amount - m_SelectedQty > 0))
				{
					vec2 DPos = vec2(Button.x + (Button.w / 2 - 8.0f), Button.y + (Button.h / 2 - 8.0f));
					if(CurItemID >= NUM_WEAPONS)
						DPos = vec2(Button.x + (Button.w / 2 - 16.0f), Button.y + (Button.h / 2 - 12.0f));

					RenderItem(CurItemID, DPos, 16.0f);

					TextRender()->TextColor(ColorRGBA(1.0f, 1.0f, 1.0f, 0.85f));
					char aBuf[8];
					if(m_SelectedCell == x)
						str_format(aBuf, sizeof(aBuf), "x%d", pCells[x].m_Amount - m_SelectedQty);
					else
						str_format(aBuf, sizeof(aBuf), "x%d", pCells[x].m_Amount);
					TextRender()->Text(Button.x + 2.0f, Button.y, 8.0f, aBuf);
					TextRender()->TextColor(ColorRGBA(1.0f, 1.0f, 1.0f, 1.0f));

					if(m_SelectedCell == -1 && Button.Inside(m_SelectorMouse) && !m_LastMousePressed && m_MousePressed)
					{
						if(m_MousePressedKey == KEY_MOUSE_1)
							m_SelectedQty = pCells[x].m_Amount;
						else if(m_MousePressedKey == KEY_MOUSE_3)
							m_SelectedQty = pCells[x].m_Amount / 2;
						else
							m_SelectedQty = 1;

						if(m_SelectedQty > 0)
							m_SelectedCell = x;

						m_LastMousePressed = true;
					}
				}
			}
			else if(Button.Inside(m_SelectorMouse))
				DrawToolTipItemName(CurItemID);
		}
	}

	// Out of zone & Mouse
	if(m_SelectedCell != -1)
	{
		if(!m_LastMousePressed && m_MousePressed && !OrgModal.Inside(m_SelectorMouse))
		{
			DoMoveCell(m_SelectedCell, -1, m_SelectedQty);
			m_SelectedCell = -1;
			m_SelectedQty = 0;
			m_LastMousePressed = true;
		}
		else
		{
			RenderItem(pCells[m_SelectedCell].m_ItemId, vec2(m_SelectorMouse.x - 12.0f, m_SelectorMouse.y - 12.0f), 16.0f);

			TextRender()->TextColor(ColorRGBA(1.0f, 1.0f, 1.0f, 0.85f));
			char aBuf[8];
			str_format(aBuf, sizeof(aBuf), "x%d", m_SelectedQty);
			TextRender()->Text(m_SelectorMouse.x - 12.0f, m_SelectorMouse.y - 12.0f, 8.0f, aBuf);
			TextRender()->TextColor(ColorRGBA(1.0f, 1.0f, 1.0f, 1.0f));
		}
	}

	if(!m_MousePressed)
		m_LastMousePressed = false;
}

void CModalCell::RenderCraftTable(CUIRect MainView)
{
	static bool m_LastMousePressed = false;
	int CurItemID = -1;

	int NumCells = 0;
	int CellsType = CELLS_NONE;
	const CCellData *pCells = GameClient()->GetLatestCells(&NumCells, &CellsType);
	if(!pCells)
		return;

	const int NumRows = (NumCells - (NUM_CELLS_LINE * 2 + 1)) / NUM_CELLS_LINE; // One line for fast inventory (the first 9 cells) + One line for craft (the last 9 cells) + One craft result (latest cell)

	CUIRect Button, ButtonLine;
	CUIRect OrgModal = MainView, Modal;
	OrgModal.h = (NumRows + 3.0f) * 30.0f + 5.0f + 120.0f;
	OrgModal.y = MainView.h / 2.0f;
	OrgModal.VMargin(120.0f, &OrgModal);
	// render background
	OrgModal.Draw(ColorRGBA(0.0f, 0.0f, 0.0f, 0.5f), IGraphics::CORNER_T, 10.0f);

	OrgModal.Margin(5.0f, &Modal);

	CUIRect Title;
	Modal.HSplitTop(30.0f, &Title, &Modal);
	TextRender()->TextColor(ColorRGBA(1.0f, 1.0f, 1.0f, 0.85f));
	TextRender()->Text(Title.x, Title.y, 28.0f, "CRAFTING TABLE");
	TextRender()->TextColor(ColorRGBA(1.0f, 1.0f, 1.0f, 1.0f));

	Modal.HSplitTop(10.0f, nullptr, &Modal);

	// Craft Zone
	CUIRect CraftZone, CraftTable, CraftResult;
	Modal.HSplitTop(90.0f, &CraftZone, &Modal);
	CraftZone.HMargin(10.0f, &CraftZone);
	CraftZone.VSplitLeft(90.0f, &CraftTable, &CraftResult);

	const float CraftCellSize = CraftTable.w / 3;

	for(int q = 0; q < 2; q++)
	{
		int StartInvIndex = NUM_CELLS_LINE * 4;
		CUIRect OrgCraftTable = CraftTable;
		for(int y = 0; y < 3; y++)
		{
			OrgCraftTable.HSplitTop(30.0f, &ButtonLine, &OrgCraftTable);
			for(int x = 0; x < 3; x++)
			{
				CurItemID = pCells[StartInvIndex].m_ItemId;
				ButtonLine.VSplitLeft(CraftCellSize, &Button, &ButtonLine);
				Button.Margin(1.0f, &Button);

				if(q == 0)
				{
					Button.Draw(ColorRGBA(1.0f, 1.0f, 1.0f, 0.5f), IGraphics::CORNER_NONE, 0.0f);

					if(m_SelectedCell != -1 && Button.Inside(m_SelectorMouse) && !m_LastMousePressed && m_MousePressed)
					{
						DoMoveCell(m_SelectedCell, StartInvIndex, m_SelectedQty);
						m_SelectedCell = -1;
						m_SelectedQty = 0;
						m_LastMousePressed = true;
					}

					if(CurItemID != 0 && (m_SelectedCell != StartInvIndex || pCells[StartInvIndex].m_Amount - m_SelectedQty > 0))
					{
						vec2 DPos = vec2(Button.x + (Button.w / 2 - 8.0f), Button.y + (Button.h / 2 - 8.0f));
						if(CurItemID >= NUM_WEAPONS)
							DPos = vec2(Button.x + (Button.w / 2 - 16.0f), Button.y + (Button.h / 2 - 8.0f));

						RenderItem(CurItemID, DPos, 16.0f);

						TextRender()->TextColor(ColorRGBA(1.0f, 1.0f, 1.0f, 0.85f));
						char aBuf[8];
						if(m_SelectedCell == StartInvIndex)
							str_format(aBuf, sizeof(aBuf), "x%d", pCells[StartInvIndex].m_Amount - m_SelectedQty);
						else
							str_format(aBuf, sizeof(aBuf), "x%d", pCells[StartInvIndex].m_Amount);
						TextRender()->Text(Button.x + 2.0f, Button.y, 8.0f, aBuf);
						TextRender()->TextColor(ColorRGBA(1.0f, 1.0f, 1.0f, 1.0f));

						if(m_SelectedCell == -1 && Button.Inside(m_SelectorMouse) && !m_LastMousePressed && m_MousePressed)
						{
							if(m_MousePressedKey == KEY_MOUSE_1)
								m_SelectedQty = pCells[StartInvIndex].m_Amount;
							else if(m_MousePressedKey == KEY_MOUSE_3)
								m_SelectedQty = pCells[StartInvIndex].m_Amount / 2;
							else
								m_SelectedQty = 1;

							if(m_SelectedQty > 0)
								m_SelectedCell = StartInvIndex;
							m_LastMousePressed = true;
						}
					}
				}
				else if(Button.Inside(m_SelectorMouse))
					DrawToolTipItemName(CurItemID);

				++StartInvIndex;
			}
		}
	}

	// Craft Result
	const int CraftResultIndex = NUM_CELLS_LINE * 5;
	CurItemID = pCells[CraftResultIndex].m_ItemId;
	CraftResult.Margin(15.0f, &Button);
	Button.VSplitLeft(40.0f, &Button, nullptr);
	Button.Draw(ColorRGBA(1.0f, 1.0f, 1.0f, 0.5f), IGraphics::CORNER_NONE, 0.0f);

	if(CurItemID != 0 && (m_SelectedCell != CraftResultIndex || pCells[CraftResultIndex].m_Amount - m_SelectedQty > 0))
	{
		vec2 DPos = vec2(Button.x + (Button.w / 2 - 8.0f), Button.y + (Button.h / 2 - 8.0f));
		if(CurItemID >= NUM_WEAPONS)
			DPos = vec2(Button.x + (Button.w / 2 - 16.0f), Button.y + (Button.h / 2 - 12.0f));

		RenderItem(CurItemID, DPos, 16.0f);

		TextRender()->TextColor(ColorRGBA(1.0f, 1.0f, 1.0f, 0.85f));
		char aBuf[8];
		if(m_SelectedCell == CraftResultIndex)
			str_format(aBuf, sizeof(aBuf), "x%d", pCells[CraftResultIndex].m_Amount - m_SelectedQty);
		else
			str_format(aBuf, sizeof(aBuf), "x%d", pCells[CraftResultIndex].m_Amount);
		TextRender()->Text(Button.x + 2.0f, Button.y, 8.0f, aBuf);
		TextRender()->TextColor(ColorRGBA(1.0f, 1.0f, 1.0f, 1.0f));
	}

	if(Button.Inside(m_SelectorMouse))
	{
		if(m_SelectedCell == -1 && !m_LastMousePressed && m_MousePressed)
		{
			m_SelectedQty = pCells[CraftResultIndex].m_Amount;
			if(m_SelectedQty > 0)
				m_SelectedCell = CraftResultIndex;
			m_LastMousePressed = true;
		}
		DrawToolTipItemName(CurItemID);
	}

	Modal.HSplitTop(30.0f, nullptr, &Modal);

	Modal.Draw(ColorRGBA(0.0f, 0.0f, 0.0f, 0.5f), IGraphics::CORNER_NONE, 0.0f); // Cool? background :/

	// Inventory Zone
	CurItemID = -1;
	const float CellSize = Modal.w / NUM_CELLS_LINE;

	CUIRect ModalTemp;
	for(int q = 0; q < 2; q++) // Two pass (1. Render | 2. Show Info)
	{
		ModalTemp = Modal;
		int InvIndex = NUM_CELLS_LINE;
		for(int y = 0; y < NumRows; y++)
		{
			ModalTemp.HSplitTop(30.0f, &ButtonLine, &ModalTemp);
			for(int x = 0; x < NUM_CELLS_LINE; x++)
			{
				CurItemID = pCells[InvIndex].m_ItemId;
				ButtonLine.VSplitLeft(CellSize, &Button, &ButtonLine);
				Button.Margin(3.0f, &Button);

				if(q == 0)
				{
					Button.Draw(ColorRGBA(1.0f, 1.0f, 1.0f, 0.5f), IGraphics::CORNER_NONE, 0.0f);

					if(m_SelectedCell != -1 && Button.Inside(m_SelectorMouse) && !m_LastMousePressed && m_MousePressed)
					{
						DoMoveCell(m_SelectedCell, InvIndex, m_SelectedQty);
						m_SelectedCell = -1;
						m_SelectedQty = 0;
						m_LastMousePressed = true;
					}

					if(CurItemID != 0 && (m_SelectedCell != InvIndex || pCells[InvIndex].m_Amount - m_SelectedQty > 0))
					{
						vec2 DPos = vec2(Button.x + (Button.w / 2 - 8.0f), Button.y + (Button.h / 2 - 8.0f));
						if(CurItemID >= NUM_WEAPONS)
							DPos = vec2(Button.x + (Button.w / 2 - 16.0f), Button.y + (Button.h / 2 - 12.0f));

						RenderItem(CurItemID, DPos, 16.0f);

						TextRender()->TextColor(ColorRGBA(1.0f, 1.0f, 1.0f, 0.85f));
						char aBuf[8];
						if(m_SelectedCell == InvIndex)
							str_format(aBuf, sizeof(aBuf), "x%d", pCells[InvIndex].m_Amount - m_SelectedQty);
						else
							str_format(aBuf, sizeof(aBuf), "x%d", pCells[InvIndex].m_Amount);
						TextRender()->Text(Button.x + 2.0f, Button.y, 8.0f, aBuf);
						TextRender()->TextColor(ColorRGBA(1.0f, 1.0f, 1.0f, 1.0f));

						if(m_SelectedCell == -1 && Button.Inside(m_SelectorMouse) && !m_LastMousePressed && m_MousePressed)
						{
							if(m_MousePressedKey == KEY_MOUSE_1)
								m_SelectedQty = pCells[InvIndex].m_Amount;
							else if(m_MousePressedKey == KEY_MOUSE_3)
								m_SelectedQty = pCells[InvIndex].m_Amount / 2;
							else
								m_SelectedQty = 1;

							if(m_SelectedQty > 0)
								m_SelectedCell = InvIndex;

							m_LastMousePressed = true;
						}
					}
				}
				else if(Button.Inside(m_SelectorMouse))
					DrawToolTipItemName(CurItemID);
				++InvIndex;
			}
		}
	}
	Modal = ModalTemp;

	// Fast inventory zone
	Modal.HSplitTop(15.0f, &ButtonLine, &Modal);
	Modal.HSplitTop(30.0f, &ButtonLine, &Modal);

	for(int q = 0; q < 2; q++)
	{
		CUIRect OrgButtonLine = ButtonLine;
		for(int x = 0; x < NUM_CELLS_LINE; x++)
		{
			CurItemID = pCells[x].m_ItemId;
			OrgButtonLine.VSplitLeft(CellSize, &Button, &OrgButtonLine);
			Button.Margin(3.0f, &Button);

			if(q == 0)
			{
				Button.Draw(ColorRGBA(1.0f, 1.0f, 1.0f, 0.5f), IGraphics::CORNER_NONE, 10.0f);
				if(m_SelectedCell != -1 && Button.Inside(m_SelectorMouse) && !m_LastMousePressed && m_MousePressed)
				{
					DoMoveCell(m_SelectedCell, x, m_SelectedQty);
					m_SelectedCell = -1;
					m_SelectedQty = 0;
					m_LastMousePressed = true;
				}
				if(CurItemID != 0 && (m_SelectedCell != x || pCells[x].m_Amount - m_SelectedQty > 0))
				{
					vec2 DPos = vec2(Button.x + (Button.w / 2 - 8.0f), Button.y + (Button.h / 2 - 8.0f));
					if(CurItemID >= NUM_WEAPONS)
						DPos = vec2(Button.x + (Button.w / 2 - 16.0f), Button.y + (Button.h / 2 - 12.0f));

					RenderItem(CurItemID, DPos, 16.0f);

					TextRender()->TextColor(ColorRGBA(1.0f, 1.0f, 1.0f, 0.85f));
					char aBuf[8];
					if(m_SelectedCell == x)
						str_format(aBuf, sizeof(aBuf), "x%d", pCells[x].m_Amount - m_SelectedQty);
					else
						str_format(aBuf, sizeof(aBuf), "x%d", pCells[x].m_Amount);
					TextRender()->Text(Button.x + 2.0f, Button.y, 8.0f, aBuf);
					TextRender()->TextColor(ColorRGBA(1.0f, 1.0f, 1.0f, 1.0f));

					if(m_SelectedCell == -1 && Button.Inside(m_SelectorMouse) && !m_LastMousePressed && m_MousePressed)
					{
						if(m_MousePressedKey == KEY_MOUSE_1)
							m_SelectedQty = pCells[x].m_Amount;
						else if(m_MousePressedKey == KEY_MOUSE_3)
							m_SelectedQty = pCells[x].m_Amount / 2;
						else
							m_SelectedQty = 1;

						if(m_SelectedQty > 0)
							m_SelectedCell = x;
						m_LastMousePressed = true;
					}
				}
			}
			else if(Button.Inside(m_SelectorMouse))
				DrawToolTipItemName(CurItemID);
		}
	}

	// Out of zone & Mouse
	if(m_SelectedCell != -1)
	{
		if(!m_LastMousePressed && m_MousePressed && !OrgModal.Inside(m_SelectorMouse))
		{
			DoMoveCell(m_SelectedCell, -1, m_SelectedQty);
			m_SelectedCell = -1;
			m_SelectedQty = 0;
			m_LastMousePressed = true;
		}
		else
		{
			RenderItem(pCells[m_SelectedCell].m_ItemId, vec2(m_SelectorMouse.x - 12.0f, m_SelectorMouse.y - 12.0f), 16.0f);

			TextRender()->TextColor(ColorRGBA(1.0f, 1.0f, 1.0f, 0.85f));
			char aBuf[8];
			str_format(aBuf, sizeof(aBuf), "x%d", m_SelectedQty);
			TextRender()->Text(m_SelectorMouse.x - 12.0f, m_SelectorMouse.y - 12.0f, 8.0f, aBuf);
			TextRender()->TextColor(ColorRGBA(1.0f, 1.0f, 1.0f, 1.0f));
		}
	}

	if(!m_MousePressed)
		m_LastMousePressed = false;
}

void CModalCell::DrawToolTipItemName(int ItemID)
{
	if(ItemID == 0 || m_SelectedCell != -1)
		return;

	char aItemName[64];

	if(ItemID < NUM_WEAPONS)
		str_copy(aItemName, g_pData->m_Weapons.m_aId[ItemID].m_pName, sizeof(aItemName));
	else
	{
		const CBlockManager::CBlockInfo *pBlockInfo = Collision()->BlockManager()->GetBlockInfo((unsigned char)(ItemID - NUM_WEAPONS));
		if(!pBlockInfo)
			return;
		str_copy(aItemName, pBlockInfo->m_aName, sizeof(aItemName));
	}

	const float TextWidth = TextRender()->TextWidth(8.0f, aItemName);
	CUIRect Tooltip;
	Tooltip.x = m_SelectorMouse.x - TextWidth / 2.0f - 2.0f;
	Tooltip.y = m_SelectorMouse.y + 24.0f;
	Tooltip.w = TextWidth + 7.0f;
	Tooltip.h = 8.0f + 4.0f;
	Tooltip.Draw(ColorRGBA(0.0f, 0.0f, 0.0f, 0.5f), IGraphics::CORNER_ALL, 3.0f);

	TextRender()->TextColor(ColorRGBA(1.0f, 1.0f, 1.0f, 0.85f));
	TextRender()->Text(m_SelectorMouse.x - TextWidth / 2, m_SelectorMouse.y + 24.0f, 8.0f, aItemName);
	TextRender()->TextColor(ColorRGBA(1.0f, 1.0f, 1.0f, 1.0f));
}

// MineTee: draw an inventory item (weapon sprite or block tile) at Pos.
// WeaponSize is fixed to 24x16 like in the original MineTee UI.
void CModalCell::RenderItem(int ItemID, vec2 Pos, float Scale)
{
	if(ItemID >= NUM_WEAPONS)
	{
		CLayers *pLayers = Layers();
		if(!pLayers || !pLayers->MineTeeLayer())
			return;

		const int ImageIndex = pLayers->MineTeeLayer()->m_Image;
		if(ImageIndex < 0 || ImageIndex >= GameClient()->m_MapImages.Num())
			return;

		Graphics()->TextureSet(GameClient()->m_MapImages.Get(ImageIndex));
		RenderTile((ItemID - NUM_WEAPONS) % CBlockManager::MAX_BLOCKS, vec2(Pos.x + 7.5f, Pos.y + 3.5f), Scale);
	}
	else
	{
		// weapons are drawn from their per-weapon skin textures (same handles
		// the statboard and the player renderer use), each texture contains
		// exactly the weapon sprite so a full-UV quad draws it correctly
		IGraphics::CTextureHandle Texture;
		switch(ItemID % NUM_WEAPONS)
		{
			case WEAPON_HAMMER:
				Texture = GameClient()->m_GameSkin.m_SpriteWeaponHammer;
				break;
			case WEAPON_HAMMER_STONE: // MineTee
				Texture = GameClient()->m_GameSkin.m_SpriteWeaponHammerStone;
				break;
			case WEAPON_HAMMER_IRON: // MineTee
				Texture = GameClient()->m_GameSkin.m_SpriteWeaponHammerIron;
				break;
			case WEAPON_GUN:
				Texture = GameClient()->m_GameSkin.m_SpriteWeaponGun;
				break;
			case WEAPON_SHOTGUN:
				Texture = GameClient()->m_GameSkin.m_SpriteWeaponShotgun;
				break;
			case WEAPON_GRENADE:
				Texture = GameClient()->m_GameSkin.m_SpriteWeaponGrenade;
				break;
			case WEAPON_RIFLE:
				// no dedicated skin sprite for the rifle, fall back to the laser
				Texture = GameClient()->m_GameSkin.m_SpriteWeaponLaser;
				break;
			case WEAPON_LASER:
				Texture = GameClient()->m_GameSkin.m_SpriteWeaponLaser;
				break;
			case WEAPON_NINJA:
				Texture = GameClient()->m_GameSkin.m_SpriteWeaponNinja;
				break;
			default:
				return;
		}
		if(!Texture.IsValid())
			return;

		Graphics()->TextureSet(Texture);
		Graphics()->QuadsBegin();
		Graphics()->SetColor(1.0f, 1.0f, 1.0f, 1.0f);
		// MineTee: scale relative to the 16px reference size so small HUD
		// icons (hotbar) shrink correctly; 16 keeps the previous size.
		const float ItemScale = Scale / 16.0f;
		IGraphics::CQuadItem QuadItem(Pos.x, Pos.y, 24.0f * ItemScale, 16.0f * ItemScale);
		Graphics()->QuadsDrawTL(&QuadItem, 1);
		Graphics()->QuadsEnd();
	}
}

// MineTee: draw one tile of the MineTee tileset (1024x1024 texture with a
// 16x16 grid of 64px tiles) as a Scale x Scale quad at Pos. Ported from the
// original CRenderTools::RenderTile; in UI space Scale is already in screen
// pixels, so the mipmap edge correction only uses the ratio between the
// rendered size and the original tile size.
void CModalCell::RenderTile(int Index, vec2 Pos, float Scale, float Alpha)
{
	Graphics()->QuadsBegin();
	Graphics()->SetColor(1.0f, 1.0f, 1.0f, Alpha);

	const float RefTileSize = 1024.0f / 32.0f;
	const float FinalTileScale = Scale / RefTileSize;

	// adjust the texture shift according to mipmap level
	const float TexSize = 1024.0f;
	const float Frac = (1.25f / TexSize) * (1.0f / FinalTileScale);
	const float Nudge = (0.5f / TexSize) * (1.0f / FinalTileScale);

	const float TileSize = 1024.0f / 16.0f;
	const int Tx = Index % 16;
	const int Ty = Index / 16;
	const float Px0 = Tx * TileSize;
	const float Py0 = Ty * TileSize;
	const float Px1 = Px0 + TileSize - 1.0f;
	const float Py1 = Py0 + TileSize - 1.0f;

	const float x0 = Nudge + Px0 / TexSize + Frac;
	const float y0 = Nudge + Py0 / TexSize + Frac;
	const float x1 = Nudge + Px1 / TexSize - Frac;
	const float y1 = Nudge + Py0 / TexSize + Frac;
	const float x2 = Nudge + Px1 / TexSize - Frac;
	const float y2 = Nudge + Py1 / TexSize - Frac;
	const float x3 = Nudge + Px0 / TexSize + Frac;
	const float y3 = Nudge + Py1 / TexSize - Frac;

	Graphics()->QuadsSetSubsetFree(x0, y0, x1, y1, x2, y2, x3, y3);
	IGraphics::CQuadItem QuadItem(Pos.x, Pos.y, Scale, Scale);
	Graphics()->QuadsDrawTL(&QuadItem, 1);

	Graphics()->QuadsEnd();
}