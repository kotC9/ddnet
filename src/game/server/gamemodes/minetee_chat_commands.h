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
CHAT_COMMAND("give", "?i[block id] ?i[amount 1-255]", CFGFLAG_CHAT | CFGFLAG_SERVER, ConMtGive, this, "Give yourself blocks from blocks.json in the MineTee inventory")

CONSOLE_COMMAND("mt_give", "i[client id] i[block id] i[amount 1-255]", CFGFLAG_SERVER, ConMtGive, this, "Give blocks to a player's MineTee inventory")
CONSOLE_COMMAND("mt_savemap", "", CFGFLAG_SERVER, ConMtSaveMap, this, "Save the MineTee world (chests, signs, spawn) next to the current map")
CONSOLE_COMMAND("mt_settime", "i[seconds since round start]", CFGFLAG_CHAT | CFGFLAG_SERVER, ConMtSetTime, this, "Shift the MineTee day/night clock (test helper)")
CHAT_COMMAND("dumparea", "?i[radius]", CFGFLAG_CHAT | CFGFLAG_SERVER, ConMtDumpArea, this, "Print the tiles around you (test helper)")
CHAT_COMMAND("lightlevel", "", CFGFLAG_CHAT | CFGFLAG_SERVER, ConMtLightLevel, this, "Show the ambient mt-light level and your tile's light value (test helper)")
CHAT_COMMAND("recipe", "?i[block id]", CFGFLAG_CHAT | CFGFLAG_SERVER, ConMtRecipe, this, "List craftable blocks or the recipe for one block id")
CHAT_COMMAND("craft", "i[block id]", CFGFLAG_CHAT | CFGFLAG_SERVER, ConMtCraft, this, "Craft a block straight out of your inventory")
CHAT_COMMAND("warp", "i[tile x] i[tile y]", CFGFLAG_CHAT | CFGFLAG_SERVER, ConMtWarp, this, "Move yourself to a tile (test helper)")

#undef CHAT_COMMAND
#undef CONSOLE_COMMAND
#endif // GAME_SERVER_GAMEMODES_MINETEE_CHAT_COMMANDS_H
