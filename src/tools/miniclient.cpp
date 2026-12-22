// MineTee headless mini-client.
//
// Connects to a MineTee (DDNet) server as a plain six client, downloads the
// map, loads it headlessly (with MineTee collision support) and provides a
// stdin command interface to act as a player: move, jump, hook, fire, aim,
// chat, inventory manipulation, crafting cells and rcon.
//
// This tool exists to reproduce and fix MineTee bugs without a graphics
// client: all interesting state (position, hook state, inventory, tiles,
// chat, rcon output) is printed as text.

#include <base/fs.h>
#include <base/hash.h>
#include <base/io.h>
#include <base/logger.h>
#include <base/math.h>
#include <base/mem.h>
#include <base/net.h>
#include <base/os.h>
#include <base/secure.h>
#include <base/str.h>
#include <base/time.h>

#include <iostream>

#include <engine/map.h>
#include <engine/message.h>
#include <engine/shared/compression.h>
#include <engine/shared/config.h>
#include <engine/shared/network.h>
#include <engine/shared/packer.h>
#include <engine/shared/protocol_ex.h>
#include <engine/shared/snapshot.h>
#include <engine/shared/uuid_manager.h>
#include <engine/storage.h>

#include <game/block_manager.h>
#include <game/collision.h>
#include <game/gamecore.h>
#include <game/layers.h>
#include <game/mapitems.h>
#include <game/version.h>

#include <generated/protocol.h>

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <limits>
#include <mutex>
#include <queue>
#include <string>
#include <thread>

static constexpr const char *const TOOL_NAME = "miniclient";

// ---------------------------------------------------------------------------
// command queue filled by the stdin reader thread
// ---------------------------------------------------------------------------

static std::mutex g_CmdMutex;
static std::condition_variable g_CmdCv;
static std::queue<std::string> g_CmdQueue;
static bool g_StdinClosed = false;

static void StdinThreadFunc()
{
	std::string Line;
	while(std::getline(std::cin, Line))
	{
		{
			std::lock_guard<std::mutex> Lock(g_CmdMutex);
			g_CmdQueue.push(Line);
		}
		g_CmdCv.notify_one();
	}
	{
		std::lock_guard<std::mutex> Lock(g_CmdMutex);
		g_StdinClosed = true;
	}
	g_CmdCv.notify_one();
}

static bool PopCommand(std::string *pOut)
{
	std::lock_guard<std::mutex> Lock(g_CmdMutex);
	if(g_CmdQueue.empty())
		return false;
	*pOut = g_CmdQueue.front();
	g_CmdQueue.pop();
	return true;
}

// ---------------------------------------------------------------------------
// mini client
// ---------------------------------------------------------------------------

class CMiniClient
{
	enum class EState
	{
		CONNECTING,
		MAP_DOWNLOAD,
		MAP_LOADED,
		INGAME,
		DISCONNECTED,
	};

	CNetClient m_NetClient;
	EState m_State = EState::CONNECTING;

	// identity
	CUuid m_ConnectionId;
	char m_aName[64] = "MiniClient";
	char m_aServerPassword[128] = "";
	char m_aRconPassword[128] = "";
	bool m_RconAuthed = false;

	// map download
	char m_aMapName[128] = "";
	int m_MapCrc = 0;
	int m_MapSize = 0;
	int m_MapDownloadChunk = 0;
	IOHANDLE m_pMapFile = nullptr;
	char m_aMapFilePath[512] = "";

	// headless world
	std::unique_ptr<IMap> m_pMap;
	std::unique_ptr<IStorage> m_pStorage;
	CLayers m_Layers;
	CCollision m_Collision;
	CBlockManager m_BlockManager;
	bool m_WorldReady = false;

	// snapshots
	CSnapshotDelta m_SnapshotDelta;
	CSnapshotStorage m_SnapshotStorage;
	const CSnapshot *m_pCurrentSnap = nullptr;
	const CSnapshot *m_pPrevSnap = nullptr;
	int m_AckGameTick = -1;
	int m_CurrentRecvTick = -1;
	int m_CurrentGameTick = -1;
	int m_PrevGameTick = -1;
	uint64_t m_SnapshotParts = 0;
	int m_SnapshotIncomingDataSize = 0;
	char m_aaSnapshotIncomingData[CSnapshot::MAX_PARTS * (int)MAX_SNAPSHOT_PACKSIZE];
	int m_SnapCrcErrors = 0;
	CNetObjHandler m_NetObjHandler;

	// player input state
	int m_InputDirection = 0;
	int m_InputTargetX = 0;
	int m_InputTargetY = -1;
	int m_InputJump = 0;
	int m_InputFire = 0;
	int m_InputHook = 0;
	int m_BgPaint = 0; // MineTee: PLAYERFLAG_BGPAINT toggle for paint testing
	int m_FgPaint = 0; // MineTee: PLAYERFLAG_FGPAINT toggle for paint testing
	int m_WantedWeapon = 0;		// 1-based, 0 = no change
	int m_WantedWeaponHold = 0; // keep the field set for N sends (server reads the previous tick's input)
	int m_NextWeapon = 0;
	int m_PrevWeapon = 0;
	int m_WantedInventoryItem = 0; // 1-based, 0 = no change
	int m_WantedInventoryItemHold = 0;
	int m_IntendedTick = -1;
	int64_t m_LastInputTime = 0;
	int64_t m_LastPingTime = 0;

	// tracking
	int m_OwnClientId = -1;
	int m_LastServerTick = -1;
	int m_LastNetState = -1;

	// cells (inventory/craft UI state received from the server)
	int m_LastCellsType = -1;
	CCellData m_aLastCells[64];
	int m_LastCellsNum = 0;

public:
	CMiniClient()
	{
		secure_random_fill(&m_ConnectionId, sizeof(m_ConnectionId));
	}

	void Run(const char *pHost, int Port, const char *pName, const char *pServerPw, const char *pRconPw)
	{
		str_copy(m_aName, pName, sizeof(m_aName));
		str_copy(m_aServerPassword, pServerPw, sizeof(m_aServerPassword));
		str_copy(m_aRconPassword, pRconPw[0] ? pRconPw : pServerPw, sizeof(m_aRconPassword));

		net_init();
		// initialize the Huffman table used for packet compression
		// (the full engine does this in CEngine's constructor)
		CNetBase::Init();

		// g_Config is not initialized by the config system in this tool,
		// so apply the defaults the network code depends on
		g_Config.m_ConnTimeout = 100;
		g_Config.m_ConnTimeoutProtection = 1000;
		g_Config.m_ConnResendRequestsPerSecond = 10;

		NETADDR BindAddr;
		mem_zero(&BindAddr, sizeof(BindAddr));
		BindAddr.type = NETTYPE_ALL;
		if(!m_NetClient.Open(BindAddr))
		{
			log_error(TOOL_NAME, "failed to open socket");
			return;
		}

		NETADDR Addr;
		if(net_host_lookup(pHost, &Addr, NETTYPE_ALL))
		{
			log_error(TOOL_NAME, "host lookup failed for '%s'", pHost);
			return;
		}
		if(Addr.port == 0)
			Addr.port = (unsigned short)Port;

		m_NetClient.Connect(&Addr, 1);

		std::thread StdinThread(StdinThreadFunc);

		bool InfoSent = false;
		while(m_State != EState::DISCONNECTED)
		{
			int64_t Now = time_get();

			// send client version and info once the connection is online;
			// queued chunks are lost if flushed before the peer is known
			if(!InfoSent && m_NetClient.State() == NETSTATE_ONLINE)
			{
				SendClientVer();
				SendInfo();
				InfoSent = true;
			}

			// send input at ~50 Hz once we are in game
			if(m_State == EState::INGAME && Now - m_LastInputTime >= time_freq() / 50)
			{
				SendInput();
				m_LastInputTime = Now;
			}

			// ping the server every second to keep the connection alive
			if(Now - m_LastPingTime >= time_freq())
			{
				SendPing();
				m_LastPingTime = Now;
			}

			m_NetClient.Update();
			m_NetClient.Flush();

			int CurNetState = m_NetClient.State();
			if(CurNetState != m_LastNetState)
			{
				log_info(TOOL_NAME, "netstate %d -> %d err='%s'", m_LastNetState, CurNetState, m_NetClient.ErrorString());
				m_LastNetState = CurNetState;
			}

			CNetChunk Chunk;
			SECURITY_TOKEN ResponseToken;
			while(m_NetClient.Recv(&Chunk, &ResponseToken, false))
			{
				if(Chunk.m_ClientId == -1)
					continue; // connless broadcast (server info etc.), ignore
				ProcessChunk(&Chunk);
				if(m_State == EState::DISCONNECTED)
					break;
			}

			// process stdin commands
			std::string Cmd;
			while(PopCommand(&Cmd))
				ExecCommand(Cmd);
			if(g_StdinClosed)
				break; // stdin closed, nothing left to do

			// sleep until the next server tick boundary-ish
			using namespace std::chrono_literals;
			net_socket_read_wait(m_NetClient.m_Socket, std::chrono::nanoseconds(2ms));
		}

		StdinThread.join();
		m_NetClient.Close();
	}

private:
	// --- sending ---

