/* (c) Alexandre Díaz. See licence.txt in the root of the distribution for more information. */
/* If you are missing that file, acquire a complete release at https://github.com/CytraL/MineTee */
#include <base/system.h>
#include <engine/keys.h>
#include <engine/shared/config.h>

#include <game/client/gameclient.h>
#include <game/collision.h>
#include <game/generated/protocol.h>
#include <game/server/cell_data.h>

#include "minetee.h"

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
	m_HotbarValid = false;
	mem_zero(m_aHotbarItems, sizeof(m_aHotbarItems));
	mem_zero(m_aHotbarAmounts, sizeof(m_aHotbarAmounts));
	m_WindowType = CELLS_MT_NONE;
	m_WindowNumItems = 0;
	mem_zero(m_aWindowItems, sizeof(m_aWindowItems));
	mem_zero(m_aWindowAmounts, sizeof(m_aWindowAmounts));
}

void CMinetee::OnMessage(int MsgType, void *pRawMsg)
{
	if(MsgType != NETMSGTYPE_SV_MTCELLS)
		return;

	CNetMsg_Sv_MtCells *pMsg = (CNetMsg_Sv_MtCells *)pRawMsg;
	const int NumItems = clamp(pMsg->m_NumItems, 0, static_cast<int>(MT_CELLS_TOTAL));

	if(pMsg->m_Open && pMsg->m_CellType != CELLS_MT_NONE)
	{
		// a full view snapshot of the server-side window
		m_WindowType = pMsg->m_CellType;
		m_WindowNumItems = NumItems;
		for(int i = 0; i < NumItems; i++)
		{
			m_aWindowItems[i] = (unsigned char)pMsg->m_aItemId[i];
			m_aWindowAmounts[i] = (unsigned char)pMsg->m_aAmount[i];
		}
		for(int i = NumItems; i < MT_CELLS_TOTAL; i++)
		{
			m_aWindowItems[i] = 0;
			m_aWindowAmounts[i] = 0;
		}
	}
	else if(!pMsg->m_Open)
	{
		if(pMsg->m_CellType == CELLS_MT_NONE)
		{
			// the server closed the window (toggle press, walk away, ...)
			m_WindowType = CELLS_MT_NONE;
			m_WindowNumItems = 0;
		}
		else if(pMsg->m_CellType == CELLS_MT_INVENTORY && NumItems >= NUM_MT_CELLS_HOTBAR)
		{
			// data-only hotbar feed, same cells the CHud hotbar renders
			for(int i = 0; i < NUM_MT_CELLS_HOTBAR; i++)
			{
				m_aHotbarItems[i] = (unsigned char)pMsg->m_aItemId[i];
				m_aHotbarAmounts[i] = (unsigned char)pMsg->m_aAmount[i];
			}
			m_HotbarValid = true;
		}
	}
}

int CMinetee::FirstBlockSlot() const
{
	if(!m_HotbarValid)
		return -1;

	// the two fast-bar placement slots, mirrors NUM_ACTIVE_BLOCKS on the
	// server and the 0..2 range of Cl_MtInput on the wire; item ids below
	// NUM_WEAPONS are the DDNet weapons the fast bar cannot place
	enum
	{
		NUM_MT_ACTIVE_BLOCKS = 2
	};
	for(int i = 0; i < NUM_MT_ACTIVE_BLOCKS && i < NUM_MT_CELLS_HOTBAR; i++)
	{
		if(m_aHotbarAmounts[i] > 0 && m_aHotbarItems[i] >= NUM_WEAPONS)
			return i;
	}
	return -1;
}

void CMinetee::SendInput(int PutBlock, int WantedX, int WantedY, int UseBlock, int OpenInventory, int ActiveBlock)
{
	if(Client()->State() != IClient::STATE_ONLINE)
		return;

	CNetMsg_Cl_MtInput Msg;
	Msg.m_ActiveBlock = ActiveBlock;
	Msg.m_OpenInventory = OpenInventory;
	Msg.m_WantedX = WantedX;
	Msg.m_WantedY = WantedY;
	Msg.m_PutBlock = PutBlock;
	Msg.m_UseBlock = UseBlock;
	Client()->SendPackMsgActive(&Msg, MSGFLAG_VITAL | MSGFLAG_FLUSH);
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

	// walk back along the ray until the point lands in a free cell far enough
	// from the player to clear the server's two tile entombment check
	vec2 Finish;
	bool Found = false;
	for(int Back = 8; Back <= 128; Back += 2)
	{
		Finish = Hit - Direction * Back;
		if(!Collision()->CheckPoint(Finish) && distance(m_pClient->m_LocalCharacterPos, Finish) > 66.0f)
		{
			Found = true;
			break;
		}
	}
	if(!Found)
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

bool CMinetee::OnInput(const IInput::CEvent &Event)
{
	const bool WindowOpen = m_WindowType != CELLS_MT_NONE;

	if(Event.m_Key == KEY_MOUSE_2)
	{
		// the cells window is modal, its clicks arrive with phase B7
		if(WindowOpen)
			return true;
		// right-click places a block; mouse2 keeps its DDNet job (hook) while
		// the fast bar has no block to spend
		if((Event.m_Flags & IInput::FLAG_PRESS) && FirstBlockSlot() >= 0)
		{
			PlaceBlock();
			return true;
		}
		return false;
	}

	if(WindowOpen && Event.m_Key == KEY_ESCAPE && (Event.m_Flags & IInput::FLAG_PRESS))
	{
		ToggleInventory();
		return true;
	}
	return false;
}
