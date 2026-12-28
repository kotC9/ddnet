/* (c) review of MineTee porting work. See licence.txt in the root of the distribution for
 * more information. If you are missing that file, acquire a complete release at
 * teeworlds.com.                */
// MineTee: small console tool to inspect a generated MineTee map, used to verify the
// A4 world generator and the server world saves without running a full server.
#include <base/logger.h>
#include <base/system.h>
#include <engine/shared/datafile.h>
#include <engine/storage.h>
#include <game/gamecore.h> // IntsToStr
#include <game/mapitems.h>

static void DumpTileLayer(CDataFileReader &Reader, const CMapItemLayerTilemap *pTilemap)
{
	char aName[13];
	IntsToStr(pTilemap->m_aName, sizeof(pTilemap->m_aName) / sizeof(int), aName);
	const CTile *pTiles = static_cast<const CTile *>(Reader.GetData(pTilemap->m_Data));
	if(!pTiles)
	{
		dbg_msg("mapdump", "layer '%s': no tile data", aName);
		return;
	}

	int NumNonEmpty = 0;
	int MaxIndex = 0;
	for(int i = 0; i < pTilemap->m_Width * pTilemap->m_Height; i++)
	{
		if(pTiles[i].m_Index)
			NumNonEmpty++;
		if(pTiles[i].m_Index > MaxIndex)
			MaxIndex = pTiles[i].m_Index;
	}
	dbg_msg("mapdump", "layer '%s' size=%dx%d tiles=%d non-empty=%d max-index=%d", aName,
		pTilemap->m_Width, pTilemap->m_Height, pTilemap->m_Width * pTilemap->m_Height, NumNonEmpty,
		MaxIndex);

	// print a surface profile every Width/32 columns: first non-empty tile from the top
	if(pTilemap->m_Width && pTilemap->m_Height)
	{
		const int Step = pTilemap->m_Width / 32 + 1;
		for(int x = 0; x < pTilemap->m_Width; x += Step)
		{
			int Surface = -1;
			for(int y = 0; y < pTilemap->m_Height; y++)
			{
				if(pTiles[y * pTilemap->m_Width + x].m_Index)
				{
					Surface = y;
					break;
				}
			}
			dbg_msg("mapdump", "  col %4d first-solid-y=%d", x, Surface);
		}
	}
}

static void DumpTileArea(CDataFileReader &Reader, const CMapItemLayerTilemap *pTilemap, const char *pLayerName,
	int AreaX, int AreaY, int AreaW, int AreaH)
{
	const CTile *pTiles = static_cast<const CTile *>(Reader.GetData(pTilemap->m_Data));
	if(!pTiles)
		return;

	dbg_msg("mapdump", "area of layer '%s' at (%d,%d) %dx%d tile ids:", pLayerName, AreaX, AreaY, AreaW, AreaH);
	for(int y = AreaY; y < AreaY + AreaH && y < pTilemap->m_Height; y++)
	{
		char aBuf[512];
		str_format(aBuf, sizeof(aBuf), "  y%3d:", y);
		for(int x = AreaX; x < AreaX + AreaW && x < pTilemap->m_Width; x++)
		{
			char aCell[8];
			str_format(aCell, sizeof(aCell), " %3d", pTiles[(size_t)y * pTilemap->m_Width + x].m_Index);
			str_append(aBuf, aCell, sizeof(aBuf));
		}
		dbg_msg("mapdump", "%s", aBuf);
	}
}

int main(int argc, const char **argv)
{
	log_set_global_logger_default();

	if(argc != 2 && argc != 7)
	{
		dbg_msg("mapdump", "usage: %s <mapfile> [layer-name x y w h]", argv[0]);
		return 1;
	}

	IStorage *pStorage = CreateLocalStorage();
	if(!pStorage)
	{
		dbg_msg("mapdump", "failed to create storage");
		return 1;
	}

	CDataFileReader Reader;
	if(!Reader.Open(pStorage, argv[1], IStorage::TYPE_ABSOLUTE))
	{
		dbg_msg("mapdump", "failed to open '%s'", argv[1]);
		return 1;
	}

	int Start, Num;
	Reader.GetType(MAPITEMTYPE_GROUP, &Start, &Num);
	dbg_msg("mapdump", "file='%s' groups=%d", argv[1], Num);

	Reader.GetType(MAPITEMTYPE_LAYER, &Start, &Num);
	dbg_msg("mapdump", "layers=%d", Num);
	for(int i = 0; i < Num; i++)
	{
		const CMapItemLayer *pLayer = static_cast<const CMapItemLayer *>(Reader.GetItem(Start + i));
		if(!pLayer || pLayer->m_Type != LAYERTYPE_TILES)
			continue;
		const CMapItemLayerTilemap *pTilemap = reinterpret_cast<const CMapItemLayerTilemap *>(pLayer);
		if(argc == 7)
		{
			char aName[13];
			IntsToStr(pTilemap->m_aName, sizeof(pTilemap->m_aName) / sizeof(int), aName);
			if(str_comp_nocase(aName, argv[2]) == 0)
				DumpTileArea(Reader, pTilemap, aName, str_toint(argv[3]), str_toint(argv[4]), str_toint(argv[5]),
					str_toint(argv[6]));
			continue;
		}
		DumpTileLayer(Reader, pTilemap);
	}

	Reader.Close();
	return 0;
}
