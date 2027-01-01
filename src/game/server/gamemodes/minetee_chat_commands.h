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
CHAT_COMMAND("pet", "?r[args]", CFGFLAG_CHAT | CFGFLAG_SERVER, ConPet, this, "Create or manage your session-only MineTee pet")
CHAT_COMMAND("minetee", "", CFGFLAG_CHAT | CFGFLAG_SERVER, ConMineTee, this, "Show MineTee world information")
CHAT_COMMAND("setblock", "i[slot 0-8] i[block id]", CFGFLAG_CHAT | CFGFLAG_SERVER, ConSetBlock, this, "Set the block used by a MineTee hotbar slot")
CHAT_COMMAND("give", "?i[block id] ?i[amount 1-255]", CFGFLAG_CHAT | CFGFLAG_SERVER, ConMtGive, this, "Give yourself blocks from blocks.json in the MineTee inventory")

CONSOLE_COMMAND("mt_give", "i[client id] i[block id] i[amount 1-255]", CFGFLAG_SERVER, ConMtGive, this, "Give blocks to a player's MineTee inventory")
CONSOLE_COMMAND("mt_give_cell", "i[client id] i[cell id] i[amount 1-255]", CFGFLAG_SERVER, ConMtGiveCell, this, "Give a one-based weapon or shifted block cell (test helper)")
CONSOLE_COMMAND("mt_savemap", "", CFGFLAG_SERVER, ConMtSaveMap, this, "Save the MineTee world (chests, signs, spawn) next to the current map")
CONSOLE_COMMAND("mt_reloadblocks", "", CFGFLAG_SERVER, ConMtReloadBlocks, this, "Atomically reload block definitions from blocks.json (test helper)")
CONSOLE_COMMAND("mt_gen", "", CFGFLAG_SERVER, ConMtGen, this, "Regenerate, save and reload the current MineTee world (test helper)")
CONSOLE_COMMAND("mt_settime", "i[seconds since round start]", CFGFLAG_CHAT | CFGFLAG_SERVER, ConMtSetTime, this, "Shift the MineTee day/night clock (test helper)")
CHAT_COMMAND("dumparea", "?i[radius]", CFGFLAG_CHAT | CFGFLAG_SERVER, ConMtDumpArea, this, "Print the tiles around you (test helper)")
CHAT_COMMAND("lightlevel", "", CFGFLAG_CHAT | CFGFLAG_SERVER, ConMtLightLevel, this, "Show the ambient mt-light level and your tile's light value (test helper)")
CHAT_COMMAND("recipe", "?r[block id or cell:n]", CFGFLAG_CHAT | CFGFLAG_SERVER, ConMtRecipe, this, "List recipes or show a block/weapon-cell recipe")
CHAT_COMMAND("craft", "r[block id or cell:n]", CFGFLAG_CHAT | CFGFLAG_SERVER, ConMtCraft, this, "Craft a block or weapon cell straight out of your inventory")
CHAT_COMMAND("warp", "i[tile x] i[tile y]", CFGFLAG_CHAT | CFGFLAG_SERVER, ConMtWarp, this, "Move yourself to a tile (test helper)")
CONSOLE_COMMAND("mt_place", "i[tile x] i[tile y] i[block id] ?i[raw]", CFGFLAG_SERVER, ConMtPlace, this, "Place one MineTee block (test helper)")
CONSOLE_COMMAND("mt_mutate", "i[tile x] i[tile y]", CFGFLAG_SERVER, ConMtMutate, this, "Run one environment mutation pass (test helper)")
CONSOLE_COMMAND("mt_tree", "i[tile x] i[tile y]", CFGFLAG_SERVER, ConMtTree, this, "Generate one tree transaction (test helper)")
CONSOLE_COMMAND("mt_damage", "i[tile x] i[tile y] i[damage]", CFGFLAG_SERVER, ConMtDamage, this, "Damage one MineTee block (test helper)")
CONSOLE_COMMAND("mt_destroy", "i[tile x] i[tile y]", CFGFLAG_SERVER, ConMtDestroy, this, "Destroy one MineTee block (test helper)")
CONSOLE_COMMAND("mt_explode", "i[tile x] i[tile y] ?i[weapon]", CFGFLAG_SERVER, ConMtExplode, this, "Explode at a MineTee tile (test helper)")
CONSOLE_COMMAND("mt_inspect", "i[tile x] i[tile y]", CFGFLAG_SERVER, ConMtInspect, this, "Inspect a MineTee tile and dropped items (test helper)")
CONSOLE_COMMAND("mt_spawn_info", "", CFGFLAG_SERVER, ConMtSpawnInfo, this, "Print the MineTee world spawn (test helper)")
CONSOLE_COMMAND("mt_kill", "i[target] ?i[killer] ?i[weapon] ?i[bot subtype]", CFGFLAG_SERVER, ConMtKill, this, "Kill a character through the normal death flow (test helper)")
CONSOLE_COMMAND("mt_test_shotgun", "i[shooter] i[target]", CFGFLAG_SERVER, ConMtTestShotgun, this, "Fire five shotgun pellets at a target and report the hit result (test helper)")
CONSOLE_COMMAND("mt_inventory", "i[client id]", CFGFLAG_SERVER, ConMtInventory, this, "Print a player's MineTee inventory (test helper)")
CONSOLE_COMMAND("mt_pet_info", "i[owner client id]", CFGFLAG_SERVER, ConMtPetInfo, this, "Inspect a player's session pet (test helper)")
CONSOLE_COMMAND("mt_drop_fail_after", "i[successful drops before failure;-1 disables]", CFGFLAG_SERVER, ConMtDropFailAfter, this, "Inject a deterministic drop allocation failure (test helper)")
CONSOLE_COMMAND("mt_put_fail", "i[client id] i[tile x] i[tile y] i[active block]", CFGFLAG_SERVER, ConMtPutFail, this, "Fail the next tile update during normal placement (test helper)")
CONSOLE_COMMAND("mt_cook_invalid", "i[input block id]", CFGFLAG_SERVER, ConMtCookInvalid, this, "Install a malformed later cook output (test helper)")
CONSOLE_COMMAND("mt_cook_restore", "", CFGFLAG_SERVER, ConMtCookRestore, this, "Restore the cook recipe and run the next cook pass (test helper)")

#undef CHAT_COMMAND
#undef CONSOLE_COMMAND
#endif // GAME_SERVER_GAMEMODES_MINETEE_CHAT_COMMANDS_H
