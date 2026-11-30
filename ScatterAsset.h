#pragma once

// Objects scattered on the ground as a game loads them: what the editor
// baked from a .scatter file (editor/ScatterSource.h).
//
//   the kinds       each a model, by its GUID, with how it sits on the
//                   ground and its cheaper levels of detail
//   the placements  where each object is, how it is turned and how large,
//                   and which kind it is
//   the levels      each kind's model drawn with fewer triangles, as lists
//                   of the model's own corners: nothing of a model is copied
//                   here, and a level costs its indices alone
//
// The places are x and z on the ground; the Scatter stands each object on
// the Terrain when the scene loads (TerrainComponent's HeightAt), so the
// ground can be shaped again without the objects being painted again.

#include "DekiScatterAPI.h"

#include <deki/providers/Buffer.h>

#include <cstddef>
#include <cstdint>

namespace DekiScatter
{

constexpr uint32_t kScatterAssetVersion = 1;
/// A model's GUID with its end.
constexpr int kGuidChars = 40;
/// The cheaper levels a kind has besides its whole model.
constexpr int kCheaperLevels = 2;
constexpr int kMaxKinds = 64;

/// One kind of object: a model and how its objects sit on the ground.
struct ScatterKind
{
    char model[kGuidChars] = {};
    // How far an object leans with the ground under it: 0 stands straight
    // up, as a tree does, 1 lies flat on the slope, as a rock does.
    float lean = 0.0f;
    // How far it is sunk into the ground, as a share of its height.
    float sink = 0.0f;
    // Its cheaper levels: where each one's ranges start in the ranges, a
    // range a submesh of the model. 0 submeshes: it has none, and is drawn
    // whole at any distance.
    uint32_t firstRange = 0;
    uint32_t submeshCount = 0;
};

struct ScatterPlacement
{
    float x = 0.0f;  // on the ground, in the Terrain's own space
    float z = 0.0f;
    float turn = 0.0f;  // round its own up, in radians
    float size = 1.0f;  // times its model's
    uint16_t kind = 0;
    uint16_t padding = 0;
};

/// Part of a cheaper level: the triangles of one submesh of the model, as
/// indices of the model's own corners.
struct ScatterRange
{
    uint32_t firstIndex = 0;
    uint32_t indexCount = 0;
};

struct ScatterAssetHeader
{
    char magic[4] = {};  // "DSCB"
    uint32_t version = 0;
    uint32_t kindCount = 0;
    uint32_t placementCount = 0;
    uint32_t rangeCount = 0;
    uint32_t indexCount = 0;
};

class DEKI_SCATTER_API ScatterAsset
{
public:
    static constexpr const char* kAssetTypeName = "Scatter";

    ScatterAsset() = default;
    ScatterAsset(const ScatterAsset&) = delete;
    ScatterAsset& operator=(const ScatterAsset&) = delete;

    bool LoadFromMemory(const uint8_t* data, size_t size);
    bool LoadFromFile(const char* path);

    /// Takes what the editor baked. A kind's ranges are its cheaper levels
    /// one after the other, kCheaperLevels of them, `submeshCount` ranges
    /// each. False, and empty, when it does not fit or there is no memory.
    bool Adopt(const ScatterKind* kinds, uint32_t kindCount, const ScatterPlacement* placements,
               uint32_t placementCount, const ScatterRange* ranges, uint32_t rangeCount, const uint32_t* indices,
               uint32_t indexCount);
    /// The file LoadFromMemory reads.
    bool Encode(Deki::Buffer<uint8_t>& out) const;

    uint32_t KindCount() const { return static_cast<uint32_t>(m_Kinds.Count()); }
    const ScatterKind& Kind(uint32_t kind) const { return m_Kinds[kind]; }
    uint32_t PlacementCount() const { return static_cast<uint32_t>(m_Placements.Count()); }
    const ScatterPlacement* Placements() const { return m_Placements.Data(); }
    /// The range of `kind`'s cheaper level `level` (0 the less cheap) for
    /// its model's submesh `submesh`, or null when the kind has no levels.
    const ScatterRange* Range(uint32_t kind, int level, uint32_t submesh) const;
    const uint32_t* Indices() const { return m_Indices.Data(); }
    uint32_t IndexCount() const { return static_cast<uint32_t>(m_Indices.Count()); }

    /// Changes whenever the scatter is loaded or adopted again.
    uint32_t Revision() const { return m_Revision; }

private:
    bool Fail(const char* why);
    void Clear();
    /// Whether every number points inside what there is.
    bool Sound() const;

    Deki::Buffer<ScatterKind> m_Kinds;
    Deki::Buffer<ScatterPlacement> m_Placements;
    Deki::Buffer<ScatterRange> m_Ranges;
    Deki::Buffer<uint32_t> m_Indices;
    uint32_t m_Revision = 0;
};

/// Registers the "Scatter" loader with the engine's AssetManager; safe to
/// call more than once.
DEKI_SCATTER_API void DekiScatterRegisterAssetLoader();

}  // namespace DekiScatter
