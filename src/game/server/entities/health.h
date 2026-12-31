/* (c) Alexandre Díaz. See licence.txt in the root of the distribution for more information. */
/* If you are missing that file, acquire a complete release at https://github.com/CytraL/MineTee */
#ifndef GAME_SERVER_ENTITIES_HEALTH_H
#define GAME_SERVER_ENTITIES_HEALTH_H

// Apply a food reward to both DDNet pools or neither. The complete transaction
// is rejected when either pool is full; each accepted value clamps at 10.
inline bool ApplyHealthAndArmorTransaction(int &rHealth, int &rArmor, int HealthAmount, int ArmorAmount)
{
	constexpr int MaxHealth = 10;
	if(HealthAmount <= 0 || ArmorAmount <= 0 || rHealth < 0 || rArmor < 0 ||
		rHealth >= MaxHealth || rArmor >= MaxHealth)
		return false;
	const int NewHealth = HealthAmount >= MaxHealth - rHealth ? MaxHealth : rHealth + HealthAmount;
	const int NewArmor = ArmorAmount >= MaxHealth - rArmor ? MaxHealth : rArmor + ArmorAmount;
	rHealth = NewHealth;
	rArmor = NewArmor;
	return true;
}

#endif // GAME_SERVER_ENTITIES_HEALTH_H
