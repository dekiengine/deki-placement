#include "GroundFeet.h"
#include "PlacementAsset.h"
#include "editor/PlacementSource.h"

#include <gtest/gtest.h>

#include <cmath>
#include <cstring>
#include <string>
#include <vector>

using namespace DekiPlacement;

namespace
{

/// A ball of `rings` by `around` faces, all one smooth surface: a model
/// that collapsing edges makes cheaper.
bool Ball(const std::string&, ModelGeometry& out)
{
    constexpr int rings = 12, around = 16;
    out = ModelGeometry{};
    for (int r = 0; r <= rings; ++r)
    {
        const float up = 3.14159265f * static_cast<float>(r) / rings;
        for (int a = 0; a < around; ++a)
        {
            const float turn = 6.2831853f * static_cast<float>(a) / around;
            out.positions.insert(out.positions.end(),
                                 { std::sin(up) * std::cos(turn), std::cos(up), std::sin(up) * std::sin(turn) });
        }
    }
    for (int r = 0; r < rings; ++r)
    {
        for (int a = 0; a < around; ++a)
        {
            const uint32_t a0 = static_cast<uint32_t>(r * around + a);
            const uint32_t a1 = static_cast<uint32_t>(r * around + (a + 1) % around);
            const uint32_t b0 = a0 + around, b1 = a1 + around;
            out.indices.insert(out.indices.end(), { a0, b0, a1, a1, b0, b1 });
        }
    }
    out.submeshes.push_back(PlacementRange{ 0, static_cast<uint32_t>(out.indices.size()) });
    return true;
}

/// Two triangles that share nothing: a model that cannot get cheaper.
bool Shards(const std::string&, ModelGeometry& out)
{
    out = ModelGeometry{};
    out.positions = { 0, 0, 0, 1, 0, 0, 0, 1, 0, 5, 0, 0, 6, 0, 0, 5, 1, 0 };
    out.indices = { 0, 1, 2, 3, 4, 5 };
    out.submeshes.push_back(PlacementRange{ 0, 6 });
    return true;
}

PlacementSource TwoKinds()
{
    PlacementSource source;
    source.AddKind("rock-guid");
    source.AddKind("tree-guid");
    source.kinds[0].spacing = 2.0f;
    source.kinds[1].spacing = 6.0f;
    return source;
}

}  // namespace

