/* Ported from MineTee (c) Alexandre Díaz. See licence.txt in the root of the distribution for more information. */
/* MineTee */
#include <base/dbg.h>
#include <base/mem.h>
#include <base/str.h>
#include <game/block_manager.h>

#include <engine/shared/json.h>

#include <cstdio>

bool CBlockManager::Init(const char *pData, int DataSize)
{
	char aError[256];

	json_settings JsonSettings;
	mem_zero(&JsonSettings, sizeof(JsonSettings));
	json_value *pJsonData = JsonParseEx(&JsonSettings, pData, DataSize, aError);
	if(!pJsonData)
	{
		dbg_msg("BlockManager", "Error: %s", aError);
		return false;
	}

	for(std::size_t k = 0; k < pJsonData->u.array.length && k < 256; k++)
	{
		m_aBlocks[k].Reset();
		CBlockInfo *pBlockInfo = &m_aBlocks[k];

		int items = 0;
		json_value *pJsonObject = pJsonData->u.array.values[k];
		if(!pJsonObject)
			return false;

		str_copy(pBlockInfo->m_aName, (*pJsonObject)["name"], sizeof(pBlockInfo->m_aName));
		pBlockInfo->m_Health = ((*pJsonObject)["health"].type == json_none) ? 1 : (*pJsonObject)["health"].u.integer;
		pBlockInfo->m_LightSize = ((*pJsonObject)["lightSize"].type == json_none) ? 0 : (*pJsonObject)["lightSize"].u.integer;
		pBlockInfo->m_CraftNum = ((*pJsonObject)["craftNum"].type == json_none) ? 1 : (*pJsonObject)["craftNum"].u.integer;
		pBlockInfo->m_Gravity = ((*pJsonObject)["gravity"].type == json_none) ? false : (*pJsonObject)["gravity"].u.boolean;
		pBlockInfo->m_PlayerCollide = ((*pJsonObject)["playerCollide"].type == json_none) ? true : (*pJsonObject)["playerCollide"].u.boolean;
		pBlockInfo->m_RandomActions = ((*pJsonObject)["randomActions"].type == json_none) ? 1 : (*pJsonObject)["randomActions"].u.integer;
		pBlockInfo->m_HalfTile = ((*pJsonObject)["halfTile"].type == json_none) ? false : (*pJsonObject)["halfTile"].u.boolean;
		pBlockInfo->m_Damage = ((*pJsonObject)["damage"].type == json_none) ? false : (*pJsonObject)["damage"].u.boolean;
		pBlockInfo->m_OnPut = ((*pJsonObject)["onPut"].type == json_none) ? (int)k : (*pJsonObject)["onPut"].u.integer;
		pBlockInfo->m_OnWear = ((*pJsonObject)["onWear"].type == json_none) ? -1 : (*pJsonObject)["onWear"].u.integer;
		pBlockInfo->m_OnSun = ((*pJsonObject)["onSun"].type == json_none) ? -1 : (*pJsonObject)["onSun"].u.integer;
		pBlockInfo->m_Explode = ((*pJsonObject)["explode"].type == json_none) ? false : (*pJsonObject)["explode"].u.boolean;
		pBlockInfo->m_PlayerVel = ((*pJsonObject)["playerVel"].type == json_none) ? 1.0f : (float)(*pJsonObject)["playerVel"].u.dbl;
		pBlockInfo->m_Hookable = ((*pJsonObject)["hookable"].type == json_none) ? true : (*pJsonObject)["hookable"].u.boolean;

		if((*pJsonObject)["effects"].type != json_none)
		{
			const json_value &JsonObjectEffects = (*pJsonObject)["effects"];
			pBlockInfo->m_Effects.m_Sway = (JsonObjectEffects["sway"].type == json_none) ? false : JsonObjectEffects["sway"].u.boolean;
		}

		if((*pJsonObject)["functionality"].type != json_none)
		{
			const json_value &JsonObjectFunctionality = (*pJsonObject)["functionality"];

			if(JsonObjectFunctionality["type"].type != json_none)
				str_copy(pBlockInfo->m_Functionality.m_aType, JsonObjectFunctionality["type"], sizeof(pBlockInfo->m_Functionality.m_aType));
			pBlockInfo->m_Functionality.m_OnActive = (JsonObjectFunctionality["onActive"].type == json_none) ? -1 : JsonObjectFunctionality["onActive"].u.integer;

			items = JsonObjectFunctionality["excludeBlocks"].u.array.length;
			if(items)
			{
				const json_value &JsonArrayExcludeBlocks = JsonObjectFunctionality["excludeBlocks"];
				for(int i = 0; i < items; i++)
				{
					json_value &JsonArray = *JsonArrayExcludeBlocks.u.array.values[i];
					for(std::size_t e = 0; e < JsonArray.u.array.length; e++)
						pBlockInfo->m_Functionality.m_vExcludeBlocks.push_back(JsonArray.u.array.values[e]->u.integer);
				}
			}

			if(JsonObjectFunctionality["fuel"].type != json_none)
			{
				const json_value &JsonObjectFuel = JsonObjectFunctionality["fuel"];
				pBlockInfo->m_Functionality.m_Fuel.m_BlockId = (JsonObjectFuel["blockId"].type == json_none) ? -1 : JsonObjectFuel["blockId"].u.integer;
				pBlockInfo->m_Functionality.m_Fuel.m_Duration = (JsonObjectFuel["duration"].type == json_none) ? -1 : JsonObjectFuel["duration"].u.integer;
			}

			pBlockInfo->m_Functionality.m_NormalItems = (JsonObjectFunctionality["normalItems"].type == json_none) ? 0 : JsonObjectFunctionality["normalItems"].u.integer;
			pBlockInfo->m_Functionality.m_MutatedItems = (JsonObjectFunctionality["mutatedItems"].type == json_none) ? 0 : JsonObjectFunctionality["mutatedItems"].u.integer;
		}

		auto ParseBlockAmountMap = [](const json_value &pObject, std::map<int, unsigned char> &pOutMap)
		{
			pOutMap.clear();
			for(unsigned i = 0; i < pObject.u.object.length; i++)
			{
				const json_object_entry &Entry = pObject.u.object.values[i];
				int BlockID = -1;
				if(sscanf(Entry.name, "%d", &BlockID) == 1)
					pOutMap.insert(std::pair<int, unsigned char>(BlockID, Entry.value->u.integer));
			}
		};

		if((*pJsonObject)["onCook"].type != json_none)
			ParseBlockAmountMap((*pJsonObject)["onCook"], pBlockInfo->m_vOnCook);

		items = (*pJsonObject)["lightColor"].u.array.length;
		if(items == 3)
		{
			pBlockInfo->m_LightColor.r = (float)((*pJsonObject)["lightColor"].u.array.values[0]->u.dbl)/255.0f;
			pBlockInfo->m_LightColor.g = (float)((*pJsonObject)["lightColor"].u.array.values[1]->u.dbl)/255.0f;
			pBlockInfo->m_LightColor.b = (float)((*pJsonObject)["lightColor"].u.array.values[2]->u.dbl)/255.0f;
		}

		items = (*pJsonObject)["aspect"].u.array.length;
		if(items == 4)
		{
			for(int i = 0; i < 4; i++)
				pBlockInfo->m_Aspect[i] = (float)((*pJsonObject)["aspect"].u.array.values[i]->u.dbl);
		}

		items = (*pJsonObject)["place"].u.array.length;
		if(items == 8)
		{
			const json_value &JsonArrayPlace = (*pJsonObject)["place"];
			for(int i = 0; i < items; i++)
			{
				std::vector<int> IndexList;
				json_value &JsonArray = *JsonArrayPlace.u.array.values[i];
				for(std::size_t e = 0; e < JsonArray.u.array.length; e++)
					IndexList.push_back(JsonArray.u.array.values[e]->u.integer);
				pBlockInfo->m_vPlace.push_back(IndexList);
			}
		}

		items = (*pJsonObject)["mutations"].u.array.length;
		if(items && items % 2 == 0)
		{
			const json_value &JsonArrayMutations = (*pJsonObject)["mutations"];
			for(int i = 0; i < items; i++)
			{
				std::vector<int> IndexList;
				json_value &JsonArray = *JsonArrayMutations.u.array.values[i];
				for(std::size_t e = 0; e < JsonArray.u.array.length; e++)
					IndexList.push_back(JsonArray.u.array.values[e]->u.integer);
				pBlockInfo->m_vMutations.push_back(IndexList);
			}
		}

		items = (*pJsonObject)["craft"].u.array.length;
		if(items == 9)
		{
			const json_value &JsonArrayCraft = (*pJsonObject)["craft"];
			for(int i = 0; i < items; i++)
			{
				int IntItems = JsonArrayCraft[i].u.object.length;
				for(int q = 0; q < IntItems; q++)
				{
					const json_object_entry &Entry = JsonArrayCraft[i].u.object.values[q];
					int CraftBlockID = -1;
					if(sscanf(Entry.name, "%d", &CraftBlockID) == 1)
						pBlockInfo->m_vCraft[i].insert(std::pair<int, unsigned char>(CraftBlockID, Entry.value->u.integer));
				}
			}
		}

		items = (*pJsonObject)["onBreak"].u.object.length;
		int itemsProbability = (*pJsonObject)["probabilityOnBreak"].u.object.length;
		for(int i = 0; i < items; i++)
		{
			const json_object_entry &Entry = (*pJsonObject)["onBreak"].u.object.values[i];
			int BreakBlockID = -1;
			if(sscanf(Entry.name, "%d", &BreakBlockID) == 1)
				pBlockInfo->m_vOnBreak.insert(std::pair<int, unsigned char>(BreakBlockID, Entry.value->u.integer));

			unsigned int BreakBlockProbability = 1;
			if(i < itemsProbability)
			{
				BreakBlockProbability = (unsigned int)(*pJsonObject)["probabilityOnBreak"].u.object.values[i].value->u.integer;
				if(BreakBlockProbability < 1)
					BreakBlockProbability = 1;
			}
			pBlockInfo->m_vProbabilityOnBreak.insert(std::pair<int, unsigned int>(BreakBlockID, BreakBlockProbability));
		}

		if(pBlockInfo->m_LightSize < 0)
			pBlockInfo->m_LightSize = 0;
		if(pBlockInfo->m_CraftNum < 0)
			pBlockInfo->m_CraftNum = 0;
	}

	json_value_free(pJsonData);

	dbg_msg("blockmanager", "Memory Usage: %u", (unsigned)sizeof(m_aBlocks));

	return true;
}

const CBlockManager::CBlockInfo *CBlockManager::GetBlockInfo(unsigned char BlockID) const
{
	if(BlockID >= 256)
		return nullptr;

	return &m_aBlocks[BlockID];
}

CBlockManager::CBlockInfo *CBlockManager::GetBlockInfo(unsigned char BlockID)
{
	return const_cast<CBlockInfo *>(const_cast<const CBlockManager *>(this)->GetBlockInfo(BlockID));
}

bool CBlockManager::IsFluid(int BlockID, int *pType) const
{
	int ftype = 0;
	if(BlockID >= CBlockManager::WATER_A && BlockID <= CBlockManager::WATER_D)
		ftype = FLUID_WATER;
	else if(BlockID >= CBlockManager::LAVA_A && BlockID <= CBlockManager::LAVA_D)
		ftype = FLUID_LAVA;

	if(pType)
		*pType = ftype;

	return (ftype != 0);
}