#include "ScatterComponent.h"

#include "deki-3d/Mesh3DBackend.h"  // NextRevision
#include "deki-terrain/TerrainComponent.h"

#include <deki/Object.h>
#include <deki/Scene.h>
#include <deki/profiling/Profiler.h>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace DekiScatter
{

namespace
{

// An object is drawn whole while it is at least this many pixels tall, and
// at its first cheaper level while at least this many.
constexpr float kWholeFrom = 110.0f;
constexpr float kCheaperFrom = 45.0f;
// A square of objects is about this long a side, in the object's units: the
// Terrain's squares cut into whole pieces no longer than it. Shorter squares
// are more draws; longer ones draw far objects as finely as near ones.
constexpr float kSquareLength = 40.0f;
constexpr int kMostSquares = 128;

uint64_t ScatterMixed(uint64_t hash, const void* data, size_t bytes)
{
    const uint8_t* at = static_cast<const uint8_t*>(data);
    for (size_t i = 0; i < bytes; ++i)
    {
        hash = (hash ^ at[i]) * 1099511628211ull;
    }
    return hash;
}

template <typename T>
uint64_t ScatterMixed(uint64_t hash, const T& value)
{
    return ScatterMixed(hash, &value, sizeof(value));
}

/// The Terrain the scatter lies on: its parent's, else the scene's first.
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

/// Whether `kind`'s cheaper level `level` is the level before it over again
/// for `submesh`: a model that got no cheaper there.
bool SameAsBefore(const ScatterAsset& asset, uint32_t kind, int level, uint32_t submesh)
{
    if (level == 0)
    {
        return false;
    }
    const ScatterRange& now = *asset.Range(kind, level, submesh);
    const ScatterRange& before = *asset.Range(kind, level - 1, submesh);
    return now.firstIndex == before.firstIndex && now.indexCount == before.indexCount;
}

// A kind as it is merged: its model and where its materials are in the
// scatter's.
struct KindModel
{
    const Deki3D::Mesh3D* mesh = nullptr;
    uint16_t firstMaterial = 0;
    bool cheaper = false;  // its cheaper levels are there and fit the model
    float height = 0.0f;
};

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

ScatterComponent::ScatterComponent()
{
    m_Mesh.layout = Deki3D::LayoutPNTC();
    m_Mesh.indexBytes = 4;
}

ScatterComponent::~ScatterComponent() = default;

#ifdef DEKI_EDITOR
void ScatterComponent::ShowEditing(const ScatterAsset* live)
{
    m_Editing = live;
    m_MadeOf = 0;
}
#endif

const ScatterAsset* ScatterComponent::Asset()
{
    if (m_Editing)
    {
        return m_Editing;
    }
    return scatter.HasGuid() ? scatter.Get() : nullptr;
}

bool ScatterComponent::Refresh()
{
    const ScatterAsset* asset = Asset();
    if (!asset || asset->PlacementCount() == 0)
    {
        m_MadeOf = 0;
        m_ObjectCount = 0;
        m_Mesh.vertexCount = 0;
        return false;
    }
    // The models, by their GUIDs.
    if (m_Models.size() != asset->KindCount())
    {
        m_Models.assign(asset->KindCount(), {});
    }
    DekiTerrain::TerrainComponent* terrain = TerrainOf(GetOwner());
    uint64_t made = 14695981039346656037ull;
    made = ScatterMixed(made, asset);
    made = ScatterMixed(made, asset->Revision());
    made = ScatterMixed(made, terrain);
    made = ScatterMixed(made, terrain ? terrain->Revision() : 0u);
    for (uint32_t k = 0; k < asset->KindCount(); ++k)
    {
        if (m_Models[k].guid != asset->Kind(k).model)
        {
            m_Models[k] = {};
            m_Models[k].guid = asset->Kind(k).model;
        }
        const Deki3D::MeshAsset* model = m_Models[k].HasGuid() ? m_Models[k].Get() : nullptr;
        model = model && model->Valid() ? model : nullptr;
        made = ScatterMixed(made, model);
        made = ScatterMixed(made, model ? model->View().revision : 0u);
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

bool ScatterComponent::Build(const ScatterAsset& asset)
{
    DEKI_PROFILE_SCOPE_C("rendering", "Scatter objects made");
    DekiTerrain::TerrainComponent* terrain = TerrainOf(GetOwner());
    const ScatterPlacement* placements = asset.Placements();

    // The kinds' models and their materials, one table for all.
    std::vector<KindModel> kinds(asset.KindCount());
    m_Materials.clear();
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
        // Its cheaper levels fit the model they were made from: a model
        // imported again since is drawn whole until the scatter is baked again.
        kind.cheaper = asset.Kind(k).submeshCount == kind.mesh->submeshCount && kind.mesh->submeshCount > 0;
        for (int level = 0; kind.cheaper && level < kCheaperLevels; ++level)
        {
            for (uint32_t s = 0; kind.cheaper && s < kind.mesh->submeshCount; ++s)
            {
                const ScatterRange& range = *asset.Range(k, level, s);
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
    const auto squareOf = [&](const ScatterPlacement& p)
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

    // How much there is to make.
    uint64_t vertexCount = 0;
    uint64_t indexCount = 0;
    for (uint32_t p : order)
    {
        const uint32_t k = placements[p].kind;
        const KindModel& kind = kinds[k];
        vertexCount += kind.mesh->vertexCount;
        indexCount += kind.mesh->indexCount;
        for (int level = 0; kind.cheaper && level < kCheaperLevels; ++level)
        {
            for (uint32_t s = 0; s < kind.mesh->submeshCount; ++s)
            {
                indexCount += SameAsBefore(asset, k, level, s) ? 0 : asset.Range(k, level, s)->indexCount;
            }
        }
    }
    if (order.empty() || vertexCount > 0xFFFFFFFFull || indexCount > 0xFFFFFFFFull ||
        !m_Vertices.Allocate(static_cast<size_t>(vertexCount), Deki::Memory::External) ||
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
    uint32_t index = 0;
    Deki::Vector3 low(1e30f, 1e30f, 1e30f);
    Deki::Vector3 high(-1e30f, -1e30f, -1e30f);
    // Where each object of the run being merged has its corners.
    std::vector<uint32_t> firstVertex;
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
        firstVertex.clear();
        for (size_t o = run; o < end; ++o)
        {
            const ScatterPlacement& p = placements[order[o]];
            const ScatterKind& sits = asset.Kind(k);
            const float ground = terrain ? terrain->HeightAt(p.x, p.z) : 0.0f;
            // Its own up: straight up, leant towards the ground's by Lean.
            Deki::Vector3 up(0.0f, 1.0f, 0.0f);
            if (terrain && sits.lean > 0.0f)
            {
                const Deki::Vector3 normal = terrain->NormalAt(p.x, p.z);
                up = (up + (normal - up) * std::min(sits.lean, 1.0f)).Normalized();
            }
            const float c = std::cos(p.turn), s = std::sin(p.turn);
            Deki::Vector3 right(c, 0.0f, -s);
            right = (right - up * right.Dot(up)).Normalized();
            const Deki::Vector3 forward = right.Cross(up);
            const Deki::Vector3 origin(p.x, ground - sits.sink * p.size * kind.height, p.z);
            firstVertex.push_back(vertex);
            for (uint32_t v = 0; v < mesh.vertexCount; ++v)
            {
                const uint8_t* from = static_cast<const uint8_t*>(mesh.VertexAt(v));
                Deki3D::VertexPNTC& to = m_Vertices[vertex++];
                Deki::Vector3 at;
                std::memcpy(&at, from + mesh.layout.positionOffset, sizeof(at));
                to.position = origin + (right * at.x + up * at.y + forward * at.z) * p.size;
                Deki::Vector3 normal(0.0f, 1.0f, 0.0f);
                if (mesh.layout.HasNormals())
                {
                    std::memcpy(&normal, from + mesh.layout.normalOffset, sizeof(normal));
                }
                to.normal = right * normal.x + up * normal.y + forward * normal.z;
                to.u = to.v = 0.0f;
                if (mesh.layout.HasUVs())
                {
                    std::memcpy(&to.u, from + mesh.layout.uvOffset, sizeof(float) * 2);
                }
                to.color = 0xFFFFFFFFu;
                if (mesh.layout.HasColors())
                {
                    std::memcpy(&to.color, from + mesh.layout.colorOffset, sizeof(to.color));
                }
                into.low = Deki::Vector3(std::min(into.low.x, to.position.x), std::min(into.low.y, to.position.y),
                                         std::min(into.low.z, to.position.z));
                into.high = Deki::Vector3(std::max(into.high.x, to.position.x), std::max(into.high.y, to.position.y),
                                          std::max(into.high.z, to.position.z));
            }
            into.tallest = std::max(into.tallest, kind.height * p.size);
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
            for (int level = 1; level < kLevels; ++level)
            {
                // Without a cheaper level, the one before it again.
                batch.first[level] = batch.first[level - 1];
                batch.count[level] = batch.count[level - 1];
                if (!kind.cheaper || SameAsBefore(asset, k, level - 1, s))
                {
                    continue;
                }
                const ScatterRange& range = *asset.Range(k, level - 1, s);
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
            m_Batches.push_back(batch);
        }
        into.batchCount = static_cast<uint32_t>(m_Batches.size()) - into.firstBatch;
        run = end;
    }

    for (const Square& square : m_Squares)
    {
        for (uint32_t b = 0; b < square.batchCount; ++b)
        {
            const Batch& batch = m_Batches[square.firstBatch + b];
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
    m_Mesh.vertexCount = vertex;
    m_Mesh.indices = m_Indices.Data();
    m_Mesh.indexCount = index;
    m_Mesh.submeshes = m_All.data();
    m_Mesh.submeshCount = static_cast<uint16_t>(std::min<size_t>(m_All.size(), 0xFFFFu));
    m_Mesh.boundsMin = low;
    m_Mesh.boundsMax = high;
    m_Mesh.revision = Deki3D::NextRevision();
    return true;
}

const Deki3D::Mesh3D* ScatterComponent::ProvideMesh()
{
    return Refresh() ? &m_Mesh : nullptr;
}

const Deki3D::Mesh3D* ScatterComponent::ProvideMeshSeen(const Deki3D::MeshView& view, float pixelsAcross)
{
    DEKI_PROFILE_SCOPE_C("rendering", "Scatter levels of detail");
    (void)pixelsAcross;
    if (!Refresh())
    {
        return nullptr;
    }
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
        const int level = (view.pixelsAtOne <= 0.0f || pixels >= kWholeFrom) ? 0 : pixels >= kCheaperFrom ? 1 : 2;
        seen.push_back(Near{ away, s, level });
    }
    std::sort(seen.begin(), seen.end(), [](const Near& a, const Near& b)
              { return a.away < b.away || (a.away == b.away && a.square < b.square); });
    m_Seen.clear();
    for (const Near& near : seen)
    {
        const Square& square = m_Squares[near.square];
        for (uint32_t b = 0; b < square.batchCount && m_Seen.size() < 0xFFFFu; ++b)
        {
            const Batch& batch = m_Batches[square.firstBatch + b];
            if (batch.count[near.level] == 0)
            {
                continue;  // the level has nothing left of this part of the model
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
    if (m_Seen.empty())
    {
        return nullptr;
    }
    m_SeenMesh = m_Mesh;
    m_SeenMesh.submeshes = m_Seen.data();
    m_SeenMesh.submeshCount = static_cast<uint16_t>(m_Seen.size());
    return &m_SeenMesh;
}

const Deki3D::Material3D* ScatterComponent::ProvideMaterials(uint16_t& outCount)
{
    outCount = Refresh() ? static_cast<uint16_t>(m_Materials.size()) : 0;
    return m_Materials.data();
}

uint32_t ScatterComponent::DrawnTriangles() const
{
    uint32_t triangles = 0;
    for (const Deki3D::Submesh3D& part : m_Seen)
    {
        triangles += part.indexCount / 3;
    }
    return triangles;
}

}  // namespace DekiScatter
