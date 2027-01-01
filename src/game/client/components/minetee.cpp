/* (c) Alexandre Díaz. See licence.txt in the root of the distribution for more information. */
/* If you are missing that file, acquire a complete release at https://github.com/CytraL/MineTee */
#include <base/system.h>
#include <engine/graphics.h>
#include <engine/keys.h>
#include <engine/shared/config.h>
#include <engine/shared/protocol_ex.h>
#include <engine/textrender.h>

#include <game/block_manager.h>
#include <game/client/gameclient.h>
#include <game/client/render.h>
#include <game/collision.h>
#include <game/generated/protocol.h>
#include <game/layers.h>
#include <game/server/cell_data.h>

#include <algorithm>

#include "mapimages.h"
#include "minetee.h"

// cell grid metrics of the modal window
enum
{
	MT_WINDOW_CELL = 40,
	MT_WINDOW_MARGIN = 3,
	MT_WINDOW_COLS = 9, // NUM_MT_CELLS_HOTBAR, the inventory rows per line
};

// CUIRect gained no point hit test helper, CUI keeps one privately
static bool RectContains(const CUIRect *pRect, const vec2 &Point)
{
	return Point.x >= pRect->x && Point.x <= pRect->x + pRect->w && Point.y >= pRect->y &&
	       Point.y <= pRect->y + pRect->h;
}

CMinetee::CMinetee()
{
	OnReset();
}

void CMinetee::OnConsoleInit()
{
	// the original MineTee client console commands, bound to e / i by default
	Console()->Register("active_block", "", CFGFLAG_CLIENT, ConActiveBlock, this, "Activate the MineTee block you aim at");
	Console()->Register("open_inventory", "", CFGFLAG_CLIENT, ConOpenInventory, this, "Open or close the MineTee inventory");
}

void CMinetee::OnReset()
{
	m_CellsValid = false;
	mem_zero(m_aCellItems, sizeof(m_aCellItems));
	mem_zero(m_aCellAmounts, sizeof(m_aCellAmounts));
	m_NumChestCells = NUM_MT_CELLS_CHEST;
	m_ExtendedCells = false;
	m_WindowType = CELLS_MT_NONE;
	m_SelectorMouse = vec2(0.0f, 0.0f);
	m_MousePressed = false;
	m_MousePressedKey = 0;
	m_SelectedCell = -1;
	m_SelectedQty = 0;
}

