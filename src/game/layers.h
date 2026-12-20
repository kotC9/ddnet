/* (c) Magnus Auvinen. See licence.txt in the root of the distribution for more information. */
/* If you are missing that file, acquire a complete release at teeworlds.com.                */
#ifndef GAME_LAYERS_H
#define GAME_LAYERS_H

class IMap;

class CMapItemGroup;
class CMapItemLayer;
class CMapItemLayerTilemap;
class CTile; // MineTee

class CLayers
{
public:
	CLayers();
	void Init(IMap *pMap, bool GameOnly, bool InitializeTilemapSkip);
	void Unload();

	int NumGroups() const { return m_GroupsNum; }
	int NumLayers() const { return m_LayersNum; }
	IMap *Map() const { return m_pMap; }
	CMapItemGroup *GameGroup() const { return m_pGameGroup; }
	CMapItemLayerTilemap *GameLayer() const { return m_pGameLayer; }
	CMapItemGroup *GetGroup(int Index) const;
	CMapItemLayer *GetLayer(int Index) const;

	// DDRace

	CMapItemLayerTilemap *TeleLayer() const { return m_pTeleLayer; }
	CMapItemLayerTilemap *SpeedupLayer() const { return m_pSpeedupLayer; }
	CMapItemLayerTilemap *FrontLayer() const { return m_pFrontLayer; }
	CMapItemLayerTilemap *SwitchLayer() const { return m_pSwitchLayer; }
	CMapItemLayerTilemap *TuneLayer() const { return m_pTuneLayer; }

	// MineTee

	int GetGameGroupIndex() const { return m_GameGroupIndex; }
	int GetGameLayerIndex() const { return m_GameLayerIndex; }
	int GetMineTeeGroupIndex() const { return m_MineTeeGroupIndex; }
	int GetMineTeeLayerIndex() const { return m_MineTeeLayerIndex; }
	int GetMineTeeBGLayerIndex() const { return m_MineTeeBGLayerIndex; }
	int GetMineTeeFGLayerIndex() const { return m_MineTeeFGLayerIndex; }

	CMapItemLayerTilemap *MineTeeLayer() const { return m_pMineTeeLayer; }
	CMapItemLayerTilemap *MineTeeBGLayer() const { return m_pMineTeeBGLayer; }
	CMapItemLayerTilemap *MineTeeFGLayer() const { return m_pMineTeeFGLayer; }
	CMapItemLayerTilemap *MineTeeLights() const { return m_pMineTeeLights; }
	CTile *TileLights() const { return m_pMineTeeLightsTiles; }

private:
	int m_GroupsNum;
	int m_GroupsStart;
	int m_LayersNum;
	int m_LayersStart;

	CMapItemGroup *m_pGameGroup;
	CMapItemLayerTilemap *m_pGameLayer;
	IMap *m_pMap;

	CMapItemLayerTilemap *m_pTeleLayer;
	CMapItemLayerTilemap *m_pSpeedupLayer;
	CMapItemLayerTilemap *m_pFrontLayer;
	CMapItemLayerTilemap *m_pSwitchLayer;
	CMapItemLayerTilemap *m_pTuneLayer;

	// MineTee
	int m_GameGroupIndex;
	int m_GameLayerIndex;
	int m_MineTeeGroupIndex;
	int m_MineTeeLayerIndex;
	int m_MineTeeBGLayerIndex;
	int m_MineTeeFGLayerIndex;
	CMapItemLayerTilemap *m_pMineTeeLayer;
	CMapItemLayerTilemap *m_pMineTeeBGLayer;
	CMapItemLayerTilemap *m_pMineTeeFGLayer;
	CMapItemLayerTilemap *m_pMineTeeLights;
	CTile *m_pMineTeeLightsTiles;
	//

	void InitTilemapSkip();

	// MineTee
	void FindMineTeeLayers(int GroupIndex, int LayerIndex, CMapItemLayerTilemap *pTilemap);
	//
};

#endif
