/* (c) Alexandre Díaz. See licence.txt in the root of the distribution for more information. */
/* If you are missing that file, acquire a complete release at https://github.com/CytraL/MineTee */
#include <base/math.h>
#include <base/system.h>

#include <engine/external/json-parser/json.h>

#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <utility>

#include <game/block_manager.h>

namespace {
bool JsonIntValue(const json_value &Value, int *pResult)
{
	if(!pResult)
		return false;

	json_int_t Integer;
	if(Value.type == json_integer)
	{
		Integer = Value.u.integer;
	}
	else if(Value.type == json_double)
	{
		if(!std::isfinite(Value.u.dbl) || std::trunc(Value.u.dbl) != Value.u.dbl ||
			Value.u.dbl < (double)std::numeric_limits<int>::min() ||
			Value.u.dbl > (double)std::numeric_limits<int>::max())
			return false;
		Integer = (json_int_t)Value.u.dbl;
	}
	else
	{
		return false;
	}

	if(Integer < std::numeric_limits<int>::min() || Integer > std::numeric_limits<int>::max())
		return false;
	*pResult = (int)Integer;
	return true;
}

int JsonInt(const json_value &Value, int Default)
{
	int Result;
	return JsonIntValue(Value, &Result) ? Result : Default;
}

bool JsonObjectKeyInt(const json_value &Object, unsigned Index, int *pResult)
{
	if(!pResult || Object.type != json_object || Index >= Object.u.object.length)
		return false;
	const auto &Entry = Object.u.object.values[Index];
	if(!Entry.name || Entry.name[0] == '\0')
		return false;

	errno = 0;
	char *pEnd = nullptr;
	const long long Value = strtoll(Entry.name, &pEnd, 10);
	if(errno == ERANGE || pEnd == Entry.name || !pEnd || *pEnd != '\0' ||
		Value < std::numeric_limits<int>::min() || Value > std::numeric_limits<int>::max())
		return false;
	*pResult = (int)Value;
	return true;
}

bool JsonRecipeEntry(const json_value &Object, unsigned Index, int *pBlockId, int *pAmount)
{
	return JsonObjectKeyInt(Object, Index, pBlockId) &&
		       JsonIntValue(*Object.u.object.values[Index].value, pAmount);
}

float JsonFloat(const json_value &Value, float Default)
{
	if(Value.type == json_double)
		return (float)Value.u.dbl;
	if(Value.type == json_integer)
		return (float)Value.u.integer;
	return Default;
}

bool JsonBool(const json_value &Value, bool Default)
{
	if(Value.type == json_boolean)
		return Value.u.boolean != 0;
	return Default;
}

int JsonObjectLength(const json_value &Value)
{
	return Value.type == json_object ? (int)Value.u.object.length : 0;
}

int JsonArrayLength(const json_value &Value)
{
	return Value.type == json_array ? (int)Value.u.array.length : 0;
}
} // namespace

