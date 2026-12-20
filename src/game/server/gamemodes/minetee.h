/* Ported from MineTee (c) Alexandre Díaz. See licence.txt in the root of the distribution for more information. */
/* MineTee */
#ifndef GAME_SERVER_GAMEMODES_MINETEE_H
#define GAME_SERVER_GAMEMODES_MINETEE_H

#include <game/server/gamecontroller.h>

class CGameControllerMineTee : public IGameController
{
public:
	CGameControllerMineTee(class CGameContext *pGameServer);

	// MineTee
	virtual bool CanSpawn(int Team, vec2 *pOutPos, int ClientId) override;
	virtual bool CheckBlockPosition(ivec2 MapPos) override;
	virtual void OnPlayerPutBlock(int ClientID, ivec2 TilePos, int BlockID, int BlockFlags, int Reserved) override;
	virtual void OnPlayerDestroyBlock(int ClientID, ivec2 TilePos) override;
	virtual bool TakeBlockDamage(vec2 WorldPos, int WeaponItemID, int Dmg, int Owner) override;
	virtual void OnClientActiveBlock(int ClientID) override;
	virtual void OnClientMoveCell(int ClientID, int From, int To, unsigned char Qty) override;
	virtual void SendCellsData(int ClientID, int CellsType) override;
	virtual void Tick() override;
	void GenerateMapSpawn(); // MineTee: find a safe spawn position in the generated world
	//

private:
	void ModifTile(ivec2 MapPos, int TileIndex, int Reserved = -1);
	void CheckCraft(int ClientID);

	vec2 m_MapSpawn; // MineTee: position protected from block placement
	vec2 m_aBedPos[MAX_CLIENTS]; // MineTee: home position of each player (set by beds)
	int64_t m_AutoSaveTimer; // MineTee: time of the last world auto save
};

#endif