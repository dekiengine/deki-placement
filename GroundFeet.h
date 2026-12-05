#pragma once

#include "DekiPlacementAPI.h"

#include "deki-3d/Mesh3D.h"

#include <deki/Vector.h>

#include <cstdint>
#include <unordered_map>
#include <vector>

namespace Deki
{
class Object;
}

namespace DekiTerrain
{
class TerrainComponent;
}

namespace DekiPlacement
{

/// The Terrain `owner` stands on: a parent's, else the scene's first. Null
/// in a scene without one.
DEKI_PLACEMENT_API DekiTerrain::TerrainComponent* TerrainOf(const Deki::Object* owner);

/// How much of the ground shows on a model `above` it, where the ground
/// reaches `height` up the model: all of it at the ground and under it, none
/// from `height` on. The ground's shader draws the edge about half way up,
/// sharper than this (deki-terrain's terrain.shader).
DEKI_PLACEMENT_API float GroundShare(float above, float height);

/// A corner of a model's triangle that may stand in the ground.
struct FootCorner
{
    Deki::Vector3 position;  // in the space of the mesh it is drawn in
    Deki::Vector3 normal;
    Deki::Vector3 place;  // where that is in the Terrain's own space
    float above = 0.0f;   // how far over the ground there, in the Terrain's units
};

/// The most corners a piece of a cut triangle has.
constexpr int kMostFootCorners = 8;

/// How far under the ground a foot is kept, as a share of how far the ground
/// reaches over it: deeper, the ground itself hides it.
constexpr float kFootUnder = 0.25f;

/// What of a triangle is near the ground: the piece under the ground, then
/// the piece over it, each flat and with its corners in order round it.
struct FootPieces
{
    FootCorner corners[2][kMostFootCorners];
    int counts[2] = { 0, 0 };  // under 3 for no piece
};

/// Cuts a triangle where the ground's `reach` over it ends, a little way
/// under the ground (kFootUnder), and along the ground between them. A
/// corner made on an edge is made from the lower corner up, so two triangles
/// that share the edge make the same one.
DEKI_PLACEMENT_API FootPieces CutFoot(const FootCorner triangle[3], float reach);

/// The feet of models that stand in a Terrain: what of their triangles is
/// near the ground, as corners and triangles to draw a second time, over
/// the models, with the Terrain's GroundCoat material. The ground's own
/// layers then lie on each foot as they do on the ground round it, folded
/// up the model from where it meets the ground, and fade out up it: it
/// grows out of the ground instead of ending in a line. A corner keeps
/// the model's normal, so the foot is lit as the model is.
///
/// A triangle is cut where the ground's reach ends, a little way under the
/// ground, where it is hidden, and along the ground, so all of the ground
/// shows from there down whatever corners the model has (CutFoot). Corners
/// that triangles share are kept once.
class DEKI_PLACEMENT_API GroundFeet
{
public:
    explicit GroundFeet(DekiTerrain::TerrainComponent& terrain);

    /// Adds what of a triangle is within `reach` of the ground, in the
    /// Terrain's units; nothing of one above it or deep under it.
    void Add(const FootCorner triangle[3], float reach);

    const std::vector<Deki3D::VertexPNTCD>& Corners() const { return m_Corners; }
    /// Three to a triangle, into Corners.
    const std::vector<uint32_t>& Indices() const { return m_Indices; }

private:
    uint32_t Corner(const FootCorner& corner, float reach);

    struct Key
    {
        float at[6];  // position and normal
        bool operator==(const Key& other) const;
    };
    struct KeyHash
    {
        size_t operator()(const Key& key) const;
    };

    DekiTerrain::TerrainComponent& m_Terrain;
    std::vector<Deki3D::VertexPNTCD> m_Corners;
    std::vector<uint32_t> m_Indices;
    std::unordered_map<Key, uint32_t, KeyHash> m_Known;
};

}  // namespace DekiPlacement
