#pragma once

// The sums of a placement, so the brush, the bake, the feet, the Placement
// that draws them and their tests share one statement of each: where the
// brush lays an object and how far apart, how an object stands on the
// ground, how far a triangle is from a point, where a triangle meets the
// ground and how its shade fades, and which level of detail a square of
// objects is drawn at from how far off. What is made of them (the files,
// the meshes, their layout) is the code's.
//
// Lengths are in the Terrain's units (metres), turns in radians, and
// `above` how far over the ground, negative under it.

#include "GroundFeet.h"

#include <deki/Vector.h>

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace DekiPlacement::Equations
{

/// A whole turn, in radians.
constexpr float kTurn = 6.2831853f;

/// How far an object's top sways at full Wind and full gust, in metres, for
/// every 10 metres of its height.
constexpr float kSwayPerTen = 0.35f;

// ---------------------------------------------------------------- the brush

/// Marsaglia's xorshift32: the next of `state`, and from it a number from 0
/// to 1, its low 24 bits over 2^24 - 1. A state of 0 stays 0.
inline float NextChance(uint32_t& state)
{
    state ^= state << 13;
    state ^= state >> 17;
    state ^= state << 5;
    return static_cast<float>(state & 0xFFFFFFu) / static_cast<float>(0xFFFFFF);
}

/// A place in the disc of `radius` round (x, z), from two chances 0 to 1:
/// `round` of a turn round it and the root of `out` of the radius out, so
/// places fall evenly over the disc (as many in a ring as its area says).
struct DiscPlace
{
    float x = 0.0f;
    float z = 0.0f;
};
inline DiscPlace InDisc(float x, float z, float radius, float round, float out)
{
    const float angle = round * kTurn;
    const float away = std::sqrt(out) * radius;
    return { x + std::cos(angle) * away, z + std::sin(angle) * away };
}

/// An object's turn round its own up, from a chance 0 to 1: any.
inline float TurnOf(float chance)
{
    return chance * kTurn;
}

/// An object's size, from a chance 0 to 1: sizeMin + (sizeMax - sizeMin) * chance.
inline float SizeOf(float sizeMin, float sizeMax, float chance)
{
    return sizeMin + (sizeMax - sizeMin) * chance;
}

/// The least room between two objects whose kinds keep `spacing` and
/// `otherSpacing`: the kind's own for two of a kind, half of each for two.
inline float LeastRoom(float spacing, float otherSpacing)
{
    return (spacing + otherSpacing) * 0.5f;
}

/// Whether two objects (dx, dz) apart are nearer than `least`:
/// dx^2 + dz^2 < least^2.
inline bool Nearer(float dx, float dz, float least)
{
    return dx * dx + dz * dz < least * least;
}

/// Whether a place (dx, dz) from a disc's middle is in the disc of
/// `radius`, its edge too: dx^2 + dz^2 <= radius^2.
inline bool InsideDisc(float dx, float dz, float radius)
{
    return dx * dx + dz * dz <= radius * radius;
}

/// Whether (x, z) is off ground `extent` to a side round the middle: further
/// than half of it out along x or z. Ground of 0 has no edge.
inline bool OffGround(float x, float z, float extent)
{
    const float half = extent * 0.5f;
    return extent > 0.0f && (std::fabs(x) > half || std::fabs(z) > half);
}

// ---------------------------------------------------------------- the bake

/// How far `p` is from triangle `a` `b` `c`: from its nearest point, on a
/// corner, an edge or the face, by which side of each corner and edge `p`
/// lies (Ericson, Real-Time Collision Detection 5.1.5).
inline float DistanceToTriangle(const float* p, const float* a, const float* b, const float* c)
{
    const auto sub = [](const float* x, const float* y, float* out)
    {
        out[0] = x[0] - y[0];
        out[1] = x[1] - y[1];
        out[2] = x[2] - y[2];
    };
    const auto dot = [](const float* x, const float* y) { return x[0] * y[0] + x[1] * y[1] + x[2] * y[2]; };
    float ab[3], ac[3], ap[3], bp[3], cp[3];
    sub(b, a, ab);
    sub(c, a, ac);
    sub(p, a, ap);
    float closest[3];
    const auto at = [&](float v, float w)
    {
        for (int i = 0; i < 3; ++i)
        {
            closest[i] = a[i] + ab[i] * v + ac[i] * w;
        }
    };
    const float d1 = dot(ab, ap), d2 = dot(ac, ap);
    if (d1 <= 0.0f && d2 <= 0.0f)
    {
        at(0.0f, 0.0f);
    }
    else
    {
        sub(p, b, bp);
        const float d3 = dot(ab, bp), d4 = dot(ac, bp);
        sub(p, c, cp);
        const float d5 = dot(ab, cp), d6 = dot(ac, cp);
        const float vc = d1 * d4 - d3 * d2, vb = d5 * d2 - d1 * d6, va = d3 * d6 - d5 * d4;
        if (d3 >= 0.0f && d4 <= d3)
        {
            at(1.0f, 0.0f);
        }
        else if (vc <= 0.0f && d1 >= 0.0f && d3 <= 0.0f)
        {
            at(d1 / (d1 - d3), 0.0f);
        }
        else if (d6 >= 0.0f && d5 <= d6)
        {
            at(0.0f, 1.0f);
        }
        else if (vb <= 0.0f && d2 >= 0.0f && d6 <= 0.0f)
        {
            at(0.0f, d2 / (d2 - d6));
        }
        else if (va <= 0.0f && (d4 - d3) >= 0.0f && (d5 - d6) >= 0.0f)
        {
            const float w = (d4 - d3) / ((d4 - d3) + (d5 - d6));
            at(1.0f - w, w);
        }
        else
        {
            const float denom = 1.0f / (va + vb + vc);
            at(vb * denom, vc * denom);
        }
    }
    float off[3];
    sub(p, closest, off);
    return std::sqrt(dot(off, off));
}

// ---------------------------------------------------------------- standing

/// Where an object's model has its origin, up: on the ground at `ground`,
/// sunk `sink` of its height (the model's `height` times its `size`).
inline float FootHeight(float ground, float sink, float size, float height)
{
    return ground - sink * size * height;
}

/// An object's own up on ground facing `normal` (a unit long): straight up
/// leant `lean` of the way to the normal, 1 and over lying on the slope.
/// normalize(up + (normal - up) * min(lean, 1)).
inline Deki::Vector3 LeanedUp(const Deki::Vector3& normal, float lean)
{
    const Deki::Vector3 up(0.0f, 1.0f, 0.0f);
    return (up + (normal - up) * std::min(lean, 1.0f)).Normalized();
}

/// An object's own right and forward, turned `turn` round its `up`: right
/// (cos turn, 0, -sin turn) made square to up, forward right x up.
inline void TurnedAxes(float turn, const Deki::Vector3& up, Deki::Vector3& right, Deki::Vector3& forward)
{
    const float c = std::cos(turn), s = std::sin(turn);
    right = Deki::Vector3(c, 0.0f, -s);
    right = (right - up * right.Dot(up)).Normalized();
    forward = right.Cross(up);
}

/// How far up an object the ground reaches: `blend` of its height.
inline float GroundReach(float blend, float size, float height)
{
    return blend * size * height;
}

/// How far up its model `y` is, 0 at the model's foot (`low`) and 1 at its
/// top (`high`), held to 0 to 1; 0 for a model with no height.
inline float HeightShare(float y, float low, float high)
{
    const float tall = high - low;
    const float upAt = tall > 0.0f ? (y - low) / tall : 0.0f;
    return std::min(std::max(upAt, 0.0f), 1.0f);
}

/// Which of `across` squares along a side of ground `size` long, round the
/// middle, the place `v` along that side is in: (v / size + 1/2) * across,
/// rounded down, the squares at the ends taking what is past them.
inline int SquareAlong(float v, float size, int across)
{
    return std::clamp(static_cast<int>((v / size + 0.5f) * static_cast<float>(across)), 0, across - 1);
}

/// How far the tallest objects' tops sway, in metres: kSwayPerTen for each
/// 10 metres of `tallest` (counted 1 at the least), by `wind` (0 to 1) and
/// the gust's `strength`.
inline float SwayReach(float wind, float strength, float tallest)
{
    return std::min(std::max(wind, 0.0f), 1.0f) * strength * kSwayPerTen * std::max(tallest, 1.0f) / 10.0f;
}

// ---------------------------------------------------------------- the feet

/// How much of the ground shows on a model `above` it, where the ground
/// reaches `height` up the model: 1 - above / height, all of it at the
/// ground and under it, none from `height` on and none with no height.
inline float GroundShare(float above, float height)
{
    if (height <= 0.0f || above >= height)
    {
        return 0.0f;
    }
    return 1.0f - std::max(above, 0.0f) / height;
}

/// How far along an edge from its lower corner, `low` over the ground, to
/// its higher, `high`, the edge crosses `level`: (level - low) / (high -
/// low), held to 0 to 1; 0 for an edge that lies level.
inline float Crossing(float low, float high, float level)
{
    const float span = high - low;
    return span > 1e-9f ? std::min(std::max((level - low) / span, 0.0f), 1.0f) : 0.0f;
}

/// How much of the shade is left `along` its way, 0 where the model meets
/// the ground and 1 where the shade ends: in two straight lines, from 1 to
/// kShadeAtMiddle at kShadeMiddle, then to 0.
inline float ShadeLeft(float along)
{
    if (along <= 0.0f)
    {
        return 1.0f;
    }
    if (along >= 1.0f)
    {
        return 0.0f;
    }
    return along < kShadeMiddle ? 1.0f + (kShadeAtMiddle - 1.0f) * along / kShadeMiddle
                                : kShadeAtMiddle * (1.0f - along) / (1.0f - kShadeMiddle);
}

/// How far out the shade's ring reaches where edges meet, for edges whose
/// shade reaches `wide`: wide / cos, where `least` is the cosine of the
/// most an edge turns from the way out there, so the ring's outer edge runs
/// straight along each; never more than wide / kShadeSharpest.
inline float ShadeReachAtMeet(float wide, float least)
{
    return wide / std::max(least, kShadeSharpest);
}

// ---------------------------------------------------------------- the view

/// How far `eye` is from the box from `low` to `high`: from its nearest
/// point in the box, 0 inside it.
inline float DistanceToBox(const Deki::Vector3& eye, const Deki::Vector3& low, const Deki::Vector3& high)
{
    const Deki::Vector3 nearest(std::min(std::max(eye.x, low.x), high.x), std::min(std::max(eye.y, low.y), high.y),
                                std::min(std::max(eye.z, low.z), high.z));
    return (nearest - eye).Length();
}

/// Whether the box from `low` to `high` is all off one side of the view
/// `m` (to clip space): all of its corners past one edge of the screen
/// (x or y over w or under -w), or behind the eye (w at most 0).
inline bool OutOfView(const Deki::Mat4& m, const Deki::Vector3& low, const Deki::Vector3& high)
{
    int off[5] = {};
    for (int corner = 0; corner < 8; ++corner)
    {
        const Deki::Vector3 p((corner & 1) ? high.x : low.x, (corner & 2) ? high.y : low.y,
                              (corner & 4) ? high.z : low.z);
        const float x = m.m[0][0] * p.x + m.m[1][0] * p.y + m.m[2][0] * p.z + m.m[3][0];
        const float y = m.m[0][1] * p.x + m.m[1][1] * p.y + m.m[2][1] * p.z + m.m[3][1];
        const float w = m.m[0][3] * p.x + m.m[1][3] * p.y + m.m[2][3] * p.z + m.m[3][3];
        off[0] += x < -w;
        off[1] += x > w;
        off[2] += y < -w;
        off[3] += y > w;
        off[4] += w <= 0.0f;
    }
    return off[0] == 8 || off[1] == 8 || off[2] == 8 || off[3] == 8 || off[4] == 8;
}

/// How many pixels tall something `tall` is `away` from the eye, where a
/// length of 1 at 1 away covers `pixelsAtOne`: tall * pixelsAtOne / away;
/// at the eye, more than any screen.
inline float PixelsTall(float tall, float pixelsAtOne, float away)
{
    return away > 1e-3f ? tall * pixelsAtOne / away : 1e9f;
}

/// How tall something must be `away` from the eye to be `smallest` pixels
/// tall on the screen: smallest * away / pixelsAtOne; 0 without a screen.
inline float ShortestSeen(float smallest, float away, float pixelsAtOne)
{
    return pixelsAtOne > 0.0f ? smallest * away / pixelsAtOne : 0.0f;
}

/// Whether something `tall` `away` from the eye is under `fewest` pixels
/// tall on the screen: tall * pixelsAtOne < fewest * away.
inline bool UnderPixels(float tall, float pixelsAtOne, float away, float fewest)
{
    return tall * pixelsAtOne < fewest * away;
}

/// The cheapest of `levels` cheaper levels (1 the least cheap) whose
/// `error`, how far it strays from the whole model, is no more than
/// `pixelError` pixels on the screen `away` from the eye: error *
/// pixelsAtOne / away <= pixelError. `level` when none is.
inline int CheapestLevel(const float* error, int levels, float pixelsAtOne, float away, float pixelError, int level)
{
    const float perMetre = pixelsAtOne / std::max(away, 1e-3f);
    for (int cheaper = levels; cheaper >= 1; --cheaper)
    {
        if (error[cheaper - 1] * perMetre <= pixelError)
        {
            return cheaper;
        }
    }
    return level;
}

/// Whether a square is drawn with its far models or impostors: when it has
/// them and its tallest object is shorter on the screen than `farFrom`
/// pixels.
inline bool DrawnFar(bool hasFar, float pixels, float farFrom)
{
    return hasFar && pixels < farFrom;
}

}  // namespace DekiPlacement::Equations
