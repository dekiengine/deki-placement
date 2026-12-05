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

/// The edge where a cut triangle meets the ground, in the Terrain's own
/// space, and the way `out` from it along the ground, away from the model,
/// a unit long: the way the triangle faces by its corners' normals, turned
/// flat. False for a triangle that does not cross the ground.
DEKI_PLACEMENT_API bool TouchOf(const FootCorner triangle[3], const FootPieces& pieces, Deki::Vector3 ends[2],
                                Deki::Vector3& out);

/// The shade where a model meets the ground (GroundFeet::LayShade): how
/// dark it is there, 1 for black; how far out over the ground it reaches,
/// as a share of how far the ground reaches up the model; where its middle
/// ring is, of the way out, and how much of it is left there, so it falls
/// off fast and ends softly; and how far over the ground it lies, in the
/// Terrain's units, so the ground does not cut through it.
constexpr float kShade = 0.4f;
constexpr float kShadeWide = 6.0f;
constexpr float kShadeMiddle = 0.35f;
constexpr float kShadeAtMiddle = 0.42f;
constexpr float kShadeLift = 0.015f;

/// How far up the model its shade climbs, as a share of how far the ground
/// reaches up it: the crease is dark on both sides. In one band, fading
/// between its corners: a corner of shade costs a small GPU as much as a
/// corner of the model, so the band is not cut again at its middle. And how
/// much of the ground's shade the model gets at the ground: its underside
/// there is dark already, and all of it drew a black line round the foot.
constexpr float kShadeUp = 2.0f;
constexpr float kShadeOnModel = 0.6f;

/// How much of the shade is left `along` its way, 0 where the model meets
/// the ground and 1 where the shade ends: most of it goes early, and it
/// ends softly (kShadeMiddle, kShadeAtMiddle).
DEKI_PLACEMENT_API float ShadeLeft(float along);

/// What of a triangle lies from `low` to `high` over the ground, flat and
/// with its corners in order round it, into `out`; how many corners that
/// is, under 3 for nothing.
DEKI_PLACEMENT_API int CutBand(const FootCorner triangle[3], float low, float high, FootCorner out[kMostFootCorners]);

/// The least a shade's corner counts as facing the edges that meet in it:
/// round a sharper point of a model it would reach out far.
constexpr float kShadeSharpest = 0.5f;

/// The material a foot's shade is drawn with: dark, as much of it showing
/// as each corner's alpha says, laid over the ground as a coat is. No
/// texture and no light: it costs a GPU next to nothing.
DEKI_PLACEMENT_API Deki3D::Material3D FootShade();

/// Where a place in the Terrain's own space is in the mesh the feet are
/// drawn in.
using PlaceInMesh = Deki::Vector3 (*)(const void* context, const Deki::Vector3& place);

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
///
/// And the shade where they meet the ground, the soft dark of a crease
/// that little light gets into (ambient occlusion), drawn with FootShade:
/// the model's triangles again from the ground up, dark at the ground and
/// fading out up the model, and a ring on the ground round each foot, dark
/// at the model and fading out (LayShade). Without it a model's dark side
/// ends on bright ground and seems to float.
class DEKI_PLACEMENT_API GroundFeet
{
public:
    explicit GroundFeet(DekiTerrain::TerrainComponent& terrain);

    /// Adds what of a triangle is within `reach` of the ground, in the
    /// Terrain's units; nothing of one above it or deep under it.
    void Add(const FootCorner triangle[3], float reach);

    /// Lays the shade's ring on the ground round what was added: out from
    /// every edge where a triangle meets the ground, kShadeWide of the
    /// ground's reach up it, its corners after the feet's. Where edges meet
    /// they share a corner, so the ring has no gaps round a model's corners.
    /// `inMesh` for feet drawn in a space that is not the Terrain's own.
    /// Once, after the last Add.
    void LayShade(PlaceInMesh inMesh = nullptr, const void* context = nullptr);

    const std::vector<Deki3D::VertexPNTCD>& Corners() const { return m_Corners; }
    /// Three to a triangle, into Corners.
    const std::vector<uint32_t>& Indices() const { return m_Indices; }
    /// The shade's, three to a triangle, into Corners: up the model, then
    /// the ring. Drawn with FootShade.
    const std::vector<uint32_t>& Shade() const { return m_Shade; }

private:
    uint32_t Corner(const FootCorner& corner, float reach);
    uint32_t ShadeCorner(const FootCorner& corner, float up);

    // An edge where a triangle meets the ground.
    struct Touch
    {
        Deki::Vector3 ends[2];  // in the Terrain's own space
        Deki::Vector3 out;      // away from the model along the ground, a unit long
        float wide = 0.0f;      // how far out its shade reaches
    };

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
    std::vector<uint32_t> m_Shade;
    std::vector<Touch> m_Touches;
    std::unordered_map<Key, uint32_t, KeyHash> m_Known;
    std::unordered_map<Key, uint32_t, KeyHash> m_KnownShade;
};

}  // namespace DekiPlacement
