/* (c) Magnus Auvinen. See licence.txt in the root of the distribution for more information. */
/* If you are missing that file, acquire a complete release at teeworlds.com.                */
#include "maplayers.h"

#include <cmath> // MineTee

#include <engine/map.h>

#include <generated/client_data.h> // MineTee

#include <game/block_manager.h> // MineTee
#include <game/client/gameclient.h>
#include <game/localization.h>
#include <game/mapitems.h> // MineTee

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
	// MineTee: pass the block manager so the tile layers render with the
	// original MineTee client's freeform tile path (mirrored tiles plus the
	// block aspect rotation, half-tile flipping and leaf sway).
	m_MapRenderer.Load(m_Type, m_pLayers, m_pImages, &m_EnvEvaluator, ProgressBarCallback, true, GameClient()->Collision()->BlockManager());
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
	m_Params.m_Zoom = GetCurCamera()->m_Zoom * GameClient()->MineTeeZoom(); // MineTee: world zoom 1.35
	m_Params.m_RenderText = g_Config.m_ClTextEntities;
	m_Params.m_DebugRenderGroupClips = g_Config.m_DbgRenderGroupClips;
	m_Params.m_DebugRenderQuadClips = g_Config.m_DbgRenderQuadClips;
	m_Params.m_DebugRenderClusterClips = g_Config.m_DbgRenderClusterClips;
	m_Params.m_DebugRenderTileClips = g_Config.m_DbgRenderTileClips;

	// MineTee: render the foreground in two parts, so that the damage cracks
	// and the animated fluid overlays are drawn over the blocks but under the
	// mt-light darkness layer, like in the original MineTee where both overlays
	// are part of the mt-break layer render.
	if(m_pLayers && m_pLayers->MineTeeLayer() && m_Type == ERenderType::RENDERTYPE_FOREGROUND)
	{
		CMapItemLayerTilemap *pLights = m_pLayers->MineTeeLights();
		if(pLights)
		{
			m_MapRenderer.Render(m_Params, pLights->m_Data, false);
			RenderMineTeeDamage();
			RenderMineTeeFluids();
			m_MapRenderer.Render(m_Params, pLights->m_Data, true);
		}
		else
		{
			m_MapRenderer.Render(m_Params);
			RenderMineTeeDamage();
			RenderMineTeeFluids();
		}
	}
	else
	{
		m_MapRenderer.Render(m_Params);
	}

	// MineTee: update the tile lighting (mt-light layer) for the current view.
	// The update is guarded to run once per game tick, so it runs in the
	// background pass - before the players carve the torch light holes into
	// the buffer - and is skipped in the foreground pass.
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

// MineTee: draw damage cracks over the blocks whose remaining health is below
// the block's maximum health, like the mat_shatter overlay in the original
// MineTee client. The shatter texture is a strip of ten 64x64 damage sprites,
// selected by the fraction of health that is missing.
void CMapLayers::RenderMineTeeDamage()
{
	CMapItemLayerTilemap *pTilemap = m_pLayers->MineTeeLayer();
	const CTile *pTiles = (const CTile *)m_pLayers->Map()->GetData(pTilemap->m_Data);
	if(!pTiles)
		return;

	const CScreenRect Screen = Graphics()->GetScreen();
	int StartY = (int)(Screen.m_TopLeft.y / 32.0f) - 1;
	int StartX = (int)(Screen.m_TopLeft.x / 32.0f) - 1;
	int EndY = (int)(Screen.m_BottomRight.y / 32.0f) + 1;
	int EndX = (int)(Screen.m_BottomRight.x / 32.0f) + 1;
	if(StartX < 0)
		StartX = 0;
	if(StartY < 0)
		StartY = 0;
	if(EndX > pTilemap->m_Width)
		EndX = pTilemap->m_Width;
	if(EndY > pTilemap->m_Height)
		EndY = pTilemap->m_Height;

	Graphics()->TextureSet(g_pData->m_aImages[IMAGE_MAT_SHATTER].m_Id);
	Graphics()->QuadsBegin();
	Graphics()->SetColor(1.0f, 1.0f, 1.0f, 0.8f);
	for(int y = StartY; y < EndY; y++)
	{
		for(int x = StartX; x < EndX; x++)
		{
			const CTile &Tile = pTiles[y * pTilemap->m_Width + x];
			if(!Tile.m_Index)
				continue;
			const CBlockManager::CBlockInfo *pBlockInfo = GameClient()->Collision()->BlockManager()->GetBlockInfo(Tile.m_Index);
			if(!pBlockInfo || pBlockInfo->m_Health <= 0 || Tile.m_MustBe0 >= pBlockInfo->m_Health)
				continue;
			const int DmgSprite = 9 - (Tile.m_MustBe0 * 9) / pBlockInfo->m_Health;
			const float U0 = DmgSprite / 10.0f;
			const float U1 = (DmgSprite + 1) / 10.0f;
			Graphics()->QuadsSetSubsetFree(U0, 0.0f, U1, 0.0f, U1, 1.0f, U0, 1.0f);
			const IGraphics::CQuadItem QuadItem(x * 32.0f, y * 32.0f, 32.0f, 32.0f);
			Graphics()->QuadsDrawTL(&QuadItem, 1);
		}
	}
	Graphics()->QuadsEnd();
}