void CMinetee::OnMessage(int MsgType, void *pRawMsg)
{
	if(MsgType == NETMSGTYPE_SV_MTCHESTCELLS)
	{
		if(!Client()->ServerHasCapability(SERVERCAPFLAG_MINETEEEXTENDEDCELLS))
			return;
		CNetMsg_Sv_MtChestCells *pMsg = (CNetMsg_Sv_MtChestCells *)pRawMsg;
		const int NumItems = clamp(pMsg->m_NumItems, 0, (int)NUM_MT_CELLS_CHEST_MAX);
		for(int i = 0; i < NUM_MT_CELLS_CHEST_MAX; i++)
		{
			const int Index = MT_CELLS_CHEST_BASE + i;
			m_aCellItems[Index] = i < NumItems ? (unsigned char)pMsg->m_aItemId[i] : 0;
			m_aCellAmounts[Index] = i < NumItems ? (unsigned char)pMsg->m_aAmount[i] : 0;
		}
		m_NumChestCells = NumItems;
		// This message is sent after the legacy open-chest message. Its arrival
		// also proves that the server accepted our capability response.
		m_ExtendedCells = true;
		return;
	}

	if(MsgType != NETMSGTYPE_SV_MTCELLS)
		return;

	CNetMsg_Sv_MtCells *pMsg = (CNetMsg_Sv_MtCells *)pRawMsg;

	// The view types address zones of the global grid, an inventory view is
	// also the data-only feed keeping those rows fresh under other windows.
	// Craft cells use the extended internal base even on the legacy wire.
	int Base = -1;
	int ZoneCells = 0;
	switch(pMsg->m_CellType)
	{
	case CELLS_MT_INVENTORY:
		Base = MT_CELLS_INVENTORY_BASE;
		ZoneCells = NUM_MT_CELLS_INVENTORY;
		break;
	case CELLS_MT_CHEST:
		Base = MT_CELLS_CHEST_BASE;
		ZoneCells = NUM_MT_CELLS_CHEST;
		break;
	case CELLS_MT_CRAFT_TABLE:
		Base = MT_CELLS_CRAFT_BASE_EXTENDED;
		ZoneCells = NUM_MT_CELLS_CRAFT;
		break;
	default:
		break;
	}

	if(Base < 0)
	{
		// CELLS_MT_NONE closes the window (toggle press, walk away, death)
		CloseWindow();
		return;
	}

	const int NumItems = clamp(pMsg->m_NumItems, 0, ZoneCells);
	if(pMsg->m_CellType == CELLS_MT_CHEST)
	{
		// A legacy chest push is authoritative for the old nine-cell view and
		// clears any stale extended cells left by a previous window.
		for(int i = 0; i < NUM_MT_CELLS_CHEST_MAX; i++)
		{
			const int Index = MT_CELLS_CHEST_BASE + i;
			m_aCellItems[Index] = i < NumItems ? (unsigned char)pMsg->m_aItemId[i] : 0;
			m_aCellAmounts[Index] = i < NumItems ? (unsigned char)pMsg->m_aAmount[i] : 0;
		}
		m_NumChestCells = NUM_MT_CELLS_CHEST;
		m_ExtendedCells = false;
	}
	else
	{
		for(int i = 0; i < ZoneCells; i++)
		{
			const int Index = Base + i;
			if(i < NumItems)
			{
				m_aCellItems[Index] = (unsigned char)pMsg->m_aItemId[i];
				m_aCellAmounts[Index] = (unsigned char)pMsg->m_aAmount[i];
			}
			else
			{
				m_aCellItems[Index] = 0;
				m_aCellAmounts[Index] = 0;
			}
		}
	}
	if(pMsg->m_CellType == CELLS_MT_INVENTORY)
		m_CellsValid = true;

	// an m_Open=0 inventory feed with another window open only refreshes data
	if(pMsg->m_Open)
	{
		// ddnet locks the real cursor to the screen center in game and offers
		// no warp, so the window's own selector starts there on every open
		if(m_WindowType == CELLS_MT_NONE)
			m_SelectorMouse = vec2(0.0f, 0.0f);
		m_WindowType = pMsg->m_CellType;
		if(pMsg->m_CellType != CELLS_MT_CHEST)
			m_ExtendedCells = false;
	}
}

void CMinetee::CloseWindow()
{
	m_WindowType = CELLS_MT_NONE;
	m_NumChestCells = NUM_MT_CELLS_CHEST;
	m_ExtendedCells = false;
	m_SelectedCell = -1;
	m_SelectedQty = 0;
	m_MousePressed = false;
}

int CMinetee::FirstBlockSlot() const
{
	if(!m_CellsValid)
		return -1;

	// Prefer the cell selected by the 1..9 hotbar keys. The fallback keeps the
	// original two-slot clients useful: their input has no MineTee selection,
	// so the first placeable block is used just as it was before P2.
	const int Wanted = m_pClient->m_Controls.m_aInputData[g_Config.m_ClDummy].m_WantedWeapon;
	if(Wanted >= 1 && Wanted <= NUM_MT_CELLS_HOTBAR)
	{
		const int Slot = Wanted - 1;
		if(m_aCellAmounts[Slot] > 0 && IsBlockCell(m_aCellItems[Slot]))
			return Slot;
		// A valid hotbar key selects that cell exactly. In particular, selecting
		// a weapon must not unexpectedly place a block from another cell.
		return -1;
	}
	for(int i = 0; i < NUM_MT_CELLS_HOTBAR; i++)
	{
		if(m_aCellAmounts[i] > 0 && IsBlockCell(m_aCellItems[i]))
			return i;
	}
	return -1;
}

