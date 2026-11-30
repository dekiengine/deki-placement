#pragma once

#include "DekiScatterAPI.h"
#include "ScatterAsset.h"

#include "deki-3d/Mesh3D.h"
#include "deki-3d/MeshAsset.h"
#include "deki-3d/MeshSourceComponent.h"

#include <deki/Vector.h>
#include <deki/assets/AssetRef.h>
#include <deki/providers/Buffer.h>
#include <deki/reflection/Property.h>

#include <cstdint>
#include <vector>

namespace DekiScatter
{

/// Draws models scattered over the ground: rocks, trees, fences, whatever
/// was painted with the Objects brush of a Terrain. Put it on an object with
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
DEKI_DISPLAY_NAME("Scatter")
DEKI_DESCRIPTION("Draws models scattered over the ground, painted with the Objects brush of a Terrain. Put it on an "
                 "object with a Mesh, a child of the Terrain's object.")
class DEKI_SCATTER_API ScatterComponent : public Deki3D::MeshSourceComponent
{
public:
    ScatterComponent();
    ~ScatterComponent() override;

    DEKI_TOOLTIP("The objects: a .scatter file, painted with the Objects brush of the Terrain.")
    DEKI_EXPORT
    Deki::AssetRef<ScatterAsset> scatter;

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

    const Deki3D::Mesh3D* ProvideMesh() override;
    const Deki3D::Mesh3D* ProvideMeshSeen(const Deki3D::MeshView& view, float pixelsAcross) override;
    const Deki3D::Material3D* ProvideMaterials(uint16_t& outCount) override;

    /// How many objects are made, and the triangles the last view drew.
    uint32_t ObjectCount() const { return m_ObjectCount; }
    uint32_t DrawnTriangles() const;

#ifdef DEKI_EDITOR
    /// While a brush works: draws `live` (the editor's, kept alive by it) in
    /// place of the asset, and again whenever it changes. Null goes back to
    /// the asset.
    void ShowEditing(const ScatterAsset* live);
#endif

private:
    // The whole model, then its cheaper levels.
    static constexpr int kLevels = 1 + kCheaperLevels;

    // One draw: a square's objects of one kind, in one of the model's
    // materials, at each level.
    struct Batch
    {
        uint32_t first[kLevels] = {};
        uint32_t count[kLevels] = {};
        uint16_t material = 0;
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
    bool Build(const ScatterAsset& asset);
    const ScatterAsset* Asset();

    const ScatterAsset* m_Editing = nullptr;
    // Each kind's model, kept loaded.
    std::vector<Deki::AssetRef<Deki3D::MeshAsset>> m_Models;
    uint64_t m_MadeOf = 0;  // what the mesh was made from; 0 for nothing
    uint32_t m_ObjectCount = 0;

    Deki3D::Mesh3D m_Mesh;
    Deki3D::Mesh3D m_SeenMesh;
    Deki::Buffer<Deki3D::VertexPNTC> m_Vertices;
    Deki::Buffer<uint32_t> m_Indices;
    std::vector<Deki3D::Material3D> m_Materials;
    std::vector<Square> m_Squares;
    std::vector<Batch> m_Batches;
    std::vector<Deki3D::Submesh3D> m_All;   // every batch, whole
    std::vector<Deki3D::Submesh3D> m_Seen;  // what the last view draws
    std::vector<Near> m_Near;               // its squares, kept for their storage
};

}  // namespace DekiScatter
