#ifdef DEKI_EDITOR

#include "ScatterSource.h"

#include "deki-3d/editor/MeshSimplify.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace DekiScatter
{

namespace
{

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
};

}  // namespace

int ScatterSource::FindKind(const std::string& model) const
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

int ScatterSource::AddKind(const std::string& model)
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
    ScatterSourceKind kind;
    kind.model = model;
    kinds.push_back(kind);
    return static_cast<int>(kinds.size()) - 1;
}

void ScatterSource::RemoveKind(int kind)
{
    if (kind < 0 || kind >= static_cast<int>(kinds.size()))
    {
        return;
    }
    kinds.erase(kinds.begin() + kind);
    std::erase_if(placements, [&](const ScatterPlacement& p) { return p.kind == kind; });
    for (ScatterPlacement& p : placements)
    {
        if (p.kind > kind)
        {
            --p.kind;
        }
    }
}

bool ScatterSource::Valid() const
{
    if (kinds.size() > static_cast<size_t>(kMaxKinds))
    {
        return false;
    }
    for (const ScatterSourceKind& kind : kinds)
    {
        if (kind.model.size() >= static_cast<size_t>(kGuidChars))
        {
            return false;
        }
    }
    for (const ScatterPlacement& p : placements)
    {
        if (p.kind >= kinds.size())
        {
            return false;
        }
    }
    return true;
}

bool EncodeScatterSource(const ScatterSource& source, std::vector<uint8_t>& out)
{
    if (!source.Valid())
    {
        return false;
    }
    SourceHeader header;
    std::memcpy(header.magic, "DSCS", 4);
    header.version = kScatterSourceVersion;
    header.kindCount = static_cast<uint32_t>(source.kinds.size());
    header.placementCount = static_cast<uint32_t>(source.placements.size());
    out.resize(sizeof(header) + source.kinds.size() * sizeof(SourceKind) +
               source.placements.size() * sizeof(ScatterPlacement));
    uint8_t* at = out.data();
    std::memcpy(at, &header, sizeof(header));
    at += sizeof(header);
    for (const ScatterSourceKind& kind : source.kinds)
    {
        SourceKind record;
        std::memcpy(record.model, kind.model.data(), kind.model.size());
        record.sizeMin = kind.sizeMin;
        record.sizeMax = kind.sizeMax;
        record.spacing = kind.spacing;
        record.lean = kind.lean;
        record.sink = kind.sink;
        record.randomTurn = kind.randomTurn ? 1 : 0;
        std::memcpy(at, &record, sizeof(record));
        at += sizeof(record);
    }
    if (!source.placements.empty())
    {
        std::memcpy(at, source.placements.data(), source.placements.size() * sizeof(ScatterPlacement));
    }
    return true;
}

bool DecodeScatterSource(const uint8_t* data, size_t size, ScatterSource& out, std::string& error)
{
    out = ScatterSource{};
    SourceHeader header;
    if (!data || size < sizeof(header))
    {
        error = "the file is too short";
        return false;
    }
    std::memcpy(&header, data, sizeof(header));
    if (std::memcmp(header.magic, "DSCS", 4) != 0 || header.version != kScatterSourceVersion)
    {
        error = "not a scatter of this version";
        return false;
    }
    const uint64_t bytes = sizeof(header) + static_cast<uint64_t>(header.kindCount) * sizeof(SourceKind) +
                           static_cast<uint64_t>(header.placementCount) * sizeof(ScatterPlacement);
    if (header.kindCount > static_cast<uint32_t>(kMaxKinds) || bytes != size)
    {
        error = "the file is not the size it says";
        return false;
    }
    const uint8_t* at = data + sizeof(header);
    for (uint32_t k = 0; k < header.kindCount; ++k)
    {
        SourceKind record;
        std::memcpy(&record, at, sizeof(record));
        at += sizeof(record);
        record.model[kGuidChars - 1] = 0;
        ScatterSourceKind kind;
        kind.model = record.model;
        kind.sizeMin = record.sizeMin;
        kind.sizeMax = record.sizeMax;
        kind.spacing = record.spacing;
        kind.lean = record.lean;
        kind.sink = record.sink;
        kind.randomTurn = record.randomTurn != 0;
        out.kinds.push_back(kind);
    }
    out.placements.resize(header.placementCount);
    if (header.placementCount > 0)
    {
        std::memcpy(out.placements.data(), at, static_cast<size_t>(header.placementCount) * sizeof(ScatterPlacement));
    }
    if (!out.Valid())
    {
        out = ScatterSource{};
        error = "an object is of a kind the file has not";
        return false;
    }
    return true;
}

float ScatterChance::Next()
{
    // xorshift32
    state ^= state << 13;
    state ^= state >> 17;
    state ^= state << 5;
    return static_cast<float>(state & 0xFFFFFFu) / static_cast<float>(0xFFFFFF);
}

int PlaceInDisc(ScatterSource& source, int kind, float x, float z, float radius, int tries, float extent,
                ScatterChance& chance)
{
    if (kind < 0 || kind >= static_cast<int>(source.kinds.size()) || radius <= 0.0f)
    {
        return 0;
    }
    if (chance.state == 0)
    {
        chance.state = 1;
    }
    const ScatterSourceKind& laid = source.kinds[static_cast<size_t>(kind)];
    const float half = extent * 0.5f;
    int placed = 0;
    for (int t = 0; t < tries; ++t)
    {
        // Evenly over the disc.
        const float angle = chance.Next() * 6.2831853f;
        const float out = std::sqrt(chance.Next()) * radius;
        ScatterPlacement p;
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
        for (const ScatterPlacement& other : source.placements)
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

int RemoveInDisc(ScatterSource& source, float x, float z, float radius, int kind)
{
    const size_t before = source.placements.size();
    std::erase_if(source.placements,
                  [&](const ScatterPlacement& p)
                  {
                      const float dx = p.x - x, dz = p.z - z;
                      return (kind < 0 || p.kind == kind) && dx * dx + dz * dz <= radius * radius;
                  });
    return static_cast<int>(before - source.placements.size());
}

bool BakeScatter(const ScatterSource& source, const ModelReader* models, ScatterAsset& out)
{
    if (!source.Valid())
    {
        return false;
    }
    std::vector<ScatterKind> kinds(source.kinds.size());
    std::vector<ScatterRange> ranges;
    std::vector<uint32_t> indices;
    for (size_t k = 0; k < source.kinds.size(); ++k)
    {
        const ScatterSourceKind& from = source.kinds[k];
        ScatterKind& kind = kinds[k];
        std::memcpy(kind.model, from.model.data(), from.model.size());
        kind.lean = from.lean;
        kind.sink = from.sink;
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
            const ScatterRange& part = model.submeshes[s];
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
                const size_t first = ranges.size() - model.submeshes.size();
                for (size_t s = 0; s < model.submeshes.size(); ++s)
                {
                    ranges.push_back(ranges[first + s]);
                }
                continue;
            }
            before = triangles.size();
            for (size_t s = 0; s < model.submeshes.size(); ++s)
            {
                ScatterRange range;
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

}  // namespace DekiScatter

#endif  // DEKI_EDITOR
