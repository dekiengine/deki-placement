#pragma once

#include "DekiPlacementAPI.h"

#include "deki-3d/Mesh3D.h"
#include "deki-3d/MeshLaidOverComponent.h"

#include <deki/providers/Buffer.h>
#include <deki/reflection/Property.h>

#include <cstdint>
#include <vector>

namespace DekiTerrain
{
class TerrainComponent;
}

namespace DekiPlacement
{

/// Draws the foot of the model the Mesh on the same object draws as the
/// ground it stands in: the ground's own layers lie on it as they do on the
/// ground round it, laid on from above, and fade out a little way up. A
/// cabin, a well or a lone rock then grows out of the grass or the sand
/// under it instead of ending in a line. The ground is the scene's Terrain
/// (a parent's first).
///
/// The foot is the model's triangles near the ground, cut out once, when
/// the scene loads and again when the model, its place or the ground
/// changes, and drawn over the model with the Terrain's own material
/// (deki-terrain's TerrainComponent::GroundCoat), so it is the ground's
/// layers, light and shader whatever the Terrain's are. The model itself is
/// drawn as ever. A GPU draws the foot's pixels a second time, as the
/// ground's; far off, where the foot is a pixel or two high, it is left
/// out. Without a GPU there is no foot.
///
/// For a model or a primitive; a model's parts with holes or laid over what
/// is behind them have no foot. Models laid with the Place brush have Blend
/// on their kind for the same.
DEKI_CATEGORY("3D")
DEKI_DISPLAY_NAME("Ground Blend")
DEKI_DESCRIPTION("Draws the foot of the Mesh on the same object as the Terrain it stands in, so it grows out of the "
                 "ground.")
class DEKI_PLACEMENT_API GroundBlendComponent : public Deki3D::MeshLaidOverComponent
{
public:
    GroundBlendComponent();
    ~GroundBlendComponent() override;

    DEKI_TOOLTIP("How high up the model the ground reaches, in metres above the ground under each part. Its edge "
                 "is drawn about half way up, broken up by the ground's own texture.")
    DEKI_UNIT(Distance)
    DEKI_RANGE(0, 10)
    DEKI_EXPORT
    float height = 0.25f;

    const Deki3D::Mesh3D* ProvideLaidOver(const Deki3D::MeshView& view, float pixelsAcross,
                                          const Deki3D::Material3D*& outMaterials, uint16_t& outCount) override;

private:
    /// A foot this many pixels high or fewer is not drawn.
    static constexpr float kFewestPixels = 2.0f;

    /// Cuts the foot out again when what it was made from has changed.
    /// False while there is none.
    bool Refresh(const Deki3D::Mesh3D& model, const Deki3D::Material3D* materials, uint16_t materialCount,
                 DekiTerrain::TerrainComponent* terrain);
    bool CutFoot(const Deki3D::Mesh3D& model, const Deki3D::Material3D* materials, uint16_t materialCount,
                 DekiTerrain::TerrainComponent& terrain);

    uint64_t m_MadeOf = 0;  // what the foot was made from; 0 for nothing
    bool m_Made = false;
    float m_FootShare = 0.0f;  // the foot's height over the model's size
    Deki3D::Mesh3D m_Mesh;     // the foot, in the model's space
    // The foot as the ground, then its shade's ring on the ground
    // (GroundFeet).
    Deki3D::Submesh3D m_Parts[2];
    Deki::Buffer<Deki3D::VertexPNTCD> m_Vertices;
    Deki::Buffer<uint8_t> m_Indices;  // 16-bit while the corners fit
    // The ground's material, as the Terrain gave it last, and the shade's.
    Deki3D::Material3D m_Materials[2];
};

}  // namespace DekiPlacement