	void SendRaw(const void *pData, int Size, int Flags)
	{
		CNetChunk Packet;
		mem_zero(&Packet, sizeof(Packet));
		Packet.m_ClientId = 0;
		Packet.m_pData = pData;
		Packet.m_DataSize = Size;
		Packet.m_Flags = Flags;
		m_NetClient.Send(&Packet);
	}

	void SendMsg(CMsgPacker &Packer, int Flags)
	{
		CPacker Pack;
		int MsgId = Packer.m_MsgId;
		Pack.Reset();
		if(MsgId < OFFSET_UUID)
			Pack.AddInt((MsgId << 1) | (Packer.m_System ? 1 : 0));
		else
		{
			Pack.AddInt(Packer.m_System ? 1 : 0);
			g_UuidManager.PackUuid(MsgId, &Pack);
		}
		Pack.AddRaw(Packer.Data(), Packer.Size());
		SendRaw(Pack.Data(), Pack.Size(), Flags);
	}

	void SendClientVer()
	{
		CMsgPacker Msg(NETMSG_CLIENTVER, true);
		Msg.AddRaw(&m_ConnectionId, sizeof(m_ConnectionId));
		Msg.AddInt(DDNET_VERSION_NUMBER);
		Msg.AddString(GAME_NAME " " GAME_RELEASE_VERSION);
		SendMsg(Msg, NETSENDFLAG_VITAL);
		log_info(TOOL_NAME, "sent CLIENTVER");
	}

	void SendInfo()
	{
		CMsgPacker Msg(NETMSG_INFO, true);
		Msg.AddString(GAME_NETVERSION);
		Msg.AddString(m_aServerPassword);
		SendMsg(Msg, NETSENDFLAG_VITAL | NETSENDFLAG_FLUSH);
		log_info(TOOL_NAME, "sent INFO (netversion '%s')", GAME_NETVERSION);
	}

	void SendReady()
	{
		CMsgPacker Msg(NETMSG_READY, true);
		SendMsg(Msg, NETSENDFLAG_VITAL | NETSENDFLAG_FLUSH);
		log_info(TOOL_NAME, "sent READY");
	}

	void SendEnterGame()
	{
		CMsgPacker Msg(NETMSG_ENTERGAME, true);
		SendMsg(Msg, NETSENDFLAG_VITAL | NETSENDFLAG_FLUSH);
		log_info(TOOL_NAME, "sent ENTERGAME");
	}

	void SendMapRequest(int Chunk)
	{
		CMsgPacker Msg(NETMSG_REQUEST_MAP_DATA, true);
		Msg.AddInt(Chunk);
		SendMsg(Msg, NETSENDFLAG_VITAL | NETSENDFLAG_FLUSH);
		log_info(TOOL_NAME, "sent REQUEST_MAP_DATA chunk=%d", Chunk);
	}

	void SendStartInfo()
	{
		CNetMsg_Cl_StartInfo Msg;
		Msg.m_pName = m_aName;
		Msg.m_pClan = "";
		Msg.m_Country = 0;
		Msg.m_pSkin = "";
		Msg.m_UseCustomColor = 0;
		Msg.m_ColorBody = 0xFF0000;
		Msg.m_ColorFeet = 0xFFFFFF;
		CMsgPacker Packer(&Msg);
		Msg.Pack(&Packer);
		SendMsg(Packer, NETSENDFLAG_VITAL | NETSENDFLAG_FLUSH);
		log_info(TOOL_NAME, "sent STARTINFO (name '%s')", m_aName);
	}

	void SendPing()
	{
		CMsgPacker Msg(NETMSG_PING, true);
		SendMsg(Msg, NETSENDFLAG_FLUSH);
	}

	void SendInput()
	{
		if(m_State != EState::INGAME)
			return;

		CNetObj_PlayerInput Input = {};
		Input.m_Direction = m_InputDirection;
		Input.m_TargetX = m_InputTargetX;
		Input.m_TargetY = m_InputTargetY;
		Input.m_Jump = m_InputJump;
		Input.m_Fire = m_InputFire;
		Input.m_Hook = m_InputHook;
		Input.m_PlayerFlags = PLAYERFLAG_PLAYING | (m_BgPaint ? PLAYERFLAG_BGPAINT : 0) | (m_FgPaint ? PLAYERFLAG_FGPAINT : 0);
		Input.m_WantedWeapon = m_WantedWeapon;
		Input.m_NextWeapon = m_NextWeapon;
		Input.m_PrevWeapon = m_PrevWeapon;
		Input.m_WantedInventoryItem = m_WantedInventoryItem;
		Input.m_NextInventoryItem = 0;
		Input.m_PrevInventoryItem = 0;

		// consume one-shot selection fields after packing.
		// The server evaluates the direct selection by comparing the freshly
		// arrived input against the previously predicted one, so a single
		// press would always see a stale value. Keep the field set for a few
		// sends (the real client holds the key), then clear it.
		if(m_WantedWeaponHold > 0 && --m_WantedWeaponHold == 0)
			m_WantedWeapon = 0;
		if(m_WantedInventoryItemHold > 0 && --m_WantedInventoryItemHold == 0)
			m_WantedInventoryItem = 0;
		m_NextWeapon = 0;
		m_PrevWeapon = 0;

		int IntendedTick = m_IntendedTick;
		if(IntendedTick < 0)
			IntendedTick = m_CurrentGameTick + 1;
		else
			IntendedTick++;
		m_IntendedTick = IntendedTick;

		CPacker Pack;
		Pack.Reset();
		Pack.AddInt((NETMSG_INPUT << 1) | 1);
		Pack.AddInt(m_AckGameTick);
		Pack.AddInt(IntendedTick);
		Pack.AddInt((int)sizeof(CNetObj_PlayerInput));
		// MineTee fix: the server unpacks the input payload field-by-field with the
		// variable-length CUnpacker::GetInt (see CServer::ProcessClientPacket), so each
		// struct field must be packed with the variable-length CPacker::AddInt exactly
		// like the real client does in CClient::PredictTick. Packing the struct as a raw
		// fixed-width int32 blob via AddRaw desyncs the variable-length decoder and
		// shifts/garbles every field (fire, aim, ...).
		const int *pInputFields = (const int *)&Input;
		const int NumInputFields = (int)sizeof(CNetObj_PlayerInput) / (int)sizeof(int);
		for(int k = 0; k < NumInputFields; k++)
			Pack.AddInt(pInputFields[k]);

		// INPUT must NOT be vital (the server drops vital input)
		SendRaw(Pack.Data(), Pack.Size(), NETSENDFLAG_FLUSH);
	}