void CMinetee::SendInput(int PutBlock, int WantedX, int WantedY, int UseBlock, int OpenInventory, int ActiveBlock)
{
	if(Client()->State() != IClient::STATE_ONLINE)
		return;

	const bool LargeCoordinates = WantedX < -1 || WantedX > 1023 || WantedY < -1 || WantedY > 1023;
	if(LargeCoordinates)
	{
		if(!Client()->ServerHasCapability(SERVERCAPFLAG_MINETEE_LARGEINPUT))
		{
			// The legacy message cannot represent this tile. Preserve an inventory
			// pulse, but never place/use a clamped tile by mistake.
			if(OpenInventory)
			{
				CNetMsg_Cl_MtInput Msg = {};
				Msg.m_OpenInventory = 1;
				Msg.m_WantedX = -1;
				Msg.m_WantedY = -1;
				Client()->SendPackMsgActive(&Msg, MSGFLAG_VITAL | MSGFLAG_FLUSH);
			}
			return;
		}
		CNetMsg_Cl_MtInputLarge Msg;
		Msg.m_ActiveBlock = ActiveBlock;
		Msg.m_OpenInventory = OpenInventory;
		Msg.m_WantedX = WantedX;
		Msg.m_WantedY = WantedY;
		Msg.m_PutBlock = PutBlock;
		Msg.m_UseBlock = UseBlock;
		Client()->SendPackMsgActive(&Msg, MSGFLAG_VITAL | MSGFLAG_FLUSH);
		return;
	}

	CNetMsg_Cl_MtInput Msg;
	Msg.m_ActiveBlock = ActiveBlock;
	Msg.m_OpenInventory = OpenInventory;
	Msg.m_WantedX = WantedX;
	Msg.m_WantedY = WantedY;
	Msg.m_PutBlock = PutBlock;
	Msg.m_UseBlock = UseBlock;
	Client()->SendPackMsgActive(&Msg, MSGFLAG_VITAL | MSGFLAG_FLUSH);
}

bool CMinetee::SendMoveCell(int From, int To, int Qty)
{
	if(Client()->State() != IClient::STATE_ONLINE || From < 0 || From >= MT_CELLS_TOTAL_EXTENDED ||
		To < -1 || To >= MT_CELLS_TOTAL_EXTENDED || From == To || Qty <= 0 || Qty > 255)
		return false;

	if(m_ExtendedCells)
	{
		CNetMsg_Cl_MtMoveChestCell Msg;
		Msg.m_From = From;
		Msg.m_To = To;
		Msg.m_Qty = Qty;
		Client()->SendPackMsgActive(&Msg, MSGFLAG_VITAL | MSGFLAG_FLUSH);
		return true;
	}

	const int LegacyFrom = MtCellIndexToLegacy(From);
	const int LegacyTo = To == -1 ? -1 : MtCellIndexToLegacy(To);
	if(LegacyFrom < 0 || (To != -1 && LegacyTo < 0))
		return false;

	CNetMsg_Cl_MtMoveCell Msg;
	Msg.m_From = LegacyFrom;
	Msg.m_To = LegacyTo;
	Msg.m_Qty = Qty;
	Client()->SendPackMsgActive(&Msg, MSGFLAG_VITAL | MSGFLAG_FLUSH);
	return true;
}

void CMinetee::DoMoveCell(int From, int To, int Qty)
{
	if(From < 0 || From >= MT_CELLS_TOTAL_EXTENDED || To < -1 || To >= MT_CELLS_TOTAL_EXTENDED ||
		From == To || Qty <= 0 || Qty > 255)
		return;

	const int CraftResult = MT_CELLS_CRAFT_BASE_EXTENDED + NUM_MT_CELLS_CRAFT - 1;
	if(To == CraftResult)
		return;

	CCellData FromCell = {m_aCellItems[From], m_aCellAmounts[From]};
	if(FromCell.m_ItemId == 0 || FromCell.m_Amount == 0 || Qty > FromCell.m_Amount)
		return;

	CCellData ToCell = {};
	CCellData *pToCell = nullptr;
	if(To != -1)
	{
		ToCell = {m_aCellItems[To], m_aCellAmounts[To]};
		pToCell = &ToCell;
	}

	if(From == CraftResult)
	{
		// Craft results are server transactions: the server either inserts the
		// whole result and consumes the recipe or creates one complete drop.
		if(Qty != FromCell.m_Amount ||
			(To != -1 && (To < MT_CELLS_INVENTORY_BASE || To >= MT_CELLS_CHEST_BASE)))
			return;
		SendMoveCell(From, To, Qty);
		return;
	}

	// Simulate the complete ordinary move before sending or changing the mirror.
	// A rejected move therefore cannot look successful until the next refresh.
	CCellData NewFrom = FromCell;
	CCellData NewTo = ToCell;
	if(!MoveCellData(&NewFrom, pToCell ? &NewTo : nullptr, Qty) || !SendMoveCell(From, To, Qty))
		return;

	m_aCellItems[From] = NewFrom.m_ItemId;
	m_aCellAmounts[From] = NewFrom.m_Amount;
	if(pToCell)
	{
		m_aCellItems[To] = NewTo.m_ItemId;
		m_aCellAmounts[To] = NewTo.m_Amount;
	}
}

