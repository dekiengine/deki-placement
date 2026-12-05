#ifdef DEKI_EDITOR

#include "PlacementSource.h"

#include "deki-3d/editor/MeshSimplify.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace DekiPlacement
{

namespace
{

/// How far `p` is from triangle `a` `b` `c` (Ericson, Real-Time Collision
/// Detection 5.1.5).
float DistanceToTriangle(const float* p, const float* a, const float* b, const float* c)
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

/// How far a cheaper level strays from the whole model: the farthest any
/// corner of the whole model's triangles lies from the level's surface.
float LevelError(const std::vector<float>& positions, const std::vector<Deki3D::SimplifyTriangle>& whole,
                 const std::vector<Deki3D::SimplifyTriangle>& level)
{
    std::vector<uint8_t> used(positions.size() / 3, 0);
    for (const Deki3D::SimplifyTriangle& triangle : whole)
    {
        for (uint32_t v : triangle.v)
        {
            used[v] = 1;
        }
    }
    float worst = 0.0f;
    for (size_t v = 0; v < used.size(); ++v)
    {
        if (!used[v])
        {
            continue;
        }
        float nearest = 1e30f;
        for (const Deki3D::SimplifyTriangle& triangle : level)
        {
            nearest = std::min(nearest, DistanceToTriangle(&positions[v * 3], &positions[triangle.v[0] * 3],
                                                           &positions[triangle.v[1] * 3],
                                                           &positions[triangle.v[2] * 3]));
            if (nearest <= worst)
            {
                break;  // no farther than one already found
            }
        }
        worst = std::max(worst, nearest);
    }
    return worst;
}

// A cheaper level's share of the model's triangles, and the most a level may
// keep of the one before it to be worth its indices.
constexpr float kLevelShare[kCheaperLevels] = { 0.5f, 0.2f };
constexpr float kWorthIt = 0.85f;

struct SourceHeader
{
    char magic[4] = {};  // "DSCS"
    uint32_t version = 0;
    uint32_t kindCount = 0;
    uint32_t placementCount = 0;
};

struct SourceKind
{
    char model[kGuidChars] = {};
    float sizeMin = 0.0f;
    float sizeMax = 0.0f;
    float spacing = 0.0f;
    float lean = 0.0f;
    float sink = 0.0f;
    uint8_t randomTurn = 0;
    uint8_t padding[3] = {};
    char farModel[kGuidChars] = {};  // version 2 on
    char midModel[kGuidChars] = {};     // version 3 on
    char farImpostor[kGuidChars] = {};  // version 4 on
    float blend = 0.0f;                 // version 5 on
};
// Version 4's kind: the same without the blend. Version 1's: without the far
// and mid models and the far impostor either; version 2's without the last
// two of them, version 3's without the last.
constexpr size_t kSourceKindV4 = sizeof(SourceKind) - sizeof(float);
constexpr size_t kSourceKindV1 = kSourceKindV4 - 3 * kGuidChars;
constexpr size_t kSourceKindV2 = kSourceKindV4 - 2 * kGuidChars;
constexpr size_t kSourceKindV3 = kSourceKindV4 - kGuidChars;

}  // namespace

int PlacementSource::FindKind(const std::string& model) const
{
    for (size_t k = 0; k < kinds.size(); ++k)
    {
        if (kinds[k].model == model)
        {
            return static_cast<int>(k);
        }
    }
    return -1;
}

int PlacementSource::AddKind(const std::string& model)
{
    const int found = FindKind(model);
    if (found >= 0)
    {
        return found;
    }
    if (model.empty() || model.size() >= static_cast<size_t>(kGuidChars) ||
        kinds.size() >= static_cast<size_t>(kMaxKinds))
    {
        return -1;
    }
    PlacementSourceKind kind;
    kind.model = model;
    kinds.push_back(kind);
    return static_cast<int>(kinds.size()) - 1;
}

void PlacementSource::RemoveKind(int kind)
{
    if (kind < 0 || kind >= static_cast<int>(kinds.size()))
    {
        return;
    }
    kinds.erase(kinds.begin() + kind);
    std::erase_if(placements, [&](const PlacedObject& p) { return p.kind == kind; });
    for (PlacedObject& p : placements)
    {
        if (p.kind > kind)
        {
            --p.kind;
        }
    }
}

bool PlacementSource::Valid() const
{
    if (kinds.size() > static_cast<size_t>(kMaxKinds))
    {
        return false;
    }
    for (const PlacementSourceKind& kind : kinds)
    {
        if (kind.model.size() >= static_cast<size_t>(kGuidChars) ||
            kind.farModel.size() >= static_cast<size_t>(kGuidChars) ||
            kind.midModel.size() >= static_cast<size_t>(kGuidChars) ||
            kind.farImpostor.size() >= static_cast<size_t>(kGuidChars))
        {
            return false;
        }
    }
    for (const PlacedObject& p : placements)
    {
        if (p.kind >= kinds.size())
        {
            return false;
        }
    }
    return true;
}

bool EncodePlacementSource(const PlacementSource& source, std::vector<uint8_t>& out)
{
    if (!source.Valid())
    {
        return false;
    }
    SourceHeader header;
    std::memcpy(header.magic, "DSCS", 4);
    header.version = kPlacementSourceVersion;
    header.kindCount = static_cast<uint32_t>(source.kinds.size());
    header.placementCount = static_cast<uint32_t>(source.placements.size());
    out.resize(sizeof(header) + source.kinds.size() * sizeof(SourceKind) +
               source.placements.size() * sizeof(PlacedObject));
    uint8_t* at = out.data();
    std::memcpy(at, &header, sizeof(header));
    at += sizeof(header);
    for (const PlacementSourceKind& kind : source.kinds)
    {
        SourceKind record;
        std::memcpy(record.model, kind.model.data(), kind.model.size());
        record.sizeMin = kind.sizeMin;
        record.sizeMax = kind.sizeMax;
        record.spacing = kind.spacing;
        record.lean = kind.lean;
        record.sink = kind.sink;
        record.blend = kind.blend;
        record.randomTurn = kind.randomTurn ? 1 : 0;
        std::memcpy(record.farModel, kind.farModel.data(), kind.farModel.size());
        std::memcpy(record.midModel, kind.midModel.data(), kind.midModel.size());
        std::memcpy(record.farImpostor, kind.farImpostor.data(), kind.farImpostor.size());
        std::memcpy(at, &record, sizeof(record));
        at += sizeof(record);
    }
    if (!source.placements.empty())
    {
        std::memcpy(at, source.placements.data(), source.placements.size() * sizeof(PlacedObject));
    }
    return true;
}

bool DecodePlacementSource(const uint8_t* data, size_t size, PlacementSource& out, std::string& error)
{
    out = PlacementSource{};
    SourceHeader header;
    if (!data || size < sizeof(header))
    {
        error = "the file is too short";
        return false;
    }
    std::memcpy(&header, data, sizeof(header));
    if (std::memcmp(header.magic, "DSCS", 4) != 0 || header.version < 1 || header.version > kPlacementSourceVersion)
    {
        error = "not a placement of this version";
        return false;
    }
    const size_t kindBytes = header.version == 1   ? kSourceKindV1
                             : header.version == 2 ? kSourceKindV2
                             : header.version == 3 ? kSourceKindV3
                             : header.version == 4 ? kSourceKindV4
                                                   : sizeof(SourceKind);
    const uint64_t bytes = sizeof(header) + static_cast<uint64_t>(header.kindCount) * kindBytes +
                           static_cast<uint64_t>(header.placementCount) * sizeof(PlacedObject);
    if (header.kindCount > static_cast<uint32_t>(kMaxKinds) || bytes != size)
    {
        error = "the file is not the size it says";
        return false;
    }
    const uint8_t* at = data + sizeof(header);
    for (uint32_t k = 0; k < header.kindCount; ++k)
    {
        SourceKind record;
        std::memcpy(&record, at, kindBytes);
        at += kindBytes;
        record.model[kGuidChars - 1] = 0;
        record.farModel[kGuidChars - 1] = 0;
        record.midModel[kGuidChars - 1] = 0;
        record.farImpostor[kGuidChars - 1] = 0;
        PlacementSourceKind kind;
        kind.model = record.model;
        kind.sizeMin = record.sizeMin;
        kind.sizeMax = record.sizeMax;
        kind.spacing = record.spacing;
        kind.lean = record.lean;
        kind.sink = record.sink;
        kind.blend = record.blend;
        kind.randomTurn = record.randomTurn != 0;
        kind.farModel = record.farModel;
        kind.midModel = record.midModel;
        kind.farImpostor = record.farImpostor;
        out.kinds.push_back(kind);
    }
    out.placements.resize(header.placementCount);
    if (header.placementCount > 0)
    {
        std::memcpy(out.placements.data(), at, static_cast<size_t>(header.placementCount) * sizeof(PlacedObject));
    }
    if (!out.Valid())
    {
        out = PlacementSource{};
        error = "an object is of a kind the file has not";
        return false;
    }
    return true;
}

float PlacementChance::Next()
{
    // xorshift32
    state ^= state << 13;
    state ^= state >> 17;
    state ^= state << 5;
    return static_cast<float>(state & 0xFFFFFFu) / static_cast<float>(0xFFFFFF);
}

int PlaceInDisc(PlacementSource& source, int kind, float x, float z, float radius, int tries, float extent,
                PlacementChance& chance)
{
    if (kind < 0 || kind >= static_cast<int>(source.kinds.size()) || radius <= 0.0f)
    {
        return 0;
    }
    if (chance.state == 0)
    {
        chance.state = 1;
    }
    const PlacementSourceKind& laid = source.kinds[static_cast<size_t>(kind)];
    const float half = extent * 0.5f;
    int placed = 0;
    for (int t = 0; t < tries; ++t)
    {
        // Evenly over the disc.
        const float angle = chance.Next() * 6.2831853f;
        const float out = std::sqrt(chance.Next()) * radius;
        PlacedObject p;
        p.x = x + std::cos(angle) * out;
        p.z = z + std::sin(angle) * out;
        p.turn = laid.randomTurn ? chance.Next() * 6.2831853f : 0.0f;
        p.size = laid.sizeMin + (laid.sizeMax - laid.sizeMin) * chance.Next();
        p.kind = static_cast<uint16_t>(kind);
        if (extent > 0.0f && (std::fabs(p.x) > half || std::fabs(p.z) > half))
        {
            continue;
        }
        bool room = true;
        for (const PlacedObject& other : source.placements)
        {
            // Two of a kind keep the kind's spacing; two kinds, half of each.
            const float least = (laid.spacing + source.kinds[other.kind].spacing) * 0.5f;
            const float dx = other.x - p.x, dz = other.z - p.z;
            if (dx * dx + dz * dz < least * least)
            {
                room = false;
                break;
            }
        }
        if (room)
        {
            source.placements.push_back(p);
            ++placed;
        }
    }
    return placed;
}

int RemoveInDisc(PlacementSource& source, float x, float z, float radius, int kind)
{
    const size_t before = source.placements.size();
    std::erase_if(source.placements,
                  [&](const PlacedObject& p)
                  {
                      const float dx = p.x - x, dz = p.z - z;
                      return (kind < 0 || p.kind == kind) && dx * dx + dz * dz <= radius * radius;
                  });
    return static_cast<int>(before - source.placements.size());
}

bool BakePlacement(const PlacementSource& source, const ModelReader* models, PlacementAsset& out)
{
    if (!source.Valid())
    {
        return false;
    }
    std::vector<PlacementKind> kinds(source.kinds.size());
    std::vector<PlacementRange> ranges;
    std::vector<uint32_t> indices;
    for (size_t k = 0; k < source.kinds.size(); ++k)
    {
        const PlacementSourceKind& from = source.kinds[k];
        PlacementKind& kind = kinds[k];
        std::memcpy(kind.model, from.model.data(), from.model.size());
        std::memcpy(kind.farModel, from.farModel.data(),
                    std::min(from.farModel.size(), static_cast<size_t>(kGuidChars - 1)));
        std::memcpy(kind.midModel, from.midModel.data(),
                    std::min(from.midModel.size(), static_cast<size_t>(kGuidChars - 1)));
        std::memcpy(kind.farImpostor, from.farImpostor.data(),
                    std::min(from.farImpostor.size(), static_cast<size_t>(kGuidChars - 1)));
        kind.lean = from.lean;
        kind.sink = from.sink;
        kind.blend = from.blend;
        ModelGeometry model;
        if (!models || !(*models)(from.model, model) || model.submeshes.empty())
        {
            continue;
        }
        // The model's triangles, each with the submesh it is of.
        std::vector<Deki3D::SimplifyTriangle> triangles;
        triangles.reserve(model.indices.size() / 3);
        for (size_t s = 0; s < model.submeshes.size(); ++s)
        {
            const PlacementRange& part = model.submeshes[s];
            for (uint32_t i = 0; i + 2 < part.indexCount; i += 3)
            {
                Deki3D::SimplifyTriangle triangle;
                for (int c = 0; c < 3; ++c)
                {
                    triangle.v[c] = model.indices[part.firstIndex + i + static_cast<uint32_t>(c)];
                }
                triangle.submesh = static_cast<uint32_t>(s);
                triangles.push_back(triangle);
            }
        }
        const size_t whole = triangles.size();
        const std::vector<Deki3D::SimplifyTriangle> wholeTriangles = triangles;
        const size_t rangesBefore = ranges.size();
        const size_t indicesBefore = indices.size();
        size_t before = whole;
        for (int level = 0; level < kCheaperLevels; ++level)
        {
            Deki3D::SimplifyMesh(model.positions, triangles,
                                 static_cast<uint32_t>(static_cast<float>(whole) * kLevelShare[level]));
            if (level > 0 && static_cast<float>(triangles.size()) > static_cast<float>(before) * kWorthIt)
            {
                // No cheaper than the level before: that one again.
                kind.error[level] = kind.error[level - 1];
                const size_t first = ranges.size() - model.submeshes.size();
                for (size_t s = 0; s < model.submeshes.size(); ++s)
                {
                    ranges.push_back(ranges[first + s]);
                }
                continue;
            }
            before = triangles.size();
            kind.error[level] = LevelError(model.positions, wholeTriangles, triangles);
            for (size_t s = 0; s < model.submeshes.size(); ++s)
            {
                PlacementRange range;
                range.firstIndex = static_cast<uint32_t>(indices.size());
                for (const Deki3D::SimplifyTriangle& triangle : triangles)
                {
                    if (triangle.submesh == s)
                    {
                        indices.insert(indices.end(), triangle.v, triangle.v + 3);
                    }
                }
                range.indexCount = static_cast<uint32_t>(indices.size()) - range.firstIndex;
                ranges.push_back(range);
            }
            if (level == 0 && static_cast<float>(triangles.size()) > static_cast<float>(whole) * kWorthIt)
            {
                // The model does not get cheaper: it has no levels.
                ranges.resize(rangesBefore);
                indices.resize(indicesBefore);
                break;
            }
        }
        if (ranges.size() > rangesBefore)
        {
            kind.firstRange = static_cast<uint32_t>(rangesBefore);
            kind.submeshCount = static_cast<uint32_t>(model.submeshes.size());
        }
    }
    return out.Adopt(kinds.data(), static_cast<uint32_t>(kinds.size()), source.placements.data(),
                     static_cast<uint32_t>(source.placements.size()), ranges.data(),
                     static_cast<uint32_t>(ranges.size()), indices.data(), static_cast<uint32_t>(indices.size()));
}

}  // namespace DekiPlacement

#endif  // DEKI_EDITOR