	void SendChat(const char *pMessage)
	{
		CNetMsg_Cl_Say Msg;
		Msg.m_Team = 0;
		Msg.m_pMessage = pMessage;
		CMsgPacker Packer(&Msg);
		Msg.Pack(&Packer);
		SendMsg(Packer, NETSENDFLAG_VITAL | NETSENDFLAG_FLUSH);
	}

	void SendRconAuth()
	{
		CMsgPacker Msg(NETMSG_RCON_AUTH, true);
		Msg.AddString("");
		Msg.AddString(m_aRconPassword);
		Msg.AddInt(1);
		SendMsg(Msg, NETSENDFLAG_VITAL);
	}

	void SendRconCmd(const char *pCmd)
	{
		CMsgPacker Msg(NETMSG_RCON_CMD, true);
		Msg.AddString(pCmd);
		SendMsg(Msg, NETSENDFLAG_VITAL);
	}

	void SendMtInput(int ActiveBlock, int OpenInventory)
	{
		CNetMsg_Cl_MTInput Msg;
		Msg.m_ActiveBlock = ActiveBlock;
		Msg.m_OpenInventory = OpenInventory;
		CMsgPacker Packer(&Msg);
		Msg.Pack(&Packer);
		SendMsg(Packer, NETSENDFLAG_VITAL);
	}

	void SendCells(int From, int To, int Qty)
	{
		CNetMsg_Cl_Cells Msg;
		Msg.m_From = From;
		Msg.m_To = To;
		Msg.m_Qty = Qty;
		CMsgPacker Packer(&Msg);
		Msg.Pack(&Packer);
		SendMsg(Packer, NETSENDFLAG_VITAL);
	}

	void SendDropItem(int Index)
	{
		CNetMsg_Cl_DropItemInventary Msg;
		Msg.m_Index = Index;
		CMsgPacker Packer(&Msg);
		Msg.Pack(&Packer);
		SendMsg(Packer, NETSENDFLAG_VITAL);
	}

	void SendRelease()
	{
		CMsgPacker Msg(NETMSGTYPE_CL_RELEASE);
		SendMsg(Msg, NETSENDFLAG_VITAL);
	}

	// --- receiving ---

	void ProcessChunk(CNetChunk *pChunk)
	{
		CUnpacker Unpacker;
		Unpacker.Reset((unsigned char *)pChunk->m_pData, pChunk->m_DataSize);
		CMsgPacker Packer(NETMSG_EX, true);

		int Msg = 0;
		bool Sys = false;
		int Result = UnpackMessageId(&Msg, &Sys, &Unpacker, &Packer);
		if(Result == UNPACKMESSAGE_ERROR)
		{
			log_warn(TOOL_NAME, "unknown message id in chunk");
			return;
		}
		if(Result == UNPACKMESSAGE_ANSWER)
		{
			// answer a uuid what-is request
			SendMsg(Packer, NETSENDFLAG_VITAL);
			return;
		}

		if(Sys)
			ProcessSysMsg(Msg, &Unpacker, pChunk);
		else
			ProcessGameMsg(Msg, &Unpacker);
	}

	void ProcessSysMsg(int Msg, CUnpacker *pUnpacker, CNetChunk *pChunk)
	{
		switch(Msg)
		{
		case NETMSG_MAP_DETAILS:
		{
			const char *pMap = pUnpacker->GetString();
			pUnpacker->GetRaw(sizeof(SHA256_DIGEST));
			m_MapCrc = pUnpacker->GetInt();
			m_MapSize = pUnpacker->GetInt();
			if(!pUnpacker->Error())
			{
				str_copy(m_aMapName, pMap, sizeof(m_aMapName));
				log_info(TOOL_NAME, "MAP_DETAILS: map='%s' crc=%08x size=%d", m_aMapName, m_MapCrc, m_MapSize);
			}
			break;
		}
		case NETMSG_MAP_CHANGE:
		{
			const char *pMap = pUnpacker->GetString();
			int Crc = pUnpacker->GetInt();
			int Size = pUnpacker->GetInt();
			if(pUnpacker->Error())
				break;
			str_copy(m_aMapName, pMap, sizeof(m_aMapName));
			m_MapCrc = Crc;
			m_MapSize = Size;
			log_info(TOOL_NAME, "MAP_CHANGE: map='%s' crc=%08x size=%d", m_aMapName, m_MapCrc, m_MapSize);

			// start the map download
			m_MapDownloadChunk = 0;
			char aAbsPath[512];
			fs_getcwd(aAbsPath, sizeof(aAbsPath));
			str_format(m_aMapFilePath, sizeof(m_aMapFilePath), "%s/miniclient_map_%s.map", aAbsPath, m_aMapName);
			m_pMapFile = io_open(m_aMapFilePath, IOFLAG_WRITE);
			if(!m_pMapFile)
			{
				log_error(TOOL_NAME, "failed to create temp map file '%s'", m_aMapFilePath);
				m_State = EState::DISCONNECTED;
				break;
			}
			m_State = EState::MAP_DOWNLOAD;
			SendMapRequest(0);
			break;
		}
		case NETMSG_MAP_DATA:
		{
			if(m_State != EState::MAP_DOWNLOAD || !m_pMapFile)
				break;
			int Last = pUnpacker->GetInt();
			int MapCrc = pUnpacker->GetInt();
			int Chunk = pUnpacker->GetInt();
			int Size = pUnpacker->GetInt();
			const unsigned char *pData = pUnpacker->GetRaw(Size);
			if(pUnpacker->Error() || Size <= 0 || MapCrc != m_MapCrc || Chunk != m_MapDownloadChunk)
			{
				log_warn(TOOL_NAME, "MAP_DATA mismatch (chunk=%d wanted=%d)", Chunk, m_MapDownloadChunk);
				break;
			}
			io_write(m_pMapFile, pData, Size);
			m_MapDownloadChunk++;
			if(Last)
			{
				io_close(m_pMapFile);
				m_pMapFile = nullptr;
				LoadWorld();
			}
			else
			{
				SendMapRequest(m_MapDownloadChunk);
			}
			break;
		}
		case NETMSG_CON_READY:
		{
			log_info(TOOL_NAME, "CON_READY");
			if(!m_WorldReady)
			{
				log_error(TOOL_NAME, "CON_READY before world is ready");
				break;
			}
			SendStartInfo();
			break;
		}
		case NETMSG_READY:
			// server -> client READY is not used in six protocol
			break;
		case NETMSG_PING:
		{
			CMsgPacker Msgp(NETMSG_PING_REPLY, true);
			SendMsg(Msgp, (pChunk->m_Flags & NETSENDFLAG_VITAL) ? NETSENDFLAG_VITAL | NETSENDFLAG_FLUSH : NETSENDFLAG_FLUSH);
			break;
		}
		case NETMSG_PING_REPLY:
			// answer to our own ping
			break;
		case NETMSG_RCON_AUTH_STATUS:
		{
			int Authed = pUnpacker->GetInt();
			pUnpacker->GetInt(); // cmdlist
			if(!pUnpacker->Error())
			{
				m_RconAuthed = Authed != 0;
				log_info(TOOL_NAME, "RCON_AUTH_STATUS: %s", m_RconAuthed ? "authed" : "denied");
			}
			break;
		}
		case NETMSG_RCON_LINE:
		{
			const char *pLine = pUnpacker->GetString();
			if(!pUnpacker->Error() && pLine[0])
				printf("[rcon] %s\n", pLine), fflush(stdout);
			break;
		}
		case NETMSG_RCONTYPE:
		{
			int UsernameReq = pUnpacker->GetInt();
			if(!pUnpacker->Error())
				log_info(TOOL_NAME, "RCONTYPE: username required=%d", UsernameReq & 1);
			break;
		}
		case NETMSG_SNAP:
		case NETMSG_SNAPSINGLE:
		case NETMSG_SNAPEMPTY:
			ProcessSnapshot(Msg, pUnpacker);
			break;
		case NETMSG_INPUTTIMING:
		case NETMSG_RCON_CMD_ADD:
		case NETMSG_RCON_CMD_REM:
			// ignore (rcon command list for autocomplete)
			break;
		default:
			if(Msg >= OFFSET_UUID)
			{
				const char *pName = g_UuidManager.GetName(Msg);
				if(pName && (str_startswith(pName, "rcon-cmd") || str_startswith(pName, "sv-vote")))
					break; // rcon command list / vote uuid messages, not useful
			}
			log_warn(TOOL_NAME, "unhandled sys message %d (%s)", Msg, Msg >= OFFSET_UUID ? g_UuidManager.GetName(Msg) : "?");
			break;
		}
	}

