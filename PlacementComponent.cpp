#include "PlacementComponent.h"

#include "GroundFeet.h"
#include "deki-3d/Mesh3DBackend.h"  // NextRevision
#include "deki-3d/MeshComponent.h"
#include "deki-impostors/ImpostorCards.h"
#include "deki-terrain/TerrainComponent.h"

#include <deki/Object.h>
#include <deki/Scene.h>
#include <deki/Time.h>
#include <deki/profiling/Profiler.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>

namespace DekiPlacement
{

namespace
{

// A mid model is made to keep the whole model's outline: taken as straying
// this share of the model's height.
constexpr float kMidError = 0.01f;
// How far an object's top sways at full Wind and full gust, in metres, for
// every 10 metres of its height.
constexpr float kSwayPerTen = 0.35f;
// A square of objects is about this long a side, in the object's units: the
// Terrain's squares cut into whole pieces no longer than it. Shorter squares
// are more draws; longer ones draw far objects as finely as near ones.
constexpr float kSquareLength = 40.0f;
constexpr int kMostSquares = 128;

uint64_t PlacementMixed(uint64_t hash, const void* data, size_t bytes)
{
    const uint8_t* at = static_cast<const uint8_t*>(data);
    for (size_t i = 0; i < bytes; ++i)
    {
        hash = (hash ^ at[i]) * 1099511628211ull;
    }
    return hash;
}

template <typename T>
uint64_t PlacementMixed(uint64_t hash, const T& value)
{
    return PlacementMixed(hash, &value, sizeof(value));
}

/// Whether `kind`'s cheaper level `level` is the level before it over again
/// for `submesh`: a model that got no cheaper there.
bool SameAsBefore(const PlacementAsset& asset, uint32_t kind, int level, uint32_t submesh)
{
    if (level == 0)
    {
        return false;
    }
    const PlacementRange& now = *asset.Range(kind, level, submesh);
    const PlacementRange& before = *asset.Range(kind, level - 1, submesh);
    return now.firstIndex == before.firstIndex && now.indexCount == before.indexCount;
}

// A kind as it is merged: its model and where its materials are in the
// placement's.
struct KindModel
{
    const Deki3D::Mesh3D* mesh = nullptr;
    uint16_t firstMaterial = 0;
    bool cheaper = false;  // its cheaper levels are there and fit the model
    float height = 0.0f;
    // How far each cheaper level (or the mid model in their place) strays
    // from the whole model, in its units; 0 for a level that is the whole.
    float error[kCheaperLevels] = {};
    // Its far and mid models, or null, and where their materials are.
    const Deki3D::Mesh3D* far = nullptr;
    uint16_t farFirstMaterial = 0;
    const Deki3D::Mesh3D* mid = nullptr;
    uint16_t midFirstMaterial = 0;
    // Its far impostor, or null, and its cards' material: drawn far off in
    // place of the far model.
    const DekiImpostors::ImpostorAsset* cards = nullptr;
    uint16_t cardMaterial = 0;
    // Its foot is drawn as the ground (PlacementKind::blend).
    bool blended = false;
};

/// Feet the ground reaches fewer pixels up than this are not drawn.
constexpr float kFewestFootPixels = 2.0f;

/// Nor their shade under this many: it is as many corners as the feet, and
/// faint from afar, so only the squares round the eye have it.
constexpr float kFewestShadePixels = 4.0f;

/// Whether this build draws impostor cards: their shader runs on a GPU.
constexpr bool kDrawsCards =
#ifdef DEKI_CAPABILITY_OPENGL
    true;
#else
    false;
#endif

/// Whether the box from `low` to `high` is all off one side of the view.
bool OutOfView(const Deki::Mat4& m, const Deki::Vector3& low, const Deki::Vector3& high)
{
    int off[5] = {};
    for (int corner = 0; corner < 8; ++corner)
    {
        const Deki::Vector3 p((corner & 1) ? high.x : low.x, (corner & 2) ? high.y : low.y,
                              (corner & 4) ? high.z : low.z);
        const float x = m.m[0][0] * p.x + m.m[1][0] * p.y + m.m[2][0] * p.z + m.m[3][0];
        const float y = m.m[0][1] * p.x + m.m[1][1] * p.y + m.m[2][1] * p.z + m.m[3][1];
        const float w = m.m[0][3] * p.x + m.m[1][3] * p.y + m.m[2][3] * p.z + m.m[3][3];
        off[0] += x < -w;
        off[1] += x > w;
        off[2] += y < -w;
        off[3] += y > w;
        off[4] += w <= 0.0f;
    }
    return off[0] == 8 || off[1] == 8 || off[2] == 8 || off[3] == 8 || off[4] == 8;
}

}  // namespace

PlacementComponent::PlacementComponent()
{
    // This package's sway.shader (its GUID comes from its path in the package).
    swayShader.guid = "f348b78b-9bf4-a16b-083d-ac6142d89f37";
    impostorShader.guid = DekiImpostors::kCardShaderGuid;
    m_Mesh.layout = Deki3D::LayoutPNTC();
    m_Mesh.indexBytes = 4;
}

PlacementComponent::~PlacementComponent() = default;

#ifdef DEKI_EDITOR
void PlacementComponent::ShowEditing(const PlacementAsset* live)
{
    m_Editing = live;
    m_MadeOf = 0;
}
#endif

const DekiRendering::ShaderAsset* PlacementComponent::CardShader()
{
    return kDrawsCards && impostorShader.HasGuid() ? impostorShader.Get() : nullptr;
}

const DekiImpostors::ImpostorAsset* PlacementComponent::FarImpostor(uint32_t kind, const DekiRendering::ShaderAsset* shader)
{
    if (!shader || kind >= m_FarImpostors.size() || !m_FarImpostors[kind].HasGuid())
    {
        return nullptr;
    }
    const DekiImpostors::ImpostorAsset* cards = m_FarImpostors[kind].Get();
    return cards && cards->Valid() ? cards : nullptr;
}

const PlacementAsset* PlacementComponent::Asset()
{
    if (m_Editing)
    {
        return m_Editing;
    }
    return placement.HasGuid() ? placement.Get() : nullptr;
}

bool PlacementComponent::Refresh()
{
    const PlacementAsset* asset = Asset();
    if (!asset || asset->PlacementCount() == 0)
    {
        m_MadeOf = 0;
        m_ObjectCount = 0;
        m_Mesh.vertexCount = 0;
        return false;
    }
    // The models, by their GUIDs.
    if (m_Models.size() != asset->KindCount() || m_FarModels.size() != asset->KindCount() ||
        m_MidModels.size() != asset->KindCount() || m_FarImpostors.size() != asset->KindCount())
    {
        m_Models.assign(asset->KindCount(), {});
        m_FarModels.assign(asset->KindCount(), {});
        m_MidModels.assign(asset->KindCount(), {});
        m_FarImpostors.assign(asset->KindCount(), {});
    }
    const DekiRendering::ShaderAsset* cardShader = CardShader();
    DekiTerrain::TerrainComponent* terrain = TerrainOf(GetOwner());
    uint64_t made = 14695981039346656037ull;
    made = PlacementMixed(made, asset);
    made = PlacementMixed(made, asset->Revision());
    made = PlacementMixed(made, terrain);
    made = PlacementMixed(made, terrain ? terrain->Revision() : 0u);
    made = PlacementMixed(made, cardShader);
    for (uint32_t k = 0; k < asset->KindCount(); ++k)
    {
        if (m_Models[k].guid != asset->Kind(k).model)
        {
            m_Models[k] = {};
            m_Models[k].guid = asset->Kind(k).model;
        }
        const Deki3D::MeshAsset* model = m_Models[k].HasGuid() ? m_Models[k].Get() : nullptr;
        model = model && model->Valid() ? model : nullptr;
        made = PlacementMixed(made, model);
        made = PlacementMixed(made, model ? model->View().revision : 0u);
        if (m_FarModels[k].guid != asset->Kind(k).farModel)
        {
            m_FarModels[k] = {};
            m_FarModels[k].guid = asset->Kind(k).farModel;
        }
        const Deki3D::MeshAsset* far = m_FarModels[k].HasGuid() ? m_FarModels[k].Get() : nullptr;
        far = far && far->Valid() ? far : nullptr;
        made = PlacementMixed(made, far);
        made = PlacementMixed(made, far ? far->View().revision : 0u);
        if (m_MidModels[k].guid != asset->Kind(k).midModel)
        {
            m_MidModels[k] = {};
            m_MidModels[k].guid = asset->Kind(k).midModel;
        }
        const Deki3D::MeshAsset* mid = m_MidModels[k].HasGuid() ? m_MidModels[k].Get() : nullptr;
        mid = mid && mid->Valid() ? mid : nullptr;
        made = PlacementMixed(made, mid);
        made = PlacementMixed(made, mid ? mid->View().revision : 0u);
        if (m_FarImpostors[k].guid != asset->Kind(k).farImpostor)
        {
            m_FarImpostors[k] = {};
            m_FarImpostors[k].guid = asset->Kind(k).farImpostor;
        }
        const DekiImpostors::ImpostorAsset* cards = FarImpostor(k, cardShader);
        made = PlacementMixed(made, cards);
        made = PlacementMixed(made, cards ? cards->Pictures().revision : 0u);
    }
    if (made == m_MadeOf)
    {
        return m_Mesh.vertexCount > 0;
    }
    m_MadeOf = made;
    if (!Build(*asset))
    {
        m_ObjectCount = 0;
        m_Mesh.vertexCount = 0;
        return false;
    }
    return true;
}

bool PlacementComponent::Build(const PlacementAsset& asset)
{
    DEKI_PROFILE_SCOPE_C("rendering", "Placement objects made");
    DekiTerrain::TerrainComponent* terrain = TerrainOf(GetOwner());
    const PlacedObject* placements = asset.Placements();

    // The kinds' models and their materials, one table for all.
    std::vector<KindModel> kinds(asset.KindCount());
    m_Materials.clear();
    m_Swaying.clear();
    for (uint32_t k = 0; k < asset.KindCount(); ++k)
    {
        const Deki3D::MeshAsset* model = m_Models[k].HasGuid() ? m_Models[k].Get() : nullptr;
        if (!model || !model->Valid())
        {
            continue;
        }
        KindModel& kind = kinds[k];
        kind.mesh = &model->View();
        kind.firstMaterial = static_cast<uint16_t>(m_Materials.size());
        kind.height = kind.mesh->boundsMax.y - kind.mesh->boundsMin.y;
        m_Materials.insert(m_Materials.end(), model->Materials(), model->Materials() + model->MaterialCount());
        // A kind whose foot is drawn as the ground stands still: the ground
        // over its foot does not sway with it.
        kind.blended = terrain && asset.Kind(k).blend > 0.0f;
        if (!kind.blended)
        {
            m_Swaying.emplace_back(kind.firstMaterial, static_cast<uint16_t>(model->MaterialCount()));
        }
        // Far off: its impostor, where this build draws one, else its far model.
        const DekiRendering::ShaderAsset* cardShader = CardShader();
        const DekiImpostors::ImpostorAsset* cards = FarImpostor(k, cardShader);
        const Deki3D::MeshAsset* far = m_FarModels[k].HasGuid() ? m_FarModels[k].Get() : nullptr;
        if (cards)
        {
            kind.cards = cards;
            kind.cardMaterial = static_cast<uint16_t>(m_Materials.size());
            m_Materials.push_back(DekiImpostors::CardMaterial(*cards, cardShader, DekiImpostors::CardLook{}));
        }
        else if (far && far->Valid() && far->View().submeshCount > 0)
        {
            kind.far = &far->View();
            kind.farFirstMaterial = static_cast<uint16_t>(m_Materials.size());
            m_Materials.insert(m_Materials.end(), far->Materials(), far->Materials() + far->MaterialCount());
        }
        const Deki3D::MeshAsset* mid = m_MidModels[k].HasGuid() ? m_MidModels[k].Get() : nullptr;
        if (mid && mid->Valid() && mid->View().submeshCount > 0)
        {
            kind.mid = &mid->View();
            kind.midFirstMaterial = static_cast<uint16_t>(m_Materials.size());
            m_Materials.insert(m_Materials.end(), mid->Materials(), mid->Materials() + mid->MaterialCount());
        }
        // Its cheaper levels fit the model they were made from: a model
        // imported again since is drawn whole until the placement is baked again.
        kind.cheaper = asset.Kind(k).submeshCount == kind.mesh->submeshCount && kind.mesh->submeshCount > 0;
        for (int level = 0; kind.cheaper && level < kCheaperLevels; ++level)
        {
            for (uint32_t s = 0; kind.cheaper && s < kind.mesh->submeshCount; ++s)
            {
                const PlacementRange& range = *asset.Range(k, level, s);
                for (uint32_t i = 0; i < range.indexCount; ++i)
                {
                    if (asset.Indices()[range.firstIndex + i] >= kind.mesh->vertexCount)
                    {
                        kind.cheaper = false;
                        break;
                    }
                }
            }
        }
        for (int level = 0; level < kCheaperLevels; ++level)
        {
            kind.error[level] = kind.mid       ? kind.height * kMidError
                                : kind.cheaper ? asset.Kind(k).error[level]
                                               : 0.0f;
        }
    }

    // The squares: the Terrain's, each cut into whole pieces, so a square
    // of objects lies within one of ground; without a Terrain, over where
    // the objects are.
    int across = terrain ? terrain->SquaresAcross() : 0;
    float size = terrain ? terrain->Size() : 0.0f;
    if (across <= 0 || size <= 0.0f)
    {
        across = 1;
        float reach = 1.0f;
        for (uint32_t p = 0; p < asset.PlacementCount(); ++p)
        {
            reach = std::max({ reach, std::fabs(placements[p].x), std::fabs(placements[p].z) });
        }
        size = reach * 2.0f + 1.0f;
    }
    const int cut = std::max(1, static_cast<int>(std::ceil(size / static_cast<float>(across) / kSquareLength)));
    across = std::min(across * cut, kMostSquares);
    const auto squareOf = [&](const PlacedObject& p)
    {
        const auto along = [&](float v)
        { return std::clamp(static_cast<int>((v / size + 0.5f) * static_cast<float>(across)), 0, across - 1); };
        return along(p.z) * across + along(p.x);
    };

    // The objects in the order they are merged: square by square, kind by
    // kind. An object whose model is missing is left out.
    std::vector<uint32_t> order;
    order.reserve(asset.PlacementCount());
    for (uint32_t p = 0; p < asset.PlacementCount(); ++p)
    {
        if (kinds[placements[p].kind].mesh)
        {
            order.push_back(p);
        }
    }
    const auto key = [&](uint32_t p)
    { return static_cast<uint32_t>(squareOf(placements[p])) * static_cast<uint32_t>(kMaxKinds) + placements[p].kind; };
    std::sort(order.begin(), order.end(),
              [&](uint32_t a, uint32_t b)
              {
                  const uint32_t ka = key(a), kb = key(b);
                  return ka < kb || (ka == kb && a < b);
              });

    // How an object stands: where its model's origin is, and its own axes.
    struct Standing
    {
        Deki::Vector3 origin, right, up, forward;
    };
    const auto standingOf = [&](const PlacedObject& p, const KindModel& kind, const PlacementKind& sits)
    {
        Standing stands;
        const float ground = terrain ? terrain->HeightAt(p.x, p.z) : 0.0f;
        // Its own up: straight up, leant towards the ground's by Lean.
        stands.up = Deki::Vector3(0.0f, 1.0f, 0.0f);
        if (terrain && sits.lean > 0.0f)
        {
            const Deki::Vector3 normal = terrain->NormalAt(p.x, p.z);
            stands.up = (stands.up + (normal - stands.up) * std::min(sits.lean, 1.0f)).Normalized();
        }
        const float c = std::cos(p.turn), s = std::sin(p.turn);
        stands.right = Deki::Vector3(c, 0.0f, -s);
        stands.right = (stands.right - stands.up * stands.right.Dot(stands.up)).Normalized();
        stands.forward = stands.right.Cross(stands.up);
        stands.origin = Deki::Vector3(p.x, ground - sits.sink * p.size * kind.height, p.z);
        return stands;
    };

    // The feet of the blended kinds' objects, a run each (a square's objects
    // of one kind), in a mesh of their own. The ground reaches Blend of each
    // object's height up it.
    std::vector<GroundFeet> feet;
    m_Feet.clear();
    uint64_t footVertexCount = 0;
    uint64_t footIndexCount = 0;
    uint64_t ringIndexCount = 0;
    std::vector<FootCorner> footCorners;
    int footSquare = -1;  // the squares counted as the merge below makes them
    uint32_t footSquares = 0;
    for (size_t run = 0; run < order.size();)
    {
        const uint32_t runKey = key(order[run]);
        size_t end = run;
        while (end < order.size() && key(order[end]) == runKey)
        {
            ++end;
        }
        const uint32_t k = placements[order[run]].kind;
        const KindModel& kind = kinds[k];
        const Deki3D::Mesh3D& mesh = *kind.mesh;
        if (static_cast<int>(runKey / static_cast<uint32_t>(kMaxKinds)) != footSquare)
        {
            footSquare = static_cast<int>(runKey / static_cast<uint32_t>(kMaxKinds));
            ++footSquares;
        }
        if (kind.blended)
        {
            feet.emplace_back(*terrain);
            float furthest = 0.0f;
            footCorners.resize(mesh.vertexCount);
            for (size_t o = run; o < end; ++o)
            {
                const PlacedObject& p = placements[order[o]];
                const PlacementKind& sits = asset.Kind(k);
                const Standing stands = standingOf(p, kind, sits);
                const float reach = sits.blend * p.size * kind.height;
                furthest = std::max(furthest, reach);
                for (uint32_t v = 0; v < mesh.vertexCount; ++v)
                {
                    const uint8_t* from = static_cast<const uint8_t*>(mesh.VertexAt(v));
                    FootCorner& to = footCorners[v];
                    Deki::Vector3 at;
                    std::memcpy(&at, from + mesh.layout.positionOffset, sizeof(at));
                    to.position =
                        stands.origin + (stands.right * at.x + stands.up * at.y + stands.forward * at.z) * p.size;
                    Deki::Vector3 normal(0.0f, 1.0f, 0.0f);
                    if (mesh.layout.HasNormals())
                    {
                        std::memcpy(&normal, from + mesh.layout.normalOffset, sizeof(normal));
                    }
                    to.normal = stands.right * normal.x + stands.up * normal.y + stands.forward * normal.z;
                    to.place = to.position;
                    to.above = to.position.y - terrain->HeightAt(to.position.x, to.position.z);
                }
                for (uint32_t s = 0; s < mesh.submeshCount; ++s)
                {
                    const Deki3D::Submesh3D& part = mesh.submeshes[s];
                    // Not of a part with holes or laid over what is behind
                    // it: the ground would fill the holes.
                    const size_t material = static_cast<size_t>(kind.firstMaterial) + part.materialIndex;
                    if (material < m_Materials.size() &&
                        (m_Materials[material].alphaTest || m_Materials[material].opacity < 1.0f))
                    {
                        continue;
                    }
                    for (uint32_t i = 0; i + 2 < part.indexCount; i += 3)
                    {
                        const FootCorner triangle[3] = { footCorners[mesh.IndexAt(part.firstIndex + i)],
                                                         footCorners[mesh.IndexAt(part.firstIndex + i + 1)],
                                                         footCorners[mesh.IndexAt(part.firstIndex + i + 2)] };
                        feet.back().Add(triangle, reach);
                    }
                }
            }
            feet.back().LayShade();
            Feet made;
            made.first = static_cast<uint32_t>(footIndexCount);
            made.count = static_cast<uint32_t>(feet.back().Indices().size());
            made.ringFirst = static_cast<uint32_t>(ringIndexCount);
            made.ringCount = static_cast<uint32_t>(feet.back().Shade().size());
            made.square = footSquares - 1;
            made.reach = furthest;
            m_Feet.push_back(made);
            footVertexCount += feet.back().Corners().size();
            footIndexCount += feet.back().Indices().size();
            ringIndexCount += feet.back().Shade().size();
        }
        run = end;
    }
    m_FootMesh = Deki3D::Mesh3D{};
    if (footIndexCount == 0 || footVertexCount > 0xFFFFFFFFull || footIndexCount + ringIndexCount > 0xFFFFFFFFull ||
        !m_FootVertices.Allocate(static_cast<size_t>(footVertexCount), Deki::Memory::External) ||
        !m_FootIndices.Allocate(static_cast<size_t>(footIndexCount + ringIndexCount), Deki::Memory::External))
    {
        m_FootVertices.Reset();
        m_FootIndices.Reset();
        m_Feet.clear();
    }
    else
    {
        // Every run's feet, then every run's ring: the feet of squares that
        // follow each other stay one draw.
        uint32_t corner = 0;
        uint32_t at = 0;
        uint32_t ringAt = static_cast<uint32_t>(footIndexCount);
        for (const GroundFeet& run : feet)
        {
            for (const uint32_t i : run.Indices())
            {
                m_FootIndices[at++] = corner + i;
            }
            for (const uint32_t i : run.Shade())
            {
                m_FootIndices[ringAt++] = corner + i;
            }
            std::memcpy(m_FootVertices.Data() + corner, run.Corners().data(),
                        run.Corners().size() * sizeof(Deki3D::VertexPNTCD));
            corner += static_cast<uint32_t>(run.Corners().size());
        }
        for (Feet& made : m_Feet)
        {
            made.ringFirst += static_cast<uint32_t>(footIndexCount);
        }
        at = ringAt;
        m_FootMesh.vertices = m_FootVertices.Data();
        m_FootMesh.vertexCount = corner;
        m_FootMesh.layout = Deki3D::LayoutPNTCD();
        m_FootMesh.indices = m_FootIndices.Data();
        m_FootMesh.indexCount = at;
        m_FootMesh.indexBytes = 4;
        m_FootMesh.revision = Deki3D::NextRevision();
    }
    feet.clear();

    // How much there is to make. The far models' and impostors' corners go
    // after every whole and mid model's, square by square: a draw of far
    // squares that follow each other then reads corners close together. Laid
    // among the whole models', one such draw spanned most of the corners,
    // and a Mali GPU keeps room for every corner in a draw's span: hundreds
    // of megabytes looking over a forest, and the handheld ran out.
    uint64_t vertexCount = 0;
    uint64_t standInVertexCount = 0;
    uint64_t indexCount = 0;
    for (uint32_t p : order)
    {
        const uint32_t k = placements[p].kind;
        const KindModel& kind = kinds[k];
        vertexCount += kind.mesh->vertexCount + (kind.mid ? kind.mid->vertexCount : 0u);
        standInVertexCount += (kind.far ? kind.far->vertexCount : 0u) + (kind.cards ? DekiImpostors::kCardCorners : 0u);
        indexCount +=
            kind.mesh->indexCount + (kind.far ? kind.far->indexCount : 0u) + (kind.mid ? kind.mid->indexCount : 0u);
        indexCount += kind.cards ? DekiImpostors::kCardIndices : 0u;
        // The far model's and impostor's again, material by material.
        indexCount += (kind.far ? kind.far->indexCount : 0u) + (kind.cards ? DekiImpostors::kCardIndices : 0u);
        for (int level = 0; kind.cheaper && level < kCheaperLevels; ++level)
        {
            for (uint32_t s = 0; s < kind.mesh->submeshCount; ++s)
            {
                indexCount += SameAsBefore(asset, k, level, s) ? 0 : asset.Range(k, level, s)->indexCount;
            }
        }
    }
    if (order.empty() || vertexCount + standInVertexCount > 0xFFFFFFFFull || indexCount > 0xFFFFFFFFull ||
        !m_Vertices.Allocate(static_cast<size_t>(vertexCount + standInVertexCount), Deki::Memory::External) ||
        !m_Indices.Allocate(static_cast<size_t>(indexCount), Deki::Memory::External))
    {
        m_Vertices.Reset();
        m_Indices.Reset();
        return false;
    }

    m_Squares.clear();
    m_Batches.clear();
    m_All.clear();
    uint32_t vertex = 0;
    uint32_t standInVertex = static_cast<uint32_t>(vertexCount);
    uint32_t index = 0;
    Deki::Vector3 low(1e30f, 1e30f, 1e30f);
    Deki::Vector3 high(-1e30f, -1e30f, -1e30f);
    // Where each object of the run being merged has its corners, and its
    // far model's.
    std::vector<uint32_t> firstVertex;
    std::vector<uint32_t> firstFarVertex;
    std::vector<uint32_t> firstMidVertex;
    std::vector<uint32_t> firstCardVertex;
    int lastSquare = -1;
    for (size_t run = 0; run < order.size();)
    {
        // A run: one square's objects of one kind.
        const uint32_t runKey = key(order[run]);
        size_t end = run;
        while (end < order.size() && key(order[end]) == runKey)
        {
            ++end;
        }
        const uint32_t k = placements[order[run]].kind;
        const KindModel& kind = kinds[k];
        const Deki3D::Mesh3D& mesh = *kind.mesh;
        const int square = static_cast<int>(runKey / static_cast<uint32_t>(kMaxKinds));
        if (square != lastSquare)
        {
            Square made;
            made.low = Deki::Vector3(1e30f, 1e30f, 1e30f);
            made.high = Deki::Vector3(-1e30f, -1e30f, -1e30f);
            made.firstBatch = static_cast<uint32_t>(m_Batches.size());
            m_Squares.push_back(made);
            lastSquare = square;
        }
        Square& into = m_Squares.back();

        // The corners, each object's stood on the ground.
        const size_t runFirstBatch = m_Batches.size();
        float runTallest = 0.0f;
        firstVertex.clear();
        firstFarVertex.clear();
        firstMidVertex.clear();
        firstCardVertex.clear();
        for (size_t o = run; o < end; ++o)
        {
            const PlacedObject& p = placements[order[o]];
            const PlacementKind& sits = asset.Kind(k);
            const Standing stands = standingOf(p, kind, sits);
            const Deki::Vector3& origin = stands.origin;
            const Deki::Vector3& right = stands.right;
            const Deki::Vector3& up = stands.up;
            const Deki::Vector3& forward = stands.forward;
            const auto place = [&](const Deki3D::Mesh3D& model, uint32_t v, uint32_t& next)
            {
                const uint8_t* from = static_cast<const uint8_t*>(model.VertexAt(v));
                Deki3D::VertexPNTC& to = m_Vertices[next++];
                Deki::Vector3 at;
                std::memcpy(&at, from + model.layout.positionOffset, sizeof(at));
                to.position = origin + (right * at.x + up * at.y + forward * at.z) * p.size;
                Deki::Vector3 normal(0.0f, 1.0f, 0.0f);
                if (model.layout.HasNormals())
                {
                    std::memcpy(&normal, from + model.layout.normalOffset, sizeof(normal));
                }
                to.normal = right * normal.x + up * normal.y + forward * normal.z;
                to.u = to.v = 0.0f;
                if (model.layout.HasUVs())
                {
                    std::memcpy(&to.u, from + model.layout.uvOffset, sizeof(float) * 2);
                }
                to.color = 0xFFFFFFFFu;
                if (model.layout.HasColors())
                {
                    std::memcpy(&to.color, from + model.layout.colorOffset, sizeof(to.color));
                }
                // Alpha: how far up its model the corner is, 0 at the foot
                // and 1 at the top, for a shader that sways it
                // (sway.shader); an opaque material does not read its
                // corners' alpha.
                const float tall = model.boundsMax.y - model.boundsMin.y;
                const float upAt = tall > 0.0f ? (at.y - model.boundsMin.y) / tall : 0.0f;
                to.color = (to.color & 0x00FFFFFFu) |
                           static_cast<uint32_t>(std::lround(std::min(std::max(upAt, 0.0f), 1.0f) * 255.0f)) << 24;
                into.low = Deki::Vector3(std::min(into.low.x, to.position.x), std::min(into.low.y, to.position.y),
                                         std::min(into.low.z, to.position.z));
                into.high = Deki::Vector3(std::max(into.high.x, to.position.x), std::max(into.high.y, to.position.y),
                                          std::max(into.high.z, to.position.z));
            };
            firstVertex.push_back(vertex);
            for (uint32_t v = 0; v < mesh.vertexCount; ++v)
            {
                place(mesh, v, vertex);
            }
            if (kind.mid)
            {
                firstMidVertex.push_back(vertex);
                for (uint32_t v = 0; v < kind.mid->vertexCount; ++v)
                {
                    place(*kind.mid, v, vertex);
                }
            }
            if (kind.far)
            {
                firstFarVertex.push_back(standInVertex);
                for (uint32_t v = 0; v < kind.far->vertexCount; ++v)
                {
                    place(*kind.far, v, standInVertex);
                }
            }
            if (kind.cards)
            {
                // One card, at the object's own place, turn and size: the
                // shader lays it out facing the eye.
                const DekiImpostors::ImpostorShape& shape = kind.cards->Shape();
                DekiImpostors::ImpostorCard card;
                card.place = origin;
                card.turn = DekiImpostors::CardTurn::FromAxes(right, up, forward);
                card.size = p.size;
                firstCardVertex.push_back(standInVertex);
                DekiImpostors::WriteCard(shape, card, &m_Vertices[standInVertex]);
                // Its corners all lie at the object's middle: the square's
                // box is the model's, which the card covers on the screen.
                standInVertex += DekiImpostors::kCardCorners;
            }
            into.tallest = std::max(into.tallest, kind.height * p.size);
            runTallest = std::max(runTallest, kind.height * p.size);
            for (int level = 0; level < kCheaperLevels; ++level)
            {
                into.error[level] = std::max(into.error[level], kind.error[level] * p.size);
            }
            into.hasFar = into.hasFar || kind.far != nullptr || kind.cards != nullptr;
        }

        // The indices: a batch a material of the model, each level's of
        // every object of the run one after the other.
        for (uint32_t s = 0; s < mesh.submeshCount; ++s)
        {
            const Deki3D::Submesh3D& part = mesh.submeshes[s];
            Batch batch;
            batch.material = static_cast<uint16_t>(kind.firstMaterial + part.materialIndex);
            batch.first[0] = index;
            for (uint32_t first : firstVertex)
            {
                for (uint32_t i = 0; i < part.indexCount; ++i)
                {
                    m_Indices[index++] = first + mesh.IndexAt(part.firstIndex + i);
                }
            }
            batch.count[0] = index - batch.first[0];
            for (int level = 1; level < kFarLevel; ++level)
            {
                // Without a cheaper level, the one before it again; with a
                // mid model, that in its place.
                batch.first[level] = kind.mid ? index : batch.first[level - 1];
                batch.count[level] = kind.mid ? 0u : batch.count[level - 1];
                if (kind.mid || !kind.cheaper || SameAsBefore(asset, k, level - 1, s))
                {
                    continue;
                }
                const PlacementRange& range = *asset.Range(k, level - 1, s);
                batch.first[level] = index;
                for (uint32_t first : firstVertex)
                {
                    for (uint32_t i = 0; i < range.indexCount; ++i)
                    {
                        m_Indices[index++] = first + asset.Indices()[range.firstIndex + i];
                    }
                }
                batch.count[level] = index - batch.first[level];
            }
            // Far off: the far model or impostor in its place, else the
            // cheapest level.
            const bool standsIn = kind.far || kind.cards;
            batch.first[kFarLevel] = standsIn ? index : batch.first[kFarLevel - 1];
            batch.count[kFarLevel] = standsIn ? 0u : batch.count[kFarLevel - 1];
            m_Batches.push_back(batch);
        }
        // The mid model's batches: in between, and far off too where there
        // is no far model.
        for (uint32_t s = 0; kind.mid && s < kind.mid->submeshCount; ++s)
        {
            const Deki3D::Submesh3D& part = kind.mid->submeshes[s];
            Batch batch;
            batch.material = static_cast<uint16_t>(kind.midFirstMaterial + part.materialIndex);
            const uint32_t first = index;
            for (uint32_t start : firstMidVertex)
            {
                for (uint32_t i = 0; i < part.indexCount; ++i)
                {
                    m_Indices[index++] = start + kind.mid->IndexAt(part.firstIndex + i);
                }
            }
            for (int level = 0; level < kLevels; ++level)
            {
                const bool drawn = level > 0 && (level < kFarLevel || (!kind.far && !kind.cards));
                batch.first[level] = first;
                batch.count[level] = drawn ? index - first : 0u;
            }
            m_Batches.push_back(batch);
        }
        // The far model's batches: drawn far off only.
        for (uint32_t s = 0; kind.far && s < kind.far->submeshCount; ++s)
        {
            const Deki3D::Submesh3D& part = kind.far->submeshes[s];
            Batch batch;
            batch.material = static_cast<uint16_t>(kind.farFirstMaterial + part.materialIndex);
            batch.standIn = true;
            for (int level = 0; level < kFarLevel; ++level)
            {
                batch.first[level] = index;
                batch.count[level] = 0;
            }
            batch.first[kFarLevel] = index;
            for (uint32_t first : firstFarVertex)
            {
                for (uint32_t i = 0; i < part.indexCount; ++i)
                {
                    m_Indices[index++] = first + kind.far->IndexAt(part.firstIndex + i);
                }
            }
            batch.count[kFarLevel] = index - batch.first[kFarLevel];
            m_Batches.push_back(batch);
        }
        // The impostor's cards: drawn far off only, the run's in one batch.
        if (kind.cards)
        {
            Batch batch;
            batch.material = kind.cardMaterial;
            batch.standIn = true;
            for (int level = 0; level < kFarLevel; ++level)
            {
                batch.first[level] = index;
                batch.count[level] = 0;
            }
            batch.first[kFarLevel] = index;
            for (uint32_t first : firstCardVertex)
            {
                DekiImpostors::WriteCardIndices(first, &m_Indices[index]);
                index += DekiImpostors::kCardIndices;
            }
            batch.count[kFarLevel] = index - batch.first[kFarLevel];
            m_Batches.push_back(batch);
        }
        for (size_t b = runFirstBatch; b < m_Batches.size(); ++b)
        {
            m_Batches[b].tallest = runTallest;
        }
        into.batchCount = static_cast<uint32_t>(m_Batches.size()) - into.firstBatch;
        run = end;
    }

    // The far models' and impostors' indices again, material by material and
    // square by square: far squares that follow each other then draw as one.
    m_StandInMaterials.clear();
    for (const Batch& batch : m_Batches)
    {
        if (batch.standIn &&
            std::find(m_StandInMaterials.begin(), m_StandInMaterials.end(), batch.material) == m_StandInMaterials.end())
        {
            m_StandInMaterials.push_back(batch.material);
        }
    }
    m_StandIns.assign(m_StandInMaterials.size() * m_Squares.size(), StandIn{});
    for (size_t m = 0; m < m_StandInMaterials.size(); ++m)
    {
        for (size_t s = 0; s < m_Squares.size(); ++s)
        {
            StandIn& in = m_StandIns[m * m_Squares.size() + s];
            in.first = index;
            for (uint32_t b = 0; b < m_Squares[s].batchCount; ++b)
            {
                const Batch& batch = m_Batches[m_Squares[s].firstBatch + b];
                if (!batch.standIn || batch.material != m_StandInMaterials[m])
                {
                    continue;
                }
                for (uint32_t i = 0; i < batch.count[kFarLevel]; ++i)
                {
                    m_Indices[index++] = m_Indices[batch.first[kFarLevel] + i];
                }
            }
            in.count = index - in.first;
        }
    }

    for (const Square& square : m_Squares)
    {
        for (uint32_t b = 0; b < square.batchCount; ++b)
        {
            const Batch& batch = m_Batches[square.firstBatch + b];
            if (batch.count[0] == 0)
            {
                continue;  // a far model's, drawn far off only
            }
            Deki3D::Submesh3D part;
            part.firstIndex = batch.first[0];
            part.indexCount = batch.count[0];
            part.materialIndex = batch.material;
            part.hasBounds = true;
            part.boundsMin = square.low;
            part.boundsMax = square.high;
            m_All.push_back(part);
        }
        low =
            Deki::Vector3(std::min(low.x, square.low.x), std::min(low.y, square.low.y), std::min(low.z, square.low.z));
        high = Deki::Vector3(std::max(high.x, square.high.x), std::max(high.y, square.high.y),
                             std::max(high.z, square.high.z));
    }
    m_ObjectCount = static_cast<uint32_t>(order.size());
    m_Mesh.vertices = m_Vertices.Data();
    m_Mesh.vertexCount = standInVertex;
    m_Mesh.indices = m_Indices.Data();
    m_Mesh.indexCount = index;
    m_Mesh.submeshes = m_All.data();
    m_Mesh.submeshCount = static_cast<uint16_t>(std::min<size_t>(m_All.size(), 0xFFFFu));
    m_Mesh.boundsMin = low;
    m_Mesh.boundsMax = high;
    m_Mesh.revision = Deki3D::NextRevision();
    return true;
}

void PlacementComponent::SetUpMesh()
{
    Deki3D::MeshComponent* mesh = GetOwner() ? GetOwner()->GetComponent<Deki3D::MeshComponent>() : nullptr;
    if (!mesh)
    {
        return;
    }
    mesh->inMirror = reflected;
    // The sway shader on the whole models' materials while the wind blows:
    // near objects sway, the cheaper ones further off keep the built-in
    // program, which costs a small GPU much less, and sway there would not
    // show. A shader of the Mesh's own (it then draws every material) is
    // left as it is; an earlier build's sway on it is taken off.
    if (mesh->shader.guid == swayShader.guid && !mesh->shader.guid.empty())
    {
        mesh->shader.guid.clear();
        mesh->shader.ptr = nullptr;
        mesh->shader.loadAttempted = false;
    }
    const DekiRendering::ShaderAsset* sway = wind > 0.0f && swayShader.HasGuid() ? swayShader.Get() : nullptr;
    for (const auto& [first, count] : m_Swaying)
    {
        for (uint16_t m = first; m < first + count && m < m_Materials.size(); ++m)
        {
            m_Materials[m].shader = sway;
        }
    }
    const bool sways = sway != nullptr;
    // Its shadow from the still objects: a swaying one would have the shadow
    // map drawn again every frame, the ground and all.
    mesh->stillShadow = sways;
    if (!sways)
    {
        return;
    }
    // uParams.x: how far the tallest objects' tops sway, in metres; uColor:
    // which way the wind blows.
    float tallest = 0.0f;
    for (const Square& square : m_Squares)
    {
        tallest = std::max(tallest, square.tallest);
    }
    // The scene's wind (a Sky's, so the trees bend the way the clouds go),
    // else a steady one the way Wind Direction says.
    Deki3D::Wind3D blowing;
    const float way = windDirection * 0.017453293f;
    blowing.towardX = std::cos(way);
    blowing.towardZ = std::sin(way);
    Deki3D::SceneWind(GetOwner(), blowing);
    const Deki::Vector3 params(std::min(std::max(wind, 0.0f), 1.0f) * blowing.strength * kSwayPerTen *
                                   std::max(tallest, 1.0f) / 10.0f,
                               0.0f, 0.0f);
    if (mesh->shaderParams != params)
    {
        mesh->shaderParams = params;
    }
    const auto byte = [](float v)
    { return static_cast<uint8_t>(std::lround(std::min(std::max(v, 0.0f), 1.0f) * 255.0f)); };
    const Deki::Color colour(byte(blowing.towardX * 0.5f + 0.5f), byte(blowing.towardZ * 0.5f + 0.5f), 0, 255);
    if (mesh->shaderColor.r != colour.r || mesh->shaderColor.g != colour.g)
    {
        mesh->shaderColor = colour;
    }
    Deki::Time::NoteTimeDrivenFrame();
}

const Deki3D::Mesh3D* PlacementComponent::ProvideMesh()
{
    return Refresh() ? &m_Mesh : nullptr;
}

const Deki3D::Mesh3D* PlacementComponent::ProvideMeshSeen(const Deki3D::MeshView& view, float pixelsAcross)
{
    DEKI_PROFILE_SCOPE_C("rendering", "Placement levels of detail");
    (void)pixelsAcross;
    if (!Refresh())
    {
        return nullptr;
    }
    SetUpMesh();
    // The squares in view, the nearest first: a GPU skips the pixels of far
    // objects already hidden by near ones drawn before them.
    std::vector<Near>& seen = m_Near;
    seen.clear();
    const float far = std::max(distance, 1.0f);
    for (uint32_t s = 0; s < m_Squares.size(); ++s)
    {
        const Square& square = m_Squares[s];
        const Deki::Vector3 nearest(std::min(std::max(view.eye.x, square.low.x), square.high.x),
                                    std::min(std::max(view.eye.y, square.low.y), square.high.y),
                                    std::min(std::max(view.eye.z, square.low.z), square.high.z));
        const float away = (nearest - view.eye).Length();
        if (away > far || OutOfView(view.toClip, square.low, square.high))
        {
            continue;
        }
        // How tall its tallest object is on the screen from there.
        const float pixels = away > 1e-3f ? square.tallest * view.pixelsAtOne / away : 1e9f;
        if (view.pixelsAtOne > 0.0f && pixels < smallest)
        {
            continue;
        }
        // A shadow map takes the mid model, or the cheapest level (the
        // far model's panels stand on edge to a high sun and cast hardly
        // any shadow); the sun's far map, a metre or two a texel, the far
        // model or impostor (a card faces the light), else the cheapest
        // level; the mirror, at half size, the far model (with Far From at
        // 0, the cheapest level before it).
        int level = view.farShadow ? (square.hasFar ? kFarLevel : kFarLevel - 1)
                    : view.shadow  ? 1
                    : view.mirror  ? (farFrom > 0.0f ? kFarLevel : kFarLevel - 1)
                                   : 0;
        if (!view.shadow && !view.mirror && view.pixelsAtOne > 0.0f)
        {
            // The cheapest level whose error is under Pixel Error from the
            // square's nearest point, where its objects are largest.
            const float perMetre = view.pixelsAtOne / std::max(away, 1e-3f);
            for (int cheaper = kCheaperLevels; cheaper >= 1; --cheaper)
            {
                if (square.error[cheaper - 1] * perMetre <= pixelError)
                {
                    level = cheaper;
                    break;
                }
            }
            // Its far model once shorter than Far From.
            if (square.hasFar && pixels < farFrom)
            {
                level = kFarLevel;
            }
        }
        seen.push_back(Near{ away, s, level });
    }
    std::sort(seen.begin(), seen.end(), [](const Near& a, const Near& b)
              { return a.away < b.away || (a.away == b.away && a.square < b.square); });
    m_Seen.clear();
    m_FarSeen.clear();
    for (const Near& near : seen)
    {
        const Square& square = m_Squares[near.square];
        // A batch whose tallest object is shorter than this is under Smallest
        // on the screen, though its square is not: rocks round a tree far off.
        const float tooSmall = view.pixelsAtOne > 0.0f ? smallest * near.away / view.pixelsAtOne : 0.0f;
        const bool farOff = near.level == kFarLevel;
        if (farOff && square.hasFar)
        {
            m_FarSeen.push_back(near.square);
        }
        for (uint32_t b = 0; b < square.batchCount && m_Seen.size() < 0xFFFFu; ++b)
        {
            const Batch& batch = m_Batches[square.firstBatch + b];
            if (batch.count[near.level] == 0 || (farOff && batch.standIn) || batch.tallest < tooSmall)
            {
                continue;  // nothing left of this part at the level, or drawn with the far squares below
            }
            Deki3D::Submesh3D part;
            part.firstIndex = batch.first[near.level];
            part.indexCount = batch.count[near.level];
            part.materialIndex = batch.material;
            part.hasBounds = true;
            part.boundsMin = square.low;
            part.boundsMax = square.high;
            m_Seen.push_back(part);
        }
    }
    // The far squares' far models and impostors, a draw a material for each
    // run of squares that follow each other: far off, many squares hold a
    // tree or two each, and a draw apiece costs more than their few cards.
    std::sort(m_FarSeen.begin(), m_FarSeen.end());
    for (size_t m = 0; m < m_StandInMaterials.size(); ++m)
    {
        Deki3D::Submesh3D part;
        part.materialIndex = m_StandInMaterials[m];
        part.hasBounds = true;
        for (const uint32_t s : m_FarSeen)
        {
            const StandIn& in = m_StandIns[m * m_Squares.size() + s];
            if (in.count == 0)
            {
                continue;
            }
            const Square& square = m_Squares[s];
            if (part.indexCount > 0 && part.firstIndex + part.indexCount == in.first)
            {
                part.indexCount += in.count;
                part.boundsMin =
                    Deki::Vector3(std::min(part.boundsMin.x, square.low.x), std::min(part.boundsMin.y, square.low.y),
                                  std::min(part.boundsMin.z, square.low.z));
                part.boundsMax =
                    Deki::Vector3(std::max(part.boundsMax.x, square.high.x), std::max(part.boundsMax.y, square.high.y),
                                  std::max(part.boundsMax.z, square.high.z));
                continue;
            }
            if (part.indexCount > 0 && m_Seen.size() < 0xFFFFu)
            {
                m_Seen.push_back(part);
            }
            part.firstIndex = in.first;
            part.indexCount = in.count;
            part.boundsMin = square.low;
            part.boundsMax = square.high;
        }
        if (part.indexCount > 0 && m_Seen.size() < 0xFFFFu)
        {
            m_Seen.push_back(part);
        }
    }
    if (m_Seen.empty())
    {
        return nullptr;
    }
    m_SeenMesh = m_Mesh;
    // Trees and rocks on the ground: a wide shadow map draws them nearer the
    // sun, so far ones still shade the ground round them.
    m_SeenMesh.standsOnGround = true;
    m_SeenMesh.submeshes = m_Seen.data();
    m_SeenMesh.submeshCount = static_cast<uint16_t>(m_Seen.size());
    return &m_SeenMesh;
}

const Deki3D::Mesh3D* PlacementComponent::ProvideLaidOver(const Deki3D::MeshView& view, float pixelsAcross,
                                                          const Deki3D::Material3D*& outMaterials, uint16_t& outCount)
{
    (void)pixelsAcross;
    outMaterials = nullptr;
    outCount = 0;
    if (!Refresh() || m_Feet.empty() || view.pixelsAtOne <= 0.0f)
    {
        return nullptr;
    }
    // The feet of the squares in view, where the ground's reach up them is
    // no smaller on the screen than Smallest: a few squares round the eye.
    m_FeetSeen.clear();
    m_RingsSeen.clear();
    // One draw for runs that follow each other.
    const auto seen = [](std::vector<Deki3D::Submesh3D>& parts, uint32_t first, uint32_t count)
    {
        if (count == 0)
        {
            return;
        }
        if (!parts.empty() && parts.back().firstIndex + parts.back().indexCount == first)
        {
            parts.back().indexCount += count;
            return;
        }
        Deki3D::Submesh3D part;
        part.firstIndex = first;
        part.indexCount = count;
        parts.push_back(part);
    };
    Deki::Vector3 low(1e30f, 1e30f, 1e30f);
    Deki::Vector3 high(-1e30f, -1e30f, -1e30f);
    const float far = std::max(distance, 1.0f);
    for (const Feet& feet : m_Feet)
    {
        const Square& square = m_Squares[feet.square];
        const Deki::Vector3 nearest(std::min(std::max(view.eye.x, square.low.x), square.high.x),
                                    std::min(std::max(view.eye.y, square.low.y), square.high.y),
                                    std::min(std::max(view.eye.z, square.low.z), square.high.z));
        const float away = (nearest - view.eye).Length();
        if (feet.count == 0 || away > far ||
            feet.reach * view.pixelsAtOne < std::max(smallest, kFewestFootPixels) * away ||
            OutOfView(view.toClip, square.low, square.high))
        {
            continue;
        }
        low =
            Deki::Vector3(std::min(low.x, square.low.x), std::min(low.y, square.low.y), std::min(low.z, square.low.z));
        high = Deki::Vector3(std::max(high.x, square.high.x), std::max(high.y, square.high.y),
                             std::max(high.z, square.high.z));
        seen(m_FeetSeen, feet.first, feet.count);
        if (feet.reach * view.pixelsAtOne >= std::max(smallest, kFewestShadePixels) * away)
        {
            seen(m_RingsSeen, feet.ringFirst, feet.ringCount);
        }
    }
    if (m_FeetSeen.empty())
    {
        return nullptr;
    }
    // The ground's material as the Terrain has it this frame.
    DekiTerrain::TerrainComponent* terrain = TerrainOf(GetOwner());
    if (!terrain || !terrain->GroundCoat(m_FootMaterials[0]))
    {
        return nullptr;
    }
    // After the feet as the ground, their shade's rings round them.
    m_FootMaterials[1] = FootShade();
    for (Deki3D::Submesh3D& part : m_RingsSeen)
    {
        part.materialIndex = 1;
        m_FeetSeen.push_back(part);
    }
    m_FootMesh.submeshes = m_FeetSeen.data();
    m_FootMesh.submeshCount = static_cast<uint16_t>(std::min<size_t>(m_FeetSeen.size(), 0xFFFFu));
    m_FootMesh.boundsMin = low;
    m_FootMesh.boundsMax = high;
    outMaterials = m_FootMaterials;
    outCount = 2;
    return &m_FootMesh;
}

const Deki3D::Material3D* PlacementComponent::ProvideMaterials(uint16_t& outCount)
{
    outCount = Refresh() ? static_cast<uint16_t>(m_Materials.size()) : 0;
    return m_Materials.data();
}

uint32_t PlacementComponent::DrawnTriangles() const
{
    uint32_t triangles = 0;
    for (const Deki3D::Submesh3D& part : m_Seen)
    {
        triangles += part.indexCount / 3;
    }
    return triangles;
}

}  // namespace DekiPlacement
