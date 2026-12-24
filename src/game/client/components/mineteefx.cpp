/* (c) MineTee port. See licence.txt in the root of the distribution for more information. */
#include "mineteefx.h"

#include <base/math.h>
#include <base/mem.h>
#include <base/time.h>

#include <engine/client.h>
#include <engine/graphics.h>

#include <generated/client_data.h> // MineTee
#include <game/client/components/mapimages.h>
#include <game/client/gameclient.h>
#include <game/layers.h>

CMineTeeFx::CMineTeeFx()
{
	mem_zero(m_aParticles, sizeof(m_aParticles));
	m_NumParticles = 0;
	m_LastTime = 0;
}

void CMineTeeFx::OnReset()
{
	m_NumParticles = 0;
	m_LastTime = time_get();
}

void CMineTeeFx::Update(float TimePassed)
{
	for(int i = 0; i < m_NumParticles;)
	{
		CParticle &p = m_aParticles[i];
		p.m_Life += TimePassed;
		if(p.m_Life >= p.m_LifeSpan)
		{
			m_aParticles[i] = m_aParticles[--m_NumParticles]; // swap-remove, re-test the new occupant
			continue;
		}

		p.m_Vel.y += p.m_Gravity * TimePassed;
		p.m_Vel *= powf(p.m_Friction, TimePassed / 0.05f); // friction is tuned per 50ms step

		vec2 Vel = p.m_Vel * TimePassed;
		Collision()->MovePoint(&p.m_Pos, &Vel, 0.5f, nullptr);
		p.m_Vel = Vel / TimePassed;

		i++;
	}
}

void CMineTeeFx::RenderParticle(const CParticle &Part, IGraphics::CTextureHandle &TileTexture, bool HaveTiles)
{
	const float Age = Part.m_Life / Part.m_LifeSpan;
	const float Size = mix(Part.m_StartSize, Part.m_EndSize, Age);
	if(Size <= 0.0f)
		return;

	Graphics()->BlendNormal();

	if(Part.m_TileIndex < 0)
	{
		// tombstone: the MineTee tombstone sprite (fx_tombstone.png), like
		// the original which draws it from IMAGE_MINETEE_FX_TOMBSTONE. The
		// original anchors it with QuadsDraw at (p.x, p.y-Size/2), i.e. the
		// quad hangs above the death position - replicate that exactly.
		Graphics()->TextureSet(g_pData->m_aImages[IMAGE_MINETEE_FX_TOMBSTONE].m_Id);
		Graphics()->QuadsBegin();
		Graphics()->SetColor(1.0f, 1.0f, 1.0f, 1.0f);
		IGraphics::CQuadItem Quad(Part.m_Pos.x - Size / 2.0f, Part.m_Pos.y - Size, Size, Size);
		Graphics()->QuadsDrawTL(&Quad, 1);
		Graphics()->QuadsEnd();
		return;
	}

	if(!HaveTiles)
		return;

	Graphics()->TextureSet(TileTexture);
	Graphics()->QuadsBegin();
	Graphics()->SetColor(1.0f, 1.0f, 1.0f, 1.0f);

	// the MineTee tileset is a 1024x1024 texture with a 16x16 grid of 64px
	// tiles; inset the subset by one texel to avoid bleeding between tiles
	const float TexSize = 1024.0f;
	const int Tx = Part.m_TileIndex % 16;
	const int Ty = Part.m_TileIndex / 16;
	const float u0 = (Tx * 64.0f + 1.0f) / TexSize;
	const float v0 = (Ty * 64.0f + 1.0f) / TexSize;
	const float u1 = ((Tx + 1) * 64.0f - 1.0f) / TexSize;
	const float v1 = ((Ty + 1) * 64.0f - 1.0f) / TexSize;
	Graphics()->QuadsSetSubset(u0, v0, u1, v1);

	IGraphics::CQuadItem Quad(Part.m_Pos.x - Size / 2.0f, Part.m_Pos.y - Size / 2.0f, Size, Size);
	Graphics()->QuadsDrawTL(&Quad, 1);
	Graphics()->QuadsEnd();
}

void CMineTeeFx::OnRender()
{
	if(Client()->State() != IClient::STATE_ONLINE && Client()->State() != IClient::STATE_DEMOPLAYBACK)
		return;
	if(m_NumParticles == 0)
		return;

	const int64_t Now = time_get();
	float TimePassed = (float)((Now - m_LastTime) / (double)time_freq());
	m_LastTime = Now;
	if(TimePassed <= 0.0f)
		return;
	if(TimePassed > 0.2f) // paused game or window drag
		TimePassed = 0.2f;

	Update(TimePassed);

	CLayers *pLayers = Layers();
	bool HaveTiles = false;
	IGraphics::CTextureHandle TileTexture;
	if(pLayers && pLayers->MineTeeLayer())
	{
		const int ImageIndex = pLayers->MineTeeLayer()->m_Image;
		if(ImageIndex >= 0 && ImageIndex < GameClient()->m_MapImages.Num())
		{
			TileTexture = GameClient()->m_MapImages.Get(ImageIndex);
			HaveTiles = TileTexture.IsValid();
		}
	}

	for(int i = 0; i < m_NumParticles; i++)
		RenderParticle(m_aParticles[i], TileTexture, HaveTiles);
}

void CMineTeeFx::AddTombstone(vec2 Pos)
{
	if(m_NumParticles >= MAX_PARTICLES)
		return;

	CParticle &p = m_aParticles[m_NumParticles++];
	p.m_Pos = Pos;
	p.m_Vel = vec2(0.0f, 0.0f);
	p.m_Life = 0.0f;
	p.m_LifeSpan = 60.0f;
	p.m_StartSize = 64.0f;
	p.m_EndSize = 8.0f;
	p.m_Gravity = 2500.0f;
	p.m_Friction = 0.9f;
	p.m_TileIndex = -1;
}

void CMineTeeFx::AddBlockRubble(vec2 Pos, int BlockIndex)
{
	for(int i = 0; i < 8; i++)
	{
		if(m_NumParticles >= MAX_PARTICLES)
			return;

		CParticle &p = m_aParticles[m_NumParticles++];
		p.m_Pos = Pos;
		const float Angle = random_float(0.0f, 2.0f * pi);
		const float Speed = powf(random_float(0.0f, 1.0f), 3) * 200.0f;
		p.m_Vel = vec2(cosf(Angle), sinf(Angle)) * Speed;
		p.m_Life = 0.0f;
		p.m_LifeSpan = 12.0f;
		p.m_StartSize = 4.0f;
		p.m_EndSize = 0.0f;
		p.m_Gravity = 2500.0f;
		p.m_Friction = 0.9f;
		p.m_TileIndex = BlockIndex;
	}
}