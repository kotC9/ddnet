/* (c) 1z1ee0 &eeee4. See licence-wikitext.txt in the root of the distribution for more
 * information. */
/* MineTee: headless test client that verifies MineTee server features without a graphics
 * client. It opens a plain CNetClient connection (DDNet token handshake, no 0.7 sixup
 * negotiation), so the server speaks the modern system message ids from
 * engine/shared/protocol.h, the 0.6 game message ids from the generated protocol.h and
 * NETMSG_EX uuid messages for the MineTee extensions. The client joins the running
 * gamemode and replays a tiny script of MineTee actions (say/put/use/inv/move/drop),
 * printing everything the server sends back (chat, snaps, Sv_TileModif, Sv_MtCells). */

#include <base/logger.h>
#include <base/math.h>
#include <base/system.h>
#include <base/vmath.h>

#include <engine/external/json-parser/json.h>
#include <engine/shared/config.h>
#include <engine/shared/compression.h>
#include <engine/shared/datafile.h>
#include <engine/shared/network.h>
#include <engine/shared/packer.h>
#include <engine/shared/protocol.h>
#include <engine/shared/protocol_ex.h>
#include <engine/shared/snapshot.h>
#include <engine/shared/uuid_manager.h>
#include <engine/storage.h>

#include <game/gamecore.h>
#include <game/mapitems.h>
#include <game/server/cell_data.h>

#include <protocol.h>

#include <array>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <thread>
#include <utility>
#include <vector>

// system message ids come from engine/shared/protocol.h, game message ids from the
// generated protocol.h (NETMSGTYPE_*/NETOBJTYPE_*), so the tool cannot drift from the
// protocol definitions. Only the message packing ((msg id << 1) | system bit, uuid for
// NETMSG_EX) is done here, mirroring CServer::RepackMsg.
enum
{
	EX_UUID_SIZE = 16,

	MAX_SCRIPT = 64,
};

static CNetClient g_NetClient;
static NETADDR g_ServerAddress;
static char g_aName[32] = "mtbot";
static char g_aMapName[64] = {0};
static char g_aSayHistory[8][128] = {{0}};
static int g_SayHistoryPos = 0;
static IOHANDLE g_MapFile = nullptr;
static int64_t g_StartTime = 0;
static int64_t g_RunUntil = 0;
static int64_t g_ScriptStart = -1;
static int64_t g_NextInput = 0;
static int64_t g_LastAuthAttempt = 0;
static int g_AckGameTick = 0;
// set when a delta arrived whose base snapshot we no longer have; the next INPUT then
// acks -1 so the server abandons the dead delta chain and sends a full snapshot again
static bool g_ResyncSnap = false;
// counts full (undelta'd) snapshots, so a script action can wait for one as ground truth
static int g_NumFullSnaps = 0;
static int g_MyClientId = -1;
static int g_CharX = 0;
static int g_CharY = 0;
// MineTee phase B1: optional watcher that logs the animal bots (fake client slots
// above sv_maxclients) — their names, kinds and wandering positions
static int g_BotsWatchUntilTick = -1;
static int g_LastSnapTick = 0; // last snap tick seen, so script lines can set watch windows
static int g_BotsBase = 0; // sv_maxclients, set by the "bots <base>" script action
static std::map<int, std::array<int, 3>> g_BotChars; // id -> {x, y, logged}
static std::map<int, std::string> g_BotNames; // id -> decoded CLIENTINFO name
static std::map<int, std::string> g_BotSkins; // id -> decoded CLIENTINFO skin
// MineTee placement uses normalize(INPUT target) as the ray direction, so the script
// engine overrides the default aim while positioning blocks
static bool g_AimOverride = false;
static int g_AimX = 64;
static int g_AimY = 0;
static int g_MoveDirection = 0;
static int g_Fire = 0;
static bool g_JumpUntilLand = false; // walk uses it to climb steps, the wire field is a boolean
static int g_WantedWeapon = 1;
static int g_PlayerFlags = 0;
static bool g_StartInfoSent = false;
static bool g_EnterGameSent = false;
static int g_NumSnaps = 0;
static bool g_CharSeen = false;
static bool g_bMapReceived = false;
static bool g_DebugSnaps = false;
static bool g_CapabilitiesHandled = false;
static bool g_ServerExtendedCells = false;
static bool g_ClientExtendedCells = true;
static bool g_ServerLargeInput = false;
static bool g_ClientLargeInput = true;
static bool g_ServerPickupArt = false;
static bool g_ClientPickupArt = true;
static bool g_SendCapabilities = true;

struct CScriptLine
{
	float m_Time;
	char m_aCommand[128];
};
static CScriptLine g_aScript[MAX_SCRIPT];
static int g_NumScriptLines = 0;
static int g_NextScriptLine = 0;

static void PrintHelp(const char *pName)
{
	dbg_msg("minetee_client", "usage: %s <host:port> [options]", pName);
	dbg_msg("minetee_client", "  --name NAME       player name (default: mtbot)");
	dbg_msg("minetee_client", "  --seconds N       disconnect after N seconds (default: 10)");
	dbg_msg("minetee_client", "  --script FILE     run '<seconds>:<command>' lines after entering the game");
	dbg_msg("minetee_client", "  --blocks FILE     blocks.json for the placement-ray mirror (default: blocks.json)");
	dbg_msg("minetee_client", "  --snaps           log every snapshot object for protocol debugging");
	dbg_msg("minetee_client", "  --no-extended-cells  decline the extended chest capability");
	dbg_msg("minetee_client", "  --no-capability-response  ignore the server capability advertisement");
	dbg_msg("minetee_client", "script commands:");
	dbg_msg("minetee_client", "  say <text>          chat line ('/cmd' runs a server chat command)");
	dbg_msg("minetee_client", "  dir <n>             movement direction for the standard input (-1/0/1)");
	dbg_msg("minetee_client", "  walk <tiles>        walk that many tiles (negative = left), jumping over steps");
	dbg_msg("minetee_client", "  put <dx> <dy> [slot] place at dx/dy tiles from the character, hotbar slot 1..9");
	dbg_msg("minetee_client", "  putat <x> <y> [slot] [aimx aimy]  place at an absolute tile");
	dbg_msg("minetee_client", "  aim <x> <y>         fixed aim offset for the standard input");
	dbg_msg("minetee_client", "  use [dx] [dy]       open the block window of a chest, sign or bed");
	dbg_msg("minetee_client", "  useat <x> <y>       open the block window at an absolute tile");
	dbg_msg("minetee_client", "  inv                 one-tick inventory-open pulse");
	dbg_msg("minetee_client", "  move <from> <to> [n] move n items between cells (Cl_MtMoveCell)");
	dbg_msg("minetee_client", "  movechest <from> <to> [n] move using the extended grid");
	dbg_msg("minetee_client", "  drop <slot>         drop inventory slot (Cl_MtDropItem)");
	dbg_msg("minetee_client", "  fire <ticks>        pulse the hammer/fire input for digging");
	dbg_msg("minetee_client", "  paint <normal|bg|fg> toggle the MineTee background/foreground paint input flags");
	dbg_msg("minetee_client", "  weapon <1..9>       select a MineTee hotbar cell through PlayerInput");
}

// --- sending ---------------------------------------------------------------

// packs one message: [int (msgid<<1|sys)] [uuid if ext] [body]; every message goes
// through the connection as a vital chunk, exactly like CClient::SendMsg does
static void SendMessage(int PackedId, const CUuid *pUuid, const std::function<void(CPacker &)> &f)
{
	static CPacker s_Packer;
	s_Packer.Reset();
	s_Packer.AddInt(PackedId);
	if(pUuid)
		s_Packer.AddRaw(pUuid->m_aData, EX_UUID_SIZE);
	f(s_Packer);

	CNetChunk Packet;
	mem_zero(&Packet, sizeof(Packet));
	Packet.m_ClientID = 0;
	Packet.m_Flags = NETSENDFLAG_VITAL;
	Packet.m_DataSize = s_Packer.Size();
	Packet.m_pData = s_Packer.Data();
	g_NetClient.Send(&Packet);
}

static void SendSys(int MsgId, const std::function<void(CPacker &)> &f)
{
	SendMessage((MsgId << 1) | 1, nullptr, f);
}

static void SendGame(int MsgId, const std::function<void(CPacker &)> &f)
{
	SendMessage((MsgId << 1) | 0, nullptr, f);
}

static void SendGameExt(const char *pUuidName, const std::function<void(CPacker &)> &f)
{
	const CUuid Uuid = CalculateUuid(pUuidName);
	SendMessage(0, &Uuid, f);
}

// mirrors CClient::SendInfo, the CLIENTVER uuid is resolved through the uuid manager
static void SendHandshake()
{
	const int ClientVerId = g_UuidManager.LookupUuid(CalculateUuid("clientver@ddnet.tw"));
	if(ClientVerId >= 0)
	{
		const CUuid Uuid = g_UuidManager.GetUuid(ClientVerId);
		SendMessage(1, &Uuid, [](CPacker &Msg) { // NETMSG_EX with system bit set
			Msg.AddRaw("\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0", 16); // connection id (DDNet-only)
			Msg.AddInt(18); // DDNet version
			Msg.AddString("minetee_client");
		});
	}
	SendSys(NETMSG_INFO, [](CPacker &Msg) {
		Msg.AddString("0.7 802f1be60a05665f"); // accepted by the server's version check
		Msg.AddString("");
	});
	dbg_msg("mtcli", "-> CLIENTVER+INFO");
}

