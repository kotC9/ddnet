/* Ported from MineTee (c) Alexandre Díaz. See licence.txt in the root of the distribution for more information. */
/* MineTee */
#ifndef ENGINE_SHARED_NOISE_H
#define ENGINE_SHARED_NOISE_H

#include <cstdint>

#include <random>
#include <array>

class CPerlin
{
public:
	CPerlin(uint32_t Seed = 0);

	double Noise(double x) const { return Noise(x, 0, 0); }
	double Noise(double x, double y) const { return Noise(x, y, 0); }
	double Noise(double x, double y, double z) const;
	int GetURandom(int Min, int Max);
	uint32_t GetSeed() const { return m_Seed; }

private:
	std::array<int, 512> m_aNumsPerlin;
	std::mt19937 m_Engine;
	uint32_t m_Seed;
};

class CPerlinOctave
{
public:
	CPerlinOctave(int Octaves, uint32_t Seed = 0);

	CPerlin *Perlin() { return &m_Perlin; }
	double Noise(double x) const { return Noise(x, 0, 0); }
	double Noise(double x, double y) const { return Noise(x, y, 0); }
	double Noise(double x, double y, double z) const;

private:
	CPerlin m_Perlin;
	int m_Octaves;
};

#endif