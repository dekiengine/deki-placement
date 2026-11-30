#pragma once

// A .scatter file as it is authored: the kinds of object, each a model with
// how the brush lays it, and where every object is. The editor bakes it into
// what a game loads (ScatterAsset.h), adding each model's cheaper levels of
// detail.
//
// Everything here is plain data and sums, so the brush, the tools and the
// tests share it.

#ifdef DEKI_EDITOR

#include "../ScatterAsset.h"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace DekiScatter
{

constexpr uint32_t kScatterSourceVersion = 1;

struct ScatterSourceKind
{
    std::string model;  // the model's GUID
    // What the brush gives each new object: a size between these, times the
    // model's own, and a turn of its own when Random Turn is on.
    float sizeMin = 0.8f;
    float sizeMax = 1.2f;
    bool randomTurn = true;
    // The least room between two objects, in metres: the brush lays none
    // nearer another than this.
    float spacing = 4.0f;
    // How every object of the kind sits (ScatterKind's lean and sink).
    float lean = 0.0f;
    float sink = 0.0f;
};

struct ScatterSource
{
    std::vector<ScatterSourceKind> kinds;
    std::vector<ScatterPlacement> placements;

    /// The kind of that model, or -1.
    int FindKind(const std::string& model) const;
    /// The kind of that model, added when there is none; -1 with no room.
    int AddKind(const std::string& model);
    /// Takes a kind out with its objects; later kinds move down.
    void RemoveKind(int kind);
    bool Valid() const;
};

/// The file's bytes, and back. Decode says why it cannot read one.
bool EncodeScatterSource(const ScatterSource& source, std::vector<uint8_t>& out);
bool DecodeScatterSource(const uint8_t* data, size_t size, ScatterSource& out, std::string& error);

/// Numbers by chance from a seed, the same each time.
struct ScatterChance
{
    uint32_t state = 1;
    /// 0 to 1.
    float Next();
};

/// Lays objects of `kind` in the disc of `radius` round (x, z): `tries`
/// places by chance, each kept unless another object is nearer than their
/// kinds' spacing or it is off ground `extent` to a side (0: no edge).
/// Returns how many it laid.
int PlaceInDisc(ScatterSource& source, int kind, float x, float z, float radius, int tries, float extent,
                ScatterChance& chance);
/// Takes out the objects in the disc: of `kind`, or of every kind with -1.
/// Returns how many.
int RemoveInDisc(ScatterSource& source, float x, float z, float radius, int kind = -1);

/// A model as its cheaper levels are made from it.
struct ModelGeometry
{
    std::vector<float> positions;  // x, y, z a corner
    std::vector<uint32_t> indices;
    std::vector<ScatterRange> submeshes;  // each one's part of the indices
};

/// Gives the model with that GUID; false when it cannot.
using ModelReader = std::function<bool(const std::string& guid, ModelGeometry& out)>;

/// Bakes `source` into `out`. With `models`, each kind gets its cheaper
/// levels, made by collapsing the model's edges; a model that does not get
/// much cheaper (one all hard edges) is left without, and is drawn whole.
bool BakeScatter(const ScatterSource& source, const ModelReader* models, ScatterAsset& out);

}  // namespace DekiScatter

#endif  // DEKI_EDITOR
