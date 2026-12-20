/* Ported from MineTee (c) Alexandre Díaz. See licence.txt in the root of the distribution for more information. */
/* MineTee */
#ifndef GAME_SERVER_GAMEMODES_MINETEE_H
#define GAME_SERVER_GAMEMODES_MINETEE_H

#include <game/server/gamecontroller.h>

class CGameControllerMineTee : public IGameController
{
public:
	CGameControllerMineTee(class CGameContext *pGameServer);
};

#endif