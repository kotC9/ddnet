/* (c) Alexandre Díaz. See licence.txt in the root of the distribution for more information. */
/* If you are missing that file, acquire a complete release at https://github.com/CytraL/MineTee */
#ifndef GAME_SERVER_ENTITIES_MINETEE_ITEM_H
#define GAME_SERVER_ENTITIES_MINETEE_ITEM_H

#include <game/server/entity.h>

// MineTee dropped block / food / inventory item (break drops, spilled chest
// contents, items thrown by players). Snapped as a DDNet pickup object so the
// wire format stays vanilla: MineTee's extended pickup type numbers (4..6)
// land on the DDNet client's weapon-armor pickup sprites as a placeholder
// until the MineTee client sprites are ported (phase B3).
class CMineteeItem : public CEntity
{
public:
	// MineTee's extra POWERUP_* types from its 0.7 protocol
	enum
	{
		MTITEM_BLOCK = 4, // a dug mt-break block, m_Subtype is the block id
		MTITEM_FOOD, // animal produce, m_Subtype is a FOOD_* value
		MTITEM_DROPITEM, // any inventory cell with its full stack
	};

	// MineTee FOOD_* subtypes (cows drop the first, pigs the second; the
	// animals themselves arrive with phase B1)
	enum
	{
		MTFOOD_COW = 0,
		MTFOOD_PIG = 1,
	};

	CMineteeItem(class CGameWorld *pGameWorld, int Type, int Subtype, int Amount = 1);

	void Tick() override;
	void Snap(int SnappingClient) override;

	int m_Type;
	int m_Subtype;
	int m_Amount;
	int m_Owner; // client id with exclusive pickup, -1 for anyone, MineTee grace 2.5 s
	vec2 m_Vel;

private:
	// Tick after which the item decays: 5 s for dug blocks, 25 s for the rest
	int m_DestroyTick;
	int m_CreateTick;
};

#endif // GAME_SERVER_ENTITIES_MINETEE_ITEM_H
