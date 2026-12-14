#ifndef SPOCK_SPLAT_H_INCLUDED
#define SPOCK_SPLAT_H_INCLUDED

#ifdef __cplusplus
#include <glm/glm.hpp>
#include <glm/gtc/packing.hpp>

#include <cstdint>

struct float16_t
{
	float16_t() = default;
	float16_t(float f)
		: value(glm::packHalf1x16(f))
	{
	}

	explicit operator float() const
	{
		return glm::unpackHalf1x16(value);
	}

	uint16_t value{0};
};

using uint = std::uint32_t;

#endif

const float SPLAT_EXTENT = 3.0;
const uint SH_DEGREE0_COUNT = 1;
const uint SH_DEGREE1_COUNT = 3;
const uint SH_DEGREE2_COUNT = 5;
const uint SH_DEGREE3_COUNT = 7;

// Structs
struct SplatInstance
{
    float position[3];
    float16_t rotation[4];
    float16_t scale[3];
    float16_t opacity;
    float16_t sh0[3];
    float16_t sh1[SH_DEGREE1_COUNT][3];
    float16_t sh2[SH_DEGREE2_COUNT][3];
    float16_t sh3[SH_DEGREE3_COUNT][3];
    uint padding;
}; // 12 + 8 + 6 + 2 + 16 * 6 = 124 bytes, padded to 128 for the float alignment

struct SplatProjection
{
	float16_t axis1[2];
	float16_t axis2[2];
	float16_t color[3];
	float16_t opacity;	
};

#endif // SPOCK_SPLAT_H_INCLUDED
