#ifndef SPOCK_SPLAT_H_INCLUDED
#define SPOCK_SPLAT_H_INCLUDED

#ifdef __cplusplus
#include <glm/glm.hpp>
#include <glm/gtc/packing.hpp>

#include <array>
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
using f16vec2 = std::array<float16_t, 2>;
using f16vec3 = std::array<float16_t, 3>;
using f16vec4 = std::array<float16_t, 4>;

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
    float16_t padding;
}; // 6 + 8 + 6 + 2 + 16 * 6 + 2 = 120 bytes

#endif // SPOCK_SPLAT_H_INCLUDED