	void ProcessGameMsg(int Msg, CUnpacker *pUnpacker)
	{
		switch(Msg)
		{
		case NETMSGTYPE_SV_READYTOENTER:
		{
			log_info(TOOL_NAME, "SV_READYTOENTER");
			SendEnterGame();
			m_State = EState::INGAME;
			m_LastInputTime = 0;
			break;
		}
		case NETMSGTYPE_SV_CHAT:
		{
			int Team = pUnpacker->GetInt();
			int ClientId = pUnpacker->GetInt();
			const char *pMessage = pUnpacker->GetString();
			if(!pUnpacker->Error())
				printf("[chat%s%d] %s\n", Team ? "t" : "", ClientId, pMessage), fflush(stdout);
			break;
		}
		case NETMSGTYPE_SV_BROADCAST:
		{
			const char *pMessage = pUnpacker->GetString();
			if(!pUnpacker->Error())
				printf("[broadcast] %s\n", pMessage), fflush(stdout);
			break;
		}
		case NETMSGTYPE_SV_KILLMSG:
		{
			int Killer = pUnpacker->GetInt();
			int Victim = pUnpacker->GetInt();
			int Weapon = pUnpacker->GetInt();
			int ModeSpecial = pUnpacker->GetInt();
			if(!pUnpacker->Error())
				printf("[kill] killer=%d victim=%d weapon=%d mode=%d\n", Killer, Victim, Weapon, ModeSpecial), fflush(stdout);
			break;
		}
		case NETMSGTYPE_SV_TILEMODIF:
		{
			// the message is packed as raw ints, unpack manually
			int X = pUnpacker->GetInt();
			int Y = pUnpacker->GetInt();
			int Group = pUnpacker->GetInt();
			int Layer = pUnpacker->GetInt();
			int Index = pUnpacker->GetInt();
			int Flags = pUnpacker->GetInt();
			int Reserved = pUnpacker->GetInt();
			if(pUnpacker->Error())
				break;
			if(m_WorldReady)
				m_Collision.ModifTile(ivec2(X, Y), Group, Layer, Index, Flags, Reserved);
			printf("[tilemodif] %d,%d group=%d layer=%d index=%d flags=%d reserved=%d\n", X, Y, Group, Layer, Index, Flags, Reserved), fflush(stdout);
			break;
		}
		case NETMSGTYPE_SV_CELLDATA:
		{
			// manual payload: CellsType, Num, Num * (ItemId, Amount)
			int CellsType = pUnpacker->GetInt();
			int Num = pUnpacker->GetInt();
			if(pUnpacker->Error() || Num < 0 || Num > 64)
				break;
			m_LastCellsType = CellsType;
			m_LastCellsNum = Num;
			for(int i = 0; i < Num; i++)
			{
				m_aLastCells[i].m_ItemId = (unsigned char)pUnpacker->GetInt();
				m_aLastCells[i].m_Amount = (unsigned char)pUnpacker->GetInt();
			}
			static const char *const aCellTypeNames[] = {"none", "chest", "inventory", "craft"};
			printf("[celldata] type=%s num=%d:", CellsType >= 0 && CellsType <= 3 ? aCellTypeNames[CellsType] : "?", Num);
			for(int i = 0; i < Num; i++)
				printf(" [%d]x%d", m_aLastCells[i].m_ItemId, m_aLastCells[i].m_Amount);
			printf("\n"), fflush(stdout);
			break;
		}
		case NETMSGTYPE_SV_RELEASE:
			log_info(TOOL_NAME, "SV_RELEASE");
			break;
		case NETMSGTYPE_SV_EXTRAPROJECTILE:
		{
			int Num = pUnpacker->GetInt();
			if(!pUnpacker->Error())
				printf("[extraprojectile] num=%d\n", Num), fflush(stdout);
			break;
		}
		case NETMSGTYPE_SV_MOTD:
		{
			const char *pMessage = pUnpacker->GetString();
			if(!pUnpacker->Error())
				printf("[motd] %s\n", pMessage), fflush(stdout);
			break;
		}
		case NETMSGTYPE_SV_TUNEPARAMS:
		case NETMSGTYPE_SV_VOTECLEAROPTIONS:
		case NETMSGTYPE_SV_VOTEOPTIONLISTADD:
		case NETMSGTYPE_SV_VOTEOPTIONADD:
		case NETMSGTYPE_SV_VOTEOPTIONREMOVE:
		case NETMSGTYPE_SV_VOTESET:
		case NETMSGTYPE_SV_VOTESTATUS:
			// ignore (ddnet vote system, not useful for the miniclient)
			break;
		default:
			if(Msg >= OFFSET_UUID)
			{
				const char *pName = g_UuidManager.GetName(Msg);
				if(pName && str_startswith(pName, "sv-vote"))
					break; // uuid vote messages, also not useful
			}
			log_warn(TOOL_NAME, "unhandled game message %d (%s)", Msg, Msg >= OFFSET_UUID ? g_UuidManager.GetName(Msg) : "?");
			break;
		}
	}

