#pragma once

#include "DekiPlacementAPI.h"
#include "PlacementAsset.h"

#include "deki-3d/Mesh3D.h"
#include "deki-3d/MeshAsset.h"
#include "deki-3d/MeshSourceComponent.h"
#include "deki-impostors/ImpostorAsset.h"
#include "deki-rendering/ShaderAsset.h"

#include <deki/Vector.h>
#include <deki/assets/AssetRef.h>
#include <deki/providers/Buffer.h>
#include <deki/reflection/Property.h>

#include <cstdint>
#include <utility>
#include <vector>

namespace DekiPlacement
{

/// Draws models placed over the ground: rocks, trees, fences, whatever
/// was laid with the Place brush of a Terrain. Put it on an object with
/// a Mesh, a child of the Terrain's object and unmoved, so its places are
/// the ground's.
///
/// The objects are made once into one mesh, in batches a square of ground
/// and a material each: a batch is one draw whatever it holds. A square out
/// of sight is not drawn; one that is, is drawn whole, with fewer triangles
/// or not at all by how large its objects are on the screen. They are plain
/// meshes with their models' materials, so they take the scene's light,
/// shadows, weather and haze and show in water's mirror image.
///
/// Each object costs its model's corners again in memory, 36 bytes a corner,
/// and its triangles' indices: a thousand rocks of 200 corners are 7 MB.
DEKI_CATEGORY("3D")
DEKI_DISPLAY_NAME("Placement")
DEKI_FORMER_NAME("DekiScatter::ScatterComponent")
DEKI_DESCRIPTION("Draws models placed on the ground with the Place brush of a Terrain. Put it on an "
                 "object with a Mesh, a child of the Terrain's object.")
class DEKI_PLACEMENT_API PlacementComponent : public Deki3D::MeshSourceComponent
{
public:
    PlacementComponent();
    ~PlacementComponent() override;

    DEKI_TOOLTIP("The objects: a .placement file, laid with the Place brush of the Terrain.")
    DEKI_EXPORT
    DEKI_RENAMED_FROM("scatter")
    Deki::AssetRef<PlacementAsset> placement;

    DEKI_TOOLTIP("How far, in pixels on the screen, an object's outline may stray from its whole model. Each "
                 "object is drawn as cheaply as this allows at its distance, so a change of level does not show. "
                 "Higher draws fewer triangles.")
    DEKI_SLIDER(0.25, 16.0)
    DEKI_EXPORT
    float pixelError = 1.0f;

    DEKI_TOOLTIP("An object whose kind has a far model or impostor draws it once it is shorter than this many pixels on the "
                 "screen. Higher draws far models nearer, for fewer triangles; 0 never draws them.")
    DEKI_SLIDER(0, 256)
    DEKI_EXPORT
    float farFrom = 70.0f;

    DEKI_TOOLTIP("The farthest any object is drawn, in metres.")
    DEKI_UNIT(Distance)
    DEKI_RANGE(1, 100000)
    DEKI_EXPORT
    float distance = 600.0f;

    DEKI_TOOLTIP("Objects are drawn while they are at least this many pixels tall on the screen, so small ones go "
                 "first with distance and a small screen draws fewer than a large one.")
    DEKI_SLIDER(0, 64)
    DEKI_EXPORT
    float smallest = 6.0f;

    DEKI_TOOLTIP("How hard the wind sways the objects, 0 to 1: their tops bend the way it blows, more in gusts that "
                 "roll across the ground, and their feet stay put. For trees and tall plants; 0 for rocks. Drawn "
                 "by the Sway Shader on the GPU.")
    DEKI_SLIDER(0, 1)
    DEKI_EXPORT
    float wind = 0.0f;

    DEKI_TOOLTIP("Which way the wind blows, in degrees round the vertical axis from +X, in a scene without a Sky: "
                 "with one, the objects bend with its wind, the way the clouds go.")
    DEKI_RANGE(-180, 180)
    DEKI_VISIBLE_WHEN(wind, 1)
    DEKI_EXPORT
    float windDirection = 34.0f;

    DEKI_TOOLTIP("The shader that sways the objects while Wind is over 0: this package's shaders/sway.shader, or "
                 "your own copy.")
    DEKI_EXPORT
    Deki::AssetRef<DekiRendering::ShaderAsset> swayShader;

    DEKI_TOOLTIP("The shader that draws the kinds' Far Impostors: deki-impostors' impostor.shader, or your own "
                 "copy.")
    DEKI_EXPORT
    Deki::AssetRef<DekiRendering::ShaderAsset> impostorShader;

    DEKI_TOOLTIP("The objects show in the water's reflection (the scene's mirror image). Off spares a small GPU "
                 "drawing them a second time: the water then reflects the ground and the sky without them.")
    DEKI_EXPORT
    bool reflected = true;

    const Deki3D::Mesh3D* ProvideMesh() override;
    const Deki3D::Mesh3D* ProvideMeshSeen(const Deki3D::MeshView& view, float pixelsAcross) override;
    /// The feet of the blended kinds' objects near the eye, drawn over them
    /// as the ground they stand in.
    const Deki3D::Mesh3D* ProvideLaidOver(const Deki3D::MeshView& view, float pixelsAcross,
                                          const Deki3D::Material3D*& outMaterials, uint16_t& outCount) override;
    const Deki3D::Material3D* ProvideMaterials(uint16_t& outCount) override;

