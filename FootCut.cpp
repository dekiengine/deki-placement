#include "GroundFeet.h"

#include <algorithm>
#include <cmath>

namespace DekiPlacement
{

namespace
{

/// The corner where the edge between `a` and `b` crosses `level` over the
/// ground. Made from the lower one up, so two triangles that share the edge
/// make the same corner.
FootCorner Between(const FootCorner& a, const FootCorner& b, float level)
{
    const FootCorner& low = a.above <= b.above ? a : b;
    const FootCorner& high = a.above <= b.above ? b : a;
    const float span = high.above - low.above;
    const float t = span > 1e-9f ? std::min(std::max((level - low.above) / span, 0.0f), 1.0f) : 0.0f;
    FootCorner made;
    made.position = low.position + (high.position - low.position) * t;
    const Deki::Vector3 normal = low.normal + (high.normal - low.normal) * t;
    made.normal = normal.Dot(normal) > 1e-12f ? normal.Normalized() : low.normal;
    made.place = low.place + (high.place - low.place) * t;
    made.above = level;
    return made;
}

/// What of the `count` corners of `from` lies under `level` (or over it),
/// into `to`; how many corners that is. A corner on the line is on both sides.
int Cut(const FootCorner* from, int count, float level, bool under, FootCorner* to)
{
    int kept = 0;
    for (int i = 0; i < count && kept < kMostFootCorners; ++i)
    {
        const FootCorner& here = from[i];
        const FootCorner& next = from[(i + 1) % count];
        const bool hereIn = under ? here.above <= level : here.above >= level;
        const bool nextIn = under ? next.above <= level : next.above >= level;
        if (hereIn)
        {
            to[kept++] = here;
        }
        if (hereIn != nextIn && kept < kMostFootCorners)
        {
            to[kept++] = Between(here, next, level);
        }
    }
    return kept;
}

}  // namespace

float GroundShare(float above, float height)
{
    if (height <= 0.0f || above >= height)
    {
        return 0.0f;
    }
    return 1.0f - std::max(above, 0.0f) / height;
}

FootPieces CutFoot(const FootCorner triangle[3], float reach)
{
    FootPieces pieces;
    if (reach <= 0.0f)
    {
        return pieces;
    }
    const float under = -reach * kFootUnder;
    const float lowest = std::min({ triangle[0].above, triangle[1].above, triangle[2].above });
    const float highest = std::max({ triangle[0].above, triangle[1].above, triangle[2].above });
    if (lowest >= reach || highest <= under)
    {
        return pieces;
    }
    // The band from a little under the ground to where its reach ends, then
    // in two along the ground: all of the ground from there down.
    FootCorner upTo[kMostFootCorners], band[kMostFootCorners];
    int count = Cut(triangle, 3, reach, true, upTo);
    count = Cut(upTo, count, under, false, band);
    pieces.counts[0] = Cut(band, count, 0.0f, true, pieces.corners[0]);
    pieces.counts[1] = Cut(band, count, 0.0f, false, pieces.corners[1]);
    return pieces;
}

float ShadeLeft(float along)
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

int CutBand(const FootCorner triangle[3], float low, float high, FootCorner out[kMostFootCorners])
{
    FootCorner upTo[kMostFootCorners];
    const int count = Cut(triangle, 3, high, true, upTo);
    return Cut(upTo, count, low, false, out);
}

bool TouchOf(const FootCorner triangle[3], const FootPieces& pieces, Deki::Vector3 ends[2], Deki::Vector3& out)
{
    // The edge of its piece over the ground that lies along the ground.
    const FootCorner* over = pieces.corners[1];
    const int count = pieces.counts[1];
    for (int i = 0; i < count && count >= 3; ++i)
    {
        const FootCorner& a = over[i];
        const FootCorner& b = over[(i + 1) % count];
        const FootCorner& beyond = over[(i + 2) % count];
        if (a.above != 0.0f || b.above != 0.0f || beyond.above <= 0.0f)
        {
            continue;
        }
        Deki::Vector3 along = b.place - a.place;
        along.y = 0.0f;
        const float length = along.Length();
        if (length < 1e-6f)
        {
            continue;
        }
        out = Deki::Vector3(along.z / length, 0.0f, -along.x / length);
        // The way the triangle faces, by its corners' normals, whichever
        // way round its corners go.
        Deki::Vector3 face = (triangle[1].place - triangle[0].place).Cross(triangle[2].place - triangle[0].place);
        const Deki::Vector3 inMesh =
            (triangle[1].position - triangle[0].position).Cross(triangle[2].position - triangle[0].position);
        if (inMesh.Dot(triangle[0].normal + triangle[1].normal + triangle[2].normal) < 0.0f)
        {
            face = face * -1.0f;
        }
        float side = out.x * face.x + out.z * face.z;
        if (std::fabs(side) <= 1e-4f * face.Length())
        {
            // It lies flat: away from what of it is over the ground.
            const Deki::Vector3 inward = beyond.place - a.place;
            side = -(out.x * inward.x + out.z * inward.z);
        }
        if (side < 0.0f)
        {
            out = out * -1.0f;
        }
        ends[0] = a.place;
        ends[1] = b.place;
        return true;
    }
    return false;
}

}  // namespace DekiPlacement
