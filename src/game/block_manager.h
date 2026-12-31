/* (c) Alexandre Díaz. See licence.txt in the root of the distribution for more information. */
/* If you are missing that file, acquire a complete release at https://github.com/CytraL/MineTee */
#ifndef GAME_BLOCK_MANAGER_H
#define GAME_BLOCK_MANAGER_H

#include <base/vmath.h>

#include <map>
#include <vector>

class CBlockManager
{
public:
	enum
	{
		AIR = 0,
		STONE,
		DIRT,
		GRASS,
		BROWN_TABLE_HORIZONTAL,
		STONE_CLEAN_B,
		STONE_CLEAN,
		BRICK,
		TNT,
		SPIDER_WEB = 11,
		ROSE,
		DAISY,
		BROWN_TREE_SAPLING = 15,
		STONE_B,
		BEDROCK = 19,
		WOOD_BROWN,
		WOOD_FRAME,
		IRON_BLOCK,
		GOLD_BLOCK,
		DIAMOND_BLOCK,
		CHEST = 27,
		MUSHROOM_RED,
		MUSHROOM_BROWN,
		COAL,
		GUNPOWDER,
		GOLD_ORE,
		IRON_ORE,
		COAL_ORE,
		LIBRARY,
		GREEN_ORE,
		VIOLET_BLOCK = 37,
		MIDDLE_STONE,
		SIGN,
		STICK,
		LARGE_CHEST_LEFT,
		LARGE_CHEST_RIGHT,
		CRAFTING_TABLE,
		OVEN_OFF,
		WHEAT = 47,
		GLASS = 49,
		DIAMOND_ORE,
		REDSTONE_ORE,
		STONE_BRICK = 54,
		OVEN_ON = 61,
		WHITE_WOOL = 64,
		MONSTER_SPAWNER,
		SNOW,
		GLASS_BLUE,
		DIRT_SNOW,
		LEAFS,
		CACTUS,
		SUGAR_CANE = 73,
		DIRT_STONE = 77,
		DIRT_STONE_BLOCK,
		BIRCH_TREE_SAPLING,
		TORCH,
		WOODEN_WINDOW_B,
		IRON_WINDOW,
		WOODEN_FENCE,
		WOODEN_WINDOW_A,
		IRON_FENCE,
		GROUND_CULTIVATION_WET,
		GROUND_CULTIVATION_DRY,
		GRASS_A,
		GRASS_B,
		GRASS_C,
		GRASS_D,
		GRASS_E,
		GRASS_F,
		GRASS_G,
		WHEAT_PLANT,
		BROWN_TABLE_VERTICAL = 97,
		STONE_BRICK_IVY = 100,
		STONE_BRICK_DIRTY,
		STONE_W_SMALL_TABLE = 108,
		STONE_STICK = 111,
		DARK_WOOL = 113,
		GRAY_WOOL,
		WOOD_BIRCH = 117,
		PUMPKIN,
		PUMPKIN_ON,
		PUMPKIN_OFF,
		CAKE = 122,
		HALF_CAKE,
		RED_WOOL = 129,
		PINK_WOOL,
		STONE_WINDOW = 132,
		STONE_WINDOW_CLOSED,
		RED_BLOCK,
		MELON = 136,
		MELON_FRAME,
		EMPTY_INDICATOR,
		DARK_GRAY_BLOCK,
		LAPISLAZULIS = 144,
		DARK_GREEN_WOOL,
		GREEN_WOOL,
		LASER_STICK = 148,
		CHAIR,
		LARGE_BED_LEFT,
		LARGE_BED_RIGHT,
		BED,
		SHADOW_A = 154,
		BREWING_STAND = 157,
		END_PORTAL_FRAME,
		END_PORTAL_STONE,
		LAPISLAZULIS_ORE,
		BROWN_WOOL,
		YELLOW_WOOL,
		IRON_STICK_HORIZONTAL = 165,
		ENCHANTING_BLOCK,
		OBSIDIAN_B,
		BONE,
		SHADOW_B = 170,
		CAULDRON,
		PAPER,
		BOOK,
		SPOT_LIGHT,
		END_STONE,
		SAND,
		DARK_BLUE_WOOL,
		BLUE_WOOL,
		ENCHANTING_TABLE = 182,
		OBSIDIAN_A,
		SEED,
		SHADOW_C = 186,
		COW_LEATHER,
		SANDSTONE = 192,
		DARK_MAGENTA_WOOL,
		MAGENTA_WOOL,
		SHADOW_D = 202,
		WATER_A = 204,
		WATER_B,
		WATER_C,
		WATER_D,
		CYAN_WOOL = 209,
		ORANGE_WOOL,
		IRON_INGOT,
		GOLD_INGOT,
		DIAMOND,
		DARK_BRICK = 224,
		LIGHT_GRAY_WOOL,
		RED_MUSHROOM_A,
		RED_MUSHROOM_B,
		RED_MUSHROOM_C,
		LAVA_A = 236,
		LAVA_B,
		LAVA_C,
		LAVA_D,
		PET,
		SKIN,
		MAX_BLOCKS = 256,

		FLUID_WATER = 1,
		FLUID_LAVA,
	};

