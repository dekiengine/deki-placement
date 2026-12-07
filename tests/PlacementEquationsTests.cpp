// The sums of a placement, each checked against its statement with numbers
// worked by hand: where the brush lays an object and how far apart, how an
// object stands, how far a point is from a triangle, how the ground and the
// shade fade up a model and out from it, and which level of detail a square
// is drawn at from how far off. The files and meshes made of them may change
// from release to release; these are the sums.

#include "PlacementEquations.h"

#include <gtest/gtest.h>

#include <cmath>

namespace
{

namespace E = DekiPlacement::Equations;
using DekiPlacement::kShadeAtMiddle;
using DekiPlacement::kShadeMiddle;
using DekiPlacement::kShadeSharpest;
using Deki::Vector3;

constexpr float kNear = 1e-5f;
constexpr float kPi = 3.14159265f;

void ExpectNear(const Vector3& is, const Vector3& was)
{
    EXPECT_NEAR(is.x, was.x, kNear);
    EXPECT_NEAR(is.y, was.y, kNear);
    EXPECT_NEAR(is.z, was.z, kNear);
}

// ---------------------------------------------------------------- the brush

// x ^= x << 13; x ^= x >> 17; x ^= x << 5; the number (x & 0xFFFFFF) / 0xFFFFFF.
TEST(PlacementEquations, TheChanceIsMarsagliasXorshift)
{
    // From 1: 0x2001 after the first shift, unchanged by the second, and
    // 0x2001 ^ 0x40020 after the third.
    uint32_t state = 1;
    EXPECT_NEAR(E::NextChance(state), 270369.0f / 16777215.0f, 1e-7f);
    EXPECT_EQ(state, 0x00042021u);
    // Then 0x04080601: past 24 bits, of which the low 24 make the number.
    EXPECT_NEAR(E::NextChance(state), static_cast<float>(0x080601) / 16777215.0f, 1e-7f);
    EXPECT_EQ(state, 0x04080601u);
    // Then 0x9DCCA8C5: its 24th bit is in the number.
    EXPECT_NEAR(E::NextChance(state), static_cast<float>(0xCCA8C5) / 16777215.0f, 1e-7f);
    EXPECT_EQ(state, 0x9DCCA8C5u);
}

TEST(PlacementEquations, AChanceOfZeroStaysZero)
{
    uint32_t state = 0;
    EXPECT_EQ(E::NextChance(state), 0.0f);
    EXPECT_EQ(state, 0u);
}

// angle = round * 2 pi; out = sqrt(chance) * radius; (x + cos(angle) out, z + sin(angle) out)
TEST(PlacementEquations, ThePlaceInTheDiscIsSoMuchOfATurnRoundAndTheRootOfAChanceOut)
{
    const E::DiscPlace east = E::InDisc(3.0f, -1.0f, 5.0f, 0.0f, 0.36f);  // 0.6 of the way out
    EXPECT_NEAR(east.x, 6.0f, kNear);
    EXPECT_NEAR(east.z, -1.0f, kNear);
    const E::DiscPlace quarter = E::InDisc(0.0f, 0.0f, 10.0f, 0.25f, 1.0f);  // on the edge, a quarter round
    EXPECT_NEAR(quarter.x, 0.0f, kNear);
    EXPECT_NEAR(quarter.z, 10.0f, kNear);
    // A chance of a quarter is half way out: as many places fall inside
    // half the radius as its quarter of the disc's area.
    const E::DiscPlace half = E::InDisc(1.0f, 2.0f, 4.0f, 0.5f, 0.25f);
    EXPECT_NEAR(half.x, -1.0f, kNear);
    EXPECT_NEAR(half.z, 2.0f, kNear);
    const E::DiscPlace middle = E::InDisc(1.0f, 2.0f, 4.0f, 0.7f, 0.0f);
    EXPECT_NEAR(middle.x, 1.0f, kNear);
    EXPECT_NEAR(middle.z, 2.0f, kNear);
}

// turn = chance * 2 pi; size = sizeMin + (sizeMax - sizeMin) * chance
TEST(PlacementEquations, AChanceGivesATurnAndASizeBetweenTheKindsTwo)
{
    EXPECT_NEAR(E::TurnOf(0.0f), 0.0f, kNear);
    EXPECT_NEAR(E::TurnOf(0.25f), 0.5f * kPi, kNear);
    EXPECT_NEAR(E::TurnOf(1.0f), 2.0f * kPi, kNear);
    EXPECT_NEAR(E::SizeOf(0.8f, 1.2f, 0.0f), 0.8f, kNear);
    EXPECT_NEAR(E::SizeOf(0.8f, 1.2f, 1.0f), 1.2f, kNear);
    EXPECT_NEAR(E::SizeOf(0.5f, 1.75f, 0.4f), 1.0f, kNear);
}

// least = (spacing_a + spacing_b) / 2; too near when dx^2 + dz^2 < least^2
TEST(PlacementEquations, TwoKindsKeepHalfOfEachOnesSpacing)
{
    EXPECT_NEAR(E::LeastRoom(4.0f, 4.0f), 4.0f, kNear);
    EXPECT_NEAR(E::LeastRoom(2.0f, 6.0f), 4.0f, kNear);
    EXPECT_NEAR(E::LeastRoom(6.0f, 2.0f), 4.0f, kNear);
    // 3 and 4 apart is 5 apart.
    EXPECT_FALSE(E::Nearer(3.0f, 4.0f, 5.0f)) << "just far enough";
    EXPECT_TRUE(E::Nearer(3.0f, 4.0f, 5.01f));
    EXPECT_TRUE(E::Nearer(-3.0f, -4.0f, 5.01f));
    EXPECT_FALSE(E::Nearer(-3.0f, 4.0f, 4.99f));
}

// in the disc when dx^2 + dz^2 <= radius^2
TEST(PlacementEquations, TheEraserTakesWhatIsInItsDiscItsEdgeToo)
{
    EXPECT_TRUE(E::InsideDisc(3.0f, 4.0f, 5.0f));
    EXPECT_TRUE(E::InsideDisc(-3.0f, 4.0f, 5.0f));
    EXPECT_TRUE(E::InsideDisc(0.0f, 0.0f, 0.0f));
    EXPECT_FALSE(E::InsideDisc(3.0f, -4.0f, 4.99f));
}

// off when |x| > extent / 2 or |z| > extent / 2, with an extent
TEST(PlacementEquations, AnObjectPastTheGroundsEdgeIsOff)
{
    EXPECT_FALSE(E::OffGround(20.0f, -20.0f, 40.0f)) << "on the edge";
    EXPECT_TRUE(E::OffGround(20.5f, 0.0f, 40.0f));
    EXPECT_TRUE(E::OffGround(-20.5f, 0.0f, 40.0f));
    EXPECT_TRUE(E::OffGround(0.0f, 20.5f, 40.0f));
    EXPECT_TRUE(E::OffGround(0.0f, -20.5f, 40.0f));
    EXPECT_FALSE(E::OffGround(1000.0f, 1000.0f, 0.0f)) << "ground of 0 has no edge";
}

// ---------------------------------------------------------------- the bake

// The distance to the nearest point of the triangle: a corner, an edge or the face.
TEST(PlacementEquations, APointIsAsFarFromATriangleAsFromItsNearestPart)
{
    const float a[3] = { 0.0f, 0.0f, 0.0f }, b[3] = { 1.0f, 0.0f, 0.0f }, c[3] = { 0.0f, 1.0f, 0.0f };
    const auto from = [&](float x, float y, float z)
    {
        const float p[3] = { x, y, z };
        return E::DistanceToTriangle(p, a, b, c);
    };
    const float root2 = std::sqrt(2.0f);
    EXPECT_NEAR(from(-1.0f, -1.0f, 0.0f), root2, kNear) << "corner a";
    EXPECT_NEAR(from(2.0f, -1.0f, 0.0f), root2, kNear) << "corner b";
    EXPECT_NEAR(from(-1.0f, 2.0f, 0.0f), root2, kNear) << "corner c";
    // Just past each corner, nearer one of its edges than the other.
    EXPECT_NEAR(from(-1.0f, -0.5f, 0.0f), std::sqrt(1.25f), kNear) << "corner a";
    EXPECT_NEAR(from(1.25f, -0.5f, 0.0f), std::sqrt(0.3125f), kNear) << "corner b";
    EXPECT_NEAR(from(-0.5f, 1.25f, 0.0f), std::sqrt(0.3125f), kNear) << "corner c";
    EXPECT_NEAR(from(0.5f, -1.0f, 0.0f), 1.0f, kNear) << "edge ab, at (0.5, 0, 0)";
    EXPECT_NEAR(from(-1.0f, 0.5f, 0.0f), 1.0f, kNear) << "edge ac, at (0, 0.5, 0)";
    EXPECT_NEAR(from(1.0f, 1.0f, 0.0f), std::sqrt(0.5f), kNear) << "edge bc, at (0.5, 0.5, 0)";
    EXPECT_NEAR(from(1.0f, 0.5f, 0.0f), std::sqrt(0.125f), kNear) << "edge bc, at (0.75, 0.25, 0)";
    EXPECT_NEAR(from(0.25f, 0.25f, 2.0f), 2.0f, kNear) << "over the face";
    EXPECT_NEAR(from(0.25f, 0.5f, 0.0f), 0.0f, kNear) << "on the face";
    EXPECT_NEAR(from(0.5f, -1.0f, 3.0f), std::sqrt(10.0f), kNear) << "edge ab, off the plane";
    EXPECT_NEAR(from(1.0f, 1.0f, -1.0f), std::sqrt(1.5f), kNear) << "edge bc, off the plane";
}

// ---------------------------------------------------------------- standing

// origin_y = ground - sink * size * height
TEST(PlacementEquations, AnObjectSinksAShareOfItsHeight)
{
    EXPECT_NEAR(E::FootHeight(10.0f, 0.0f, 2.0f, 4.0f), 10.0f, kNear);
    EXPECT_NEAR(E::FootHeight(10.0f, 0.25f, 2.0f, 4.0f), 8.0f, kNear);  // a quarter of 8
    EXPECT_NEAR(E::FootHeight(-3.0f, 0.5f, 1.0f, 2.0f), -4.0f, kNear);
}

// up = normalize(up + (normal - up) * min(lean, 1))
TEST(PlacementEquations, AnObjectLeansTowardsTheGroundsNormalByLean)
{
    const Vector3 slope = Vector3(0.6f, 0.8f, 0.0f);
    ExpectNear(E::LeanedUp(slope, 0.0f), Vector3(0.0f, 1.0f, 0.0f));
    ExpectNear(E::LeanedUp(slope, 1.0f), slope);
    ExpectNear(E::LeanedUp(slope, 3.0f), slope);
    // Half way to lying on its side: (0.5, 0.5, 0), a unit long.
    ExpectNear(E::LeanedUp(Vector3(1.0f, 0.0f, 0.0f), 0.5f), Vector3(std::sqrt(0.5f), std::sqrt(0.5f), 0.0f));
}

// right = (cos t, 0, -sin t) less its part along up, a unit long; forward = right x up
TEST(PlacementEquations, AnObjectTurnsRoundItsOwnUp)
{
    Vector3 right, forward;
    E::TurnedAxes(0.0f, Vector3(0.0f, 1.0f, 0.0f), right, forward);
    ExpectNear(right, Vector3(1.0f, 0.0f, 0.0f));
    ExpectNear(forward, Vector3(0.0f, 0.0f, 1.0f));
    E::TurnedAxes(0.5f * kPi, Vector3(0.0f, 1.0f, 0.0f), right, forward);
    ExpectNear(right, Vector3(0.0f, 0.0f, -1.0f));
    ExpectNear(forward, Vector3(1.0f, 0.0f, 0.0f));
    // Leant: (1, 0, 0) less 0.6 of (0.6, 0.8, 0) is (0.64, -0.48, 0), 0.8 long.
    E::TurnedAxes(0.0f, Vector3(0.6f, 0.8f, 0.0f), right, forward);
    ExpectNear(right, Vector3(0.8f, -0.6f, 0.0f));
    ExpectNear(forward, Vector3(0.0f, 0.0f, 1.0f));
}

// reach = blend * size * height
TEST(PlacementEquations, TheGroundReachesBlendOfAnObjectsHeightUpIt)
{
    EXPECT_NEAR(E::GroundReach(0.2f, 1.5f, 4.0f), 1.2f, kNear);
    EXPECT_NEAR(E::GroundReach(0.0f, 1.5f, 4.0f), 0.0f, kNear);
}

// (y - low) / (high - low), held to 0 to 1
TEST(PlacementEquations, ACornersHeightIsItsShareOfTheWayUpItsModel)
{
    EXPECT_NEAR(E::HeightShare(1.0f, -1.0f, 3.0f), 0.5f, kNear);
    EXPECT_NEAR(E::HeightShare(-1.0f, -1.0f, 3.0f), 0.0f, kNear);
    EXPECT_NEAR(E::HeightShare(3.0f, -1.0f, 3.0f), 1.0f, kNear);
    EXPECT_NEAR(E::HeightShare(-2.0f, -1.0f, 3.0f), 0.0f, kNear);
    EXPECT_NEAR(E::HeightShare(5.0f, -1.0f, 3.0f), 1.0f, kNear);
    EXPECT_NEAR(E::HeightShare(5.0f, 2.0f, 2.0f), 0.0f, kNear) << "a flat model";
}

// floor((v / size + 1/2) * across), held to the squares there are
TEST(PlacementEquations, APlaceIsInTheSquareItsShareOfTheGroundSays)
{
    // Ground 100 long in 4 squares: from -50, -25, 0 and 25.
    EXPECT_EQ(E::SquareAlong(-50.0f, 100.0f, 4), 0);
    EXPECT_EQ(E::SquareAlong(-25.5f, 100.0f, 4), 0);
    EXPECT_EQ(E::SquareAlong(-25.0f, 100.0f, 4), 1);
    EXPECT_EQ(E::SquareAlong(0.0f, 100.0f, 4), 2);
    EXPECT_EQ(E::SquareAlong(49.0f, 100.0f, 4), 3);
    EXPECT_EQ(E::SquareAlong(50.0f, 100.0f, 4), 3) << "the far edge is the last square's";
    EXPECT_EQ(E::SquareAlong(80.0f, 100.0f, 4), 3);
    EXPECT_EQ(E::SquareAlong(-80.0f, 100.0f, 4), 0);
}

// sway = min(max(wind, 0), 1) * strength * kSwayPerTen * max(tallest, 1) / 10
TEST(PlacementEquations, TheTallestSwaySoFarForEveryTenMetres)
{
    EXPECT_NEAR(E::SwayReach(1.0f, 1.0f, 20.0f), 2.0f * E::kSwayPerTen, kNear);
    EXPECT_NEAR(E::SwayReach(0.5f, 2.0f, 10.0f), E::kSwayPerTen, kNear);
    EXPECT_NEAR(E::SwayReach(2.0f, 1.0f, 20.0f), 2.0f * E::kSwayPerTen, kNear) << "Wind is at most 1";
    EXPECT_NEAR(E::SwayReach(-1.0f, 1.0f, 20.0f), 0.0f, kNear);
    EXPECT_NEAR(E::SwayReach(1.0f, 1.0f, 0.5f), 0.1f * E::kSwayPerTen, kNear) << "counted a metre at the least";
}

// ---------------------------------------------------------------- the feet

// share = 1 - max(above, 0) / height, none from height on
TEST(PlacementEquations, TheGroundShowsLessTheHigherUpAModel)
{
    EXPECT_NEAR(E::GroundShare(-1.0f, 0.4f), 1.0f, kNear);
    EXPECT_NEAR(E::GroundShare(0.0f, 0.4f), 1.0f, kNear);
    EXPECT_NEAR(E::GroundShare(0.1f, 0.4f), 0.75f, kNear);
    EXPECT_NEAR(E::GroundShare(0.2f, 0.4f), 0.5f, kNear);
    EXPECT_NEAR(E::GroundShare(0.4f, 0.4f), 0.0f, kNear);
    EXPECT_NEAR(E::GroundShare(3.0f, 0.4f), 0.0f, kNear);
    EXPECT_NEAR(E::GroundShare(-1.0f, 0.0f), 0.0f, kNear) << "no reach, no ground";
    EXPECT_NEAR(E::GroundShare(-1.0f, -0.4f), 0.0f, kNear);
}

// t = (level - low) / (high - low), held to 0 to 1; 0 for a level edge
TEST(PlacementEquations, AnEdgeCrossesALevelItsShareOfTheWayUp)
{
    EXPECT_NEAR(E::Crossing(-1.0f, 3.0f, 0.0f), 0.25f, kNear);
    EXPECT_NEAR(E::Crossing(-1.0f, 3.0f, 1.0f), 0.5f, kNear);
    EXPECT_NEAR(E::Crossing(-1.0f, 3.0f, 3.0f), 1.0f, kNear);
    EXPECT_NEAR(E::Crossing(-1.0f, 3.0f, 5.0f), 1.0f, kNear);
    EXPECT_NEAR(E::Crossing(-1.0f, 3.0f, -2.0f), 0.0f, kNear);
    EXPECT_NEAR(E::Crossing(2.0f, 2.0f, 2.0f), 0.0f, kNear) << "a level edge";
}

// 1 + (atMiddle - 1) * along / middle up to the middle, then atMiddle * (1 - along) / (1 - middle)
TEST(PlacementEquations, TheShadeFallsInTwoStraightLines)
{
    EXPECT_NEAR(E::ShadeLeft(-0.5f), 1.0f, kNear);
    EXPECT_NEAR(E::ShadeLeft(0.0f), 1.0f, kNear);
    EXPECT_NEAR(E::ShadeLeft(0.5f * kShadeMiddle), 0.5f * (1.0f + kShadeAtMiddle), kNear);
    EXPECT_NEAR(E::ShadeLeft(kShadeMiddle), kShadeAtMiddle, kNear);
    EXPECT_NEAR(E::ShadeLeft(0.5f * (1.0f + kShadeMiddle)), 0.5f * kShadeAtMiddle, kNear);
    EXPECT_NEAR(E::ShadeLeft(1.0f), 0.0f, kNear);
    EXPECT_NEAR(E::ShadeLeft(2.0f), 0.0f, kNear);
}

// reach = wide / max(least, kShadeSharpest): least the cosine of the most an edge turns from the way out
TEST(PlacementEquations, TheShadesRingReachesFurtherWhereEdgesMeetAtAnAngle)
{
    EXPECT_NEAR(E::ShadeReachAtMeet(2.0f, 1.0f), 2.0f, kNear) << "edges in a line";
    const float least = 0.5f * (1.0f + kShadeSharpest);
    EXPECT_NEAR(E::ShadeReachAtMeet(2.0f, least), 2.0f / least, kNear);
    EXPECT_NEAR(E::ShadeReachAtMeet(2.0f, 0.5f * kShadeSharpest), 2.0f / kShadeSharpest, kNear) << "a sharp point";
    EXPECT_NEAR(E::ShadeReachAtMeet(2.0f, -1.0f), 2.0f / kShadeSharpest, kNear);
}

// ---------------------------------------------------------------- the view

// |eye - clamp(eye, low, high)|
TEST(PlacementEquations, TheEyeIsAsFarFromABoxAsFromItsNearestPoint)
{
    const Vector3 low(-1.0f, 0.0f, -2.0f), high(1.0f, 3.0f, 2.0f);
    EXPECT_NEAR(E::DistanceToBox(Vector3(0.5f, 1.0f, -1.0f), low, high), 0.0f, kNear) << "inside";
    EXPECT_NEAR(E::DistanceToBox(Vector3(3.0f, 1.0f, 0.0f), low, high), 2.0f, kNear);
    EXPECT_NEAR(E::DistanceToBox(Vector3(4.0f, 7.0f, -6.0f), low, high), std::sqrt(41.0f), kNear);  // (3, 4, 4)
    EXPECT_NEAR(E::DistanceToBox(Vector3(-4.0f, -1.0f, 5.0f), low, high), std::sqrt(19.0f), kNear);  // (3, 1, 3)
}

// Out when all eight corners have x < -w, or x > w, or y < -w, or y > w, or w <= 0.
TEST(PlacementEquations, ABoxIsOutOfViewWhenAllOfItIsPastOneSide)
{
    const Deki::Mat4 flat;  // x and y as they are, w 1
    const auto out = [&](const Deki::Mat4& m, Vector3 low, Vector3 high) { return E::OutOfView(m, low, high); };
    EXPECT_FALSE(out(flat, Vector3(-0.5f, -0.5f, -0.5f), Vector3(0.5f, 0.5f, 0.5f)));
    EXPECT_TRUE(out(flat, Vector3(2.0f, -0.5f, 0.0f), Vector3(3.0f, 0.5f, 1.0f))) << "right";
    EXPECT_TRUE(out(flat, Vector3(-3.0f, -0.5f, 0.0f), Vector3(-2.0f, 0.5f, 1.0f))) << "left";
    EXPECT_TRUE(out(flat, Vector3(-0.5f, 2.0f, 0.0f), Vector3(0.5f, 3.0f, 1.0f))) << "above";
    EXPECT_TRUE(out(flat, Vector3(-0.5f, -3.0f, 0.0f), Vector3(0.5f, -2.0f, 1.0f))) << "below";
    EXPECT_FALSE(out(flat, Vector3(0.5f, -0.5f, 0.0f), Vector3(1.5f, 0.5f, 1.0f))) << "across the edge";
    EXPECT_FALSE(out(flat, Vector3(1.0f, -0.5f, 0.0f), Vector3(2.0f, 0.5f, 1.0f))) << "touching the right edge";
    EXPECT_FALSE(out(flat, Vector3(-2.0f, -0.5f, 0.0f), Vector3(-1.0f, 0.5f, 1.0f))) << "touching the left edge";
    EXPECT_FALSE(out(flat, Vector3(-0.5f, 1.0f, 0.0f), Vector3(0.5f, 2.0f, 1.0f))) << "touching the top";
    EXPECT_FALSE(out(flat, Vector3(-0.5f, -2.0f, 0.0f), Vector3(0.5f, -1.0f, 1.0f))) << "touching the bottom";
    EXPECT_TRUE(out(flat, Vector3(2.0f, 2.0f, 0.0f), Vector3(3.0f, 3.0f, 1.0f))) << "past two sides";

    // w = -z, as a camera looking down -z has it.
    Deki::Mat4 eye;
    eye.m[2][3] = -1.0f;
    eye.m[3][3] = 0.0f;
    EXPECT_FALSE(out(eye, Vector3(-0.5f, -0.5f, -2.0f), Vector3(0.5f, 0.5f, -1.0f))) << "in front";
    EXPECT_TRUE(out(eye, Vector3(-5.0f, -5.0f, 1.0f), Vector3(5.0f, 5.0f, 2.0f))) << "behind";
    EXPECT_TRUE(out(eye, Vector3(-5.0f, -5.0f, 0.0f), Vector3(5.0f, 5.0f, 1.0f))) << "behind, from the eye's plane";
    EXPECT_FALSE(out(eye, Vector3(-5.0f, -5.0f, -1.0f), Vector3(5.0f, 5.0f, 1.0f))) << "round the eye";
}

// pixels = tall * pixelsAtOne / away
TEST(PlacementEquations, SomethingIsSmallerOnTheScreenTheFurtherOff)
{
    EXPECT_NEAR(E::PixelsTall(10.0f, 500.0f, 100.0f), 50.0f, kNear);
    EXPECT_NEAR(E::PixelsTall(10.0f, 500.0f, 200.0f), 25.0f, kNear);
    EXPECT_GT(E::PixelsTall(10.0f, 500.0f, 0.0f), 1e6f) << "at the eye, larger than any screen";
}

// tall = smallest * away / pixelsAtOne
TEST(PlacementEquations, TheShortestSeenIsTheSmallestPixelsThatFarOff)
{
    EXPECT_NEAR(E::ShortestSeen(4.0f, 100.0f, 500.0f), 0.8f, kNear);
    EXPECT_NEAR(E::ShortestSeen(4.0f, 100.0f, 0.0f), 0.0f, kNear) << "no screen";
}

// under when tall * pixelsAtOne < fewest * away
TEST(PlacementEquations, SomethingIsUnderSoManyPixelsWhenItsSizeOverItsDistanceIs)
{
    EXPECT_FALSE(E::UnderPixels(0.4f, 500.0f, 100.0f, 2.0f)) << "2 pixels, just enough";
    EXPECT_TRUE(E::UnderPixels(0.39f, 500.0f, 100.0f, 2.0f));
    EXPECT_FALSE(E::UnderPixels(0.4f, 500.0f, 50.0f, 2.0f));
    EXPECT_TRUE(E::UnderPixels(0.4f, 500.0f, 200.0f, 2.0f)) << "1 pixel twice as far off";
}

// The cheapest level with error * pixelsAtOne / max(away, 1e-3) <= pixelError, else the one given.
TEST(PlacementEquations, TheCheapestLevelThatStraysUnderAPixelIsDrawn)
{
    // Levels straying 0.25 and 1, a length of 1 at 1 away 400 pixels.
    const float error[2] = { 0.25f, 1.0f };
    EXPECT_EQ(E::CheapestLevel(error, 2, 400.0f, 400.0f, 1.0f, 0), 2) << "1 pixel at 400: the cheapest";
    EXPECT_EQ(E::CheapestLevel(error, 2, 400.0f, 100.0f, 1.0f, 0), 1) << "4 pixels and 1 at 100";
    EXPECT_EQ(E::CheapestLevel(error, 2, 400.0f, 50.0f, 1.0f, 0), 0) << "too near for either: the whole model";
    EXPECT_EQ(E::CheapestLevel(error, 2, 400.0f, 50.0f, 1.0f, 3), 3) << "or what was given";
    EXPECT_EQ(E::CheapestLevel(error, 2, 400.0f, 50.0f, 2.0f, 0), 1) << "a looser Pixel Error";
    EXPECT_EQ(E::CheapestLevel(error, 1, 400.0f, 400.0f, 1.0f, 0), 1) << "only so many levels";
    const float same[2] = { 0.25f, 0.25f };
    EXPECT_EQ(E::CheapestLevel(same, 2, 400.0f, 100.0f, 1.0f, 0), 2) << "of two as good, the cheaper";
    const float whole[2] = { 0.0f, 0.0f };
    EXPECT_EQ(E::CheapestLevel(whole, 2, 400.0f, 0.0f, 1.0f, 0), 2) << "a level that strays nothing, even at the eye";
}

// far when it has a far model and pixels < farFrom
TEST(PlacementEquations, TheFarModelTakesOverOnceShorterThanFarFrom)
{
    EXPECT_TRUE(E::DrawnFar(true, 30.0f, 40.0f));
    EXPECT_FALSE(E::DrawnFar(true, 40.0f, 40.0f));
    EXPECT_FALSE(E::DrawnFar(false, 1.0f, 40.0f));
}

}  // namespace