static void SendRequestMapData(int Chunk)
{
	SendSys(NETMSG_REQUEST_MAP_DATA, [Chunk](CPacker &Msg) {
		Msg.AddInt(Chunk);
	});
}

static void SendReady()
{
	SendSys(NETMSG_READY, [](CPacker &Msg) {});
	dbg_msg("mtcli", "-> READY");
}

static void SendClientCapabilities()
{
	if(!g_SendCapabilities)
	{
		dbg_msg("mtcli", "-> capabilities response disabled");
		return;
	}
	int Flags = 0;
	if(g_ClientExtendedCells && g_ServerExtendedCells)
		Flags |= CLIENTCAPFLAG_MINETEEEXTENDEDCELLS;
	if(g_ClientLargeInput && g_ServerLargeInput)
		Flags |= CLIENTCAPFLAG_MINETEE_LARGEINPUT;
	if(g_ClientPickupArt && g_ServerPickupArt)
		Flags |= CLIENTCAPFLAG_MINETEE_PICKUPART;
	const CUuid Uuid = CalculateUuid("capabilities@ddnet.tw");
	SendMessage(1, &Uuid, [Flags](CPacker &Msg) {
		Msg.AddInt(CLIENTCAP_CURVERSION);
		Msg.AddInt(Flags);
	});
	dbg_msg("mtcli", "-> CAPABILITIES version=%d extended=%s", CLIENTCAP_CURVERSION, Flags ? "yes" : "no");
}

static void SendEnterGame()
{
	SendSys(NETMSG_ENTERGAME, [](CPacker &Msg) {});
	g_EnterGameSent = true;
	g_ScriptStart = time_get();
	dbg_msg("mtcli", "-> ENTERGAME");
}

static void SendStartInfo()
{
	SendGame(NETMSGTYPE_CL_STARTINFO, [](CPacker &Msg) {
		Msg.AddString(g_aName);
		Msg.AddString("");
		Msg.AddInt(0); // country
		Msg.AddString("hitler");
		Msg.AddInt(1); // custom colors
		Msg.AddInt(0x00656565);
		Msg.AddInt(0x00464646);
	});
	g_StartInfoSent = true;
	dbg_msg("mtcli", "-> STARTINFO (name='%s')", g_aName);
}

static void SendSay(const char *pText)
{
	str_copy(g_aSayHistory[g_SayHistoryPos], pText, sizeof(g_aSayHistory[0]));
	g_SayHistoryPos = (g_SayHistoryPos + 1) % 8;
	SendGame(NETMSGTYPE_CL_SAY, [Text = std::string(pText)](CPacker &Msg) mutable {
		Msg.AddInt(0); // team chat off
		Msg.AddString(Text.c_str());
	});
	dbg_msg("mtcli", "-> SAY '%s'", pText);
}

// CNetObj_PlayerInput as 10 packer ints, like CClient::SendInput: the ack field is the
// CurrentGameTick of the newest received snapshot and the intended tick is the next one,
// which is the number space the server matches inputs and snapshot deltas against
static void SendPlayerInput()
{
	if(g_AckGameTick < 0)
		return;
	// ack -1 on a dead delta chain: the server's snapshot builder then has no delta
	// base and sends the next snapshot in full, exactly how the real client resyncs
	const int Ack = g_ResyncSnap ? -1 : g_AckGameTick;
	g_ResyncSnap = false;
	// two ticks ahead of the newest snapshot: the server queues an input whose intended
	// tick has not come yet, but silently drops one that is already past, and the ack
	// always lags the running tick by the snapshot we have not received yet
	SendSys(NETMSG_INPUT, [Ack, Tick = Ack + 2](CPacker &Msg) {
		Msg.AddInt(Ack); // last acked snapshot
		Msg.AddInt(Tick); // intended tick
		Msg.AddInt(10 * 4);
		Msg.AddInt(g_MoveDirection); // direction
		Msg.AddInt(g_AimOverride ? g_AimX : 64); // target x: aim right, the put/use rays need a non-zero aim
		Msg.AddInt(g_AimOverride ? g_AimY : 0); // target y
		Msg.AddInt(g_JumpUntilLand); // jump until land
		Msg.AddInt(g_Fire); // fire
		Msg.AddInt(0); // hook
		Msg.AddInt(g_PlayerFlags);
		Msg.AddInt(g_WantedWeapon);
		Msg.AddInt(0); // next weapon
		Msg.AddInt(0); // prev weapon
	});
}

// Cl_MtInput: active block, open inventory pulse, wanted tile, put pulse, use pulse
static void SendMtInput(bool PutBlock, int ActiveBlock, bool OpenInventory, int X, int Y, bool UseBlock)
{
	const bool Large = X < -1 || X > 1023 || Y < -1 || Y > 1023;
	if(Large && g_ServerLargeInput && g_ClientLargeInput)
	{
		SendGameExt("mtinputlarge@msg.minetee.ddnet.tw", [=](CPacker &Msg) {
			Msg.AddInt(PutBlock ? ActiveBlock : 0);
			Msg.AddInt(OpenInventory ? 1 : 0);
			Msg.AddInt(X);
			Msg.AddInt(Y);
			Msg.AddInt(PutBlock ? 1 : 0);
			Msg.AddInt(UseBlock ? 1 : 0);
		});
	}
	else
	{
		// Without the extension, an out-of-range placement cannot be represented.
		// Keep inventory pulses but do not turn them into a clamped tile action.
		const bool LegacyPut = PutBlock && !Large;
		const bool LegacyUse = UseBlock && !Large;
		SendGameExt("mtinput@msg.minetee.ddnet.tw", [=](CPacker &Msg) {
			Msg.AddInt(LegacyPut ? ActiveBlock : 0);
			Msg.AddInt(OpenInventory ? 1 : 0);
			Msg.AddInt(Large ? -1 : X);
			Msg.AddInt(Large ? -1 : Y);
			Msg.AddInt(LegacyPut ? 1 : 0);
			Msg.AddInt(LegacyUse ? 1 : 0);
		});
	}
	dbg_msg("mtcli", "-> MT_INPUT put=%d blk=%d inv=%d x=%d y=%d use=%d large=%d", PutBlock, ActiveBlock, OpenInventory, X, Y, UseBlock, Large);
}

static void SendMtMoveCell(int From, int To, int Qty)
{
	SendGameExt("mtmovecell@msg.minetee.ddnet.tw", [=](CPacker &Msg) {
		Msg.AddInt(From);
		Msg.AddInt(To);
		Msg.AddInt(Qty);
	});
	dbg_msg("mtcli", "-> MT_MOVECELL from=%d to=%d qty=%d", From, To, Qty);
}

static void SendMtMoveChestCell(int From, int To, int Qty)
{
	SendGameExt("mtmovechestcell@msg.minetee.ddnet.tw", [=](CPacker &Msg) {
		Msg.AddInt(From);
		Msg.AddInt(To);
		Msg.AddInt(Qty);
	});
	dbg_msg("mtcli", "-> MT_MOVECHESTCELL from=%d to=%d qty=%d", From, To, Qty);
}

static void SendMtDropItem(int Slot)
{
	SendGameExt("mtdropitem@msg.minetee.ddnet.tw", [=](CPacker &Msg) {
		Msg.AddInt(Slot);
	});
	dbg_msg("mtcli", "-> MT_DROPITEM slot=%d", Slot);
}

// --- receiving -------------------------------------------------------------

// the server registers static sizes for the 21 static netobj types (CGameContext::Init),
// and CSnapshotDelta::CreateDelta then omits the word count for exactly those items; uuid
// extension types (>= 0x4000) and NETOBJTYPE_EX always carry an explicit word count.
// mirrored here with the modern generated structs the server binary was built from
static int SnapStaticWords(int Type)
{
	switch(Type)
	{
	case NETOBJTYPE_PLAYERINPUT: return sizeof(CNetObj_PlayerInput) / 4;
	case NETOBJTYPE_PROJECTILE: return sizeof(CNetObj_Projectile) / 4;
	case NETOBJTYPE_LASER: return sizeof(CNetObj_Laser) / 4;
	case NETOBJTYPE_PICKUP: return sizeof(CNetObj_Pickup) / 4;
	case NETOBJTYPE_FLAG: return sizeof(CNetObj_Flag) / 4;
	case NETOBJTYPE_GAMEINFO: return sizeof(CNetObj_GameInfo) / 4;
	case NETOBJTYPE_GAMEDATA: return sizeof(CNetObj_GameData) / 4;
	case NETOBJTYPE_CHARACTERCORE: return sizeof(CNetObj_CharacterCore) / 4;
	case NETOBJTYPE_CHARACTER: return sizeof(CNetObj_Character) / 4;
	case NETOBJTYPE_PLAYERINFO: return sizeof(CNetObj_PlayerInfo) / 4;
	case NETOBJTYPE_CLIENTINFO: return sizeof(CNetObj_ClientInfo) / 4;
	case NETOBJTYPE_SPECTATORINFO: return sizeof(CNetObj_SpectatorInfo) / 4;
	default: return 0; // stream carries the word count
	}
}

static unsigned long long ItemKey(int Type, int Id)
{
	return ((unsigned long long)(unsigned)Type << 16) | (unsigned)Id;
}

// last seen state of every snap item, keyed like CSnapshotItem::Key(); deltas are
// unpacked against these values, so the map always holds the reconstructed snapshot
static std::map<unsigned long long, std::vector<int>> g_SnapItems;

