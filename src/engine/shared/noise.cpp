/* Ported from MineTee (c) Alexandre Díaz. See licence.txt in the root of the distribution for more information. */
/* MineTee */
#include <algorithm>
#include <numeric>

#include "noise.h"

static double NoiseFade(double t)
{
	return t * t * t * (t * (t * 6 - 15) + 10);
}

static double NoiseLerp(double t, double a, double b)
{
	return a + t * (b - a);
}

static double NoiseGrad(int hash, double x, double y, double z)
{
	int h = hash & 15;
	double u = h < 8 ? x : y;
	double v = h < 4 ? y : h == 12 || h == 14 ? x : z;
	return ((h & 1) == 0 ? u : -u) + ((h & 2) == 0 ? v : -v);
}

CPerlin::CPerlin(uint32_t Seed)
: m_Engine(Seed)
{
	m_Seed = Seed;
	auto MidRange = m_aNumsPerlin.begin() + 256;

	std::iota(m_aNumsPerlin.begin(), MidRange, 0);
	std::shuffle(m_aNumsPerlin.begin(), MidRange, m_Engine);
	std::copy(m_aNumsPerlin.begin(), MidRange, MidRange);
}

int CPerlin::GetURandom(int Min, int Max)
{
	std::uniform_int_distribution<int> uni(Min, Max);
	return uni(m_Engine);
}

double CPerlin::Noise(double x, double y, double z) const
{
	// See here for algorithm: http://cs.nyu.edu/~perlin/noise/

	const int32_t X = static_cast<int32_t>(std::floor(x)) & 255;
	const int32_t Y = static_cast<int32_t>(std::floor(y)) & 255;
	const int32_t Z = static_cast<int32_t>(std::floor(z)) & 255;

	x -= std::floor(x);
	y -= std::floor(y);
	z -= std::floor(z);

	const double u = NoiseFade(x);
	const double v = NoiseFade(y);
	const double w = NoiseFade(z);

	const int A = m_aNumsPerlin[X] + Y;
	const int AA = m_aNumsPerlin[A] + Z;
	const int AB = m_aNumsPerlin[A + 1] + Z;
	const int B = m_aNumsPerlin[X + 1] + Y;
	const int BA = m_aNumsPerlin[B] + Z;
	const int BB = m_aNumsPerlin[B + 1] + Z;

	const int PAA = m_aNumsPerlin[AA];
	const int PBA = m_aNumsPerlin[BA];
	const int PAB = m_aNumsPerlin[AB];
	const int PBB = m_aNumsPerlin[BB];
	const int PAA1 = m_aNumsPerlin[AA + 1];
	const int PBA1 = m_aNumsPerlin[BA + 1];
	const int PAB1 = m_aNumsPerlin[AB + 1];
	const int PBB1 = m_aNumsPerlin[BB + 1];

	const double a = NoiseLerp(v,
		NoiseLerp(u, NoiseGrad(PAA, x, y, z), NoiseGrad(PBA, x-1, y, z)),
		NoiseLerp(u, NoiseGrad(PAB, x, y-1, z), NoiseGrad(PBB, x-1, y-1, z))
	);

	const double b = NoiseLerp(v,
		NoiseLerp(u, NoiseGrad(PAA1, x, y, z-1), NoiseGrad(PBA1, x-1, y, z-1)),
		NoiseLerp(u, NoiseGrad(PAB1, x, y-1, z-1), NoiseGrad(PBB1, x-1, y-1, z-1))
	);

	return NoiseLerp(w, a, b);
}

CPerlinOctave::CPerlinOctave(int Octaves, uint32_t Seed)
: m_Perlin(Seed),
  m_Octaves(Octaves)
{
}

double CPerlinOctave::Noise(double x, double y, double z) const
{
	double Result = 0.0;
	double Amp = 1.0;

	int i = m_Octaves;
	while(i--)
	{
		Result += m_Perlin.Noise(x, y, z) * Amp;
		x *= 2.0;
		y *= 2.0;
		z *= 2.0;
		Amp *= 0.5;
	}

	return Result;
}