bool CBlockManager::Init(const char *pBlocksData, int BlocksDataSize)
{
	char aError[256];

	json_settings JsonSettings;
	mem_zero(&JsonSettings, sizeof(JsonSettings));
	const json_value *pJsonData = json_parse_ex(&JsonSettings, pBlocksData, BlocksDataSize, aError);
	if(!pJsonData)
	{
		dbg_msg("blockmanager", "error: %s", aError);
		return false;
	}
	if(pJsonData->type != json_array)
	{
		dbg_msg("blockmanager", "error: expected a JSON array of block definitions");
		json_value_free(const_cast<json_value *>(pJsonData));
		return false;
	}
	auto ParseFailure = [&pJsonData](const char *pMessage) {
		dbg_msg("blockmanager", "error: %s", pMessage);
		json_value_free(const_cast<json_value *>(pJsonData));
		return false;
	};

	for(size_t k = 0; k < pJsonData->u.array.length && k < MAX_BLOCKS; k++)
	{
		m_aBlocks[k].Reset();
		CBlockInfo *pBlockInfo = &m_aBlocks[k];

		const json_value *pJsonObject = pJsonData->u.array.values[k];
		if(!pJsonObject || pJsonObject->type != json_object)
		{
			dbg_msg("blockmanager", "error: block %zu is not a JSON object", k);
			json_value_free(const_cast<json_value *>(pJsonData));
			return false;
		}

		const json_value &Name = (*pJsonObject)["name"];
		if(Name.type != json_string)
		{
			dbg_msg("blockmanager", "error: block %zu has no name", k);
			json_value_free(const_cast<json_value *>(pJsonData));
			return false;
		}
		str_copy(pBlockInfo->m_aName, Name.u.string.ptr, sizeof(pBlockInfo->m_aName));

		const int Health = JsonInt((*pJsonObject)["health"], 1);
		if(Health < 0 || Health > 255)
			return ParseFailure("health must be between 0 and 255");
		pBlockInfo->m_Health = Health;
		pBlockInfo->m_LightSize = JsonInt((*pJsonObject)["lightSize"], 0);
		if(pBlockInfo->m_LightSize < 0)
			return ParseFailure("lightSize must not be negative");
		const json_value &JsonCraftNum = (*pJsonObject)["craftNum"];
		if(JsonCraftNum.type != json_none && !JsonIntValue(JsonCraftNum, &pBlockInfo->m_CraftNum))
			return ParseFailure("craftNum must be a representable integer");
		if(JsonCraftNum.type == json_none)
			pBlockInfo->m_CraftNum = 1;
		pBlockInfo->m_Gravity = JsonBool((*pJsonObject)["gravity"], false);
		pBlockInfo->m_PlayerCollide = JsonBool((*pJsonObject)["playerCollide"], true);
		pBlockInfo->m_RandomActions = JsonInt((*pJsonObject)["randomActions"], 1);
		pBlockInfo->m_HalfTile = JsonBool((*pJsonObject)["halfTile"], false);
		pBlockInfo->m_Damage = JsonBool((*pJsonObject)["damage"], false);
		pBlockInfo->m_OnPut = JsonInt((*pJsonObject)["onPut"], (int)k);
		pBlockInfo->m_OnWear = JsonInt((*pJsonObject)["onWear"], -1);
		pBlockInfo->m_OnSun = JsonInt((*pJsonObject)["onSun"], -1);
		pBlockInfo->m_Explode = JsonBool((*pJsonObject)["explode"], false);
		pBlockInfo->m_PlayerVel = JsonFloat((*pJsonObject)["playerVel"], 1.0f);
		pBlockInfo->m_Hookable = JsonBool((*pJsonObject)["hookable"], true);

		if((*pJsonObject)["effects"].type != json_none)
			pBlockInfo->m_Effects.m_Sway = JsonBool((*pJsonObject)["effects"]["sway"], false);

		if((*pJsonObject)["functionality"].type != json_none)
		{
			const json_value &JsonFunctionality = (*pJsonObject)["functionality"];

			if(JsonFunctionality["type"].type == json_string)
				str_copy(pBlockInfo->m_Functionality.m_aType, JsonFunctionality["type"].u.string.ptr, sizeof(pBlockInfo->m_Functionality.m_aType));
			pBlockInfo->m_Functionality.m_OnActive = JsonInt(JsonFunctionality["onActive"], -1);

			if(JsonFunctionality["excludeBlocks"].type == json_array)
			{
				const json_value &JsonArrayExcludeBlocks = JsonFunctionality["excludeBlocks"];
				for(int i = 0; i < JsonArrayLength(JsonArrayExcludeBlocks); i++)
				{
					const json_value &JsonExcludeList = *JsonArrayExcludeBlocks.u.array.values[i];
					for(int e = 0; e < JsonArrayLength(JsonExcludeList); e++)
						pBlockInfo->m_Functionality.m_vExcludeBlocks.push_back((int)JsonExcludeList.u.array.values[e]->u.integer);
				}
			}

			if(JsonFunctionality["fuel"].type != json_none)
			{
				const json_value &JsonFuel = JsonFunctionality["fuel"];
				pBlockInfo->m_Functionality.m_Fuel.m_BlockId = JsonInt(JsonFuel["blockId"], -1);
				pBlockInfo->m_Functionality.m_Fuel.m_Duration = JsonInt(JsonFuel["duration"], -1);
			}

			pBlockInfo->m_Functionality.m_NormalItems = JsonInt(JsonFunctionality["normalItems"], 0);
			pBlockInfo->m_Functionality.m_MutatedItems = JsonInt(JsonFunctionality["mutatedItems"], 0);
		}

		const json_value &JsonOnCook = (*pJsonObject)["onCook"];
		if(JsonOnCook.type != json_none && JsonOnCook.type != json_object)
			return ParseFailure("onCook must be an object");
		for(int i = 0; i < JsonObjectLength(JsonOnCook); i++)
		{
			int CookBlockId;
			int CookBlockAmount;
			if(!JsonRecipeEntry(JsonOnCook, i, &CookBlockId, &CookBlockAmount))
				return ParseFailure("onCook contains an invalid block id or amount");
			pBlockInfo->m_vOnCook.insert(std::make_pair(CookBlockId, CookBlockAmount));
		}

		const json_value &JsonLightColor = (*pJsonObject)["lightColor"];
		if(JsonArrayLength(JsonLightColor) == 3)
		{
			pBlockInfo->m_LightColor.r = JsonFloat(*JsonLightColor.u.array.values[0], 255.0) / 255.0f;
			pBlockInfo->m_LightColor.g = JsonFloat(*JsonLightColor.u.array.values[1], 255.0) / 255.0f;
			pBlockInfo->m_LightColor.b = JsonFloat(*JsonLightColor.u.array.values[2], 255.0) / 255.0f;
		}

		const json_value &JsonAspect = (*pJsonObject)["aspect"];
		if(JsonArrayLength(JsonAspect) == 4)
		{
			for(int i = 0; i < 4; i++)
				pBlockInfo->m_Aspect[i] = JsonFloat(*JsonAspect.u.array.values[i], 0.0);
		}

		const json_value &JsonPlace = (*pJsonObject)["place"];
		if(JsonArrayLength(JsonPlace) == 8)
		{
			for(int i = 0; i < 8; i++)
			{
				const json_value &JsonPlaceList = *JsonPlace.u.array.values[i];
				std::vector<int> IndexList;
				for(int e = 0; e < JsonArrayLength(JsonPlaceList); e++)
					IndexList.push_back((int)JsonPlaceList.u.array.values[e]->u.integer);
				pBlockInfo->m_vPlace.push_back(IndexList);
			}
		}

		const json_value &JsonMutations = (*pJsonObject)["mutations"];
		if(JsonArrayLength(JsonMutations) % 2 == 0)
		{
			for(int i = 0; i < JsonArrayLength(JsonMutations); i++)
			{
				const json_value &JsonMutationList = *JsonMutations.u.array.values[i];
				std::vector<int> IndexList;
				for(int e = 0; e < JsonArrayLength(JsonMutationList); e++)
					IndexList.push_back((int)JsonMutationList.u.array.values[e]->u.integer);
				pBlockInfo->m_vMutations.push_back(IndexList);
			}
		}

		const json_value &JsonCraft = (*pJsonObject)["craft"];
		if(JsonCraft.type != json_none && (JsonCraft.type != json_array || JsonCraft.u.array.length != 9))
			return ParseFailure("craft must contain exactly nine cells");
		if(JsonCraft.type == json_array)
		{
			for(int i = 0; i < 9; i++)
			{
				const json_value &JsonCraftTable = JsonCraft[i];
				if(JsonCraftTable.type != json_object)
					return ParseFailure("craft cell must be an object");
				for(int q = 0; q < JsonObjectLength(JsonCraftTable); q++)
				{
					int CraftBlockId;
					int CraftBlockAmount;
					if(!JsonRecipeEntry(JsonCraftTable, q, &CraftBlockId, &CraftBlockAmount))
						return ParseFailure("craft contains an invalid block id or amount");
					pBlockInfo->m_vCraft[i].insert(std::make_pair(CraftBlockId, CraftBlockAmount));
				}
			}
		}

		const json_value &JsonOnBreak = (*pJsonObject)["onBreak"];
		const json_value &JsonProbability = (*pJsonObject)["probabilityOnBreak"];
		if(JsonOnBreak.type != json_none && JsonOnBreak.type != json_object)
			return ParseFailure("onBreak must be an object");
		if(JsonProbability.type != json_none && JsonProbability.type != json_object)
			return ParseFailure("probabilityOnBreak must be an object");

		for(int i = 0; i < JsonObjectLength(JsonOnBreak); i++)
		{
			int BreakBlockId;
			int BreakBlockAmount;
			if(!JsonRecipeEntry(JsonOnBreak, i, &BreakBlockId, &BreakBlockAmount))
				return ParseFailure("onBreak contains an invalid block id or amount");
			pBlockInfo->m_vOnBreak.insert(std::make_pair(BreakBlockId, BreakBlockAmount));
		}

		// Probabilities belong to a concrete onBreak output. Silently dropping an
		// unmatched entry (or turning a zero probability into one) would make a
		// malformed mixed recipe look valid and could later divide by zero.
		std::map<int, unsigned int> Probabilities;
		for(int i = 0; i < JsonObjectLength(JsonProbability); i++)
		{
			int ProbabilityId;
			int Probability;
			if(!JsonObjectKeyInt(JsonProbability, i, &ProbabilityId) ||
				!JsonIntValue(*JsonProbability.u.object.values[i].value, &Probability) ||
				ProbabilityId < 0 || ProbabilityId >= MAX_BLOCKS || Probability <= 0 ||
				pBlockInfo->m_vOnBreak.find(ProbabilityId) == pBlockInfo->m_vOnBreak.end())
				return ParseFailure("probabilityOnBreak contains an invalid block id or probability");
			Probabilities[ProbabilityId] = (unsigned int)Probability;
		}
		for(const auto &Break : pBlockInfo->m_vOnBreak)
		{
			const auto Probability = Probabilities.find(Break.first);
			const unsigned int BreakBlockProbability = Probability != Probabilities.end() ? Probability->second : 1;
			pBlockInfo->m_vProbabilityOnBreak.insert(std::make_pair(Break.first, BreakBlockProbability));
		}

		if(pBlockInfo->m_LightSize < 0)
			pBlockInfo->m_LightSize = 0;
	}

	json_value_free(const_cast<json_value *>(pJsonData));

	return true;
}

CBlockManager::CBlockInfo *CBlockManager::GetBlockInfo(int BlockID)
{
	if(BlockID < 0 || BlockID >= MAX_BLOCKS)
		return nullptr;

	return &m_aBlocks[BlockID];
}

bool CBlockManager::IsFluid(int BlockID, int *pType)
{
	int Type = 0;
	if(BlockID >= WATER_A && BlockID <= WATER_D)
		Type = FLUID_WATER;
	else if(BlockID >= LAVA_A && BlockID <= LAVA_D)
		Type = FLUID_LAVA;

	if(pType)
		*pType = Type;

	return Type != 0;
}