// MineTee: draw the animated water and lava fluid overlay for the MineTee
// layer, like the animated tilemap pass in the original MineTee client. The
// surface tiles (WATER_A/WATER_B) draw a sine-sheared crest band whose phase
// advances over time, the remaining fluid tiles draw static quads taken from
// the fluid textures (fx_water.png/fx_lava.png).
void CMapLayers::RenderMineTeeFluids()
{
	CMapItemLayerTilemap *pTilemap = m_pLayers->MineTeeLayer();
	const CTile *pTiles = (const CTile *)m_pLayers->Map()->GetData(pTilemap->m_Data);
	if(!pTiles)
		return;

	const CScreenRect Screen = Graphics()->GetScreen();
	int StartY = (int)(Screen.m_TopLeft.y / 32.0f) - 1;
	int StartX = (int)(Screen.m_TopLeft.x / 32.0f) - 1;
	int EndY = (int)(Screen.m_BottomRight.y / 32.0f) + 1;
	int EndX = (int)(Screen.m_BottomRight.x / 32.0f) + 1;
	if(StartX < 0)
		StartX = 0;
	if(StartY < 0)
		StartY = 0;
	if(EndX > pTilemap->m_Width)
		EndX = pTilemap->m_Width;
	if(EndY > pTilemap->m_Height)
		EndY = pTilemap->m_Height;

	// advance the wave phase about six times per second, like the original
	static int s_WaveSum = 0;
	static int s_LastWaveTick = -1000;
	const int CurTick = Client()->GameTick(g_Config.m_ClDummy);
	if(CurTick - s_LastWaveTick >= Client()->GameTickSpeed() / 6)
	{
		s_WaveSum++;
		s_LastWaveTick = CurTick;
	}

	for(int y = StartY; y < EndY; y++)
	{
		for(int x = StartX; x < EndX; x++)
		{
			const int Index = pTiles[y * pTilemap->m_Width + x].m_Index;
			const bool Water = Index >= CBlockManager::WATER_A && Index <= CBlockManager::WATER_D;
			const bool Lava = Index >= CBlockManager::LAVA_A && Index <= CBlockManager::LAVA_D;
			if(!Water && !Lava)
				continue;

			Graphics()->TextureSet(Water ? g_pData->m_aImages[IMAGE_MINETEE_FX_WATER].m_Id
										 : g_pData->m_aImages[IMAGE_MINETEE_FX_LAVA].m_Id);
			Graphics()->QuadsBegin();
			Graphics()->SetColor(1.0f, 1.0f, 1.0f, 1.0f);
			Graphics()->QuadsSetSubsetFree(0.0f, 0.0f, 1.0f, 0.0f, 1.0f, 1.0f, 0.0f, 1.0f);

			if(Water && (Index == CBlockManager::WATER_A || Index == CBlockManager::WATER_B))
			{
				// animated surface wave: a crest band sheared by a sine
				const int Div = (Index == CBlockManager::WATER_A ? 4 : 2);
				const float OffY = std::sin((float)(x + s_WaveSum)) * 2.0f;
				const float TopY = y * 32.0f + 32.0f - 32.0f / Div + OffY;
				const float BottomY = y * 32.0f + 32.0f - 32.0f / Div + 32.0f / Div;
				IGraphics::CFreeformItem Freeform(
					x * 32.0f + 32.0f, TopY,
					x * 32.0f, TopY,
					x * 32.0f + 32.0f, BottomY,
					x * 32.0f, BottomY);
				Graphics()->QuadsDrawFreeform(&Freeform, 1);
			}
			else if(Lava && Index == CBlockManager::LAVA_A)
			{
				const IGraphics::CQuadItem QuadItem(x * 32.0f, y * 32.0f + 24.0f, 32.0f, 8.0f);
				Graphics()->QuadsDrawTL(&QuadItem, 1);
			}
			else if(Lava && Index == CBlockManager::LAVA_B)
			{
				const IGraphics::CQuadItem QuadItem(x * 32.0f, y * 32.0f + 16.0f, 32.0f, 16.0f);
				Graphics()->QuadsDrawTL(&QuadItem, 1);
			}
			else
			{
				const IGraphics::CQuadItem QuadItem(x * 32.0f, y * 32.0f, 32.0f, 32.0f);
				Graphics()->QuadsDrawTL(&QuadItem, 1);
			}
			Graphics()->QuadsEnd();
		}
	}
}