void CMinetee::PlaceBlock()
{
	if(m_WindowType != CELLS_MT_NONE)
		return;
	if(!m_pClient->m_Snap.m_pLocalCharacter)
		return;
	const int Slot = FirstBlockSlot();
	if(Slot < 0)
		return;

	// replay of the MineTee placement ray (see CGameControllerMineTee::
	// OnClientPutBlock): aim is the mouse offset, probe past the character,
	// back off the hit and floor it into the mt-break tile grid
	const vec2 Aim = m_pClient->m_Controls.m_aMousePos[g_Config.m_ClDummy];
	if(length(Aim) < 1.0f)
		return;
	const vec2 Direction = normalize(Aim);
	const vec2 Start = m_pClient->m_LocalCharacterPos + Direction * 38.0f;
	vec2 Hit;
	if(!Collision()->IntersectLine(Start, Start + Direction * 512.0f, &Hit, nullptr))
		return;

	// MineTee backs the hit point up by exactly 8px into the free cell in
	// front of the wall and refuses the spot when it is too close to the tee
	// (the same 42px floor the original CCharacter::OnInput enforced)
	vec2 Finish = Hit - Direction * 8.0f;
	if(Collision()->CheckPoint(Finish) || distance(m_pClient->m_LocalCharacterPos, Finish) < 42.0f)
		return;

	const int Width = Collision()->GetWidth();
	const int Height = Collision()->GetHeight();
	const int TileX = clamp((int)Finish.x / 32, 0, Width - 1);
	const int TileY = clamp((int)Finish.y / 32, 0, Height - 1);

	SendInput(1, TileX, TileY, 0, 0, Slot + 1);
}

void CMinetee::UseBlock()
{
	if(m_WindowType != CELLS_MT_NONE)
	{
		return;
	}
	if(!m_pClient->m_Snap.m_pLocalCharacter)
	{
		return;
	}

	// same ray as PlaceBlock, but the solid tile it hits is the block to use;
	// the client decides it here because the aim offset the server holds may be
	// stale (ddnet predicted inputs) when the message is processed
	const vec2 Aim = m_pClient->m_Controls.m_aMousePos[g_Config.m_ClDummy];
	if(length(Aim) < 1.0f)
	{
		return;
	}
	const vec2 Direction = normalize(Aim);
	const vec2 Start = m_pClient->m_LocalCharacterPos + Direction * 12.0f;

	// march the ray in small steps and stop on the first MineTee block; ddnet's
	// IntersectLine is not usable here because many functional blocks (chests,
	// craft tables) are mirrored as TILE_NOHOOK, not TILE_SOLID
	vec2 Inside;
	bool Found = false;
	for(float f = 0.0f; f <= 480.0f; f += 4.0f)
	{
		const vec2 Probe = Start + Direction * f;
		const CTile *pTile = Collision()->MineTeeTileAt(Probe);
		if(pTile && pTile->m_Index != 0)
		{
			Inside = Probe;
			Found = true;
			break;
		}
	}
	if(!Found)
		return;

	const int Width = Collision()->GetWidth();
	const int Height = Collision()->GetHeight();
	const int TileX = clamp((int)Inside.x / 32, 0, Width - 1);
	const int TileY = clamp((int)Inside.y / 32, 0, Height - 1);

	SendInput(0, TileX, TileY, 1, 0, 0);
}

void CMinetee::ToggleInventory()
{
	if(!m_pClient->m_Snap.m_pLocalCharacter)
		return;
	// the server toggles the view and answers with Sv_MtCells, open or closed
	SendInput(0, -1, -1, 0, 1, 0);
}

void CMinetee::ConActiveBlock(IConsole::IResult *pResult, void *pUserData)
{
	((CMinetee *)pUserData)->UseBlock();
}

void CMinetee::ConOpenInventory(IConsole::IResult *pResult, void *pUserData)
{
	((CMinetee *)pUserData)->ToggleInventory();
}