	void ProcessSnapshot(int Msg, CUnpacker *pUnpacker)
	{
		if(m_State != EState::INGAME && m_State != EState::MAP_LOADED)
			return;

		int GameTick = pUnpacker->GetInt();
		int DeltaTick = GameTick - pUnpacker->GetInt();

		int NumParts = 1;
		int Part = 0;
		if(Msg == NETMSG_SNAP)
		{
			NumParts = pUnpacker->GetInt();
			Part = pUnpacker->GetInt();
		}

		unsigned int Crc = 0;
		int PartSize = 0;
		if(Msg != NETMSG_SNAPEMPTY)
		{
			Crc = pUnpacker->GetInt();
			PartSize = pUnpacker->GetInt();
		}

		const char *pData = (const char *)pUnpacker->GetRaw(PartSize);
		if(pUnpacker->Error() || NumParts < 1 || NumParts > CSnapshot::MAX_PARTS || Part < 0 || Part >= NumParts || PartSize < 0 || PartSize > MAX_SNAPSHOT_PACKSIZE)
			return;

		// check whether we already got a snapshot for this tick
		if(GameTick >= m_CurrentRecvTick && GameTick > m_AckGameTick)
		{
			if(GameTick != m_CurrentRecvTick)
			{
				m_SnapshotParts = 0;
				m_CurrentRecvTick = GameTick;
				m_SnapshotIncomingDataSize = 0;
			}

			mem_copy(m_aaSnapshotIncomingData + Part * MAX_SNAPSHOT_PACKSIZE, pData, std::clamp(PartSize, 0, (int)sizeof(m_aaSnapshotIncomingData) - Part * MAX_SNAPSHOT_PACKSIZE));
			m_SnapshotParts |= (uint64_t)(1) << Part;

			if(Part == NumParts - 1)
				m_SnapshotIncomingDataSize = (NumParts - 1) * MAX_SNAPSHOT_PACKSIZE + PartSize;

			bool Complete = (NumParts < CSnapshot::MAX_PARTS && m_SnapshotParts == (((uint64_t)(1) << NumParts) - 1)) ||
				(NumParts == CSnapshot::MAX_PARTS && m_SnapshotParts == std::numeric_limits<uint64_t>::max());
			if(!Complete)
				return;

			CSnapshotDeltaBuffer TmpDeltaBuffer;
			CSnapshotBuffer TmpSnapBuffer;

			m_SnapshotParts = 0;

			// find the delta snapshot
			const CSnapshot *pDeltaShot = CSnapshot::EmptySnapshot();
			if(DeltaTick >= 0)
			{
				int DeltashotSize = m_SnapshotStorage.Get(DeltaTick, nullptr, &pDeltaShot, nullptr);
				if(DeltashotSize < 0)
				{
					// couldn't find the delta snapshot, force the server to resync
					m_AckGameTick = -1;
					return;
				}
			}

			// decompress
			const void *pDeltaData = m_SnapshotDelta.EmptyDelta();
			int DeltaSize = sizeof(int) * 3;
			if(m_SnapshotIncomingDataSize)
			{
				int IntSize = CVariableInt::Decompress(m_aaSnapshotIncomingData, m_SnapshotIncomingDataSize, TmpDeltaBuffer.m_aData, sizeof(TmpDeltaBuffer.m_aData));
				if(IntSize < 0)
					return;
				pDeltaData = TmpDeltaBuffer.m_aData;
				DeltaSize = IntSize;
			}

			// unpack delta
			int SnapSize = m_SnapshotDelta.UnpackDelta(pDeltaShot, &TmpSnapBuffer, pDeltaData, DeltaSize);
			if(SnapSize < 0)
			{
				log_warn(TOOL_NAME, "delta unpack failed, error=%d", SnapSize);
				return;
			}
			if(!TmpSnapBuffer.AsSnapshot()->IsValid(SnapSize))
			{
				log_warn(TOOL_NAME, "snapshot invalid");
				return;
			}

			if(Msg != NETMSG_SNAPEMPTY && TmpSnapBuffer.AsSnapshot()->Crc() != Crc)
			{
				log_warn(TOOL_NAME, "snapshot crc error #%d tick=%d", m_SnapCrcErrors, GameTick);
				m_SnapCrcErrors++;
				if(m_SnapCrcErrors > 10)
				{
					m_AckGameTick = -1;
					m_SnapCrcErrors = 0;
				}
				return;
			}
			if(m_SnapCrcErrors)
				m_SnapCrcErrors--;

			// purge old snapshots
			int PurgeTick = DeltaTick;
			if(m_SnapshotStorage.m_pFirst && m_SnapshotStorage.m_pFirst->m_Tick < PurgeTick)
				PurgeTick = m_SnapshotStorage.m_pFirst->m_Tick;
			if(m_SnapshotStorage.m_pLast && m_SnapshotStorage.m_pLast->m_Tick < PurgeTick)
				PurgeTick = m_SnapshotStorage.m_pLast->m_Tick;
			m_SnapshotStorage.PurgeUntil(PurgeTick);

			// validate and copy into storage
			CSnapshotBuffer AltSnapBuffer;
			int AltSnapSize = UnpackAndValidateSnapshot(TmpSnapBuffer.AsSnapshot(), &AltSnapBuffer);
			if(AltSnapSize < 0)
			{
				log_warn(TOOL_NAME, "snapshot validation failed, error=%d", AltSnapSize);
				return;
			}

			m_SnapshotStorage.Add(GameTick, time_get(), SnapSize, TmpSnapBuffer.AsSnapshot(), AltSnapSize, AltSnapBuffer.AsSnapshot());

			m_pPrevSnap = m_SnapshotStorage.m_pFirst ? m_SnapshotStorage.m_pFirst->m_pSnap : nullptr;
			m_pCurrentSnap = m_SnapshotStorage.m_pLast ? m_SnapshotStorage.m_pLast->m_pSnap : nullptr;
			m_PrevGameTick = m_SnapshotStorage.m_pFirst ? m_SnapshotStorage.m_pFirst->m_Tick : -1;
			m_CurrentGameTick = m_SnapshotStorage.m_pLast ? m_SnapshotStorage.m_pLast->m_Tick : -1;

			m_AckGameTick = GameTick;
			m_LastServerTick = GameTick;

			UpdateOwnClientId();

			// keep the intended input tick in sync with the latest snapshot
			if(m_IntendedTick < m_CurrentGameTick + 1)
				m_IntendedTick = m_CurrentGameTick + 1;
		}
	}

	int UnpackAndValidateSnapshot(CSnapshot *pFrom, CSnapshotBuffer *pTo)
	{
		CUnpacker Unpacker;
		CSnapshotBuilder Builder;
		Builder.Init();

		int Num = pFrom->NumItems();
		for(int Index = 0; Index < Num; Index++)
		{
			const CSnapshotItem *pFromItem = pFrom->GetItem(Index);
			int FromItemSize = pFrom->GetItemSize(Index);
			int ItemType = pFrom->GetItemType(Index);
			const void *pData = pFromItem->Data();
			Unpacker.Reset(pData, FromItemSize);

			if(ItemType <= 0)
				continue;

			void *pSecuredData = m_NetObjHandler.SecureUnpackObj(ItemType, &Unpacker);
			if(!pSecuredData)
				continue;
			int ItemSize = m_NetObjHandler.GetUnpackedObjSize(ItemType);

			if(!Builder.NewItem(ItemType, pFromItem->Id(), pSecuredData, ItemSize))
				return -4;
		}

		return Builder.Finish(pTo);
	}

	// --- world ---