// reconstructed snapshots by game tick, the base each delta chunk is diffed against
// (the wire's second header field is GameTick minus the base snapshot's tick). The
// server keeps snapshots for about three seconds, matching that retention is enough
// for reordering and resends.
static std::map<int, std::map<unsigned long long, std::vector<int>>> g_SnapHistory;

// mirror of the server's placement ray, built from the downloaded map's "mt-break"
// block layer and the solidity flags in blocks.json, exactly as CCollision::IsSolid
// interprets them (playerCollide, fluids never solid). Running the same intersection
// here lets put send the tile the server will actually compute.
static int g_MapW = 0, g_MapH = 0;
static std::vector<unsigned char> g_MapSolid;
static char g_aBlocksJson[512] = "blocks.json";
// tile the next put wants to change; a Sv_TileModif for exactly this tile confirms it,
// ambient world events (controllers, other tiles) must not fake a placement success
static bool g_WantModif = false;
static int g_WantModifX = -1, g_WantModifY = -1;
static bool g_ConfirmedModif = false;
// last ambient mt-light level received via Sv_MtLight, -1 when none arrived
static int g_MtLightLevel = -1;

static bool BlockSolidityFromJson(const char *pJson, unsigned char *pSolid)
{
	json_value *pData = json_parse(pJson, strlen(pJson));
	if(!pData || pData->type != json_array)
	{
		if(pData)
			json_value_free(pData);
		return false;
	}
	for(size_t k = 0; k < pData->u.array.length && k < 256; k++)
	{
		const json_value *pBlock = pData->u.array.values[k];
		unsigned char Solid = 1;
		if(pBlock && pBlock->type == json_object)
		{
			const json_value &Name = (*pBlock)["name"];
			if(Name.type == json_string)
			{
				if(!str_comp_nocase(Name.u.string.ptr, "AIR") || str_startswith(Name.u.string.ptr, "WATER") ||
					str_startswith(Name.u.string.ptr, "LAVA"))
					Solid = 0;
			}
			if((*pBlock)["playerCollide"].type == json_boolean && !(*pBlock)["playerCollide"].u.boolean)
				Solid = 0;
		}
		pSolid[k] = Solid;
	}
	json_value_free(pData);
	return true;
}

// solidity per block id, from blocks.json, plus the mt-break tile grid of the map the
// server sent; indices match the server's ModifTile group/layer numbering so
// Sv_TileModif messages can keep the mirror up to date
static unsigned char g_aBlockSolid[256];
static int g_MapGroup = -1, g_MapLayer = -1;

static bool LoadMapCollision(const char *pMapFile)
{
	for(unsigned char &b : g_aBlockSolid)
		b = 1;
	// the tool usually runs from a test directory, so also look inside a ddnet checkout
	IOHANDLE Json = nullptr;
	static const char *s_apJsonPaths[] = {g_aBlocksJson, "data/blocks.json", "../data/blocks.json", "blocks.json"};
	for(const char *pPath : s_apJsonPaths)
	{
		Json = io_open(pPath, IOFLAG_READ);
		if(Json)
			break;
	}
	if(Json)
	{
		char *pAll = io_read_all_str(Json);
		io_close(Json);
		if(!pAll || !BlockSolidityFromJson(pAll, g_aBlockSolid))
			dbg_msg("mtcli", "blocks.json unusable, assuming all blocks solid");
		free(pAll);
	}
	else
		dbg_msg("mtcli", "no blocks.json next to the tool, assuming all blocks solid");

	IStorage *pStorage = CreateLocalStorage();
	if(!pStorage)
		return false;
	CDataFileReader Reader;
	bool Loaded = false;
	if(Reader.Open(pStorage, pMapFile, IStorage::TYPE_ABSOLUTE))
	{
		int StartGroup = 0, NumGroups = 0, StartLayer = 0, NumLayers = 0;
		Reader.GetType(MAPITEMTYPE_GROUP, &StartGroup, &NumGroups);
		Reader.GetType(MAPITEMTYPE_LAYER, &StartLayer, &NumLayers);
		dbg_msg("mtcli", "map %s: groups=%d@%d layers=%d@%d", pMapFile, NumGroups, StartGroup, NumLayers, StartLayer);
		for(int g = 0; g < NumGroups && !Loaded; g++)
		{
			const CMapItemGroup *pGroup = static_cast<const CMapItemGroup *>(Reader.GetItem(StartGroup + g));
			if(!pGroup)
				continue;
			for(int l = 0; l < pGroup->m_NumLayers; l++)
			{
				const CMapItemLayer *pLayer =
					static_cast<const CMapItemLayer *>(Reader.GetItem(StartLayer + pGroup->m_StartLayer + l));
				if(!pLayer || pLayer->m_Type != LAYERTYPE_TILES)
					continue;
				const CMapItemLayerTilemap *pTilemap = reinterpret_cast<const CMapItemLayerTilemap *>(pLayer);
				char aLayerName[13];
				// names are packed like StrToInt/IntsToStr: 4 chars per int, each offset by 128, big-endian order
				for(int c = 0; c < 12; c++)
					aLayerName[c] = (char)((pTilemap->m_aName[c / 4] >> (24 - 8 * (c % 4))) & 0xff) - 128;
				aLayerName[12] = '\0';
				if(str_comp_nocase(aLayerName, "mt-break") != 0)
					continue;
				const CTile *pTiles = static_cast<const CTile *>(Reader.GetData(pTilemap->m_Data));
				if(!pTiles || pTilemap->m_Width <= 0 || pTilemap->m_Height <= 0)
					break;
				g_MapW = pTilemap->m_Width;
				g_MapH = pTilemap->m_Height;
				g_MapGroup = g;
				g_MapLayer = l;
				g_MapSolid.resize((size_t)g_MapW * g_MapH);
				for(int y = 0; y < g_MapH; y++)
					for(int x = 0; x < g_MapW; x++)
						g_MapSolid[(size_t)y * g_MapW + x] = g_aBlockSolid[pTiles[(size_t)y * g_MapW + x].m_Index];
				Loaded = true;
				break;
			}
		}
		Reader.Close();
	}
	delete pStorage;
	if(Loaded)
		dbg_msg("mtcli", "collision mirror ready: %dx%d tiles from mt-break group=%d layer=%d", g_MapW, g_MapH,
			g_MapGroup, g_MapLayer);
	return Loaded;
}

static bool MapSolidAt(int X, int Y)
{
	if(g_MapW <= 0 || X < 0 || Y < 0 || X >= g_MapW * 32 || Y >= g_MapH * 32)
		return false;
	return g_MapSolid[(size_t)(Y / 32) * g_MapW + X / 32] != 0;
}

// CCollision::IntersectLine port: sample the segment at every pixel and report the
// first solid point
static bool IntersectLineMt(const vec2 &Pos0, const vec2 &Pos1, vec2 *pHit)
{
	const float Dist = distance(Pos0, Pos1);
	const int End = (int)Dist + 1;
	for(int i = 0; i <= End; i++)
	{
		const float a = End ? i / (float)End : 0.0f;
		const vec2 Pos = mix(Pos0, Pos1, a);
		if(MapSolidAt(round_to_int(Pos.x), round_to_int(Pos.y)))
		{
			*pHit = Pos;
			return true;
		}
	}
	return false;
}

static void UpdateNetwork(); // defined with the network loop below, needed by the aim pump
static void PumpAim(); // ditto: sends inputs until the server advanced three ticks

// CCharacter::m_Pos as the placement ray sees it: this port writes CCharacterCore::Write
// without the usual 256 scaling, so the snapshot carries the raw pixel position that the
// server's own put debug output also prints (verified against the same run, 6960,625 both)
static vec2 CharacterPos()
{
	return vec2((float)g_CharX, (float)g_CharY);
}

// Mirror of the server's placement rule. The direction is an integer aim pair, because
// that is what INPUT carries and what the server normalizes: searching angles instead
// would test directions the server can never produce (its normalize(-99,12) differs from
// cos/sin of the angle we picked), and a 0.1° difference already moves the placement tile
// here, because MineTee backs the hit point up by only 8px. For each pair, keep those
// whose ray from the character hits a solid tile and places 8px before that hit inside
// TileX/TileY. For window use, SolidHit instead accepts the hit tile itself. The pair
// closest to the straight line to the target wins, the way a player
// would point with the mouse; the full-length ones win ties, they aim most precisely.
static bool FindAim(int TileX, int TileY, bool SolidHit, int *pAimX, int *pAimY)
{
	const vec2 ChrPos = CharacterPos();
	const vec2 To = normalize(vec2(TileX * 32.0f + 16.0f - ChrPos.x, TileY * 32.0f + 16.0f - ChrPos.y));
	float BestScore = 1e30f;
	int BestX = 0, BestY = 0;
	for(int Y = -100; Y <= 100; Y++)
	{
		for(int X = -100; X <= 100; X++)
		{
			if(X == 0 && Y == 0)
				continue;
			const float Length = length(vec2((float)X, (float)Y));
			const vec2 Dir((float)X / Length, (float)Y / Length);
			const vec2 Start = ChrPos + Dir * 38.0f;
			vec2 Hit;
			if(!IntersectLineMt(Start, Start + Dir * 512.0f, &Hit))
				continue;
			// Placement backs off the hit by 8 px; opening a window uses the solid
			// hit tile itself, so an existing chest is a valid use target.
			const vec2 Place = SolidHit ? Hit : Hit - Dir * 8.0f;
			if((int)Place.x / 32 != TileX || (int)Place.y / 32 != TileY)
				continue;
			float Score = 1.0f - dot(Dir, To);
			if(Length < 100.0f)
				Score += 1e-3f; // prefer the aim with the finest angle
			if(Score < BestScore)
			{
				BestScore = Score;
				BestX = X;
				BestY = Y;
			}
		}
	}
	if(BestScore > 1e29f)
	{
		dbg_msg("mtcli", "aim: no direction from (%.0f,%.0f) places into tile (%d,%d)", ChrPos.x, ChrPos.y, TileX,
			TileY);
		return false;
	}
	*pAimX = BestX;
	*pAimY = BestY;
	return true;
}

