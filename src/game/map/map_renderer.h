#ifndef GAME_MAP_MAP_RENDERER_H
#define GAME_MAP_MAP_RENDERER_H

#include <engine/map.h>

#include <game/layers.h>
#include <game/map/render_component.h>
#include <game/map/render_layer.h>

typedef std::function<void(int GroupId, int NumGroups, int LayerId, int NumLayers)> FCallbackMapRendererInit;

class CBlockManager; // MineTee

class CMapRenderer : public CRenderComponent
{
public:
	CMapRenderer() = default;

	void Clear();
	// MineTee: pBlockManager != nullptr enables the original MineTee client's
	// freeform tile render path (mirrored tiles) for the non-game tile layers,
	// with the block aspect rotation, half-tile flipping and leaf sway on the
	// mineable block layer.
	void Load(ERenderType Type, CLayers *pLayers, IMapImages *pMapImages, const IEnvelopeEval *pEnvelopeEval, std::optional<FCallbackMapRendererInit> CallbackMapRendererInitOptional, bool TileAndQuadBuffering, const CBlockManager *pBlockManager = nullptr);
	// MineTee: DataIndexFilter >= 0 restricts rendering to (or, with
	// OnlyMatching false, excludes) the tile layer whose tilemap data index
	// matches, so the MineTee damage/fluid overlays can be drawn between the
	// block layers and the mt-light darkness layer.
	void Render(const CRenderLayerParams &Params, int DataIndexFilter = -1, bool OnlyMatching = false);
	//

private:
	int GetLayerType(const CMapItemLayer *pLayer) const;

	std::vector<std::unique_ptr<CRenderLayer>> m_vpRenderLayers;
};

#endif