    /// How many objects are made, and the triangles the last view drew.
    uint32_t ObjectCount() const { return m_ObjectCount; }
    uint32_t DrawnTriangles() const;

#ifdef DEKI_EDITOR
    /// While a brush works: draws `live` (the editor's, kept alive by it) in
    /// place of the asset, and again whenever it changes. Null goes back to
    /// the asset.
    void ShowEditing(const PlacementAsset* live);
#endif

private:
    // The whole model, then its cheaper levels, then its far model.
    static constexpr int kFarLevel = 1 + kCheaperLevels;
    static constexpr int kLevels = kFarLevel + 1;

    // One draw: a square's objects of one kind, in one of the model's
    // materials, at each level.
    struct Batch
    {
        uint32_t first[kLevels] = {};
        uint32_t count[kLevels] = {};
        uint16_t material = 0;
        // How tall its tallest object is: a batch smaller on the screen than
        // Smallest is left out, though its square is drawn.
        float tallest = 0.0f;
        // A far model's or impostor's: drawn far off only, with the other
        // far squares' of its material (StandIn).
        bool standIn = false;
    };

    // The feet of a square's objects of one blended kind
    // (PlacementKind::blend), in the feet's own mesh.
    struct Feet
    {
        uint32_t first = 0;  // in m_FootIndices
        uint32_t count = 0;
        // Their shade's ring on the ground (GroundFeet::LayShade), after
        // every run's feet in m_FootIndices.
        uint32_t ringFirst = 0;
        uint32_t ringCount = 0;
        uint32_t square = 0;
        float reach = 0.0f;  // how far up its objects the ground reaches, at most
    };

    // A square's far models and impostors in one material: their indices
    // again, laid material by material and square by square, so the far
    // squares in view that follow each other draw as one.
    struct StandIn
    {
        uint32_t first = 0;
        uint32_t count = 0;
    };

    // A square of ground: its batches, the box round its objects, and how
    // tall its tallest is.
    struct Square
    {
        Deki::Vector3 low;
        Deki::Vector3 high;
        uint32_t firstBatch = 0;
        uint32_t batchCount = 0;
        float tallest = 0.0f;
        // The most any of its objects' cheaper levels strays, in metres, a
        // level each, and whether any of its kinds has a far model.
        float error[kCheaperLevels] = {};
        bool hasFar = false;
    };

    // A square a view draws: how far it is and at which level.
    struct Near
    {
        float away;
        uint32_t square;
        int level;
    };

    /// Makes the objects again when what they are made from has changed.
    /// False while there are none.
    bool Refresh();
    bool Build(const PlacementAsset& asset);
    /// Sets the Mesh beside it to sway the objects as Wind says, or not.
    void SetUpMesh();
    const PlacementAsset* Asset();
    /// The impostor shader, where this build draws cards (on a GPU).
    const DekiRendering::ShaderAsset* CardShader();
    /// `kind`'s far impostor, loaded, where `shader` draws it.
    const DekiImpostors::ImpostorAsset* FarImpostor(uint32_t kind, const DekiRendering::ShaderAsset* shader);

    const PlacementAsset* m_Editing = nullptr;
    // Each kind's model, kept loaded.
    std::vector<Deki::AssetRef<Deki3D::MeshAsset>> m_Models;
    // And each kind's far and mid models and far impostor, where it has them.
    std::vector<Deki::AssetRef<Deki3D::MeshAsset>> m_FarModels;
    std::vector<Deki::AssetRef<Deki3D::MeshAsset>> m_MidModels;
    std::vector<Deki::AssetRef<DekiImpostors::ImpostorAsset>> m_FarImpostors;
    uint64_t m_MadeOf = 0;  // what the mesh was made from; 0 for nothing
    uint32_t m_ObjectCount = 0;

    Deki3D::Mesh3D m_Mesh;
    Deki3D::Mesh3D m_SeenMesh;
    Deki::Buffer<Deki3D::VertexPNTC> m_Vertices;
    // The blended kinds' feet: a mesh of their own, laid over the objects
    // with the Terrain's GroundCoat (ProvideLaidOver). Their corners carry
    // the ground's layers, which the objects' own have no room for.
    Deki3D::Mesh3D m_FootMesh;
    Deki::Buffer<Deki3D::VertexPNTCD> m_FootVertices;
    Deki::Buffer<uint32_t> m_FootIndices;
    std::vector<Feet> m_Feet;                   // square after square
    // What the last view draws of them: the feet as the ground, then
    // their shade's rings.
    std::vector<Deki3D::Submesh3D> m_FeetSeen;
    std::vector<Deki3D::Submesh3D> m_RingsSeen;
    // The ground's material, as the Terrain gave it last, and the shade's.
    Deki3D::Material3D m_FootMaterials[2];
    Deki::Buffer<uint32_t> m_Indices;
    std::vector<Deki3D::Material3D> m_Materials;
    std::vector<Square> m_Squares;
    // The materials of the kinds' whole models, where they lie in
    // m_Materials (first, count): the ones Wind sways.
    std::vector<std::pair<uint16_t, uint16_t>> m_Swaying;
    std::vector<Batch> m_Batches;
    std::vector<Deki3D::Submesh3D> m_All;      // every batch, whole
    std::vector<Deki3D::Submesh3D> m_Seen;     // what the last view draws
    std::vector<uint16_t> m_StandInMaterials;  // the materials far models and impostors draw in
    std::vector<StandIn> m_StandIns;           // a square each, material after material
    std::vector<uint32_t> m_FarSeen;           // the squares the last view draws far off
    std::vector<Near> m_Near;                  // its squares, kept for their storage
};

}  // namespace DekiPlacement
