/* (c) Alexandre Díaz. See licence.txt in the root of the distribution for more information. */
/* If you are missing that file, acquire a complete release at https://github.com/CytraL/MineTee */
#ifndef GAME_CLIENT_COMPONENTS_MINETEE_H
#define GAME_CLIENT_COMPONENTS_MINETEE_H

#include <game/client/component.h>
#include <game/server/cell_data.h>

// MineTee port of the fast-bar side of the client: right-click block placement,
// the active_block (use) and open_inventory keys, and from phase B7 the modal
// cells window. The HUD hotbar itself lives in CHud, fed by the same Sv_MtCells.
class CMinetee : public CComponent
{
	// Mirror of the 9 hotbar cells (first inventory row) from Sv_MtCells, the
	// placement path picks the first cell holding a block.
	unsigned char m_aHotbarItems[NUM_MT_CELLS_HOTBAR];
	unsigned char m_aHotbarAmounts[NUM_MT_CELLS_HOTBAR];
	bool m_HotbarValid;

	// Open cells window as the server last told us, CELLS_MT_NONE when closed.
	// Phase B7 draws and interacts with it, phase B6 only tracks and guards it.
	int m_WindowType;
	int m_WindowNumItems;
	unsigned char m_aWindowItems[MT_CELLS_TOTAL];
	unsigned char m_aWindowAmounts[MT_CELLS_TOTAL];

	static void ConActiveBlock(IConsole::IResult *pResult, void *pUserData);
	static void ConOpenInventory(IConsole::IResult *pResult, void *pUserData);

	// First of the two placement slots holding a block item, -1 when none.
	int FirstBlockSlot() const;
	// Replays the server's placement ray client-side and asks to place there.
	void PlaceBlock();
	void UseBlock();
	void ToggleInventory();
	void SendInput(int PutBlock, int WantedX, int WantedY, int UseBlock, int OpenInventory, int ActiveBlock);

public:
	CMinetee();
	virtual int Sizeof() const override { return sizeof(*this); }

	virtual void OnConsoleInit() override;
	virtual void OnReset() override;
	virtual void OnMessage(int MsgType, void *pRawMsg) override;
	virtual bool OnInput(const IInput::CEvent &Event) override;
};

#endif