// MineTee places at the point its placement ray hits, moved back 8px along the ray.
// Recompute a matching aim from the newest snapshot position and resend inputs until the
// character stands still, because it keeps sinking for a few pixels after spawn and the
// mirrored ray only predicts the server for a resting character. The aim then needs more
// than one input: the server applies an input at its intended tick, so MT_INPUT sent
// immediately would still use the previous direction. Keep pumping until the newest
// snapshot tick has passed the intended tick of an aim input, which proves that the aim
// the server holds is the one we just computed.
static bool AimAtTile(int TileX, int TileY, bool SolidHit)
{
	if(g_MapW <= 0)
	{
		dbg_msg("mtcli", "aim: no map collision mirror, cannot aim");
		return false;
	}

	g_AimOverride = true;
	const int64_t AimDeadline = time_get() + 2 * time_freq();
	vec2 LastPos(-1.0f, -1.0f);
	int LastAimX = 0, LastAimY = 0;
	int AimProvenTick = -1; // intended tick of the first input carrying this aim
	bool Found = false;
	while(true)
	{
		UpdateNetwork();
		const vec2 ChrPos = CharacterPos();
		int AimX = 0, AimY = 0;
		// keep the best aim seen so far: the character may still settle a pixel after a
		// warp, and one unlucky iteration must not throw away an aim that did exist
		if(FindAim(TileX, TileY, SolidHit, &AimX, &AimY))
		{
			Found = true;
			LastAimX = AimX;
			LastAimY = AimY;
		}
		if(Found)
		{
			g_AimX = LastAimX;
			g_AimY = LastAimY;
			if(AimProvenTick < 0)
				AimProvenTick = g_AckGameTick + 2; // the intended tick sent below
		}
		SendPlayerInput();
		if(Found && ChrPos == LastPos && g_AckGameTick >= AimProvenTick)
			break;
		LastPos = ChrPos;
		if(time_get() > AimDeadline)
		{
			dbg_msg("mtcli", "aim: no stable aim for tile (%d,%d), sending anyway", TileX, TileY);
			break;
		}
		std::this_thread::sleep_for(std::chrono::milliseconds(5));
	}
	if(!Found)
	{
		g_AimOverride = false;
		return false;
	}
	return true;
}

// Ask the server for a full snapshot (ack -1) and wait for it. Deltas carry only changed
// items and are diffed against a base tick that may be far back, so an action that needs
// to know where the character really stands (after a scripted warp, before aiming) reads
// its state from a full snapshot instead of trusting the accumulated reconstruction.
static bool SyncFullSnapshot()
{
	const int Base = g_NumFullSnaps;
	g_ResyncSnap = true;
	const int64_t Deadline = time_get() + time_freq();
	while(g_NumFullSnaps == Base && time_get() < Deadline)
	{
		UpdateNetwork();
		SendPlayerInput();
		std::this_thread::sleep_for(std::chrono::milliseconds(5));
	}
	return g_NumFullSnaps != Base;
}

// Waits for the server to confirm the tile the last put targeted; only a placement it
// accepted produces Sv_TileModif for that tile, a refused ray stays silent. Set the
// wanted tile before sending the input.
static bool WaitForTargetedTileModif()
{
	const int64_t Deadline = time_get() + time_freq();
	while(!g_ConfirmedModif && time_get() < Deadline)
	{
		UpdateNetwork();
		std::this_thread::sleep_for(std::chrono::milliseconds(10));
	}
	g_WantModif = false;
	return g_ConfirmedModif;
}

// MineTee phase B1: CLIENTINFO carries name/skin; bytes were packed by
// StrToInts as (char+128)<<24|…, so reverse that to read them back
static void IntsToStr(char *pBuf, int Max, const int *pInts)
{
	int Pos = 0;
	while(Pos < Max - 1)
	{
		bool Done = false;
		for(int Shift = 24; Shift >= 0; Shift -= 8)
		{
			const int C = (pInts[Pos / 4] >> Shift) & 0xFF;
			pBuf[Pos++] = (char)(C - 128);
			if(C == 128)
			{
				Done = true;
				break;
			}
		}
		if(Done)
			break;
	}
	pBuf[Pos] = 0;
}

static void LogBots(int GameTick, int DeltaTicks)
{
	std::set<int> Present;
	int Alive = 0;
	for(const auto &It : g_SnapItems)
	{
		const int Type = (int)(It.first >> 16), Id = (int)(It.first & 0xFFFF);
		if(Id < g_BotsBase || Id >= MAX_CLIENTS)
			continue;
		if(Type == NETOBJTYPE_CLIENTINFO && It.second.size() >= 17)
		{
			char aName[17], aSkin[25];
			IntsToStr(aName, sizeof(aName), &It.second[0]); // m_Name0..3
			IntsToStr(aSkin, sizeof(aSkin), &It.second[8]); // m_Clan0..5 = 6 words, then m_Skin0..6
			if(g_BotNames[Id] != aName)
			{
				dbg_msg("mtcli", "bot id=%d name='%s'", Id, aName);
				g_BotNames[Id] = aName;
			}
			if(g_BotSkins[Id] != aSkin)
			{
				dbg_msg("mtcli", "bot id=%d skin='%s'", Id, aSkin);
				g_BotSkins[Id] = aSkin;
			}
		}
		else if(Type == NETOBJTYPE_CHARACTER && It.second.size() >= 22 && It.second[1] != 0)
		{
			Present.insert(Id);
			Alive++;
			const auto Old = g_BotChars.find(Id);
			const int X = It.second[1], Y = It.second[2];
			if(Old == g_BotChars.end() || Old->second[0] != X || Old->second[1] != Y)
			{
				auto NameIt = g_BotNames.find(Id);
				auto SkinIt = g_BotSkins.find(Id);
				dbg_msg("mtcli", "bot id=%d %s skin=%s pos=(%d,%d) health=%d tick=%d", Id,
					NameIt != g_BotNames.end() ? NameIt->second.c_str() : "?",
					SkinIt != g_BotSkins.end() ? SkinIt->second.c_str() : "?", X, Y, It.second[16], GameTick);
				g_BotChars[Id] = {X, Y, 1};
			}
		}
	}
	static int s_LastAlive = -1;
	if(Alive != s_LastAlive)
	{
		dbg_msg("mtcli", "bots alive=%d", Alive);
		s_LastAlive = Alive;
	}
	// report bots whose character object vanished since the last snapshot
	for(auto It = g_BotChars.begin(); It != g_BotChars.end();)
	{
		if(!Present.count(It->first))
		{
			dbg_msg("mtcli", "bot id=%d gone tick=%d", It->first, GameTick);
			It = g_BotChars.erase(It);
		}
		else
			++It;
	}
	if(GameTick >= g_BotsWatchUntilTick)
	{
		dbg_msg("mtcli", "bot watch done at tick %d", GameTick);
		g_BotsWatchUntilTick = -1;
	}
}

