/* (c) Magnus Auvinen. See licence.txt in the root of the distribution for more information. */
/* If you are missing that file, acquire a complete release at teeworlds.com.                */
#ifndef GAME_SERVER_GAMECONTROLLER_H
#define GAME_SERVER_GAMECONTROLLER_H

#include <base/vmath.h>
#include <engine/map.h>
#include <engine/shared/protocol.h>
#include <game/server/teams.h>

#include <map>
#include <vector>

struct CScoreLoadBestTimeResult;

/*
	Class: Game Controller
		Controls the main game logic. Keeping track of team and player score,
		winning conditions and specific game logic.
*/
class IGameController
{
	friend class CSaveTeam; // need access to GameServer() and Server()

	std::vector<vec2> m_avSpawnPoints[3];

	class CGameContext *m_pGameServer;
	class CConfig *m_pConfig;
	class IServer *m_pServer;

	CGameTeams m_Teams;

protected:
	CGameContext *GameServer() const { return m_pGameServer; }
	CConfig *Config() { return m_pConfig; }
	IServer *Server() const { return m_pServer; }

	void DoActivityCheck();

	struct CSpawnEval
	{
		CSpawnEval()
		{
			m_Got = false;
			m_FriendlyTeam = -1;
			m_Pos = vec2(100, 100);
		}

		vec2 m_Pos;
		bool m_Got;
		int m_FriendlyTeam;
		float m_Score;
	};

	float EvaluateSpawnPos(CSpawnEval *pEval, vec2 Pos, int DDTeam);
	void EvaluateSpawnType(CSpawnEval *pEval, int Type, int DDTeam);

	void ResetGame();

	char m_aMapWish[MAX_MAP_LENGTH];

	int m_RoundStartTick;
	int m_GameOverTick;
	int m_SuddenDeath;

	int m_Warmup;
	int m_RoundCount;

	int m_GameFlags;
	int m_UnbalancedTick;
	bool m_ForceBalanced;

public:
	const char *m_pGameType;

	IGameController(class CGameContext *pGameServer);
	virtual ~IGameController();

	// event
	/*
		Function: OnCharacterDeath
			Called when a CCharacter in the world dies.

		Arguments:
			victim - The CCharacter that died.
			killer - The player that killed it.
			weapon - What weapon that killed it. Can be -1 for undefined
				weapon when switching team or player suicides.
	*/
	virtual int OnCharacterDeath(class CCharacter *pVictim, class CPlayer *pKiller, int Weapon);
	/*
		Function: OnCharacterSpawn
			Called when a CCharacter spawns into the game world.

		Arguments:
			chr - The CCharacter that was spawned.
	*/
	virtual void OnCharacterSpawn(class CCharacter *pChr);

	virtual void HandleCharacterTiles(class CCharacter *pChr, int MapIndex);

	/*
		Function: OnEntity
			Called when the map is loaded to process an entity
			in the map.

		Arguments:
			index - Entity index.
			pos - Where the entity is located in the world.

		Returns:
			bool?
	*/
	virtual bool OnEntity(int Index, int x, int y, int Layer, int Flags, bool Initial, int Number = 0);

	virtual void OnPlayerConnect(class CPlayer *pPlayer);
	virtual void OnPlayerDisconnect(class CPlayer *pPlayer, const char *pReason);
	// MineTee: the client selected a block from its inventory / hotbar
	virtual void OnClientActiveBlock(int ClientID, ivec2 TilePos);
	// MineTee: pick a world spawn point after a procedurally generated map was filled
	virtual void GenerateMapSpawn();
	// MineTee: a weapon hit a mt-break block. Damage is the block damage of the
	// weapon, Weapon one of the WEAPON_* values. Returns true when the shot was
	// consumed by a block, so the caller should skip its own tile side effects.
	virtual bool TakeBlockDamage(vec2 WorldPos, int ClientID, int Weapon, int Damage);
	// MineTee: a tool swing spends one item from its inventory stack (original
	// FireWeapon consumes the hammer stack). Returns false when no stack was
	// left, so the swing must not happen.
	virtual bool ConsumeSwingStack(int ClientID, int CellItemId);
	// MineTee: the client asked to place a block from its hotbar slot into the world
	virtual void OnClientPutBlock(int ClientID, ivec2 TilePos, int ActiveBlock);
	// MineTee: a player placed a block tile, used for chest / sign / bed bookkeeping
	virtual void OnPlayerPutBlock(int ClientID, ivec2 TilePos, int BlockID);
	// MineTee: initialise functional blocks from the mt-break layer after a save
	// has been loaded. The default gametypes have no functional-block registry.
	virtual bool OnFunctionalBlock(int BlockID, ivec2 TilePos);
	// MineTee: inventory / chest cell views (see Sv_MtCells); the client only ever
	// sees the view its character opened, so these all address one character
	virtual void OnClientOpenInventory(int ClientID);
	virtual void OnClientMoveCell(int ClientID, int From, int To, int Qty);
	virtual void OnClientMoveChestCell(int ClientID, int From, int To, int Qty);
	virtual void OnClientDropItem(int ClientID, int Slot);
	// MineTee: the server closed an open chest / craft table view (player walked away)
	virtual void OnClientCellsRelease(int ClientID);
	// MineTee: push a cell view to the client; CELLS_MT_NONE re-sends whatever
	// the character currently has open
	virtual void SendCellsData(int ClientID, int CellsType);
	// MineTee: chat starting with '/' reaches the gamemode before the console;
	// returning true lets the message through to normal chat handling
	virtual bool OnPlayerChat(int ClientID, int Team, const char *pText);
	// MineTee: persist the gamemode world (chests, signs, world spawn) next to the map.
	// Returns false when the world data could not be written.
	virtual bool SaveData();
	virtual void LoadData();

	virtual void OnReset();

	// game
	void DoWarmup(int Seconds);

	void StartRound();
	void EndRound();
	void ChangeMap(const char *pToMap);

	bool IsForceBalanced();

	/*

	*/
	virtual bool CanBeMovedOnBalance(int ClientID);

	virtual void Tick();

	virtual void Snap(int SnappingClient);

	//spawn
	virtual bool CanSpawn(int Team, vec2 *pOutPos, int DDTeam);

	// MineTee: fake-client-slot bots (animals etc.) get their own spawn rules,
	// the default just reuses the player spawns
	virtual bool CanSpawnBot(int Team, vec2 *pOutPos, int BotType, int BotSubType) { return CanSpawn(Team, pOutPos, 0); }

	// MineTee: ambient mt-light darkness 0..4 from the day/night cycle, -1 when the
	// gamemode has no lighting. The game context broadcasts it as Sv_MtLight.
	virtual int GetMtLightLevel() { return -1; }

	virtual void DoTeamChange(class CPlayer *pPlayer, int Team, bool DoChatMsg = true);
	/*

	*/
	virtual const char *GetTeamName(int Team);
	virtual int GetAutoTeam(int NotThisID);
	virtual bool CanJoinTeam(int Team, int NotThisID);
	int ClampTeam(int Team);

	CClientMask GetMaskForPlayerWorldEvent(int Asker, int ExceptID = -1);
	virtual void InitTeleporter();

	// DDRace

	float m_CurrentRecord;
	std::map<int, std::vector<vec2>> m_TeleOuts;
	std::map<int, std::vector<vec2>> m_TeleCheckOuts;
	CGameTeams &Teams() { return m_Teams; }
	std::shared_ptr<CScoreLoadBestTimeResult> m_pLoadBestTimeResult;
};

#endif