TEST(Placement, TheFileKeepsKindsAndObjects)
{
    PlacementSource source = TwoKinds();
    // Every setting of every kind its own, and none as a new kind has it: one
    // the file drops, or mixes up with another, does not come back.
    source.kinds[0].sizeMin = 0.6f;
    source.kinds[0].sizeMax = 1.4f;
    source.kinds[0].lean = 0.75f;
    source.kinds[0].sink = 0.15f;
    source.kinds[0].blend = 0.2f;
    source.kinds[0].farModel = "rock-far-guid";
    source.kinds[0].midModel = "rock-mid-guid";
    source.kinds[0].farImpostor = "rock-impostor-guid";
    source.kinds[1].sizeMin = 0.7f;
    source.kinds[1].sizeMax = 1.9f;
    source.kinds[1].lean = 0.25f;
    source.kinds[1].sink = 0.35f;
    source.kinds[1].blend = 0.1f;
    source.kinds[1].randomTurn = false;
    source.kinds[1].farModel = "tree-far-guid";
    source.kinds[1].midModel = "tree-mid-guid";
    source.kinds[1].farImpostor = "tree-impostor-guid";
    PlacementChance chance;
    // The trees first: once the rocks are down there is no room between them.
    ASSERT_GT(PlaceInDisc(source, 1, 10.0f, -4.0f, 20.0f, 20, 0.0f, chance), 0);
    ASSERT_GT(PlaceInDisc(source, 0, 10.0f, -4.0f, 20.0f, 200, 0.0f, chance), 0);

    std::vector<uint8_t> bytes;
    ASSERT_TRUE(EncodePlacementSource(source, bytes));
    PlacementSource read;
    std::string error;
    ASSERT_TRUE(DecodePlacementSource(bytes.data(), bytes.size(), read, error)) << error;
    ASSERT_EQ(read.kinds.size(), 2u);
    for (size_t k = 0; k < 2; ++k)
    {
        const PlacementSourceKind& was = source.kinds[k];
        const PlacementSourceKind& is = read.kinds[k];
        EXPECT_EQ(is.model, was.model) << "kind " << k;
        EXPECT_FLOAT_EQ(is.sizeMin, was.sizeMin) << "kind " << k;
        EXPECT_FLOAT_EQ(is.sizeMax, was.sizeMax) << "kind " << k;
        EXPECT_EQ(is.randomTurn, was.randomTurn) << "kind " << k;
        EXPECT_FLOAT_EQ(is.spacing, was.spacing) << "kind " << k;
        EXPECT_FLOAT_EQ(is.lean, was.lean) << "kind " << k;
        EXPECT_FLOAT_EQ(is.sink, was.sink) << "kind " << k;
        EXPECT_FLOAT_EQ(is.blend, was.blend) << "kind " << k;
        EXPECT_EQ(is.farModel, was.farModel) << "kind " << k;
        EXPECT_EQ(is.midModel, was.midModel) << "kind " << k;
        EXPECT_EQ(is.farImpostor, was.farImpostor) << "kind " << k;
    }
    ASSERT_EQ(read.placements.size(), source.placements.size());
    for (size_t i = 0; i < source.placements.size(); ++i)
    {
        const PlacedObject& was = source.placements[i];
        const PlacedObject& is = read.placements[i];
        EXPECT_FLOAT_EQ(is.x, was.x) << "object " << i;
        EXPECT_FLOAT_EQ(is.z, was.z) << "object " << i;
        EXPECT_FLOAT_EQ(is.turn, was.turn) << "object " << i;
        EXPECT_FLOAT_EQ(is.size, was.size) << "object " << i;
        EXPECT_EQ(is.kind, was.kind) << "object " << i;
    }

    // A file cut short is not read.
    EXPECT_FALSE(DecodePlacementSource(bytes.data(), bytes.size() - 3, read, error));
}

// Nor is one that is not a placement, one from a later version than this,
// or one with an object of a kind it has not.
TEST(Placement, AFileThatIsNotAPlacementIsNotRead)
{
    PlacementSource source = TwoKinds();
    PlacementChance chance;
    ASSERT_GT(PlaceInDisc(source, 0, 0.0f, 0.0f, 20.0f, 20, 0.0f, chance), 0);
    std::vector<uint8_t> bytes;
    ASSERT_TRUE(EncodePlacementSource(source, bytes));
    PlacementSource read;
    std::string error;

    std::vector<uint8_t> other = bytes;
    other[0] = 'X';  // the magic, "DSCS"
    EXPECT_FALSE(DecodePlacementSource(other.data(), other.size(), read, error));

    other = bytes;
    other[4] = static_cast<uint8_t>(kPlacementSourceVersion + 1);  // the version, little-endian
    EXPECT_FALSE(DecodePlacementSource(other.data(), other.size(), read, error));

    // The last object's kind, two bytes before its last two.
    other = bytes;
    other[other.size() - 4] = 2;
    EXPECT_FALSE(DecodePlacementSource(other.data(), other.size(), read, error));
    EXPECT_TRUE(read.placements.empty());
}

// A model is one kind however often it is added, and there is room for so
// many kinds.
TEST(Placement, AModelIsAddedOnceAndNoMoreKindsThanFit)
{
    PlacementSource source = TwoKinds();
    EXPECT_EQ(source.AddKind("tree-guid"), 1);
    EXPECT_EQ(source.kinds.size(), 2u);
    for (int k = 2; k < kMaxKinds; ++k)
    {
        ASSERT_EQ(source.AddKind("kind-" + std::to_string(k)), k);
    }
    EXPECT_EQ(source.AddKind("one-too-many"), -1);
    EXPECT_EQ(source.kinds.size(), static_cast<size_t>(kMaxKinds));
}