void CMinetee::DrawCellIcon(float X, float Y, float Size, int ItemID)
{
	IGraphics::CTextureHandle Tex = IGraphics::CTextureHandle();
	vec2 Subset = vec2(0.0f, 0.0f);
	vec2 SubsetSize = vec2(1.0f, 1.0f);
	if(ItemID > 0 && ItemID <= NUM_WEAPONS)
	{
		if(!m_pClient->m_GameSkin.m_aSpriteWeapons[ItemID - 1].IsValid())
			return;
		Tex = m_pClient->m_GameSkin.m_aSpriteWeapons[ItemID - 1];
	}
	else if(IsExtendedWeaponCell(ItemID))
	{
		// The original stone/iron hammers share the wooden hammer sprite in the
		// DDNet atlas; their distinct inventory ids remain intact on the server.
		Tex = m_pClient->m_GameSkin.m_aSpriteWeapons[WEAPON_HAMMER];
	}
	else if(IsBlockCell(ItemID))
	{
		const CMapItemLayerTilemap *pTmap = m_pClient->Layers()->MineTeeLayer();
		if(!pTmap || pTmap->m_Image < 0)
			return;
		Tex = m_pClient->m_MapImages.Get(pTmap->m_Image);
		if(!Tex.IsValid())
			return;
		// the mt-* tileset atlas, 16x16 cells, block id = cell index
		const int Cell = (ItemID - NUM_WEAPONS) % CBlockManager::MAX_BLOCKS;
		Subset.x = (Cell % 16) / 16.0f;
		Subset.y = (Cell / 16) / 16.0f;
		SubsetSize = vec2(1.0f / 16.0f, 1.0f / 16.0f);
	}

	// threaded graphics demand TextureSet outside of QuadsBegin/QuadsEnd
	Graphics()->TextureSet(Tex);
	Graphics()->QuadsBegin();
	Graphics()->SetColor(1.0f, 1.0f, 1.0f, 1.0f);
	Graphics()->QuadsSetSubset(Subset.x, Subset.y, Subset.x + SubsetSize.x, Subset.y + SubsetSize.y);
	IGraphics::CQuadItem Quad(X, Y, Size, Size);
	Graphics()->QuadsDrawTL(&Quad, 1);
	Graphics()->QuadsEnd();
}

void CMinetee::DrawCellAmount(float X, float Y, int Index)
{
	int Amount = m_aCellAmounts[Index];
	if(m_SelectedCell == Index)
		Amount -= m_SelectedQty;
	if(Amount <= 1)
		return;

	char aBuf[8];
	str_format(aBuf, sizeof(aBuf), "x%d", Amount);
	TextRender()->Text(X, Y, 10.0f, aBuf, -1.0f);
}

void CMinetee::DrawToolTipItemName(int ItemID, const vec2 &Mouse)
{
	if(ItemID == 0 || m_SelectedCell != -1)
		return;

	static const char *s_apapWeaponNames[] = {"Hammer", "Gun", "Shotgun", "Grenade", "Laser", "Ninja"};
	char aName[32] = "";
	if(ItemID > 0 && ItemID <= NUM_WEAPONS)
	{
		if(ItemID - 1 < (int)(sizeof(s_apapWeaponNames) / sizeof(s_apapWeaponNames[0])))
			str_copy(aName, s_apapWeaponNames[ItemID - 1], sizeof(aName));
	}
	else if(ItemID == MT_EXTENDED_WEAPON_CELL_STONE)
		str_copy(aName, "Hammer Stone", sizeof(aName));
	else if(ItemID == MT_EXTENDED_WEAPON_CELL_IRON)
		str_copy(aName, "Hammer Iron", sizeof(aName));
	else if(IsBlockCell(ItemID))
	{
		const CBlockManager::CBlockInfo *pInfoBlock = m_pClient->BlockManager()->GetBlockInfo(ItemID - NUM_WEAPONS);
		if(pInfoBlock)
			str_copy(aName, pInfoBlock->m_aName, sizeof(aName));
	}
	if(!aName[0])
		return;

	const float TextWidth = TextRender()->TextWidth(10.0f, aName, -1.0f);
	CUIRect Tooltip;
	Tooltip.x = Mouse.x - TextWidth / 2.0f - 2.0f;
	Tooltip.y = Mouse.y + 24.0f;
	Tooltip.w = TextWidth + 7.0f;
	Tooltip.h = 18.0f;
	Tooltip.Draw(ColorRGBA(0.0f, 0.0f, 0.0f, 0.5f), IGraphics::CORNER_ALL, 3.0f);

	TextRender()->TextColor(1.0f, 1.0f, 1.0f, 0.85f);
	TextRender()->Text(Mouse.x - TextWidth / 2.0f, Mouse.y + 24.0f, 10.0f, aName, -1.0f);
	TextRender()->TextColor(TextRender()->DefaultTextColor());
}