static void HandleSnapshot(CUnpacker &Unpacker, int Msg)
{
	int NumParts = 1, Part = 0;
	const int GameTick = Unpacker.GetInt();
	g_LastSnapTick = GameTick; // MineTee B1
	const int DeltaTicks = Unpacker.GetInt(); // distance back to the base snapshot
	const int DeltaTick = GameTick - DeltaTicks; // -1 or less requests an empty base
	if(Msg == NETMSG_SNAPEMPTY)
	{
		if(g_DebugSnaps)
			dbg_msg("mtcli", "<- snap empty tick=%d", GameTick);
		return;
	}
	if(DeltaTick < 0)
		g_NumFullSnaps++;
	// the first field is the server tick of this snapshot, exactly what the real client
	// puts into the INPUT ack field. only snapshots carrying data are kept by the server
	// as delta bases, so acknowledging an empty one would wedge the delta chain forever
	if(!Unpacker.Error() && GameTick > g_AckGameTick)
	{
		if(g_DebugSnaps)
			dbg_msg("mtcli", "<- snap %s tick=%d", Msg == NETMSG_SNAPSINGLE ? "single" : "multi", GameTick);
		g_AckGameTick = GameTick;
	}
	if(Msg == NETMSG_SNAP)
	{
		NumParts = Unpacker.GetInt();
		Part = Unpacker.GetInt();
	}
	const unsigned Crc = Unpacker.GetInt();
	const int Size = Unpacker.GetInt();
	const char *pRaw = (const char *)Unpacker.GetRaw(Size);
	if(Unpacker.Error() || !pRaw || Size < 4)
		return;

	// a snapshot delta that does not fit one packet is split into NETMSG_SNAP parts
	// (MAX_SNAPSHOT_PACKSIZE each); buffer the raw bytes and only decode once the
	// whole transfer has arrived, parts always come in order within one group
	static unsigned char aXfer[CSnapshot::MAX_SIZE];
	static int s_XferSize = 0, s_XferTick = -1, s_XferCrc = -1, s_XferParts = 0, s_XferGot = 0;
	const unsigned char *pFull = (const unsigned char *)pRaw;
	int FullSize = Size;
	if(Msg == NETMSG_SNAP)
	{
		if(GameTick != s_XferTick || Crc != (unsigned)s_XferCrc)
		{
			s_XferTick = GameTick;
			s_XferCrc = Crc;
			s_XferParts = NumParts;
			s_XferGot = 0;
			s_XferSize = 0;
		}
		if(s_XferSize + Size <= (int)sizeof(aXfer))
		{
			mem_copy(&aXfer[s_XferSize], pRaw, Size);
			s_XferSize += Size;
			s_XferGot++;
		}
		if(s_XferGot < s_XferParts)
			return;
		pFull = aXfer;
		FullSize = s_XferSize;
	}

	// the payload is a CVariableInt compressed CSnapshotDelta stream, decoded the
	// same way as CSnapshotDelta::UnpackDelta
	static int aInts[CSnapshot::MAX_SIZE / sizeof(int) + 16];
	const int NumInts = CVariableInt::Decompress(pFull, FullSize, aInts, sizeof(aInts));
	if(NumInts < 3)
	{
		dbg_msg("mtcli", "<- SNAP part %d/%d decompression failed (%d)", Part + 1, NumParts, NumInts);
		return;
	}

	g_NumSnaps++;
	// snap flood otherwise: log the first one and then roughly once per second
	const bool LogItems = (g_NumSnaps == 1 || g_NumSnaps % 50 == 0);
	if(LogItems)
	{
		dbg_msg("mtcli", "<- SNAP part %d/%d crc=%u ints=%d", Part + 1, NumParts, Crc, NumInts);
		if(g_NumSnaps == 1)
		{
			char aHex[512] = {0};
			int Pos = 0;
			for(int i = 0; i < NumInts && Pos < 400; i++)
				Pos += snprintf(aHex + Pos, sizeof(aHex) - Pos, "%d ", aInts[i]);
			dbg_msg("mtcli", "   raw: %s", aHex);
		}
	}

	int *pData = aInts;
	const int *pEnd = aInts + NumInts;
	const int NumDeleted = *pData++;
	const int NumUpdates = *pData++;
	const int NumTemp = *pData++;
	if(NumDeleted < 0 || NumUpdates < 0 || NumTemp < 0 || NumDeleted > pEnd - pData)
		return;

	// Delta chunks are relative to a specific older snapshot, not to the newest
	// state we happened to receive. Reconstruct from that exact base so items
	// created by a newer, unacked snapshot cannot survive a full resync.
	const std::map<unsigned long long, std::vector<int>> *pBase = nullptr;
	if(DeltaTick >= 0)
	{
		auto BaseIt = g_SnapHistory.find(DeltaTick);
		if(BaseIt == g_SnapHistory.end())
		{
			// Without the exact base the diff words cannot be added back. Ask for
			// a fresh full snapshot instead of corrupting the reconstruction.
			g_ResyncSnap = true;
			return;
		}
		pBase = &BaseIt->second;
	}

	std::map<unsigned long long, std::vector<int>> NextItems;
	if(pBase)
		NextItems = *pBase;
	for(int i = 0; i < NumDeleted; i++)
		NextItems.erase((unsigned long long)(unsigned)*pData++);

	for(int u = 0; u < NumUpdates; u++)
	{
		if(pEnd - pData < 2)
			return;
		const int Type = *pData++;
		const int Id = *pData++;
		if(Type < 0 || Type > CSnapshot::MAX_TYPE || Id < 0 || Id > CSnapshot::MAX_ID)
			return;
		int Words = SnapStaticWords(Type);
		if(Words == 0) // dynamic item (NETOBJTYPE_EX or uuid extension type) carries its size
		{
			if(pEnd - pData < 1)
				return;
			Words = *pData++;
		}
		if(Words < 0 || Words > pEnd - pData)
			return;

		// The delta stream stores each item as a word-wise difference against the
		// same item in the base snapshot; add it back with wrapping unsigned
		// addition, or copy raw when the base lacks the item.
		const unsigned long long Key = ItemKey(Type, Id);
		std::vector<int> Item(Words);
		bool HasBaseItem = false;
		if(pBase)
		{
			const auto BaseIt = pBase->find(Key);
			if(BaseIt != pBase->end())
			{
				if(BaseIt->second.size() != (size_t)Words)
					return;
				for(int w = 0; w < Words; w++)
					Item[w] = (int)((unsigned)BaseIt->second[w] + (unsigned)pData[w]);
				HasBaseItem = true;
			}
		}
		if(!HasBaseItem)
		{
			for(int w = 0; w < Words; w++)
				Item[w] = pData[w];
		}
		NextItems[Key] = std::move(Item);
		pData += Words;
		if(LogItems)
			dbg_msg("mtcli", "   obj type=%d id=%d words=%d", Type, Id, Words);
	}
	g_SnapItems.swap(NextItems);

	// The vanilla scoreboard marks the local player in PlayerInfo. Use that
	// instead of relying on a chat echo, which may be filtered or delayed.
	for(const auto &It : g_SnapItems)
	{
		if((int)(It.first >> 16) == NETOBJTYPE_PLAYERINFO && It.second.size() >= 5 && It.second[0] == 1 &&
			It.second[1] >= 0 && It.second[1] < MAX_CLIENTS && g_MyClientId != It.second[1])
		{
			g_MyClientId = It.second[1];
			dbg_msg("mtcli", "   (local player info, client id %d)", g_MyClientId);
		}
	}

	static int s_LastLaserLogTick = -1;
	if(s_LastLaserLogTick != GameTick)
	{
		for(const auto &It : g_SnapItems)
		{
			if((int)(It.first >> 16) == NETOBJTYPE_LASER && It.second.size() >= 5)
			{
				dbg_msg("mtcli", "   laser id=%d to=(%d,%d) from=(%d,%d) start=%d",
					(int)(It.first & 0xFFFF), It.second[0], It.second[1],
					It.second[2], It.second[3], It.second[4]);
				s_LastLaserLogTick = GameTick;
				break;
			}
		}
	}

	// keep the character position fresh for the script's put aiming; this port writes
	// CCharacterCore::Write without the usual 256 scaling, so the snap holds raw pixels
	if(g_MyClientId >= 0)
	{
		auto It = g_SnapItems.find(ItemKey(NETOBJTYPE_CHARACTER, g_MyClientId));
		if(It != g_SnapItems.end() && It->second.size() >= 22)
		{
			if(It->second[1] != g_CharX || It->second[2] != g_CharY)
				dbg_msg("mtcli", "charpos tick=%d deltatic=%d (%d,%d) -> (%d,%d)", GameTick, DeltaTicks, g_CharX,
					g_CharY, It->second[1], It->second[2]);
			g_CharX = It->second[1];
			g_CharY = It->second[2];
			g_CharSeen = true;
			if(LogItems)
				dbg_msg("mtcli", "   character x=%d y=%d weapon=%d health=%d", It->second[1], It->second[2], It->second[19], It->second[16]);
		}
		else if(g_CharSeen)
		{
			g_CharSeen = false;
			dbg_msg("mtcli", "character gone tick=%d", GameTick);
		}
	}

	// MineTee B1: watch the animal bots when a "bots <base>" script line asked for it
	if(g_BotsWatchUntilTick >= 0 && g_BotsBase > 0)
		LogBots(GameTick, DeltaTicks);

	g_SnapHistory[GameTick] = g_SnapItems;
	for(auto It = g_SnapHistory.begin(); It != g_SnapHistory.end() && It->first < GameTick - 160;)
		It = g_SnapHistory.erase(It);
}

static void HandleMtCells(CUnpacker &Unpacker)
{
	const int CellType = Unpacker.GetInt();
	const int Open = Unpacker.GetInt();
	const int NumItems = Unpacker.GetInt();
	if(Unpacker.Error() || NumItems < 0 || NumItems > 46)
	{
		dbg_msg("mtcli", "<- Sv_MtCells (broken)");
		return;
	}
	static const char *s_apViews[] = {"none", "chest", "inventory", "craft_table"};
	dbg_msg("mtcli", "<- Sv_MtCells view=%s open=%d items=%d",
		s_apViews[CellType >= 0 && CellType <= 3 ? CellType : 0], Open, NumItems);
	int aItems[46], aAmount[46];
	for(int &i : aItems)
		i = Unpacker.GetInt();
	for(int &i : aAmount)
		i = Unpacker.GetInt();
	if(Unpacker.Error())
		return;
	char aBuf[512] = {0};
	char *pCur = aBuf;
	for(int i = 0; i < NumItems; i++)
	{
		if(aItems[i] != 0)
			pCur += str_format(pCur, sizeof(aBuf) - (pCur - aBuf), " [%d]=%d*%d", i, aItems[i], aAmount[i]);
	}
	dbg_msg("mtcli", "  cells:%s", aBuf);
}

static void HandleMtChestCells(CUnpacker &Unpacker)
{
	if(!g_ServerExtendedCells)
	{
		dbg_msg("mtcli", "<- Sv_MtChestCells ignored without server capability");
		return;
	}
	const int NumItems = Unpacker.GetInt();
	if(Unpacker.Error() || NumItems < 0 || NumItems > NUM_MT_CELLS_CHEST_MAX)
	{
		dbg_msg("mtcli", "<- Sv_MtChestCells (broken)");
		return;
	}
	int aItems[NUM_MT_CELLS_CHEST_MAX], aAmounts[NUM_MT_CELLS_CHEST_MAX];
	for(int &Item : aItems)
		Item = Unpacker.GetInt();
	for(int &Amount : aAmounts)
		Amount = Unpacker.GetInt();
	if(Unpacker.Error())
		return;
	dbg_msg("mtcli", "<- Sv_MtChestCells items=%d", NumItems);
	char aBuf[512] = {0};
	char *pCur = aBuf;
	for(int Cell = 0; Cell < NumItems; ++Cell)
	{
		if(aItems[Cell] != 0)
			pCur += str_format(pCur, sizeof(aBuf) - (pCur - aBuf), " [%d]=%d*%d", Cell, aItems[Cell], aAmounts[Cell]);
	}
	dbg_msg("mtcli", "  chest cells:%s", aBuf);
}

