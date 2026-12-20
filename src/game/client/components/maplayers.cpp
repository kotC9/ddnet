/* (c) Magnus Auvinen. See licence.txt in the root of the distribution for more information. */
/* If you are missing that file, acquire a complete release at teeworlds.com.                */
#include "maplayers.h"

#include <engine/map.h>

#include <game/client/gameclient.h>
#include <game/localization.h>

CMapLayers::CMapLayers(ERenderType Type, bool OnlineOnly)
{
	m_Type = Type;
	m_OnlineOnly = OnlineOnly;

	// static parameters for ingame rendering
	m_Params.m_RenderType = m_Type;
	m_Params.m_RenderInvalidTiles = false;
	m_Params.m_RenderTileBorder = true;
}

void CMapLayers::OnInit()
{
	m_pLayers = Layers();
	m_pImages = &GameClient()->m_MapImages;
	m_MapRenderer.Clear();
}

CCamera *CMapLayers::GetCurCamera()
{
	return &GameClient()->m_Camera;
}

void CMapLayers::OnMapLoad()
{
	char aCaption[64 + MAX_MAP_LENGTH];
	str_format(aCaption, sizeof(aCaption), "%s: %s", Localize("Loading map"), m_pLayers->Map()->BaseName());

	FCallbackMapRendererInit ProgressBarCallback = [&](int GroupId, int NumGroups, int LayerId, int NumLayers) {
		GameClient()->m_Menus.RenderLoadingDirect(aCaption, Localize("Initializing layers"), std::make_optional((GroupId + (float)LayerId / NumLayers) / (float)NumGroups));
	};

	// can't do that in CMapLayers::OnInit, because some of this interfaces are not available yet
	m_MapRenderer.OnInit(Graphics(), TextRender(), RenderMap());

	m_EnvEvaluator = CEnvelopeState(m_pLayers->Map(), m_OnlineOnly);
	m_EnvEvaluator.OnInterfacesInit(GameClient());
	m_MapRenderer.Load(m_Type, m_pLayers, m_pImages, &m_EnvEvaluator, ProgressBarCallback, true);
}

void CMapLayers::OnStateChange(int NewState, int OldState)
{
	if(NewState < IClient::STATE_ONLINE && m_pLayers == Layers())
	{
		m_MapRenderer.Clear();
	}
}

void CMapLayers::OnRender()
{
	if(m_OnlineOnly && Client()->State() != IClient::STATE_ONLINE && Client()->State() != IClient::STATE_DEMOPLAYBACK)
		return;

	m_EnvEvaluator.Update();

	// dynamic parameters for ingame rendering
	m_Params.m_EntityOverlayVal = m_Type == RENDERTYPE_FULL_DESIGN ? 0 : g_Config.m_ClOverlayEntities;
	m_Params.m_Center = GetCurCamera()->m_Center;
	m_Params.m_Zoom = GetCurCamera()->m_Zoom;
	m_Params.m_RenderText = g_Config.m_ClTextEntities;
	m_Params.m_DebugRenderGroupClips = g_Config.m_DbgRenderGroupClips;
	m_Params.m_DebugRenderQuadClips = g_Config.m_DbgRenderQuadClips;
	m_Params.m_DebugRenderClusterClips = g_Config.m_DbgRenderClusterClips;
	m_Params.m_DebugRenderTileClips = g_Config.m_DbgRenderTileClips;

	m_MapRenderer.Render(m_Params);

	// MineTee: update the tile lighting (mt-light layer) for the current view
	if(m_pLayers && m_pLayers->MineTeeLayer())
		UpdateMineTeeLights();
	//
}

// MineTee: the darkness overlay is rendered from the mt-light layer, whose
// tile indices select the darkness sprites in the MineTee tileset. The light
// level follows the day/night cycle over the server round time (300 seconds
// per full cycle, like the tuning default in the original MineTee).
void CMapLayers::UpdateMineTeeLights()
{
	static int s_LastTick = -1;

	const int CurTick = Client()->GameTick(g_Config.m_ClDummy);
	if(CurTick == s_LastTick)
		return;
	s_LastTick = CurTick;

	CGameClient *pClient = GameClient();

	float Time = 0.0f;
	if(pClient->m_Snap.m_pGameInfoObj)
		Time = (CurTick - pClient->m_Snap.m_pGameInfoObj->m_RoundStartTick) / (float)Client()->GameTickSpeed();

	const int DayNightDuration = 300;
	const int TimeOfDay = ((int)Time % DayNightDuration + DayNightDuration) % DayNightDuration;
	const float Tt = (float)TimeOfDay / (float)DayNightDuration;

	int LightLevel = 0;
	if(TimeOfDay < DayNightDuration / 2)
	{
		// day, with a short dawn transition after the day starts
		if(Tt < 0.01f)
			LightLevel = 4;
		else if(Tt < 0.02f)
			LightLevel = 3;
		else if(Tt < 0.03f)
			LightLevel = 2;
		else if(Tt < 0.04f)
			LightLevel = 1;
	}
	else
	{
		// night, with a short dusk transition after the night starts
		if(Tt < 0.51f)
			LightLevel = 0;
		else if(Tt < 0.52f)
			LightLevel = 1;
		else if(Tt < 0.53f)
			LightLevel = 2;
		else if(Tt < 0.54f)
			LightLevel = 3;
		else
			LightLevel = 4;
	}

	const CScreenRect Screen = Graphics()->GetScreen();
	pClient->Collision()->UpdateLayerLights(Screen.m_TopLeft.x, Screen.m_TopLeft.y, Screen.m_BottomRight.x, Screen.m_BottomRight.y, LightLevel);
}
