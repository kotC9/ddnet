/* Ported from MineTee (c) Alexandre Díaz. See licence.txt in the root of the distribution for more information. */
/* MineTee */
#include "minetee.h"

#include <game/server/gamecontext.h>

CGameControllerMineTee::CGameControllerMineTee(CGameContext *pGameServer) :
	IGameController(pGameServer)
{
	m_pGameType = "MineTee";
}