	void LoadWorld()
	{
		log_info(TOOL_NAME, "loading map '%s' from '%s'", m_aMapName, m_aMapFilePath);

		const char *aNames[] = {"miniclient"};
		m_pStorage = std::unique_ptr<IStorage>(CreateStorage(IStorage::EInitializationType::BASIC, 1, aNames));
		if(!m_pStorage)
		{
			log_error(TOOL_NAME, "failed to create storage");
			m_State = EState::DISCONNECTED;
			return;
		}

		m_pMap = std::unique_ptr<IMap>(CreateMap());
		if(!m_pMap->Load(m_pStorage.get(), m_aMapFilePath, IStorage::TYPE_ABSOLUTE))
		{
			log_error(TOOL_NAME, "failed to load map '%s'", m_aMapFilePath);
			m_State = EState::DISCONNECTED;
			return;
		}
		log_info(TOOL_NAME, "map loaded: %d items, %d data", m_pMap->NumItems(), m_pMap->NumData());

		// set up the snapshot delta static sizes (mirror of gameclient.cpp)
		for(int i = 0; i < NUM_NETOBJTYPES; i++)
			m_SnapshotDelta.SetStaticsize(i, m_NetObjHandler.GetObjSize(i));

		// set up collision/layers/blocks (mirror of CGameClient::OnConnected)
		m_Layers.Init(m_pMap.get(), false, true);
		m_Collision.Init(&m_Layers);
		{
			IOHANDLE File = m_pStorage->OpenFile("blocks.json", IOFLAG_READ, IStorage::TYPE_ALL);
			if(File)
			{
				char *pData = io_read_all_str(File);
				io_close(File);
				if(pData)
				{
					if(!m_BlockManager.Init(pData, (int)str_length(pData) + 1))
						log_warn(TOOL_NAME, "blocks.json init failed");
					free(pData);
				}
			}
			else
			{
				log_warn(TOOL_NAME, "blocks.json not found, MineTee collision disabled");
			}
			m_Collision.InitMineTee(&m_BlockManager);
		}

		m_WorldReady = true;
		m_State = EState::MAP_LOADED;
		SendReady();
	}

	// --- commands ---

	void ExecCommand(const std::string &CmdLine)
	{
		char aCmd[64];
		char aArgs[512];
		aCmd[0] = 0;
		aArgs[0] = 0;
		sscanf(CmdLine.c_str(), "%63s %511[^\n]", aCmd, aArgs);
		// sscanf with %511[^\n] leaves aArgs empty when there are no args
		if(aCmd[0] == 0)
			return;

		if(str_comp(aCmd, "quit") == 0 || str_comp(aCmd, "q") == 0)
		{
			m_State = EState::DISCONNECTED;
			return;
		}
		if(str_comp(aCmd, "help") == 0 || str_comp(aCmd, "?") == 0)
		{
			PrintHelp();
			return;
		}
		if(str_comp(aCmd, "status") == 0)
		{
			PrintStatus();
			return;
		}
		if(str_comp(aCmd, "pos") == 0)
		{
			PrintPos();
			return;
		}
		if(str_comp(aCmd, "inv") == 0)
		{
			PrintInventory();
			return;
		}
		if(str_comp(aCmd, "hookstate") == 0)
		{
			PrintHookState();
			return;
		}
		if(str_comp(aCmd, "near") == 0)
		{
			PrintNear();
			return;
		}
		if(str_comp(aCmd, "tiles") == 0)
		{
			PrintTiles();
			return;
		}
		if(str_comp(aCmd, "dump") == 0)
		{
			PrintSnapshotDump();
			return;
		}
		if(str_comp(aCmd, "layers") == 0)
		{
			PrintLayers();
			return;
		}
		if(str_comp(aCmd, "move") == 0)
		{
			if(str_comp(aArgs, "left") == 0)
				m_InputDirection = -1;
			else if(str_comp(aArgs, "right") == 0)
				m_InputDirection = 1;
			else
				m_InputDirection = 0;
			printf("direction=%d\n", m_InputDirection), fflush(stdout);
			return;
		}
		if(str_comp(aCmd, "stop") == 0)
		{
			m_InputDirection = 0;
			printf("direction=0\n"), fflush(stdout);
			return;
		}
		if(str_comp(aCmd, "jump") == 0)
		{
			m_InputJump = aArgs[0] == '0' ? 0 : 1;
			printf("jump=%d\n", m_InputJump), fflush(stdout);
			return;
		}
		if(str_comp(aCmd, "hook") == 0)
		{
			m_InputHook = aArgs[0] == '0' ? 0 : 1;
			printf("hook=%d\n", m_InputHook), fflush(stdout);
			return;
		}
		if(str_comp(aCmd, "bgpaint") == 0) // MineTee
		{
			m_BgPaint = aArgs[0] == '0' ? 0 : 1;
			printf("bgpaint=%d\n", m_BgPaint), fflush(stdout);
			return;
		}
		if(str_comp(aCmd, "fgpaint") == 0) // MineTee
		{
			m_FgPaint = aArgs[0] == '0' ? 0 : 1;
			printf("fgpaint=%d\n", m_FgPaint), fflush(stdout);
			return;
		}
		if(str_comp(aCmd, "fire") == 0)
		{
			// MineTee: mimic the real client's fire-key counter. The server
			// counts presses by cycling through the INPUT_STATE_MASK states,
			// so a raw 1 -> 0 toggle would be seen as a burst of presses on
			// release (extra shots for non-fullauto weapons).
			const int Stroke = aArgs[0] == '0' ? 0 : 1;
			if(((m_InputFire) & 1) != Stroke)
				m_InputFire++;
			m_InputFire &= INPUT_STATE_MASK;
			printf("fire=%d\n", m_InputFire), fflush(stdout);
			return;
		}
		if(str_comp(aCmd, "aim") == 0)
		{
			int X = 0, Y = 0;
			if(sscanf(aArgs, "%d %d", &X, &Y) == 2)
			{
				m_InputTargetX = X;
				m_InputTargetY = Y;
				printf("aim=%d,%d\n", X, Y), fflush(stdout);
			}
			else
			{
				printf("usage: aim <x> <y>\n"), fflush(stdout);
			}
			return;
		}
		if(str_comp(aCmd, "select") == 0)
		{
			// select fast inventory slot (1-based like the input field)
			int Slot = str_toint(aArgs);
			if(Slot >= 1 && Slot <= 9)
			{
				m_WantedInventoryItem = Slot;
				m_WantedInventoryItemHold = 6;
				printf("wanted inventory slot %d\n", Slot), fflush(stdout);
			}
			else
			{
				printf("usage: select <1-9>\n"), fflush(stdout);
			}
			return;
		}
		if(str_comp(aCmd, "weapon") == 0)
		{
			int W = str_toint(aArgs);
			if(W >= 0 && W <= NUM_WEAPONS)
			{
				m_WantedWeapon = W;
				m_WantedWeaponHold = 6;
				printf("wanted weapon %d\n", W), fflush(stdout);
			}
			else
			{
				printf("usage: weapon <0-%d>\n", NUM_WEAPONS), fflush(stdout);
			}
			return;
		}
		if(str_comp(aCmd, "drop") == 0)
		{
			int Index = aArgs[0] ? str_toint(aArgs) : -1;
			SendDropItem(Index);
			printf("drop index=%d sent\n", Index), fflush(stdout);
			return;
		}
		if(str_comp(aCmd, "activeblock") == 0)
		{
			int Block = aArgs[0] ? str_toint(aArgs) : 1;
			SendMtInput(Block, 0);
			printf("activeblock=%d sent\n", Block), fflush(stdout);
			return;
		}
		if(str_comp(aCmd, "openinv") == 0)
		{
			SendMtInput(0, 1);
			printf("openinv sent\n"), fflush(stdout);
			return;
		}
		if(str_comp(aCmd, "movecell") == 0)
		{
			int From = 0, To = 0, Qty = 1;
			if(sscanf(aArgs, "%d %d %d", &From, &To, &Qty) >= 2)
			{
				SendCells(From, To, Qty);
				printf("movecell %d->%d x%d sent\n", From, To, Qty), fflush(stdout);
			}
			else
			{
				printf("usage: movecell <from> <to> [qty]\n"), fflush(stdout);
			}
			return;
		}
		if(str_comp(aCmd, "release") == 0)
		{
			SendRelease();
			printf("release sent\n"), fflush(stdout);
			return;
		}
		if(str_comp(aCmd, "chat") == 0)
		{
			if(aArgs[0])
				SendChat(aArgs);
			return;
		}
		if(str_comp(aCmd, "rcon") == 0)
		{
			if(!m_RconAuthed)
			{
				SendRconAuth();
				printf("rcon auth sent, retry the command\n"), fflush(stdout);
				return;
			}
			SendRconCmd(aArgs);
			return;
		}
		if(str_comp(aCmd, "wait") == 0)
		{
			int Ms = aArgs[0] ? str_toint(aArgs) : 100;
			if(Ms < 0)
				Ms = 0;
			int64_t Target = time_get() + (int64_t)Ms * time_freq() / 1000;
			while(time_get() < Target && m_State != EState::DISCONNECTED)
			{
				m_NetClient.Update();
				m_NetClient.Flush();
				CNetChunk Chunk;
				SECURITY_TOKEN ResponseToken;
				while(m_NetClient.Recv(&Chunk, &ResponseToken, false))
				{
					if(Chunk.m_ClientId == -1)
						continue;
					ProcessChunk(&Chunk);
				}
				std::string Extra;
				while(PopCommand(&Extra))
					ExecCommand(Extra);
				using namespace std::chrono_literals;
				net_socket_read_wait(m_NetClient.m_Socket, std::chrono::nanoseconds(2ms));
			}
			return;
		}

		printf("unknown command '%s' (type 'help')\n", aCmd), fflush(stdout);
	}