void CMinetee::RenderCellButton(CUIRect Button, int Index, const vec2 &Mouse)
{
	Button.Margin(MT_WINDOW_MARGIN, &Button);
	Button.Draw(ColorRGBA(1.0f, 1.0f, 1.0f, 0.5f), IGraphics::CORNER_NONE, 0.0f);

	const bool Hovered = RectContains(&Button, Mouse);
	const bool Press = m_MousePressed;
	const int ItemID = m_aCellItems[Index];

	if(m_SelectedCell != -1)
	{
		// drop the held stack into this cell
		if(Hovered && Press)
		{
			// clicking the cell the stack came from just puts it back, the
			// server ignores From == To and an optimistic mirror would erase
			// the stack from the window until the next full view
			if(Index != m_SelectedCell)
				DoMoveCell(m_SelectedCell, Index, m_SelectedQty);
			m_SelectedCell = -1;
			m_SelectedQty = 0;
		}
	}
	else if(ItemID != 0 && Hovered && Press)
	{
		// MineTee pickups: mouse1 the whole stack, mouse3 half of it, mouse2 one
		int Qty = 1;
		if(m_MousePressedKey == KEY_MOUSE_1)
			Qty = m_aCellAmounts[Index];
		else if(m_MousePressedKey == KEY_MOUSE_3)
			Qty = m_aCellAmounts[Index] / 2;
		if(Qty > 0)
		{
			m_SelectedCell = Index;
			m_SelectedQty = Qty;
		}
	}

	if(ItemID != 0 && !(m_SelectedCell == Index && m_aCellAmounts[Index] - m_SelectedQty <= 0))
	{
		// block tiles need a wider cell than the weapon sprites, MineTee centered
		// both on the same 16 px square, this port draws 24 UI units
		const float Scale = IsBlockCell(ItemID) ? 24.0f : 16.0f;
		DrawCellIcon(Button.x + Button.w / 2.0f - Scale / 2.0f, Button.y + Button.h / 2.0f - Scale / 2.0f, Scale,
			ItemID);

		TextRender()->TextColor(1.0f, 1.0f, 1.0f, 0.85f);
		DrawCellAmount(Button.x + 2.0f, Button.y + 1.0f, Index);
		TextRender()->TextColor(TextRender()->DefaultTextColor());
	}

	if(Hovered && ItemID != 0 && m_SelectedCell == -1)
		DrawToolTipItemName(ItemID, Mouse);
}

void CMinetee::RenderCellZone(const CUIRect &Zone, int BaseIndex, int NumRows, int NumCols, const vec2 &Mouse)
{
	CUIRect Remaining = Zone;
	for(int y = 0; y < NumRows; y++)
	{
		CUIRect Line;
		Remaining.HSplitTop(MT_WINDOW_CELL, &Line, &Remaining);
		CUIRect Rest = Line;
		for(int x = 0; x < NumCols; x++)
		{
			CUIRect Cell;
			Rest.VSplitLeft(Line.w / NumCols, &Cell, &Rest);
			RenderCellButton(Cell, BaseIndex + y * NumCols + x, Mouse);
		}
	}
}

