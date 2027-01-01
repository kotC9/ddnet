#ifndef GAME_MINETEE_RENDER_H
#define GAME_MINETEE_RENDER_H

#include <game/block_manager.h>
#include <game/mapitems.h>

// MineTee rotates a block towards the last occupied neighbour in top, left,
// right, bottom order. Its aspect table swaps the right and bottom entries.
// Keep this shared by buffered and immediate tile paths so both omit exactly
// the tiles that the dynamic renderer draws.
inline float MtTileAspectRotation(CTile *pTiles, int Width, int Height, int X, int Y, CBlockManager *pBlockManager)
{
	if(pTiles == nullptr || pBlockManager == nullptr || X < 0 || Y < 0 || X >= Width || Y >= Height)
		return 0.0f;
	const CTile &Tile = pTiles[X + Y * Width];
	if(Tile.m_Index == 0)
		return 0.0f;
	const CBlockManager::CBlockInfo *pBlockInfo = pBlockManager->GetBlockInfo(Tile.m_Index);
	if(pBlockInfo == nullptr)
		return 0.0f;

	float Rotation = 0.0f;
	const int aOffsetX[4] = {0, -1, 1, 0};
	const int aOffsetY[4] = {-1, 0, 0, 1};
	const int aAspectDirection[4] = {0, 1, 3, 2};
	for(int Direction = 0; Direction < 4; ++Direction)
	{
		const int NeighborX = X + aOffsetX[Direction];
		const int NeighborY = Y + aOffsetY[Direction];
		if(NeighborX >= 0 && NeighborY >= 0 && NeighborX < Width && NeighborY < Height &&
			pTiles[NeighborX + NeighborY * Width].m_Index != 0)
		{
			Rotation = pBlockInfo->m_Aspect[aAspectDirection[Direction]];
		}
	}
	return Rotation;
}

inline bool MtTileShouldFlipHalf(CTile *pTiles, int Width, int Height, int X, int Y, CBlockManager *pBlockManager)
{
	if(pTiles == nullptr || pBlockManager == nullptr || X < 0 || Y <= 0 || X >= Width || Y >= Height)
		return false;
	const CTile &Tile = pTiles[X + Y * Width];
	if(Tile.m_Index == 0 || (Tile.m_Flags & TILEFLAG_YFLIP) != 0)
		return false;
	const CBlockManager::CBlockInfo *pBlockInfo = pBlockManager->GetBlockInfo(Tile.m_Index);
	return pBlockInfo && pBlockInfo->m_HalfTile && pTiles[X + (Y - 1) * Width].m_Index != 0;
}

inline bool MtTileNeedsDynamicRender(CTile *pTiles, int Width, int Height, int X, int Y, CBlockManager *pBlockManager)
{
	if(pTiles == nullptr || pBlockManager == nullptr || X < 0 || Y < 0 || X >= Width || Y >= Height)
		return false;
	const CTile &Tile = pTiles[X + Y * Width];
	if(Tile.m_Index == 0)
		return false;
	const CBlockManager::CBlockInfo *pBlockInfo = pBlockManager->GetBlockInfo(Tile.m_Index);
	if(pBlockInfo == nullptr)
		return false;
	if(pBlockInfo->m_Effects.m_Sway || pBlockManager->IsFluid(Tile.m_Index))
		return true;
	return MtTileAspectRotation(pTiles, Width, Height, X, Y, pBlockManager) != 0.0f || pBlockInfo->m_HalfTile;
}

#endif // GAME_MINETEE_RENDER_H
