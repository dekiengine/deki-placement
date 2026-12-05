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

void GroundFeet::Add(const FootCorner triangle[3], float reach)
{
    if (reach <= 0.0f)
    {
        return;
    }
    const FootPieces pieces = CutFoot(triangle, reach);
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