static void HandleCapabilities(CUnpacker &Unpacker)
{
	// Map reloads and game-type changes can advertise capabilities again after
	// the first exchange. Always refresh the response, just like CClient does.
	const int Version = Unpacker.GetInt();
	const int Flags = Unpacker.GetInt();
	if(Unpacker.Error() || Version <= 0)
	{
		dbg_msg("mtcli", "<- CAPABILITIES (broken)");
		return;
	}
	g_CapabilitiesHandled = true;
	g_ServerExtendedCells = Version >= 6 && (Flags & SERVERCAPFLAG_MINETEEEXTENDEDCELLS) != 0;
	g_ServerLargeInput = Version >= 6 && (Flags & SERVERCAPFLAG_MINETEE_LARGEINPUT) != 0;
	g_ServerPickupArt = Version >= 6 && (Flags & SERVERCAPFLAG_MINETEE_PICKUPART) != 0;
	dbg_msg("mtcli", "<- CAPABILITIES version=%d flags=0x%x extended=%s large-input=%s pickup-art=%s", Version, Flags,
		g_ServerExtendedCells ? "yes" : "no", g_ServerLargeInput ? "yes" : "no", g_ServerPickupArt ? "yes" : "no");
	SendClientCapabilities();
}

// system messages: modern ids from engine/shared/protocol.h
static void HandleSysMsg(CUnpacker &Unpacker, int Msg)
{
	switch(Msg)
	{
	case NETMSG_CAPABILITIES:
		HandleCapabilities(Unpacker);
		break;
	case NETMSG_MAP_CHANGE:
	{
		if(!g_CapabilitiesHandled)
		{
			g_CapabilitiesHandled = true;
			g_ServerExtendedCells = false;
			g_ServerLargeInput = false;
			g_ServerPickupArt = false;
			dbg_msg("mtcli", "<- MAP_CHANGE without capabilities");
		}
		const char *pName = Unpacker.GetString(-1);
		str_copy(g_aMapName, pName ? pName : "", sizeof(g_aMapName));
		Unpacker.GetInt(); // crc
		Unpacker.GetInt(); // size
		dbg_msg("mtcli", "<- MAP_CHANGE '%s'", g_aMapName);
		SendRequestMapData(0);
		break;
	}
	case NETMSG_MAP_DATA:
	{
		const int Last = Unpacker.GetInt();
		Unpacker.GetInt(); // map crc
		const int Chunk = Unpacker.GetInt();
		const int ChunkSize = Unpacker.GetInt();
		const char *pData = (const char *)Unpacker.GetRaw(ChunkSize);
		if(!g_MapFile)
		{
			char aFileName[128];
			str_format(aFileName, sizeof(aFileName), "%s.map", g_aMapName[0] ? g_aMapName : "map");
			g_MapFile = io_open(aFileName, IOFLAG_WRITE);
			if(!g_MapFile)
				dbg_msg("mtcli", "failed to open %s for writing", aFileName);
		}
		if(g_MapFile && pData && !Unpacker.Error())
			io_write(g_MapFile, pData, ChunkSize);
		if(Last)
		{
			if(g_MapFile)
				io_close(g_MapFile);
			g_MapFile = nullptr;
			g_bMapReceived = true;
			char aFileName[128];
			str_format(aFileName, sizeof(aFileName), "%s.map", g_aMapName[0] ? g_aMapName : "map");
			LoadMapCollision(aFileName);
			dbg_msg("mtcli", "<- map received, READY");
			SendReady();
		}
		else
			SendRequestMapData(Chunk + 1);
		break;
	}
	case NETMSG_CON_READY:
		dbg_msg("mtcli", "<- CON_READY, sending STARTINFO");
		SendStartInfo();
		break;
	case NETMSG_SNAP:
	case NETMSG_SNAPSINGLE:
	case NETMSG_SNAPEMPTY:
		HandleSnapshot(Unpacker, Msg);
		break;
	case NETMSG_PING_REPLY:
		break;
	default:
		dbg_msg("mtcli", "<- sys msg %d", Msg);
		break;
	}
}

// game messages: 0.6 ids from the generated protocol.h, as the server repacks them for
// clients that did not negotiate 0.7 sixup
static void HandleGameMsg(CUnpacker &Unpacker, int Msg)
{
	switch(Msg)
	{
	case NETMSGTYPE_SV_MOTD:
	case NETMSGTYPE_SV_BROADCAST:
	{
		const char *pText = Unpacker.GetString(-1);
		if(pText && !Unpacker.Error())
			dbg_msg("mtcli", "<- %s %s", Msg == NETMSGTYPE_SV_MOTD ? "MOTD" : "BROADCAST", pText);
		break;
	}
	case NETMSGTYPE_SV_CHAT:
	{
		Unpacker.GetInt(); // team
		const int ClientId = Unpacker.GetInt();
		const char *pText = Unpacker.GetString(-1);
		if(pText && !Unpacker.Error())
		{
			dbg_msg("mtcli", "<- CHAT from=%d %s", ClientId, pText);
			// the echo of one of our recent say lines carries our client id
			if(g_MyClientId < 0 && ClientId >= 0)
			{
				for(int i = 0; i < 8; i++)
				{
					if(g_aSayHistory[i][0] && str_comp(pText, g_aSayHistory[i]) == 0)
					{
						g_MyClientId = ClientId;
						dbg_msg("mtcli", "   (that's us, client id %d)", ClientId);
						break;
					}
				}
			}
		}
		break;
	}
	case NETMSGTYPE_SV_READYTOENTER:
		dbg_msg("mtcli", "<- READYTOENTER");
		SendEnterGame();
		break;
	case NETMSGTYPE_SV_EXTRAPROJECTILE:
	{
		const int NumProjectiles = Unpacker.GetInt();
		if(NumProjectiles < 0 || NumProjectiles > 32 || Unpacker.Error())
		{
			dbg_msg("mtcli", "<- Sv_ExtraProjectile invalid count=%d", NumProjectiles);
			break;
		}
		dbg_msg("mtcli", "<- Sv_ExtraProjectile count=%d", NumProjectiles);
		for(int ProjectileIndex = 0; ProjectileIndex < NumProjectiles; ++ProjectileIndex)
		{
			CNetObj_Projectile Projectile = {};
			int *pInts = (int *)&Projectile;
			for(unsigned IntIndex = 0; IntIndex < sizeof(CNetObj_Projectile) / sizeof(int); ++IntIndex)
				pInts[IntIndex] = Unpacker.GetInt();
			if(Unpacker.Error())
			{
				dbg_msg("mtcli", "<- Sv_ExtraProjectile truncated at=%d", ProjectileIndex);
				break;
			}
			dbg_msg("mtcli", "   projectile=%d type=%d start=%d pos=(%d,%d) vel=(%d,%d)",
				ProjectileIndex, Projectile.m_Type, Projectile.m_StartTick,
				Projectile.m_X, Projectile.m_Y, Projectile.m_VelX, Projectile.m_VelY);
		}
		break;
	}
	default:
		dbg_msg("mtcli", "<- game msg %d", Msg);
		break;
	}
}

static void HandleMessage(const CNetChunk *pChunk)
{
	CUnpacker Unpacker;
	Unpacker.Reset(pChunk->m_pData, pChunk->m_DataSize);
	const int Packed = Unpacker.GetInt();
	if(Unpacker.Error())
		return;

	// NETMSG_EX: packed id is 0 (game) or 1 (system), followed by the 16 byte uuid
	if(Packed == 0 || Packed == 1)
	{
		const bool Sys = Packed == 1;
		const CUuid *pUuid = (const CUuid *)Unpacker.GetRaw(EX_UUID_SIZE);
		if(!pUuid || Unpacker.Error())
			return;
		const int MsgId = g_UuidManager.LookupUuid(*pUuid);
		if(Sys)
		{
			if(MsgId == NETMSG_CAPABILITIES)
				HandleCapabilities(Unpacker);
			else
				dbg_msg("mtcli", "<- sys ext %s", MsgId >= 0 ? g_UuidManager.GetName(MsgId) : "unknown");
			return;
		}
		if(MsgId == NETMSGTYPE_SV_MTCELLS)
			HandleMtCells(Unpacker);
		else if(MsgId == NETMSGTYPE_SV_MTCHESTCELLS)
			HandleMtChestCells(Unpacker);
		else if(MsgId == NETMSGTYPE_SV_TILEMODIF)
		{
			const int X = Unpacker.GetInt();
			const int Y = Unpacker.GetInt();
			const int Group = Unpacker.GetInt();
			const int Layer = Unpacker.GetInt();
			const int Index = Unpacker.GetInt();
			const int Flags = Unpacker.GetInt();
			if(!Unpacker.Error())
			{
				dbg_msg("mtcli", "<- Sv_TileModif x=%d y=%d group=%d layer=%d index=%d flags=%d", X, Y, Group, Layer, Index, Flags);
				if(g_WantModif && X == g_WantModifX && Y == g_WantModifY)
					g_ConfirmedModif = true;
			}
			// keep the local placement-ray mirror in sync with the server's map
			if(!Unpacker.Error() && Group == g_MapGroup && Layer == g_MapLayer && g_MapW > 0 && Index >= 0 &&
				Index < 256 && X >= 0 && Y >= 0 && X < g_MapW && Y < g_MapH)
				g_MapSolid[(size_t)Y * g_MapW + X] = g_aBlockSolid[Index];
		}
		else if(MsgId == NETMSGTYPE_SV_MTLIGHT)
		{
			const int Level = Unpacker.GetInt();
			if(!Unpacker.Error())
			{
				if(Level != g_MtLightLevel)
					dbg_msg("mtcli", "<- Sv_MtLight level=%d (was %d)", Level, g_MtLightLevel);
				g_MtLightLevel = Level;
			}
		}
		else
			dbg_msg("mtcli", "<- game ext %s", MsgId >= 0 ? g_UuidManager.GetName(MsgId) : "unknown");
		return;
	}

	const int Msg = Packed >> 1;
	if(Packed & 1)
		HandleSysMsg(Unpacker, Msg);
	else if(g_StartInfoSent)
		HandleGameMsg(Unpacker, Msg);
	else
		dbg_msg("mtcli", "<- game msg %d before STARTINFO", Msg);
}

