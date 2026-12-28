/* (c) Alexandre Díaz. See licence.txt in the root of the distribution for more information. */
/* If you are missing that file, acquire a complete release at https://github.com/CytraL/MineTee */
#ifndef GAME_SERVER_GAMEMODES_MINETEE_CHAT_COMMANDS_H
#define GAME_SERVER_GAMEMODES_MINETEE_CHAT_COMMANDS_H

// This file can be included several times.
//
// MineTee console / chat commands. Registered from CGameContext::Init with both
// CONSOLE_COMMAND and CHAT_COMMAND defined, kept out of game/ddracechat.h so the
// client-side chat command autocomplete (and its checksum) stays untouched.

#ifndef CONSOLE_COMMAND
#define CONSOLE_COMMAND(name, params, flags, callback, userdata, help)
#endif

#ifndef CHAT_COMMAND
#define CHAT_COMMAND(name, params, flags, callback, userdata, help)
#endif

// /text is also reachable through the unknown '/' command callback, mirroring
// the MineTee 0.7 chat hook for clients that send it without console registration
CHAT_COMMAND("text", "?r[text]", CFGFLAG_CHAT | CFGFLAG_SERVER, ConText, this, "Change the text of the sign you are looking at")
CHAT_COMMAND("minetee", "", CFGFLAG_CHAT | CFGFLAG_SERVER, ConMineTee, this, "Show MineTee world information")
CHAT_COMMAND("setblock", "i[slot 0-1] i[block id]", CFGFLAG_CHAT | CFGFLAG_SERVER, ConSetBlock, this, "Set the block used by a MineTee hotbar slot")

CONSOLE_COMMAND("mt_savemap", "", CFGFLAG_SERVER, ConMtSaveMap, this, "Save the MineTee world (chests, signs, spawn) next to the current map")

#undef CHAT_COMMAND
#undef CONSOLE_COMMAND
#endif // GAME_SERVER_GAMEMODES_MINETEE_CHAT_COMMANDS_H
