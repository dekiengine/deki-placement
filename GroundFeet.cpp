#include "GroundFeet.h"

#include "deki-terrain/TerrainComponent.h"

#include <deki/Object.h>
#include <deki/Scene.h>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace DekiPlacement
{

bool GroundFeet::Key::operator==(const Key& other) const
{
    return std::memcmp(at, other.at, sizeof(at)) == 0;
}

size_t GroundFeet::KeyHash::operator()(const Key& key) const
{
    uint64_t hash = 14695981039346656037ull;
    const uint8_t* bytes = reinterpret_cast<const uint8_t*>(key.at);
    for (size_t i = 0; i < sizeof(key.at); ++i)
    {
        hash = (hash ^ bytes[i]) * 1099511628211ull;
    }
    return static_cast<size_t>(hash);
}

GroundFeet::GroundFeet(DekiTerrain::TerrainComponent& terrain)
    : m_Terrain(terrain)
{
}

uint32_t GroundFeet::Corner(const FootCorner& corner, float reach)
{
    Key key;
    std::memcpy(key.at, &corner.position, sizeof(float) * 3);
    std::memcpy(key.at + 3, &corner.normal, sizeof(float) * 3);
    const auto known = m_Known.find(key);
    if (known != m_Known.end())
    {
        return known->second;
    }
    Deki3D::VertexPNTCD made{};
    made.position = corner.position;
    made.normal = corner.normal;
    const uint32_t shows = static_cast<uint32_t>(std::lround(GroundShare(corner.above, reach) * 255.0f));
    made.color = shows << 24;
    m_Terrain.CoatCorner(corner.place.x, corner.place.z, corner.above, made);
    const uint32_t index = static_cast<uint32_t>(m_Corners.size());
    m_Corners.push_back(made);
    m_Known.emplace(key, index);
    return index;
}

Deki3D::Material3D FootShade()
{
    Deki3D::Material3D shade;
    shade.tint = 0xFF000000u;
    shade.shading = Deki3D::ShadingModel::Unlit;
    shade.doubleSided = true;
    shade.opacity = kShade;
    shade.coat = true;
    return shade;
}

uint32_t GroundFeet::ShadeCorner(const FootCorner& corner, float up)
{
    Key key{};
    std::memcpy(key.at, &corner.position, sizeof(float) * 3);
    const auto known = m_KnownShade.find(key);
    if (known != m_KnownShade.end())
    {
        return known->second;
    }
    Deki3D::VertexPNTCD made{};
    made.position = corner.position;
    made.normal = corner.normal;
    made.color = static_cast<uint32_t>(std::lround(ShadeLeft(corner.above / up) * kShadeOnModel * 255.0f)) << 24;
    const uint32_t index = static_cast<uint32_t>(m_Corners.size());
    m_Corners.push_back(made);
    m_KnownShade.emplace(key, index);
    return index;
}

void GroundFeet::Add(const FootCorner triangle[3], float reach)
{
    if (reach <= 0.0f)
    {
        return;
    }
    const FootPieces pieces = CutFoot(triangle, reach);
    // Where it meets the ground, its shade goes out from.
    Touch touch;
    if (TouchOf(triangle, pieces, touch.ends, touch.out))
    {
        touch.wide = reach * kShadeWide;
        m_Touches.push_back(touch);
    }
    // The shade up the model: its triangles from the ground up, cut where
    // the shade's middle is, so it fades between its corners as it does on
    // the ground.
    const float up = reach * kShadeUp;
    const float levels[3] = { 0.0f, up * kShadeMiddle, up };
    for (int band = 0; band < 2; ++band)
    {
        FootCorner cut[kMostFootCorners];
        const int corners = CutBand(triangle, levels[band], levels[band + 1], cut);
        if (corners < 3)
        {
            continue;
        }
        uint32_t index[kMostFootCorners];
        for (int i = 0; i < corners; ++i)
        {
            index[i] = ShadeCorner(cut[i], up);
        }
        for (int i = 1; i + 1 < corners; ++i)
        {
            if (index[0] != index[i] && index[i] != index[i + 1] && index[i + 1] != index[0])
            {
                m_Shade.insert(m_Shade.end(), { index[0], index[i], index[i + 1] });
            }
        }
    }
    for (int piece = 0; piece < 2; ++piece)
    {
        const int corners = pieces.counts[piece];
        if (corners < 3)
        {
            continue;
        }
        uint32_t index[kMostFootCorners];
        for (int i = 0; i < corners; ++i)
        {
            index[i] = Corner(pieces.corners[piece][i], reach);
        }
        for (int i = 1; i + 1 < corners; ++i)
        {
            // None for a part that is a line: one lying along the ground.
            if (index[0] != index[i] && index[i] != index[i + 1] && index[i + 1] != index[0])
            {
                m_Indices.insert(m_Indices.end(), { index[0], index[i], index[i + 1] });
            }
        }
    }
}

void GroundFeet::LayShade(PlaceInMesh inMesh, const void* context)
{
    // Where edges meet: the way out there is between theirs, and as much
    // further as they turn away from it, so the ring's outer edge runs
    // straight along each.
    struct Meet
    {
        Deki::Vector3 out;
        float least = 1.0f;  // how little an edge faces that way
        uint32_t first = 0;  // its three corners, from the model out
        bool made = false;
    };
    const auto keyOf = [](const Deki::Vector3& place)
    {
        Key key{};
        std::memcpy(key.at, &place, sizeof(float) * 3);
        return key;
    };
    std::unordered_map<Key, Meet, KeyHash> meets;
    for (const Touch& touch : m_Touches)
    {
        for (const Deki::Vector3& end : touch.ends)
        {
            Meet& meet = meets[keyOf(end)];
            meet.out = meet.out + touch.out;
        }
    }
    for (auto& [key, meet] : meets)
    {
        const float length = meet.out.Length();
        meet.out = length > 1e-6f ? meet.out * (1.0f / length) : Deki::Vector3(0.0f, 0.0f, 0.0f);
    }
    for (const Touch& touch : m_Touches)
    {
        for (const Deki::Vector3& end : touch.ends)
        {
            Meet& meet = meets[keyOf(end)];
            meet.least = std::min(meet.least, meet.out.Dot(touch.out));
        }
    }
    static const float kSteps[3] = { 0.0f, kShadeMiddle, 1.0f };
    static const float kShows[3] = { 1.0f, ShadeLeft(kShadeMiddle), 0.0f };
    for (const Touch& touch : m_Touches)
    {
        uint32_t first[2];
        for (int e = 0; e < 2; ++e)
        {
            Meet& meet = meets[keyOf(touch.ends[e])];
            if (!meet.made)
            {
                meet.made = true;
                meet.first = static_cast<uint32_t>(m_Corners.size());
                const float reach = touch.wide / std::max(meet.least, kShadeSharpest);
                for (int step = 0; step < 3; ++step)
                {
                    Deki::Vector3 place = touch.ends[e] + meet.out * (reach * kSteps[step]);
                    place.y = m_Terrain.HeightAt(place.x, place.z) + kShadeLift;
                    Deki3D::VertexPNTCD made{};
                    made.position = inMesh ? inMesh(context, place) : place;
                    made.normal = Deki::Vector3(0.0f, 1.0f, 0.0f);
                    made.color = static_cast<uint32_t>(std::lround(kShows[step] * 255.0f)) << 24;
                    m_Corners.push_back(made);
                }
            }
            first[e] = meet.first;
        }
        for (uint32_t step = 0; step < 2; ++step)
        {
            const uint32_t a = first[0] + step, b = first[1] + step;
            m_Shade.insert(m_Shade.end(), { a, b, b + 1, a, b + 1, a + 1 });
        }
    }
    m_Touches.clear();
}

DekiTerrain::TerrainComponent* TerrainOf(const Deki::Object* owner)
{
    using DekiTerrain::TerrainComponent;
    if (!owner)
    {
        return nullptr;
    }
    for (Deki::Object* parent = owner->GetParent(); parent; parent = parent->GetParent())
    {
        if (TerrainComponent* found = parent->GetComponent<TerrainComponent>())
        {
            return found;
        }
    }
    const Deki::Scene* scene = owner->GetOwnerScene();
    if (!scene)
    {
        return nullptr;
    }
    const auto find = [](const auto& self, Deki::Object* object) -> TerrainComponent*
    {
        if (TerrainComponent* found = object->GetComponent<TerrainComponent>())
        {
            return found;
        }
        for (Deki::Object* child : object->GetChildren())
        {
            if (TerrainComponent* found = self(self, child))
            {
                return found;
            }
        }
        return nullptr;
    };
    for (Deki::Object* root : scene->GetObjects())
    {
        if (TerrainComponent* found = find(find, root))
        {
            return found;
        }
    }
    return nullptr;
}

}  // namespace DekiPlacement
