/* (c) Magnus Auvinen. See licence.txt in the root of the distribution for more information. */
/* If you are missing that file, acquire a complete release at teeworlds.com.                */
#ifndef GAME_LAYERS_H
#define GAME_LAYERS_H

class IKernel;
class IMap;

struct CMapItemGroup;
struct CMapItemLayer;
struct CMapItemLayerTilemap;
struct CTile;

class CLayers
{
	int m_GroupsNum;
	int m_GroupsStart;
	int m_LayersNum;
	int m_LayersStart;
	CMapItemGroup *m_pGameGroup;
	CMapItemLayerTilemap *m_pGameLayer;
	IMap *m_pMap;

	void InitTilemapSkip();

public:
	CLayers();
	void Init(IKernel *pKernel);
	void InitBackground(IMap *pMap);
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

	CMapItemLayerTilemap *MineTeeLayer() const { return m_pMineTeeLayer; }
	CMapItemLayerTilemap *MineTeeBGLayer() const { return m_pMineTeeBGLayer; }
	CMapItemLayerTilemap *MineTeeFGLayer() const { return m_pMineTeeFGLayer; }
	CMapItemLayerTilemap *MineTeeLightsLayer() const { return m_pMineTeeLightsLayer; }
	// Resolved tile data of the mt-light layer, null if the layer is missing or malformed.
	CTile *MineTeeLightsTiles() const { return m_pMineTeeLightsTiles; }
	int MineTeeGroupIndex() const { return m_MineTeeGroupIndex; }
	int MineTeeLayerIndex() const { return m_MineTeeLayerIndex; }
	int MineTeeBGGroupIndex() const { return m_MineTeeBGGroupIndex; }
	int MineTeeBGLayerIndex() const { return m_MineTeeBGLayerIndex; }
	int MineTeeFGGroupIndex() const { return m_MineTeeFGGroupIndex; }
	int MineTeeFGLayerIndex() const { return m_MineTeeFGLayerIndex; }
	// MineTee: index of the game layer within its group, -1 if the map has none
	int GameLayerIndex() const { return m_GameLayerIndex; }
	// Whether a tile belongs to the foreground side of the game layer.
	bool IsForegroundLayer(int Group, int Layer) const;

private:
	CMapItemLayerTilemap *m_pTeleLayer;
	CMapItemLayerTilemap *m_pSpeedupLayer;
	CMapItemLayerTilemap *m_pFrontLayer;
	CMapItemLayerTilemap *m_pSwitchLayer;
	CMapItemLayerTilemap *m_pTuneLayer;

	// MineTee: tile layers are located by name (mt-break/mt-bg/mt-fg/mt-light)
	// instead of DDNet's layer flags.
	CMapItemLayerTilemap *m_pMineTeeLayer;
	CMapItemLayerTilemap *m_pMineTeeBGLayer;
	CMapItemLayerTilemap *m_pMineTeeFGLayer;
	CMapItemLayerTilemap *m_pMineTeeLightsLayer;
	CTile *m_pMineTeeLightsTiles;
	int m_MineTeeGroupIndex;
	int m_MineTeeLayerIndex;
	int m_MineTeeBGGroupIndex;
	int m_MineTeeBGLayerIndex;
	int m_MineTeeFGGroupIndex;
	int m_MineTeeFGLayerIndex;
	int m_GameLayerIndex;
};

#endif