TEST(Placement, AKindsBlendGoesThroughTheFileAndTheBake)
{
    PlacementSource source = TwoKinds();
    source.kinds[0].blend = 0.25f;
    PlacementChance chance;
    ASSERT_GT(PlaceInDisc(source, 0, 0.0f, 0.0f, 20.0f, 50, 0.0f, chance), 0);

    std::vector<uint8_t> bytes;
    ASSERT_TRUE(EncodePlacementSource(source, bytes));
    PlacementSource read;
    std::string error;
    ASSERT_TRUE(DecodePlacementSource(bytes.data(), bytes.size(), read, error)) << error;
    EXPECT_FLOAT_EQ(read.kinds[0].blend, 0.25f);
    EXPECT_FLOAT_EQ(read.kinds[1].blend, 0.0f);

    PlacementAsset baked;
    ASSERT_TRUE(BakePlacement(source, nullptr, baked));
    EXPECT_FLOAT_EQ(baked.Kind(0).blend, 0.25f);
    EXPECT_FLOAT_EQ(baked.Kind(1).blend, 0.0f);
}

// Version 4 of the file had no blend: its kinds are four bytes shorter, and
// read as kinds that blend nothing.
TEST(Placement, AFileFromBeforeBlendReadsWithNone)
{
    PlacementSource source = TwoKinds();
    source.kinds[0].blend = 0.25f;
    source.kinds[1].lean = 0.5f;
    std::vector<uint8_t> bytes;
    ASSERT_TRUE(EncodePlacementSource(source, bytes));
    // The header (16 bytes), then the kinds: each one's blend is its last
    // four bytes.
    const size_t kindBytes = (bytes.size() - 16) / 2;
    std::vector<uint8_t> old(bytes.begin(), bytes.begin() + 16);
    for (size_t k = 0; k < 2; ++k)
    {
        const auto first = bytes.begin() + 16 + static_cast<std::ptrdiff_t>(k * kindBytes);
        old.insert(old.end(), first, first + static_cast<std::ptrdiff_t>(kindBytes - 4));
    }
    old[4] = 4;  // the version, little-endian
    PlacementSource read;
    std::string error;
    ASSERT_TRUE(DecodePlacementSource(old.data(), old.size(), read, error)) << error;
    ASSERT_EQ(read.kinds.size(), 2u);
    EXPECT_EQ(read.kinds[1].model, "tree-guid");
    EXPECT_FLOAT_EQ(read.kinds[1].lean, 0.5f);
    EXPECT_FLOAT_EQ(read.kinds[0].blend, 0.0f);
}

TEST(Placement, TheBrushKeepsObjectsApartAndOnTheGround)
{
    PlacementSource source = TwoKinds();
    PlacementChance chance;
    const int trees = PlaceInDisc(source, 1, 0.0f, 0.0f, 30.0f, 40, 40.0f, chance);
    const int rocks = PlaceInDisc(source, 0, 0.0f, 0.0f, 30.0f, 4000, 40.0f, chance);
    EXPECT_GT(rocks, 50);
    EXPECT_GT(trees, 0);
    for (size_t a = 0; a < source.placements.size(); ++a)
    {
        const PlacedObject& p = source.placements[a];
        EXPECT_LE(std::fabs(p.x), 20.0f);
        EXPECT_LE(std::fabs(p.z), 20.0f);
        EXPECT_LE(std::hypot(p.x, p.z), 30.0f + 1e-3f);
        for (size_t b = a + 1; b < source.placements.size(); ++b)
        {
            const PlacedObject& q = source.placements[b];
            const float least = (source.kinds[p.kind].spacing + source.kinds[q.kind].spacing) * 0.5f;
            EXPECT_GE(std::hypot(p.x - q.x, p.z - q.z), least - 1e-3f);
        }
    }
    // A disc as good as full takes next to nothing more.
    PlaceInDisc(source, 0, 0.0f, 0.0f, 30.0f, 40000, 40.0f, chance);
    EXPECT_LE(PlaceInDisc(source, 0, 0.0f, 0.0f, 30.0f, 2000, 40.0f, chance), 2);
}