void CMinetee::RenderBackground(const CUIRect &Screen, CUIRect *pBody, CUIRect *pPanel)
{
	enum
	{
		NUM_WINDOW_VIEWS = 4,
	};
	static const char *s_apapTitles[NUM_WINDOW_VIEWS] = {"", "CHEST", "INVENTORY", "CRAFT TABLE"};

	// the original sized the modal from the main view rows, a fixed grid reads
	// the same on ddnet's 1920x1080 ui units
	int Rows = 3;
	if(m_WindowType == CELLS_MT_CHEST)
	{
		const int ChestRows = clamp((m_NumChestCells + MT_WINDOW_COLS - 1) / MT_WINDOW_COLS,
			0, NUM_MT_CELLS_CHEST_MAX / MT_WINDOW_COLS);
		Rows = ChestRows + 3; // chest rows + inventory rows
	}
	else if(m_WindowType == CELLS_MT_CRAFT_TABLE)
		Rows = 6; // 3x3 craft grid rows + inventory rows, the result floats
			  // in the column right of the grid

	float PanelW = MT_WINDOW_COLS * MT_WINDOW_CELL + 4.0f * MT_WINDOW_MARGIN;
	if(m_WindowType == CELLS_MT_CRAFT_TABLE)
		PanelW += MT_WINDOW_CELL + 4.0f * MT_WINDOW_MARGIN; // room beside the 3x3 grid

	float PanelH = 30.0f + Rows * MT_WINDOW_CELL + 4.0f * MT_WINDOW_MARGIN;
	CUIRect Panel;
	Panel.w = PanelW;
	Panel.h = PanelH;
	Panel.x = Screen.x + (Screen.w - PanelW) / 2.0f;
	Panel.y = Screen.y + (Screen.h - PanelH) / 2.0f;
	Panel.Draw(ColorRGBA(0.0f, 0.0f, 0.0f, 0.5f), IGraphics::CORNER_T, 10.0f);

	TextRender()->TextColor(1.0f, 1.0f, 1.0f, 0.85f);
	TextRender()->Text(Panel.x + 8.0f, Panel.y + 4.0f, 20.0f, s_apapTitles[m_WindowType], -1.0f);
	TextRender()->TextColor(TextRender()->DefaultTextColor());

	CUIRect Body = Panel;
	Body.y += 30.0f;
	Body.h -= 30.0f;
	Body.Margin(2.0f, &Body);
	*pPanel = Panel;
	*pBody = Body;
}

void CMinetee::OnRender()
{
	if(m_WindowType == CELLS_MT_NONE || Client()->State() != IClient::STATE_ONLINE)
		return;
	if(m_pClient->m_Menus.IsActive() || m_pClient->m_Snap.m_SpecInfo.m_Active)
		return;

	CUIRect Screen = *UI()->Screen();
	Graphics()->MapScreen(Screen.x, Screen.y, Screen.w, Screen.h);
	Graphics()->BlendNormal();
	Graphics()->TextureSet(IGraphics::CTextureHandle());

	// screen centered cursor, clamp to the screen like CEmoticon does
	m_SelectorMouse.x = clamp(m_SelectorMouse.x, -Screen.w / 2.0f, Screen.w / 2.0f);
	m_SelectorMouse.y = clamp(m_SelectorMouse.y, -Screen.h / 2.0f, Screen.h / 2.0f);
	const vec2 Mouse = Screen.Center() + m_SelectorMouse;

	CUIRect Body, Panel;
	RenderBackground(Screen, &Body, &Panel);

	// the window reads the global grid mirror, so cells of the open view and
	// of the always-fresh inventory can be shown together (chest next to it)
	if(m_WindowType == CELLS_MT_INVENTORY)
		RenderCellZone(Body, MT_CELLS_INVENTORY_BASE, 3, MT_WINDOW_COLS, Mouse);
	else if(m_WindowType == CELLS_MT_CHEST)
	{
		const int ChestRows = clamp((m_NumChestCells + MT_WINDOW_COLS - 1) / MT_WINDOW_COLS,
			0, NUM_MT_CELLS_CHEST_MAX / MT_WINDOW_COLS);
		if(ChestRows > 0)
		{
			RenderCellZone(Body, MT_CELLS_CHEST_BASE, ChestRows, MT_WINDOW_COLS, Mouse);
			CUIRect Zone = Body;
			Zone.HSplitTop(ChestRows * MT_WINDOW_CELL, nullptr, &Zone);
			RenderCellZone(Zone, MT_CELLS_INVENTORY_BASE, 3, MT_WINDOW_COLS, Mouse);
		}
		else
			RenderCellZone(Body, MT_CELLS_INVENTORY_BASE, 3, MT_WINDOW_COLS, Mouse);
	}
	else if(m_WindowType == CELLS_MT_CRAFT_TABLE)
	{
		CUIRect Grid, Results, Zone = Body;
		Zone.HSplitTop(3 * MT_WINDOW_CELL, &Grid, &Zone);
		Grid.VSplitLeft(3.0f * MT_WINDOW_CELL, &Grid, &Results);
		RenderCellZone(Grid, MT_CELLS_CRAFT_BASE_EXTENDED, 3, 3, Mouse);

		CUIRect ResultCell = Results;
		ResultCell.Margin((ResultCell.w - MT_WINDOW_CELL) / 2.0f, &ResultCell);
		ResultCell.y += (ResultCell.h - MT_WINDOW_CELL) / 2.0f;
		ResultCell.h = MT_WINDOW_CELL;
		RenderCellButton(ResultCell, MT_CELLS_CRAFT_BASE_EXTENDED + NUM_MT_CELLS_CRAFT - 1, Mouse);

		RenderCellZone(Zone, MT_CELLS_INVENTORY_BASE, 3, MT_WINDOW_COLS, Mouse);
	}

	// the held stack follows the cursor; dropping it outside the panel throws
	// the items to the ground, like the original modal cell
	if(m_SelectedCell != -1)
	{
		if(m_MousePressed && !RectContains(&Panel, Mouse))
		{
			DoMoveCell(m_SelectedCell, -1, m_SelectedQty);
			m_SelectedCell = -1;
			m_SelectedQty = 0;
		}
		else
		{
			const int ItemID = m_aCellItems[m_SelectedCell];
			const float Scale = IsBlockCell(ItemID) ? 24.0f : 16.0f;
			DrawCellIcon(Mouse.x - Scale / 2.0f, Mouse.y - Scale / 2.0f, Scale, ItemID);

			TextRender()->TextColor(1.0f, 1.0f, 1.0f, 0.85f);
			char aBuf[8];
			str_format(aBuf, sizeof(aBuf), "x%d", m_SelectedQty);
			TextRender()->Text(Mouse.x - 12.0f, Mouse.y - 12.0f, 10.0f, aBuf, -1.0f);
			TextRender()->TextColor(TextRender()->DefaultTextColor());
		}
	}

	RenderTools()->RenderCursor(Mouse, 24.0f);

	// the mouse press is a one-render-frame latch, the modal window consumes
	// it here whether or not the release already landed in the same input batch
	m_MousePressed = false;
	m_MousePressedKey = 0;
}