// --- script ---------------------------------------------------------------
static bool LoadScript(const char *pFileName)
{
	IOHANDLE File = io_open(pFileName, IOFLAG_READ);
	if(!File)
	{
		dbg_msg("mtcli", "failed to open script '%s'", pFileName);
		return false;
	}
	char *pAll = io_read_all_str(File);
	io_close(File);
	if(!pAll)
	{
		dbg_msg("mtcli", "failed to read script '%s'", pFileName);
		return false;
	}
	char *pSave = nullptr;
	for(char *pLine = ::strtok_r(pAll, "\r\n", &pSave); pLine; pLine = ::strtok_r(nullptr, "\r\n", &pSave))
	{
		char *pStart = str_skip_whitespaces(pLine);
		char *pEnd = pStart + str_length(pStart) - 1;
		while(pEnd > pStart && isspace((unsigned char)*pEnd))
			*pEnd-- = 0;
		if(pStart[0] == 0 || pStart[0] == '#')
			continue;
		char *pColon = const_cast<char *>(str_find(pStart, ":"));
		if(!pColon)
		{
			dbg_msg("mtcli", "script: bad line '%s' (expected '<seconds>:<command>')", pStart);
			continue;
		}
		*pColon = 0;
		char *pCmd = str_skip_whitespaces(pColon + 1);
		if(g_NumScriptLines < MAX_SCRIPT)
		{
			g_aScript[g_NumScriptLines].m_Time = (float)atof(pStart);
			str_copy(g_aScript[g_NumScriptLines].m_aCommand, pCmd, sizeof(g_aScript[g_NumScriptLines].m_aCommand));
			g_NumScriptLines++;
		}
	}
	free(pAll);
	dbg_msg("mtcli", "loaded %d script lines", g_NumScriptLines);
	return true;
}

// dispatch pending chunks and flush outgoing ones; the script engine pumps this while
// waiting for the server to advance ticks, which it only does while packets arrive
static void UpdateNetwork()
{
	CNetChunk Chunk;
	while(g_NetClient.Recv(&Chunk))
		HandleMessage(&Chunk);
	g_NetClient.Update();
}

// wait until the game tick advanced past the INPUTs carrying the current aim: the
// character only adopts a new aim when the server runs a new tick, so require a few
// new snapshot ticks before sending an MT_INPUT whose placement depends on that aim
static void PumpAim()
{
	const int AckBase = g_AckGameTick;
	const int64_t AimDeadline = time_get() + 2 * time_freq();
	while(g_AckGameTick < AckBase + 3 && time_get() < AimDeadline)
	{
		UpdateNetwork();
		SendPlayerInput();
		std::this_thread::sleep_for(std::chrono::milliseconds(5));
	}
}

static void RunScriptLine(const char *pCommand)
{
	char aArgs[4][64];
	int NumArgs = 0;
	char aCopy[128];
	str_copy(aCopy, pCommand, sizeof(aCopy));
	char *pSave = nullptr;
	for(char *pTok = ::strtok_r(aCopy, " \t", &pSave); pTok; pTok = ::strtok_r(nullptr, " \t", &pSave))
	{
		if(NumArgs < 4)
			str_copy(aArgs[NumArgs], pTok, sizeof(aArgs[NumArgs]));
		NumArgs++;
	}
	if(NumArgs == 0)
		return;

	if(str_comp(aArgs[0], "say") == 0 && NumArgs >= 2)
	{
		const char *pLine = pCommand + 3;
		while(*pLine == ' ')
			pLine++;
		SendSay(pLine);
	}
	else if(str_comp(aArgs[0], "dir") == 0 && NumArgs >= 2)
	{
		g_MoveDirection = str_toint(aArgs[1]);
		dbg_msg("mtcli", "-> movement direction %d", g_MoveDirection);
	}
	else if(str_comp(aArgs[0], "walk") == 0 && NumArgs >= 2)
	{
		// Walk a whole number of tiles: scripts use it to leave the 30-tile spawn
		// protection zone that CheckBlockPosition enforces around the world spawn.
		// Jumps whenever the character stops moving, which is how one climbs steps.
		const int Tiles = str_toint(aArgs[1]);
		if(Tiles == 0 || g_MyClientId < 0)
		{
			dbg_msg("mtcli", "walk: needs a direction and a character");
			return;
		}
		g_MoveDirection = Tiles < 0 ? -1 : 1;
		const float TargetX = (float)g_CharX + Tiles * 32.0f;
		const int64_t Deadline = time_get() + 30 * time_freq();
		int LastX = g_CharX;
		int64_t LastProgress = time_get();
		bool Jump = false;
		while((Tiles < 0 ? (float)g_CharX > TargetX : (float)g_CharX < TargetX) && time_get() < Deadline)
		{
			UpdateNetwork();
			if(g_CharX != LastX)
			{
				LastX = g_CharX;
				LastProgress = time_get();
				Jump = false;
			}
			else if(time_get() - LastProgress > time_freq() / 3)
				Jump = true; // stuck against a step: hold jump until airborne
			g_JumpUntilLand = Jump;
			SendPlayerInput();
			std::this_thread::sleep_for(std::chrono::milliseconds(10));
		}
		g_MoveDirection = 0;
		g_JumpUntilLand = false;
		SendPlayerInput();
		dbg_msg("mtcli", "walked to x=%d (tile %d)", g_CharX, (int)(g_CharX / 32.0f));
	}
	else if(str_comp(aArgs[0], "put") == 0 && NumArgs >= 3)
	{
		const int Dx = str_toint(aArgs[1]);
		const int Dy = str_toint(aArgs[2]);
		const int Block = NumArgs >= 4 ? str_toint(aArgs[3]) : 1;
		if(g_MyClientId < 0)
		{
			dbg_msg("mtcli", "put: no character in a snapshot yet");
			return;
		}
		// the tile comes from a full snapshot: after a scripted warp the accumulated
		// reconstruction can still hold the old position and the target would drift
		SyncFullSnapshot();
		const int TileX = (int)(g_CharX / 32.0f) + Dx;
		const int TileY = (int)(g_CharY / 32.0f) + Dy;
		if(distance(CharacterPos(), vec2(TileX * 32.0f + 16.0f, TileY * 32.0f + 16.0f)) < 42.0f)
		{
			dbg_msg("mtcli", "put: (%d,%d) is closer than the 42px reach, the server refuses", TileX, TileY);
			return;
		}
		// MineTee also refuses to entomb a player: keep the target at least two tiles away.
		// The server stays silent when its ray missed, so re-aim from the newest snapshot
		// and retry instead of trusting the first guess.
		for(int Try = 0; Try < 3; Try++)
		{
			if(!AimAtTile(TileX, TileY, false))
				return;
			g_ConfirmedModif = false;
			g_WantModif = true;
			g_WantModifX = TileX;
			g_WantModifY = TileY;
			SendMtInput(true, Block, false, TileX, TileY, false);
			if(WaitForTargetedTileModif())
				break;
			dbg_msg("mtcli", "put: (%d,%d) refused, aiming again", TileX, TileY);
		}
	}
	else if(str_comp(aArgs[0], "putat") == 0 && NumArgs >= 3)
	{
		const int TileX = str_toint(aArgs[1]);
		const int TileY = str_toint(aArgs[2]);
		const int Block = NumArgs >= 4 ? str_toint(aArgs[3]) : 1;
		SyncFullSnapshot();
		if(distance(CharacterPos(), vec2(TileX * 32.0f + 16.0f, TileY * 32.0f + 16.0f)) < 42.0f)
		{
			dbg_msg("mtcli", "putat: (%d,%d) is closer than the 42px reach, the server refuses", TileX, TileY);
			return;
		}
		for(int Try = 0; Try < 3; ++Try)
		{
			if(NumArgs >= 6)
			{
				// Optional explicit aim is useful for deterministic fixtures where
				// the generated terrain makes the automatic ray search unstable.
				g_AimOverride = true;
				g_AimX = str_toint(aArgs[4]);
				g_AimY = str_toint(aArgs[5]);
				SendPlayerInput();
				PumpAim();
			}
			else if(!AimAtTile(TileX, TileY, false))
				return;
			g_ConfirmedModif = false;
			g_WantModif = true;
			g_WantModifX = TileX;
			g_WantModifY = TileY;
			SendMtInput(true, Block, false, TileX, TileY, false);
			if(WaitForTargetedTileModif())
				break;
			dbg_msg("mtcli", "putat: (%d,%d) refused, aiming again", TileX, TileY);
		}
	}
	else if(str_comp(aArgs[0], "paint") == 0 && NumArgs >= 2)
	{
		if(str_comp(aArgs[1], "bg") == 0)
			g_PlayerFlags = MineTee::PLAYERFLAG_BGPAINT;
		else if(str_comp(aArgs[1], "fg") == 0)
			g_PlayerFlags = MineTee::PLAYERFLAG_FGPAINT;
		else
			g_PlayerFlags = 0;
		dbg_msg("mtcli", "-> paint mode %s", aArgs[1]);
		SendPlayerInput();
	}
	else if(str_comp(aArgs[0], "weapon") == 0 && NumArgs >= 2)
	{
		g_WantedWeapon = clamp(str_toint(aArgs[1]), 1, (int)NUM_MT_CELLS_HOTBAR);
		dbg_msg("mtcli", "-> hotbar selection %d", g_WantedWeapon);
		SendPlayerInput();
	}
	else if(str_comp(aArgs[0], "fire") == 0 && NumArgs >= 2)
	{
		const int Ticks = clamp(str_toint(aArgs[1]), 1, 20);
		g_Fire = 1;
		for(int Tick = 0; Tick < Ticks; ++Tick)
		{
			SendPlayerInput();
			UpdateNetwork();
			std::this_thread::sleep_for(std::chrono::milliseconds(20));
		}
		g_Fire = 0;
		SendPlayerInput();
	}
	else if(str_comp(aArgs[0], "aim") == 0 && NumArgs >= 3)
	{
		g_AimOverride = true;
		g_AimX = str_toint(aArgs[1]);
		g_AimY = str_toint(aArgs[2]);
		dbg_msg("mtcli", "-> aim x=%d y=%d", g_AimX, g_AimY);
	}
	else if(str_comp(aArgs[0], "useat") == 0 && NumArgs >= 3)
	{
		const int TileX = str_toint(aArgs[1]);
		const int TileY = str_toint(aArgs[2]);
		if(!AimAtTile(TileX, TileY, true))
			return;
		SendMtInput(false, 0, false, TileX, TileY, true);
		g_AimOverride = false;
	}
	else if(str_comp(aArgs[0], "use") == 0)
	{
		int UseX = -1, UseY = -1;
		if(NumArgs >= 3)
		{
			const int TileX = (int)(g_CharX / 32.0f) + str_toint(aArgs[1]);
			const int TileY = (int)(g_CharY / 32.0f) + str_toint(aArgs[2]);
			if(!AimAtTile(TileX, TileY, true))
				return;
			UseX = TileX;
			UseY = TileY;
		}
		else if(g_AimOverride)
			PumpAim();
		SendMtInput(false, 0, false, UseX, UseY, true);
		g_AimOverride = false;
	}
	else if(str_comp(aArgs[0], "inv") == 0)
		SendMtInput(false, 0, true, -1, -1, false);
	else if(str_comp(aArgs[0], "move") == 0 && NumArgs >= 3)
		SendMtMoveCell(str_toint(aArgs[1]), str_toint(aArgs[2]), NumArgs >= 4 ? str_toint(aArgs[3]) : 255);
	else if(str_comp(aArgs[0], "movechest") == 0 && NumArgs >= 3)
		SendMtMoveChestCell(str_toint(aArgs[1]), str_toint(aArgs[2]), NumArgs >= 4 ? str_toint(aArgs[3]) : 255);
	else if(str_comp(aArgs[0], "drop") == 0 && NumArgs >= 2)
		SendMtDropItem(str_toint(aArgs[1]));
	else if(str_comp(aArgs[0], "bots") == 0 && NumArgs >= 2)
	{
		// MineTee B1: watch the animal bot slots (id >= sv_maxclients) for ~10s
		g_BotsBase = str_toint(aArgs[1]);
		g_ResyncSnap = true; // start from a fresh full snapshot
		g_BotsWatchUntilTick = g_LastSnapTick + 500;
		g_BotChars.clear();
		g_BotNames.clear();
		g_BotSkins.clear();
		dbg_msg("mtcli", "watching bot slots %d..%d", g_BotsBase, MAX_CLIENTS - 1);
	}
}