TEST(Placement, ShiftTakesOutWhatIsUnderTheBrush)
{
    PlacementSource source = TwoKinds();
    PlacementChance chance;
    PlaceInDisc(source, 1, 0.0f, 0.0f, 30.0f, 60, 0.0f, chance);
    PlaceInDisc(source, 0, 0.0f, 0.0f, 30.0f, 2000, 0.0f, chance);
    const auto under = [&](int kind)
    {
        int count = 0;
        for (const PlacedObject& p : source.placements)
        {
            count += p.kind == kind && std::hypot(p.x, p.z) <= 10.0f ? 1 : 0;
        }
        return count;
    };
    const int rocks = under(0);
    ASSERT_GT(rocks, 0);
    const size_t all = source.placements.size();
    // Of one kind: the other kind's stay.
    const int trees = RemoveInDisc(source, 0.0f, 0.0f, 10.0f, 1);
    EXPECT_GT(trees, 0);
    EXPECT_EQ(under(1), 0);
    EXPECT_EQ(under(0), rocks);
    const int rest = RemoveInDisc(source, 0.0f, 0.0f, 10.0f);
    EXPECT_EQ(rest, rocks);
    EXPECT_EQ(source.placements.size(), all - static_cast<size_t>(trees + rest));
    for (const PlacedObject& p : source.placements)
    {
        EXPECT_GT(std::hypot(p.x, p.z), 10.0f);
    }
}

TEST(Placement, RemovingAKindTakesItsObjectsAndRenumbersTheRest)
{
    PlacementSource source = TwoKinds();
    PlacementChance chance;
    PlaceInDisc(source, 1, 0.0f, 0.0f, 30.0f, 40, 0.0f, chance);
    const size_t trees = source.placements.size();
    PlaceInDisc(source, 0, 0.0f, 0.0f, 30.0f, 500, 0.0f, chance);
    ASSERT_GT(trees, 0u);
    ASSERT_GT(source.placements.size(), trees);
    source.RemoveKind(0);
    ASSERT_EQ(source.kinds.size(), 1u);
    EXPECT_EQ(source.kinds[0].model, "tree-guid");
    EXPECT_EQ(source.placements.size(), trees);
    EXPECT_TRUE(source.Valid());
}

TEST(Placement, ASmoothModelGetsCheaperLevelsOfItsOwnCorners)
{
    PlacementSource source;
    source.AddKind("ball");
    source.kinds[0].lean = 1.0f;
    PlacementChance chance;
    PlaceInDisc(source, 0, 0.0f, 0.0f, 10.0f, 50, 0.0f, chance);
    const ModelReader models = Ball;
    PlacementAsset baked;
    ASSERT_TRUE(BakePlacement(source, &models, baked));
    ASSERT_EQ(baked.KindCount(), 1u);
    EXPECT_FLOAT_EQ(baked.Kind(0).lean, 1.0f);
    ASSERT_EQ(baked.Kind(0).submeshCount, 1u);
    ModelGeometry ball;
    Ball("", ball);
    const PlacementRange& half = *baked.Range(0, 0, 0);
    const PlacementRange& fifth = *baked.Range(0, 1, 0);
    EXPECT_LT(half.indexCount, ball.indices.size());
    EXPECT_LT(fifth.indexCount, half.indexCount);
    // How far each level strays from the ball: some, the cheaper more, and
    // less than the ball is across. Not how much: many of its edges cost the
    // same to collapse, and which goes first is the standard library's to
    // say. The cheaper level strays from half its radius to nearly all of it.
    EXPECT_GT(baked.Kind(0).error[0], 0.0f);
    EXPECT_GE(baked.Kind(0).error[1], baked.Kind(0).error[0]);
    EXPECT_LT(baked.Kind(0).error[1], 2.0f);
    for (uint32_t i = 0; i < baked.IndexCount(); ++i)
    {
        EXPECT_LT(baked.Indices()[i], ball.positions.size() / 3);
    }

    // And the baked file reads back the same.
    Deki::Buffer<uint8_t> bytes;
    ASSERT_TRUE(baked.Encode(bytes));
    PlacementAsset read;
    ASSERT_TRUE(read.LoadFromMemory(bytes.Data(), bytes.Count()));
    EXPECT_EQ(read.PlacementCount(), baked.PlacementCount());
    EXPECT_EQ(read.IndexCount(), baked.IndexCount());
    EXPECT_STREQ(read.Kind(0).model, "ball");
    EXPECT_EQ(read.Range(0, 1, 0)->indexCount, fifth.indexCount);
    EXPECT_FLOAT_EQ(read.Kind(0).error[1], baked.Kind(0).error[1]);
    EXPECT_FALSE(read.LoadFromMemory(bytes.Data(), bytes.Count() - 1));
}

