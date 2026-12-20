/* (c) MineTee port. See licence.txt in the root of the distribution for more information. */
#ifndef GAME_CLIENT_COMPONENTS_MINETEEFX_H
#define GAME_CLIENT_COMPONENTS_MINETEEFX_H

#include <base/vmath.h>

#include <engine/graphics.h>

#include <game/client/component.h>

// MineTee: small standalone particle component for the two MineTee net events
// (player tombstones and block rubble). ddnet's CParticles could not be
// reused because its quad rendering is bound to a fixed list of particle
// sprite handles, while MineTee draws tiles from the MineTee tileset image.
class CMineTeeFx : public CComponent
{
	struct CParticle
	{
		vec2 m_Pos;
		vec2 m_Vel;
		float m_Life;
		float m_LifeSpan;
		float m_StartSize;
		float m_EndSize;
		float m_Gravity;
		float m_Friction;
		int m_TileIndex; // tile index in the MineTee tileset, -1 for a plain grey quad
	};

	enum
	{
		MAX_PARTICLES = 512,
	};

	CParticle m_aParticles[MAX_PARTICLES];
	int m_NumParticles;
	int64_t m_LastTime;

	void Update(float TimePassed);
	void RenderParticle(const CParticle &Part, IGraphics::CTextureHandle &TileTexture, bool HaveTiles);

public:
	CMineTeeFx();

	int Sizeof() const override { return sizeof(*this); }

	void OnReset() override;
	void OnRender() override;

	void AddTombstone(vec2 Pos);
	void AddBlockRubble(vec2 Pos, int BlockIndex);
};

#endif