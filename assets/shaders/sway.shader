// Placemented objects swaying in the wind (the Placement's Wind): each corner
// bends the way the wind blows, by how far up its model it is (the Placement
// keeps that in the corner's colour alpha, 0 at the foot and 1 at the top),
// so the foot stays put and the top moves most. Gusts roll across the
// ground as waves along the wind, so neighbouring objects sway together and
// a forest moves as one; each also flutters a little of its own.
//
// What the Placement gives it:
//
//   uParams.x    how far the top of an object sways, in metres at full gust
//   uColor       red and green: which way the wind blows (x and z, 0 to 1
//                for -1 to 1)
//
// And the scene's wind from deki-3d (uWind): how far its air has moved,
// which rolls the gusts across the ground.
//
// Only the corners move: light, shadows and the rest are the meshes' own.

// The gusts' waves, fixed to the ground: whole turns every 2048 m (Wind3D's
// kRepeat, where uWind.zw starts again), 2 pi / 2048 times whole numbers.
// Two long ones across each other, each bent by a slower one.
static const float2 kGustA = float2(18.0, 14.0) * 0.0030679616;
static const float2 kGustA2 = float2(-14.0, 18.0) * 0.0030679616;
static const float2 kGustBend = float2(-6.0, 8.0) * 0.0030679616;
static const float2 kGustBend2 = float2(8.0, 6.0) * 0.0030679616;

float3 Displace(float3 position, float3 normal)
{
    const float up = gCornerColour.a;
    const float bend = up * up;
    const float2 way = uColor.rg * 2.0 - 1.0;
    // The gust here: long waves fixed to the ground, bent so their fronts
    // are not straight lines, rolled along with the air as far as it has
    // moved (uWind.zw). A wind that turns changes only the way they roll.
    // (Waves laid along the wind turned with it about the world's middle:
    // far from it, a whole forest jumped as it turned.)
    const float2 air = position.xz - uWind.zw;
    const float gust = 0.5 + 0.25 * (sin(dot(air, kGustA) + sin(dot(air, kGustBend)) * 1.8) +
                                     sin(dot(air, kGustA2) + sin(dot(air, kGustBend2)) * 1.8));
    // Leaning with the wind, more in a gust, and a quick small flutter.
    const float lean = 0.35 + 0.65 * gust * gust;
    const float flutter = 0.12 * sin(uTime * 2.1 + position.x * 0.37 + position.z * 0.29);
    const float sway = uParams.x * bend * (lean + flutter);
    return position + float3(way.x, 0.0, way.y) * sway - float3(0.0, 0.25 * sway * bend, 0.0);
}