	void PrintHelp()
	{
		printf(
			"commands:\n"
			"  status                connection state, own cid, server tick\n"
			"  pos                   own position/velocity/health/weapon\n"
			"  inv                   fast inventory (items+ammo, selected)\n"
			"  hookstate             hook state\n"
			"  near                  nearby characters and pickups\n"
			"  tiles                 tiles around the player (collision view)\n"
			"  move <left|right>     set movement direction\n"
			"  stop                  stop moving\n"
			"  jump [0|1]            set jump flag\n"
			"  hook [0|1]            set hook flag\n"
			"  bgpaint [0|1]         set the background-paint player flag\n"
			"  fgpaint [0|1]         set the foreground-paint player flag\n"
			"  fire [0|1]            set fire flag\n"
			"  aim <x> <y>           set aim direction vector\n"
			"  select <1-9>          select fast inventory slot\n"
			"  weapon <0-9>          select weapon slot\n"
			"  drop [index]          drop inventory item\n"
			"  activeblock [id]      activate block placement (auto if no id)\n"
			"  openinv               open inventory cells UI\n"
			"  movecell <f> <t> [q]  move cells in the UI\n"
			"  release               release active block\n"
			"  chat <msg>            send chat message\n"
			"  rcon <cmd>            run server console command\n"
			"  wait <ms>             wait while processing network\n"
			"  dump                  dump raw snapshot items\n"
			"  layers                dump tile layer dimensions\n"
			"  quit                  disconnect and exit\n");
		fflush(stdout);
	}

	const CNetObj_Character *GetOwnChar() const
	{
		if(!m_pCurrentSnap || m_OwnClientId < 0)
			return nullptr;
		const void *pItem = m_pCurrentSnap->FindItem(NETOBJTYPE_CHARACTER, m_OwnClientId);
		return (const CNetObj_Character *)pItem;
	}

	void PrintStatus()
	{
		static const char *const aStateNames[] = {"CONNECTING", "MAP_DOWNLOAD", "MAP_LOADED", "INGAME", "DISCONNECTED"};
		printf("state=%s own_cid=%d server_tick=%d acked_snap=%d rcon=%s\n",
			aStateNames[(int)m_State], m_OwnClientId, m_CurrentGameTick, m_AckGameTick, m_RconAuthed ? "authed" : "no");
		const CNetObj_Character *pChar = GetOwnChar();
		if(pChar)
			printf("  pos=%.1f,%.1f vel=%.1f,%.1f health=%d armor=%d weapon=%d\n",
				(double)pChar->m_X, (double)pChar->m_Y, (double)pChar->m_VelX, (double)pChar->m_VelY, pChar->m_Health, pChar->m_Armor, pChar->m_Weapon);
		fflush(stdout);
	}

	void PrintPos()
	{
		const CNetObj_Character *pChar = GetOwnChar();
		if(!pChar)
		{
			printf("no character in snapshot\n");
			fflush(stdout);
			return;
		}
		printf("pos=%.1f,%.1f vel=%.1f,%.1f angle=%.1f dir=%d jumped=%d hooked_player=%d hook_state=%d health=%d armor=%d ammo=%d weapon=%d flags=%d\n",
			(double)pChar->m_X, (double)pChar->m_Y, (double)pChar->m_VelX, (double)pChar->m_VelY, (double)pChar->m_Angle, pChar->m_Direction, pChar->m_Jumped,
			pChar->m_HookedPlayer, pChar->m_HookState, pChar->m_Health, pChar->m_Armor, pChar->m_AmmoCount, pChar->m_Weapon, pChar->m_PlayerFlags);
		fflush(stdout);
	}

	void PrintInventory()
	{
		if(!m_pCurrentSnap || m_OwnClientId < 0)
		{
			printf("no snapshot\n");
			fflush(stdout);
			return;
		}
		const void *pItem = m_pCurrentSnap->FindItem(NETOBJTYPE_INVENTORY, m_OwnClientId);
		const CNetObj_Inventory *pInv = (const CNetObj_Inventory *)pItem;
		if(!pInv)
		{
			printf("no inventory netobj for cid=%d\n", m_OwnClientId);
			fflush(stdout);
			return;
		}
		printf("inventory (selected=%d):\n", pInv->m_Selected);
		for(int i = 0; i < 9; i++)
		{
			if(pInv->m_aItems[i] || pInv->m_aAmmo[i])
				printf("  [%d] item=%d ammo=%d\n", i, pInv->m_aItems[i], pInv->m_aAmmo[i]);
		}
		fflush(stdout);
	}

	void PrintHookState()
	{
		const CNetObj_Character *pChar = GetOwnChar();
		if(!pChar)
		{
			printf("no character\n");
			fflush(stdout);
			return;
		}
		static const char *const aHookStates[] = {"retracted", "idle", "retract_start", "?", "retract_end", "flying", "grabbed"};
		int State = pChar->m_HookState;
		printf("hook_state=%d (%s) hook_pos=%.1f,%.1f hook_delta=%.1f,%.1f hooked_player=%d hook_tick=%d\n",
			State,
			State >= HOOK_RETRACTED && State <= HOOK_GRABBED ? aHookStates[State + 1] : "?",
			(double)pChar->m_HookX, (double)pChar->m_HookY, (double)pChar->m_HookDx, (double)pChar->m_HookDy,
			pChar->m_HookedPlayer, pChar->m_HookTick);
		fflush(stdout);
	}

