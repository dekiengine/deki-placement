#include "PlacementAsset.h"
#include "editor/PlacementSource.h"

#include <gtest/gtest.h>

#include <cmath>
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
    source.kinds[1].lean = 0.25f;
    source.kinds[1].randomTurn = false;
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
    EXPECT_EQ(read.kinds[1].model, "tree-guid");
    EXPECT_FLOAT_EQ(read.kinds[1].lean, 0.25f);
    EXPECT_FALSE(read.kinds[1].randomTurn);
    ASSERT_EQ(read.placements.size(), source.placements.size());
    EXPECT_FLOAT_EQ(read.placements.back().x, source.placements.back().x);
    EXPECT_EQ(read.placements.back().kind, source.placements.back().kind);

    // A file cut short is not read.
    EXPECT_FALSE(DecodePlacementSource(bytes.data(), bytes.size() - 3, read, error));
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
    const size_t all = source.placements.size();
    const int trees = RemoveInDisc(source, 0.0f, 0.0f, 10.0f, 1);
    EXPECT_GT(trees, 0);
    const int rest = RemoveInDisc(source, 0.0f, 0.0f, 10.0f);
    EXPECT_GT(rest, 0);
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
    // less than the ball is across.
    EXPECT_GT(baked.Kind(0).error[0], 0.0f);
    EXPECT_GE(baked.Kind(0).error[1], baked.Kind(0).error[0]);
    EXPECT_LT(baked.Kind(0).error[1], 1.0f);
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
    // Nor has one whose model cannot be read, or a bake without models.
    PlacementAsset plain;
    ASSERT_TRUE(BakePlacement(source, nullptr, plain));
    EXPECT_EQ(plain.Kind(0).submeshCount, 0u);
    EXPECT_EQ(plain.PlacementCount(), source.placements.size());
}
