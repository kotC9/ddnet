/* (c) See licence.txt in the root of the distribution for more information. */
/* MineTee port: shared day/night ambient light ramp. */
#ifndef GAME_MINETEE_LIGHT_H
#define GAME_MINETEE_LIGHT_H

#include <cstdint>

// Ambient mt-light darkness level 0..4 (0 = full daylight, 4 = pitch black). Time is
// seconds since round start, DayNightDuration the full cycle length in seconds; the
// first half of every cycle is day and the ramps occupy its first and last 4 %. Ported
// from MineTee, where the same ramp was duplicated in UpdateLayerLights (server) and
// CMapLayers::OnRender (client).
inline int MtLightLevel(bool IsDay, float Time, int DayNightDuration)
{
	const float Tt = (float)((int64_t)Time % (int64_t)DayNightDuration) / (float)DayNightDuration;
	if(IsDay)
	{
		if(Tt < 0.01f)
			return 4; // dawn, still dark
		else if(Tt < 0.02f)
			return 3;
		else if(Tt < 0.03f)
			return 2;
		else if(Tt < 0.04f)
			return 1;
		return 0; // full day
	}
	if(Tt < 0.51f)
		return 0; // dusk begins
	else if(Tt < 0.52f)
		return 1;
	else if(Tt < 0.53f)
		return 2;
	else if(Tt < 0.54f)
		return 3;
	return 4; // full night
}

#endif