	struct CBlockInfo
	{
		// Whether every configured output can be represented by a dropped block.
		// An empty recipe, or one with any invalid entry, must not consume its input:
		// cooking is all-or-nothing rather than a partial output recipe.
		bool HasValidCookOutput() const
		{
			if(m_vOnCook.empty())
				return false;
			for(const auto &Cook : m_vOnCook)
			{
				if(Cook.first <= 0 || Cook.first >= MAX_BLOCKS || Cook.second <= 0 || Cook.second > 255)
					return false;
			}
			return true;
		}

		// An empty onBreak table means the usual one-block drop. The explicit
		// {0: 0} entry is MineTee's "drop nothing" placeholder and remains valid.
		// Any other malformed entry invalidates the complete table so callers never
		// destroy the source after emitting only a subset of its outputs.
		bool HasValidBreakOutput() const
		{
			for(const auto &Break : m_vOnBreak)
			{
				if(Break.first == 0 && Break.second == 0)
					continue;
				if(Break.first <= 0 || Break.first >= MAX_BLOCKS || Break.second <= 0 || Break.second > 255)
					return false;
			}
			// A probability is a denominator used by rand() % probability. Reject
			// zero and unmatched entries before any drop or tile mutation occurs.
			for(const auto &Probability : m_vProbabilityOnBreak)
			{
				if(Probability.second == 0 || m_vOnBreak.find(Probability.first) == m_vOnBreak.end())
					return false;
			}
			return true;
		}

		// Validate the complete 3x3 recipe before matching or consuming it. Empty
		// cells are allowed only through the explicit {0: 0} placeholder, and at
		// least one real ingredient is required to prevent free craft results.
		bool HasValidCraftOutput() const
		{
			if(m_CraftNum <= 0 || m_CraftNum > 255)
				return false;
			bool HasIngredient = false;
			for(int Cell = 0; Cell < 9; ++Cell)
			{
				if(m_vCraft[Cell].empty())
					return false;
				for(const auto &Craft : m_vCraft[Cell])
				{
					if(Craft.first == 0 && Craft.second == 0)
						continue;
					if(Craft.first <= 0 || Craft.first >= MAX_BLOCKS || Craft.second <= 0 || Craft.second > 255)
						return false;
					HasIngredient = true;
				}
			}
			return HasIngredient;
		}

		void Reset()
		{
			m_aName[0] = '\0';
			m_Health = 1;
			m_LightSize = 0;
			m_LightColor = vec3(1.0f, 1.0f, 1.0f);
			m_CraftNum = 1;
			m_Gravity = false;
			m_Damage = false;
			m_HalfTile = false;
			m_PlayerCollide = true;
			m_RandomActions = 0;
			m_OnPut = -1;
			m_OnWear = -1;
			m_OnSun = -1;
			m_vOnBreak.clear();
			m_vOnCook.clear();
			for(int i = 0; i < 9; i++)
				m_vCraft[i].clear();
			m_Explode = false;
			m_PlayerVel = 1.0f;
			m_Hookable = true;

			m_Aspect[0] = 0.0f;
			m_Aspect[1] = 0.0f;
			m_Aspect[2] = 0.0f;
			m_Aspect[3] = 0.0f;

			m_Functionality.m_aType[0] = '\0';
			m_Functionality.m_NormalItems = 0;
			m_Functionality.m_MutatedItems = 0;
			m_Functionality.m_OnActive = -1;
			m_Functionality.m_vExcludeBlocks.clear();
			m_Functionality.m_Fuel.m_BlockId = -1;
			m_Functionality.m_Fuel.m_Duration = -1;

			m_Effects.m_Sway = false;

			m_vPlace.clear();
			m_vMutations.clear();

			m_vProbabilityOnBreak.clear();
		}

		char m_aName[24];
		int m_Health;
		int m_LightSize;
		vec3 m_LightColor;
		int m_CraftNum;
		bool m_Gravity;
		bool m_Damage;
		bool m_HalfTile;
		bool m_PlayerCollide;
		bool m_Explode;
		bool m_Hookable;
		int m_OnFunctionality;
		int m_RandomActions;
		int m_OnPut;
		int m_OnWear;
		int m_OnSun;
		float m_Aspect[4];
		float m_PlayerVel;
		// Recipe amounts stay wide until the complete table has been validated.
		// Cell drops are still unsigned-char on the wire and in CCellData.
		std::map<int, int> m_vOnBreak;
		std::map<int, unsigned int> m_vProbabilityOnBreak;
		std::map<int, int> m_vOnCook;
		std::map<int, int> m_vCraft[9];
		std::vector<std::vector<int>> m_vPlace;
		std::vector<std::vector<int>> m_vMutations;

		struct
		{
			char m_aType[12];
			int m_OnActive;
			std::vector<int> m_vExcludeBlocks;
			struct
			{
				int m_BlockId;
				int m_Duration;
			} m_Fuel;
			int m_NormalItems;
			int m_MutatedItems;
		} m_Functionality;

		struct
		{
			bool m_Sway;
		} m_Effects;
	} m_aBlocks[MAX_BLOCKS];

	CBlockManager()
	{
		for(int i = 0; i < MAX_BLOCKS; i++)
			m_aBlocks[i].Reset();
	}

	bool Init(const char *pBlocksData, int BlocksDataSize);

	CBlockInfo *GetBlockInfo(int BlockID);
	bool IsFluid(int BlockID, int *pType = nullptr);
};

#endif