TEST(Placement, AModelThatGetsNoCheaperHasNoLevels)
{
    PlacementSource source;
    source.AddKind("shards");
    PlacementChance chance;
    PlaceInDisc(source, 0, 0.0f, 0.0f, 10.0f, 20, 0.0f, chance);
    const ModelReader models = Shards;
    PlacementAsset baked;
    ASSERT_TRUE(BakePlacement(source, &models, baked));
    EXPECT_EQ(baked.Kind(0).submeshCount, 0u);
    EXPECT_EQ(baked.IndexCount(), 0u);
    EXPECT_EQ(baked.Range(0, 0, 0), nullptr);
    // Nor has one whose model cannot be read, though the reader got part of
    // the way, or a bake without models.
    const ModelReader unreadable = [](const std::string& guid, ModelGeometry& out)
    {
        Ball(guid, out);
        return false;
    };
    PlacementAsset unread;
    ASSERT_TRUE(BakePlacement(source, &unreadable, unread));
    EXPECT_EQ(unread.Kind(0).submeshCount, 0u);
    EXPECT_EQ(unread.IndexCount(), 0u);
    PlacementAsset plain;
    ASSERT_TRUE(BakePlacement(source, nullptr, plain));
    EXPECT_EQ(plain.Kind(0).submeshCount, 0u);
    EXPECT_EQ(plain.PlacementCount(), source.placements.size());
}

namespace
{

/// A corner of a wall standing on level ground at height 0: `up` over it.
FootCorner WallCorner(float along, float up)
{
    FootCorner corner;
    corner.position = Deki::Vector3(along, up, 0.0f);
    corner.normal = Deki::Vector3(0.0f, 0.0f, 1.0f);
    corner.place = corner.position;
    corner.above = up;
    return corner;
}

}  // namespace

// How much of the ground shows on a model: all of it at the ground and
// under it, none where its reach ends.
TEST(GroundFeet, TheGroundShowsLessTheHigherUp)
{
    EXPECT_FLOAT_EQ(GroundShare(-1.0f, 0.4f), 1.0f);
    EXPECT_FLOAT_EQ(GroundShare(0.0f, 0.4f), 1.0f);
    EXPECT_FLOAT_EQ(GroundShare(0.2f, 0.4f), 0.5f);
    EXPECT_FLOAT_EQ(GroundShare(0.4f, 0.4f), 0.0f);
    EXPECT_FLOAT_EQ(GroundShare(3.0f, 0.4f), 0.0f);
    EXPECT_FLOAT_EQ(GroundShare(0.1f, 0.0f), 0.0f) << "no reach, no ground";
}