bool CMinetee::OnCursorMove(float x, float y, IInput::ECursorType CursorType)
{
	if(m_WindowType == CELLS_MT_NONE || m_pClient->m_Menus.IsActive())
		return false;

	UI()->ConvertMouseMove(&x, &y, CursorType);
	m_SelectorMouse += vec2(x, y);
	return true;
}

bool CMinetee::OnInput(const IInput::CEvent &Event)
{
	if(m_WindowType != CELLS_MT_NONE)
	{
		// the modal window owns the mouse buttons while open so cell clicks
		// never swing the hammer or throw the hook (MineTee CModalCell)
		if(Event.m_Key == KEY_MOUSE_1 || Event.m_Key == KEY_MOUSE_2 || Event.m_Key == KEY_MOUSE_3)
		{
			if(Event.m_Flags & IInput::FLAG_PRESS)
			{
				// latch the press, a fast click's release can land in the same
				// input batch and would erase the edge before the window renders
				m_MousePressed = true;
				m_MousePressedKey = Event.m_Key;
			}
			return true;
		}

		if(Event.m_Key == KEY_ESCAPE && (Event.m_Flags & IInput::FLAG_PRESS))
		{
			// MineTee's escape: throw whatever the cursor holds away, close
			// the window, and hand the rest of the key press to ddnet
			if(m_SelectedCell != -1)
				DoMoveCell(m_SelectedCell, -1, m_SelectedQty);
			CloseWindow();
			ToggleInventory();
			return true;
		}

		// movement keys keep working, walking out of reach closes the window
		return false;
	}

	if(Event.m_Key == KEY_MOUSE_1)
	{
		// A selected block consumes mouse1 for placement instead of firing the
		// hammer. Weapon cells keep DDNet's ordinary click-to-swing behavior.
		if((Event.m_Flags & IInput::FLAG_PRESS) && FirstBlockSlot() >= 0)
		{
			PlaceBlock();
			return true;
		}
	}

	// Mouse2 always remains DDNet's hook, including while a block is selected.
	return false;
}