int main(int argc, const char **argv)
{
	CCmdlineFix CmdlineFix(&argc, &argv);
	log_set_global_logger_default();

	if(argc < 2)
	{
		PrintHelp(argv[0]);
		return -1;
	}

	net_init();
	secure_random_init();
	CNetBase::Init(); // initialize the huffman tables, net_init alone does not do this
	// CConfig is zero-initialized, only the config manager applies the defaults from
	// config_variables.h; the network layer needs a working connection timeout
	g_Config.m_ConnTimeout = CConfig::ms_ConnTimeout;
	g_Config.m_ConnTimeoutProtection = CConfig::ms_ConnTimeoutProtection;
	g_Config.m_Debug = 1; // verbose connection logging from network_conn.cpp
	// g_UuidManager self-registers via engine/shared/global_uuid_manager.cpp

	NETADDR BindAddr;
	mem_zero(&BindAddr, sizeof(BindAddr));
	BindAddr.type = NETTYPE_ALL;
	g_NetClient.Open(BindAddr);

	if(net_host_lookup(argv[1], &g_ServerAddress, NETTYPE_ALL))
	{
		dbg_msg("minetee_client", "host lookup failed");
		return -1;
	}
	if(g_ServerAddress.port == 0)
		g_ServerAddress.port = 8303;

	int Seconds = 10;
	const char *pScriptFile = nullptr;
	for(int i = 2; i < argc; i++)
	{
		if(str_comp(argv[i], "--name") == 0 && i + 1 < argc)
			str_copy(g_aName, argv[++i], sizeof(g_aName));
		else if(str_comp(argv[i], "--seconds") == 0 && i + 1 < argc)
			Seconds = str_toint(argv[++i]);
		else if(str_comp(argv[i], "--script") == 0 && i + 1 < argc)
			pScriptFile = argv[++i];
		else if(str_comp(argv[i], "--blocks") == 0 && i + 1 < argc)
			str_copy(g_aBlocksJson, argv[++i], sizeof(g_aBlocksJson));
		else if(str_comp(argv[i], "--snaps") == 0)
			g_DebugSnaps = true;
		else if(str_comp(argv[i], "--no-extended-cells") == 0)
			g_ClientExtendedCells = false;
		else if(str_comp(argv[i], "--no-capability-response") == 0)
			g_SendCapabilities = false;
		else if(str_comp(argv[i], "--dump") == 0 && i + 1 < argc)
		{
			// raw packet logs for protocol debugging: [int type][int size][bytes] records
			char aDumpFile[512];
			str_format(aDumpFile, sizeof(aDumpFile), "%s_sent.log", argv[i + 1]);
			IOHANDLE Sent = io_open(aDumpFile, IOFLAG_WRITE);
			str_format(aDumpFile, sizeof(aDumpFile), "%s_recv.log", argv[i + 1]);
			IOHANDLE Recv = io_open(aDumpFile, IOFLAG_WRITE);
			CNetBase::OpenLog(Sent, Recv);
		}
	}
	if(pScriptFile && !LoadScript(pScriptFile))
		return -1;

	g_NetClient.Connect(&g_ServerAddress, 1);
	dbg_msg("mtcli", "connecting…");

	g_StartTime = time_get();
	g_RunUntil = g_StartTime + (int64_t)Seconds * time_freq();

	while(true)
	{
		const int64_t Now = time_get();
		if(Now > g_RunUntil)
			break;

		const int State = g_NetClient.State();
		static int s_LastState = -1;
		if(State != s_LastState)
		{
			dbg_msg("mtcli", "net state %d, conn state %s, error '%s'", State,
				g_NetClient.SecurityTokenUnknown() ? "token-unknown" : "token-known", g_NetClient.ErrorString());
			s_LastState = State;
		}

		// keep repeating CLIENTVER+INFO until the server starts the map transfer, like
		// the real client which retries SendInfo while the connection is not online yet
		if(State != NETSTATE_OFFLINE && !g_StartInfoSent && Now > g_LastAuthAttempt + time_freq())
		{
			SendHandshake();
			g_LastAuthAttempt = Now;
		}

		CNetChunk Chunk;
		while(g_NetClient.Recv(&Chunk))
			HandleMessage(&Chunk);
		g_NetClient.Update();

		if(g_EnterGameSent && Now > g_NextInput)
		{
			SendPlayerInput();
			g_NextInput = Now + time_freq() / 50; // every 20ms
		}

		if(g_EnterGameSent && g_ScriptStart >= 0)
		{
			const float fElapsed = (float)(Now - g_ScriptStart) / (float)time_freq();
			while(g_NextScriptLine < g_NumScriptLines && fElapsed >= g_aScript[g_NextScriptLine].m_Time)
			{
				RunScriptLine(g_aScript[g_NextScriptLine].m_aCommand);
				g_NextScriptLine++;
			}
		}

		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	}

	dbg_msg("mtcli", "done after %llds: map=%s entergame=%s snaps=%d self=%d charseen=%s",
		(long long)Seconds, g_bMapReceived ? "yes" : "no", g_EnterGameSent ? "yes" : "no", g_NumSnaps, g_MyClientId,
		g_CharSeen ? "yes" : "no");
	return g_EnterGameSent ? 0 : 1;
}