// A wall with corners only deep under the ground and at its top is cut
// where the ground's reach ends, a little under the ground and along it:
// the foot is the band between, whatever corners the model has.
TEST(GroundFeet, ATallTriangleIsCutToTheBandAtTheGround)
{
    const float reach = 0.4f;
    const FootCorner wall[3] = { WallCorner(0.0f, -2.0f), WallCorner(1.0f, -2.0f), WallCorner(0.5f, 3.0f) };
    const FootPieces pieces = CutFoot(wall, reach);
    ASSERT_GE(pieces.counts[0], 3);
    ASSERT_GE(pieces.counts[1], 3);
    for (int i = 0; i < pieces.counts[0]; ++i)
    {
        EXPECT_GE(pieces.corners[0][i].above, -reach * kFootUnder - 1e-5f);
        EXPECT_LE(pieces.corners[0][i].above, 1e-5f) << "the piece under the ground";
    }
    bool atTheGround = false, atTheEnd = false;
    for (int i = 0; i < pieces.counts[1]; ++i)
    {
        const FootCorner& corner = pieces.corners[1][i];
        EXPECT_GE(corner.above, -1e-5f);
        EXPECT_LE(corner.above, reach + 1e-5f) << "the piece over it";
        EXPECT_NEAR(corner.position.y, corner.above, 1e-5f) << "a corner made on an edge lies on it";
        atTheGround = atTheGround || std::fabs(corner.above) < 1e-5f;
        atTheEnd = atTheEnd || std::fabs(corner.above - reach) < 1e-5f;
    }
    EXPECT_TRUE(atTheGround) << "cut along the ground: all of the ground shows from there down";
    EXPECT_TRUE(atTheEnd);
}

// Nothing of a triangle over the ground's reach, nor of one deep under the
// ground.
TEST(GroundFeet, ATriangleAwayFromTheGroundHasNoFoot)
{
    const FootCorner over[3] = { WallCorner(0.0f, 0.5f), WallCorner(1.0f, 0.6f), WallCorner(0.5f, 2.0f) };
    const FootCorner deep[3] = { WallCorner(0.0f, -3.0f), WallCorner(1.0f, -2.0f), WallCorner(0.5f, -1.0f) };
    for (const FootCorner* triangle : { over, deep })
    {
        const FootPieces pieces = CutFoot(triangle, 0.4f);
        EXPECT_LT(pieces.counts[0], 3);
        EXPECT_LT(pieces.counts[1], 3);
    }
}

// Two triangles that share an edge make the same corners on it, bit for
// bit, whichever way round each has the edge: the feet weld them into one.
TEST(GroundFeet, TwoTrianglesCutTheirSharedEdgeAlike)
{
    const FootCorner low = WallCorner(0.3f, -1.7f), high = WallCorner(0.9f, 2.3f);
    const FootCorner left[3] = { low, high, WallCorner(-1.0f, 0.2f) };
    const FootCorner right[3] = { high, low, WallCorner(2.0f, 0.1f) };
    const FootPieces a = CutFoot(left, 0.4f);
    const FootPieces b = CutFoot(right, 0.4f);
    // The shared edge's corners: on the line from `low` to `high`.
    const auto onEdge = [&](const FootCorner& corner)
    {
        const float t = (corner.position.y - low.position.y) / (high.position.y - low.position.y);
        return std::fabs(corner.position.x - (low.position.x + (high.position.x - low.position.x) * t)) < 1e-4f;
    };
    int shared = 0;
    for (int piece = 0; piece < 2; ++piece)
    {
        for (int i = 0; i < a.counts[piece]; ++i)
        {
            if (!onEdge(a.corners[piece][i]))
            {
                continue;
            }
            bool same = false;
            for (int j = 0; j < b.counts[piece]; ++j)
            {
                same = same || std::memcmp(&a.corners[piece][i].position, &b.corners[piece][j].position,
                                           sizeof(Deki::Vector3)) == 0;
            }
            EXPECT_TRUE(same) << "piece " << piece << " corner " << i;
            ++shared;
        }
    }
    EXPECT_GE(shared, 4) << "the edge crosses the ground and both ends of the band";
}