	void PrintNear()
	{
		if(!m_pCurrentSnap)
		{
			printf("no snapshot\n");
			fflush(stdout);
			return;
		}
		const CNetObj_Character *pOwn = GetOwnChar();
		float OwnX = pOwn ? pOwn->m_X : 0.0f;
		float OwnY = pOwn ? pOwn->m_Y : 0.0f;

		printf("nearby (within 3000 units) of %.0f,%.0f:\n", OwnX, OwnY);
		int Num = m_pCurrentSnap->NumItems();
		for(int i = 0; i < Num; i++)
		{
			int ItemType = m_pCurrentSnap->GetItemType(i);
			int ItemId = m_pCurrentSnap->GetItem(i)->Id();

			if(ItemType == NETOBJTYPE_CHARACTER && ItemId != m_OwnClientId)
			{
				const CNetObj_Character *pChar = (const CNetObj_Character *)m_pCurrentSnap->GetItem(i)->Data();
				float dx = pChar->m_X - OwnX;
				float dy = pChar->m_Y - OwnY;
				float Dist = sqrtf(dx * dx + dy * dy);
				if(Dist < 3000.0f)
					printf("  char cid=%d at %.0f,%.0f (dist %.0f) health=%d hook_state=%d hook=%.0f,%.0f hooked_player=%d\n",
						ItemId, (double)pChar->m_X, (double)pChar->m_Y, Dist, pChar->m_Health,
						pChar->m_HookState, (double)pChar->m_HookX, (double)pChar->m_HookY, pChar->m_HookedPlayer); // MineTee: debug hook state of others
			}
			else if(ItemType == NETOBJTYPE_PICKUP)
			{
				const CNetObj_Pickup *pPickup = (const CNetObj_Pickup *)m_pCurrentSnap->GetItem(i)->Data();
				float dx = pPickup->m_X - OwnX;
				float dy = pPickup->m_Y - OwnY;
				float Dist = sqrtf(dx * dx + dy * dy);
				if(Dist < 3000.0f)
					printf("  pickup id=%d type=%d subtype=%d at %.0f,%.0f (dist %.0f)\n", ItemId, pPickup->m_Type, pPickup->m_Subtype, (double)pPickup->m_X, (double)pPickup->m_Y, Dist);
			}
		}
		fflush(stdout);
	}

	void PrintTiles()
	{
		if(!m_WorldReady)
		{
			printf("world not ready\n");
			fflush(stdout);
			return;
		}
		const CNetObj_Character *pChar = GetOwnChar();
		if(!pChar)
		{
			printf("no character\n");
			fflush(stdout);
			return;
		}

		int CenterX = (int)(pChar->m_X / 32.0f);
		int CenterY = (int)(pChar->m_Y / 32.0f);
		printf("tiles around %d,%d (tile coords), 2 chars per tile:\n", CenterX, CenterY);
		printf("  [MineTee layer: digit=block id, F=fluid, .=empty, ?=oob] [game layer: g=solid, .=empty]\n");
		for(int Y = CenterY - 5; Y <= CenterY + 5; Y++)
		{
			for(int X = CenterX - 10; X <= CenterX + 10; X++)
			{
				vec2 Pos(X * 32.0f + 16.0f, Y * 32.0f + 16.0f);
				int BlockIndex = m_Collision.GetMineTeeTileIndexAt(Pos);
				if(BlockIndex > 0)
				{
					int FluidType = -1;
					if(m_BlockManager.IsFluid(BlockIndex, &FluidType))
						printf("F");
					else
						printf("%c", BlockIndex <= 9 ? '0' + BlockIndex : '#');
				}
				else if(BlockIndex == 0)
				{
					printf(".");
				}
				else
				{
					printf("?");
				}

				// game layer: what the vanilla collision code (IsSolid fallthrough) sees
				int TileType = m_Collision.GetCollisionAt(Pos.x, Pos.y);
				printf(TileType == TILE_SOLID || TileType == TILE_NOHOOK ? "g" : ".");
			}
			printf("\n");
		}
		fflush(stdout);
	}

	void PrintSnapshotDump()
	{
		if(!m_pCurrentSnap)
		{
			printf("no snapshot\n");
			fflush(stdout);
			return;
		}
		int Num = m_pCurrentSnap->NumItems();
		printf("snapshot tick=%d items=%d\n", m_CurrentGameTick, Num);
		for(int i = 0; i < Num; i++)
		{
			const CSnapshotItem *pItem = m_pCurrentSnap->GetItem(i);
			int Size = m_pCurrentSnap->GetItemSize(i);
			const int *pData = pItem->Data();
			int NumInts = Size / (int)sizeof(int);
			printf("[%d] type=%d internal=%d id=%d size=%d:", i, m_pCurrentSnap->GetItemType(i), pItem->InternalType(), pItem->Id(), Size);
			for(int j = 0; j < NumInts && j < 26; j++)
				printf(" %d", pData[j]);
			if(NumInts > 26)
				printf(" ...");
			printf("\n");
		}
		fflush(stdout);
	}

	void PrintLayers()
	{
		if(!m_WorldReady)
		{
			printf("world not ready\n");
			fflush(stdout);
			return;
		}
		auto Dump = [](const char *pName, CMapItemLayerTilemap *pLayer) {
			if(pLayer)
				printf("  %-16s width=%d height=%d data=%d\n", pName, pLayer->m_Width, pLayer->m_Height, pLayer->m_Data);
			else
				printf("  %-16s (null)\n", pName);
		};
		printf("layers (game layer width is what CCollision::m_Width uses for IsSolid indexing):\n");
		Dump("GameLayer", m_Layers.GameLayer());
		Dump("MineTeeLayer", m_Layers.MineTeeLayer());
		Dump("MineTeeBGLayer", m_Layers.MineTeeBGLayer());
		Dump("MineTeeFGLayer", m_Layers.MineTeeFGLayer());
		printf("mine tee group/layer idx: group=%d layer=%d bg=%d fg=%d\n",
			m_Layers.GetMineTeeGroupIndex(), m_Layers.GetMineTeeLayerIndex(),
			m_Layers.GetMineTeeBGLayerIndex(), m_Layers.GetMineTeeFGLayerIndex());
		fflush(stdout);
	}

	// finds our own client id from the PLAYERINFO netobj with m_Local=1
	void UpdateOwnClientId()
	{
		if(!m_pCurrentSnap || m_OwnClientId >= 0)
			return;
		int Num = m_pCurrentSnap->NumItems();
		for(int i = 0; i < Num; i++)
		{
			if(m_pCurrentSnap->GetItemType(i) != NETOBJTYPE_PLAYERINFO)
				continue;
			const CNetObj_PlayerInfo *pInfo = (const CNetObj_PlayerInfo *)m_pCurrentSnap->GetItem(i)->Data();
			if(pInfo->m_Local)
			{
				m_OwnClientId = pInfo->m_ClientId;
				log_info(TOOL_NAME, "own client id = %d", m_OwnClientId);
			}
		}
	}
};

// ---------------------------------------------------------------------------
// main
// ---------------------------------------------------------------------------

int main(int argc, const char **argv)
{
	CCmdlineFix CmdlineFix(&argc, &argv);

	log_set_global_logger_default();

	const char *pHost = nullptr;
	int Port = 8303;
	const char *pName = "MiniClient";
	const char *pServerPw = "";
	const char *pRconPw = "";

	for(int i = 1; i < argc; i++)
	{
		if(str_comp(argv[i], "-n") == 0 && i + 1 < argc)
			pName = argv[++i];
		else if(str_comp(argv[i], "-pw") == 0 && i + 1 < argc)
			pServerPw = argv[++i];
		else if(str_comp(argv[i], "-r") == 0 && i + 1 < argc)
			pRconPw = argv[++i];
		else if(!pHost)
			pHost = argv[i];
	}

	if(!pHost)
	{
		printf("Usage: %s [host[:port]] [-n name] [-pw server_password] [-r rcon_password]\n", argv[0]);
		return 1;
	}

	// split host and port
	char aHost[256];
	str_copy(aHost, pHost, sizeof(aHost));
	const char *pColon = str_rchr(aHost, ':');
	if(pColon)
	{
		aHost[pColon - aHost] = 0;
		Port = str_toint(pColon + 1);
	}

	CMiniClient Client;
	Client.Run(aHost, Port, pName, pServerPw, pRconPw);
	return 0;
}