#include "GroundBlendComponent.h"

#include "GroundFeet.h"
#include "deki-3d/Math3D.h"
#include "deki-3d/Mesh3DBackend.h"  // NextRevision
#include "deki-3d/MeshAsset.h"
#include "deki-3d/MeshComponent.h"
#include "deki-terrain/TerrainComponent.h"

#include <deki/Object.h>
#include <deki/profiling/Profiler.h>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace DekiPlacement
{

namespace
{

uint64_t Mixed(uint64_t hash, const void* data, size_t bytes)
{
    const uint8_t* at = static_cast<const uint8_t*>(data);
    for (size_t i = 0; i < bytes; ++i)
    {
        hash = (hash ^ at[i]) * 1099511628211ull;
    }
    return hash;
}

template <typename T>
uint64_t Mixed(uint64_t hash, const T& value)
{
    return Mixed(hash, &value, sizeof(value));
}

/// Where an object's own space lies in the world: scaled, turned, then moved.
struct Stance
{
    Deki::Vector3 origin;
    Deki::Vector3 size;
    Deki::Vector3 axis[3];  // its own x, y and z, in the world

    explicit Stance(const Deki::Object& object)
        : origin(object.GetWorldX(), object.GetWorldY(), object.GetWorldZ()),
          size(object.GetWorldScaleX(), object.GetWorldScaleY(), object.GetWorldScaleZ())
    {
        const Deki::Mat4 turn = Deki3D::Mul(
            Deki3D::RotateZ(object.GetWorldRotation()),
            Deki3D::Mul(Deki3D::RotateY(object.GetWorldRotationY()), Deki3D::RotateX(object.GetWorldRotationX())));
        axis[0] = Deki3D::TransformDirection(turn, Deki::Vector3(1.0f, 0.0f, 0.0f));
        axis[1] = Deki3D::TransformDirection(turn, Deki::Vector3(0.0f, 1.0f, 0.0f));
        axis[2] = Deki3D::TransformDirection(turn, Deki::Vector3(0.0f, 0.0f, 1.0f));
    }

    Deki::Vector3 TurnedOut(const Deki::Vector3& v) const { return axis[0] * v.x + axis[1] * v.y + axis[2] * v.z; }
    Deki::Vector3 TurnedIn(const Deki::Vector3& v) const
    {
        return Deki::Vector3(v.Dot(axis[0]), v.Dot(axis[1]), v.Dot(axis[2]));
    }
    Deki::Vector3 Out(const Deki::Vector3& p) const
    {
        return origin + TurnedOut(Deki::Vector3(p.x * size.x, p.y * size.y, p.z * size.z));
    }
    Deki::Vector3 In(const Deki::Vector3& p) const
    {
        const Deki::Vector3 at = TurnedIn(p - origin);
        const auto over = [](float length, float scale) { return std::fabs(scale) > 1e-6f ? length / scale : length; };
        return Deki::Vector3(over(at.x, size.x), over(at.y, size.y), over(at.z, size.z));
    }
    uint64_t MixedInto(uint64_t hash) const
    {
        hash = Mixed(hash, origin);
        hash = Mixed(hash, size);
        return Mixed(hash, axis);
    }
};

}  // namespace

GroundBlendComponent::GroundBlendComponent() = default;
GroundBlendComponent::~GroundBlendComponent() = default;

const Deki3D::Mesh3D* GroundBlendComponent::ProvideLaidOver([[maybe_unused]] const Deki3D::MeshView& view,
                                                            float pixelsAcross, const Deki3D::Material3D*& outMaterials,
                                                            uint16_t& outCount)
{
    outMaterials = nullptr;
    outCount = 0;
    const Deki::Object* owner = GetOwner();
    const Deki3D::MeshComponent* mesh = owner ? owner->GetComponent<Deki3D::MeshComponent>() : nullptr;
    // What the Mesh draws whole, and the materials its parts are drawn in.
    const Deki3D::Mesh3D* model = mesh ? mesh->Resolve() : nullptr;
    const Deki3D::MeshAsset* asset = mesh ? mesh->Asset() : nullptr;
    uint16_t materialCount = 0;
    const Deki3D::Material3D* materials = mesh ? mesh->SourceMaterials(materialCount) : nullptr;
    if (!materials && asset)
    {
        materials = asset->Materials();
        materialCount = asset->MaterialCount();
    }
    DekiTerrain::TerrainComponent* terrain = TerrainOf(owner);
    // Far off the foot is a pixel or two high: the model alone, then.
    if (!model || !Refresh(*model, materials, materialCount, terrain) || pixelsAcross * m_FootShare < kFewestPixels ||
        !terrain->GroundCoat(m_Materials[0]))
    {
        return nullptr;
    }
    m_Materials[1] = FootShade();
    outMaterials = m_Materials;
    outCount = 2;
    return &m_Mesh;
}

bool GroundBlendComponent::Refresh(const Deki3D::Mesh3D& model, const Deki3D::Material3D* materials,
                                   uint16_t materialCount, DekiTerrain::TerrainComponent* terrain)
{
    const Deki::Object* ground = terrain ? terrain->GetOwner() : nullptr;
    uint64_t made = 14695981039346656037ull;
    made = Mixed(made, &model);
    made = Mixed(made, model.revision);
    made = Mixed(made, materials);
    made = Mixed(made, materialCount);
    made = Mixed(made, terrain);
    made = Mixed(made, terrain ? terrain->Revision() : 0u);
    made = Mixed(made, height);
    made = Stance(*GetOwner()).MixedInto(made);
    if (ground)
    {
        made = Stance(*ground).MixedInto(made);
    }
    if (made == m_MadeOf)
    {
        return m_Made;
    }
    m_MadeOf = made;
    m_Made = ground && height > 0.0f && model.vertexCount > 0 && CutFoot(model, materials, materialCount, *terrain);
    if (!m_Made)
    {
        m_Vertices.Reset();
        m_Indices.Reset();
    }
    return m_Made;
}

bool GroundBlendComponent::CutFoot(const Deki3D::Mesh3D& model, const Deki3D::Material3D* materials,
                                   uint16_t materialCount, DekiTerrain::TerrainComponent& terrain)
{
    DEKI_PROFILE_SCOPE_C("rendering", "Ground Blend foot");
    const Stance own(*GetOwner());
    const Stance ground(*terrain.GetOwner());
    // Height is in metres of the world; the Terrain measures in its own.
    const float reach = height / std::max(std::fabs(ground.size.y), 1e-6f);

    // The model's corners: where each stands on the ground and how far
    // above it.
    std::vector<FootCorner> corners(model.vertexCount);
    for (uint32_t v = 0; v < model.vertexCount; ++v)
    {
        const uint8_t* from = static_cast<const uint8_t*>(model.VertexAt(v));
        FootCorner& to = corners[v];
        std::memcpy(&to.position, from + model.layout.positionOffset, sizeof(to.position));
        to.normal = model.sharedNormal;
        if (model.layout.HasNormals())
        {
            std::memcpy(&to.normal, from + model.layout.normalOffset, sizeof(to.normal));
        }
        to.place = ground.In(own.Out(to.position));
        to.above = to.place.y - terrain.HeightAt(to.place.x, to.place.z);
    }
    // Their triangles' feet. Not of a part with holes or laid over what is
    // behind it: the ground would fill the holes.
    GroundFeet feet(terrain);
    for (uint16_t s = 0; s < model.submeshCount; ++s)
    {
        const Deki3D::Submesh3D& part = model.submeshes[s];
        if (part.materialIndex < materialCount &&
            (materials[part.materialIndex].alphaTest || materials[part.materialIndex].opacity < 1.0f))
        {
            continue;
        }
        for (uint32_t i = part.firstIndex; i + 2 < part.firstIndex + part.indexCount && i + 2 < model.indexCount;
             i += 3)
        {
            const FootCorner triangle[3] = { corners[model.IndexAt(i)], corners[model.IndexAt(i + 1)],
                                             corners[model.IndexAt(i + 2)] };
            feet.Add(triangle, reach);
        }
    }
    // The shade's ring on the ground, brought into the model's space.
    struct Spaces
    {
        const Stance& own;
        const Stance& ground;
    };
    const Spaces spaces{ own, ground };
    feet.LayShade(
        [](const void* context, const Deki::Vector3& place)
        {
            const Spaces& in = *static_cast<const Spaces*>(context);
            return in.own.In(in.ground.Out(place));
        },
        &spaces);
    const size_t cornerCount = feet.Corners().size();
    const size_t footCount = feet.Indices().size();
    const size_t indexCount = footCount + feet.Shade().size();
    const size_t indexBytes = cornerCount > 0xFFFFu ? sizeof(uint32_t) : sizeof(uint16_t);
    if (footCount == 0 || cornerCount > 0xFFFFFFFFull || indexCount > 0xFFFFFFFFull ||
        !m_Vertices.Allocate(cornerCount, Deki::Memory::External) ||
        !m_Indices.Allocate(indexCount * indexBytes, Deki::Memory::External))
    {
        return false;
    }
    std::memcpy(m_Vertices.Data(), feet.Corners().data(), cornerCount * sizeof(Deki3D::VertexPNTCD));
    Deki::Vector3 low(1e30f, 1e30f, 1e30f);
    Deki::Vector3 high(-1e30f, -1e30f, -1e30f);
    for (const Deki3D::VertexPNTCD& corner : feet.Corners())
    {
        low = Deki::Vector3(std::min(low.x, corner.position.x), std::min(low.y, corner.position.y),
                            std::min(low.z, corner.position.z));
        high = Deki::Vector3(std::max(high.x, corner.position.x), std::max(high.y, corner.position.y),
                             std::max(high.z, corner.position.z));
    }
    for (size_t i = 0; i < indexCount; ++i)
    {
        const uint32_t index = i < footCount ? feet.Indices()[i] : feet.Shade()[i - footCount];
        if (indexBytes == sizeof(uint32_t))
        {
            std::memcpy(m_Indices.Data() + i * sizeof(uint32_t), &index, sizeof(uint32_t));
        }
        else
        {
            const uint16_t narrow = static_cast<uint16_t>(index);
            std::memcpy(m_Indices.Data() + i * sizeof(uint16_t), &narrow, sizeof(narrow));
        }
    }

    // The foot as the ground, then the shade's ring that follows it.
    m_Parts[0] = Deki3D::Submesh3D{};
    m_Parts[0].indexCount = static_cast<uint32_t>(footCount);
    m_Parts[1] = Deki3D::Submesh3D{};
    m_Parts[1].firstIndex = static_cast<uint32_t>(footCount);
    m_Parts[1].indexCount = static_cast<uint32_t>(indexCount - footCount);
    m_Parts[1].materialIndex = 1;
    m_Mesh = Deki3D::Mesh3D{};
    m_Mesh.vertices = m_Vertices.Data();
    m_Mesh.vertexCount = static_cast<uint32_t>(cornerCount);
    m_Mesh.layout = Deki3D::LayoutPNTCD();
    m_Mesh.indices = m_Indices.Data();
    m_Mesh.indexCount = static_cast<uint32_t>(indexCount);
    m_Mesh.indexBytes = static_cast<uint8_t>(indexBytes);
    m_Mesh.submeshes = m_Parts;
    m_Mesh.submeshCount = indexCount > footCount ? 2 : 1;
    m_Mesh.boundsMin = low;
    m_Mesh.boundsMax = high;
    m_Mesh.revision = Deki3D::NextRevision();

    // How much of the model's size on the screen the foot is high: the ball
    // round its bounds is what the pass measures.
    const Deki::Vector3 size = model.boundsMax - model.boundsMin;
    const float scale = std::max({ std::fabs(own.size.x), std::fabs(own.size.y), std::fabs(own.size.z) });
    m_FootShare = height / std::max(size.Length() * scale, 1e-6f);
    return true;
}

}  // namespace DekiPlacement