// A wall that crosses the ground meets it along a line, and its shade goes
// out from there the way the wall faces, whichever way round its corners go.
TEST(GroundFeet, AWallsShadeGoesOutTheWayItFaces)
{
    const FootCorner wall[3] = { WallCorner(0.0f, -2.0f), WallCorner(1.0f, -2.0f), WallCorner(0.5f, 3.0f) };
    const FootCorner turned[3] = { wall[1], wall[0], wall[2] };
    for (const FootCorner* triangle : { wall, turned })
    {
        const FootPieces pieces = CutFoot(triangle, 0.4f);
        Deki::Vector3 ends[2], out;
        ASSERT_TRUE(TouchOf(triangle, pieces, ends, out));
        EXPECT_NEAR(ends[0].y, 0.0f, 1e-5f);
        EXPECT_NEAR(ends[1].y, 0.0f, 1e-5f);
        EXPECT_GT(std::fabs(ends[1].x - ends[0].x), 0.1f) << "along the wall";
        EXPECT_NEAR(out.x, 0.0f, 1e-5f);
        EXPECT_NEAR(out.y, 0.0f, 1e-5f);
        EXPECT_NEAR(out.z, 1.0f, 1e-5f) << "as the wall's normal";
    }
}

// A triangle that does not cross the ground has no edge on it.
TEST(GroundFeet, ATriangleOverTheGroundTouchesNothing)
{
    const FootCorner over[3] = { WallCorner(0.0f, 0.1f), WallCorner(1.0f, 0.1f), WallCorner(0.5f, 3.0f) };
    Deki::Vector3 ends[2], out;
    EXPECT_FALSE(TouchOf(over, CutFoot(over, 0.4f), ends, out));
}

// The shade is all there where the model meets the ground, most of it gone
// by its middle, and none where it ends.
TEST(GroundFeet, TheShadeFallsOffFastAndEndsAtNothing)
{
    EXPECT_FLOAT_EQ(ShadeLeft(-0.5f), 1.0f);
    EXPECT_FLOAT_EQ(ShadeLeft(0.0f), 1.0f);
    EXPECT_NEAR(ShadeLeft(kShadeMiddle), kShadeAtMiddle, 1e-5f);
    EXPECT_FLOAT_EQ(ShadeLeft(1.0f), 0.0f);
    EXPECT_FLOAT_EQ(ShadeLeft(2.0f), 0.0f);
    EXPECT_GT(ShadeLeft(0.1f), ShadeLeft(0.2f));
    EXPECT_GT(ShadeLeft(0.6f), ShadeLeft(0.9f));
    EXPECT_LT(ShadeLeft(0.5f), 0.5f) << "less than half of it is left half way";
}

// A band of a wall between two heights over the ground: every corner in
// it, and corners on both of its edges.
TEST(GroundFeet, ABandOfATriangleLiesBetweenItsTwoHeights)
{
    const FootCorner wall[3] = { WallCorner(0.0f, -2.0f), WallCorner(1.0f, -2.0f), WallCorner(0.5f, 3.0f) };
    FootCorner band[kMostFootCorners];
    const int corners = CutBand(wall, 0.2f, 0.7f, band);
    ASSERT_GE(corners, 3);
    bool low = false, high = false;
    for (int i = 0; i < corners; ++i)
    {
        EXPECT_GE(band[i].above, 0.2f - 1e-5f);
        EXPECT_LE(band[i].above, 0.7f + 1e-5f);
        low = low || std::fabs(band[i].above - 0.2f) < 1e-5f;
        high = high || std::fabs(band[i].above - 0.7f) < 1e-5f;
    }
    EXPECT_TRUE(low);
    EXPECT_TRUE(high);
    EXPECT_LT(CutBand(wall, 3.5f, 4.0f, band), 3) << "nothing of it is that high";
}
