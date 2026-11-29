// One way to draw a Terrain (deki-terrain): its colours from the ground map,
// with each base layer's grain close by. Set it as the Shader of the Mesh
// beside the Terrain; any other shader can draw a terrain too, from what the
// Terrain gives it:
//
//   uTexture1  the ground map. Left half: the colour every layer mixes to,
//              times the ground's shade over 1.25 (rgb), and how much of it
//              is layer 1 (a). Right half: which way the ground faces, its
//              normal's x and z as 0 to 1 (rg), and how much of it is layers
//              2 and 3 (b, a). Layer 0 is the rest. Texel i of a half is at
//              i / 1023 of the ground, as a corner's u is.
//   uTexture2  the grain, when the terrain bakes it: each base layer's photo
//              against its average, a channel each, half way no change.
//              Past four layers, each texel's two strongest layers instead:
//              red the strongest's number / 255, green the next's, blue how
//              much of the two is the next, alpha the one of them a shader
//              reading one grain takes (dithered where they blend; 255 in a
//              terrain baked before it was there); read
//              texel by texel, at the ground's u and v (texel i is the
//              weights at (i + 0.5) / side).
//   uTextureArray  past four layers: each layer's grain, an image a layer,
//              in alpha (uTextures bit 6 says it is there).
//   uTexture3  to uTexture6: the Terrain's Shader textures.
//
// This one reads:
//
//   uVariant   the Terrain's Detail, written into the program: 0 the ground
//              map alone, 1 with the layers' grain, 2 with the grain's
//              relief as well
//   uParams.x  how many units one photo spans on the ground (0: 6)
//   uParams.y  the layers laid from the side where the ground is steep, so a
//              cliff is not stretched: 1 the first, 2 the second, 4 the
//              third, 8 the fourth, and so on, added up (0: none)
//
// Everything the ground map holds was worked out when the terrain was baked,
// so a pixel is a few reads and a few sums, which the one-core GPU of a
// small handheld keeps up with. Which way a steep layer is laid from the side
// is chosen by the mesh's own normal, not the map's: with the map's, the
// Mali-G31's compiler needs more than 32 registers and runs the ground at
// half speed.

static const float kMapSide = 1024.0;   // TerrainTextures.h's kGroundMapSide
static const float kShadeRange = 1.25;  // kGroundShadeRange
static const float kSharper = -0.8;     // mip levels finer the grain is read, for ground seen at a shallow angle
static const float kBumpReach = 0.05;   // how far towards the light the grain is read again for its relief, in metres
static const float kBump = 1.4;         // how much the grain's relief turns the strongest light
static const float kWetAbove = 0.22;    // how far above the scene's water the ground is wet, in metres

// The light on ground facing `n`. Vertex lit, the shading model's light from
// the corners, with the strongest light's share there swapped for its share
// here from the map's finer normal: the small rises and dips catch the sun
// as the finest ground would, whatever level of detail draws it, and the
// GPU works out one light a pixel rather than every one. Lit any other way,
// the shading model's light as it is.
float3 GroundLight(Fragment f, float3 n, float relief)
{
    float3 light = f.light;
    if (uShading != 1 || uHasNormals == 0)
    {
        return light;
    }
    // The strongest light is the first; a directional one shines the same
    // way everywhere, so the swap is exact.
    if (uLightCount > 0 && uLightPosition[0].w < 0.5)
    {
        const float3 toward = -uLightDirection[0].xyz;
        // The grain's relief with it: where the ground's fine detail rises
        // away from the light it is darker, where it faces it lighter.
        const float change = max(dot(n, toward), 0.0) - max(dot(f.normal, toward), 0.0) + relief;
        // In its shadow, if it casts one, as much as reaches here, from the
        // shading model rather than a shadow read of its own (the clouds'
        // shade in); without a shadow, under the clouds' shade.
        const float map = uLightCone[0].z;
        const float reach = map > 1.5 ? f.shadow.y : (map > 0.5 ? f.shadow.x : f.clouds);
        light += uLightColor[0].rgb * (change * reach);
    }
    return clamp(light, 0.0, 2.0);
}

float4 Shade(Fragment f)
{
    // Without the ground map, the terrain's colours as the shading model
    // draws them.
    if ((uTextures & 1) == 0)
    {
        return f.base;
    }

    // The ground map where this pixel is, between its texels.
    const float2 at = (f.uv * (kMapSide - 1.0) + 0.5) / kMapSide;
    const float4 colour = uTexture1.Sample(uTexture1Sampler, float2(at.x * 0.5, at.y));
    // In a mirror image (water's), the ground's colour under the shading
    // model's light: its grain and the finer light are lost in a small
    // image bent by ripples, and cost as much there as here.
    if (uInMirror != 0)
    {
        return float4(SnowOn(colour.rgb * kShadeRange, SnowLevel(f.normal), 0.5) * f.light, 1.0);
    }
    const float4 lies = uTexture1.Sample(uTexture1Sampler, float2(at.x * 0.5 + 0.5, at.y));
    const float2 nxz = lies.rg * 2.0 - 1.0;
    const float3 own = float3(nxz.x, sqrt(saturate(1.0 - dot(nxz, nxz))), nxz.y);
    // Unit already, and the normal matrix only turns it.
    const float3 n = mul((float3x3)uNormalMatrix, own);

    // Each base layer's grain, by how much of it lies here; half way where
    // the terrain bakes none.
    float grain = 0.5;
    // The grain's relief: its height here against its height a step towards
    // the strongest light, as a bump would catch it (the grain is the
    // photo's brightness, which stands in for height). One more read of
    // the grain, where a normal of its own would be an image more a layer.
    float relief = 0.0;
    const float span = uParams.x > 0.0 ? uParams.x : 6.0;
    const float3 world = f.position;
    if (uVariant != 0 && (uTextures & 64) != 0 && (uTextures & 2) != 0)
    {
        // Past four layers: the one the bake picked here, from the array.
        // One read, not the two strongest blended: two keep the Mali-G31
        // over 32 registers, which halves the ground's speed; where two
        // layers blend, the bake dithers between them.
        // A terrain baked before the bake picked one has 255 there: the
        // strongest, then.
        const float4 pick = uTexture2.Sample(uTexture2Sampler, f.uv);
        const float layer = round((pick.a > 0.998 ? pick.r : pick.a) * 255.0);
        float2 p = world.xz / span;
        const float sideMask = uParams.y;
        if (sideMask > 0.5 && fmod(floor(sideMask / exp2(layer)), 2.0) > 0.5)
        {
            const float3 facing = abs(f.normal);
            const float2 side = (facing.x > facing.z ? world.zy : world.xy) / (span * 1.6);
            p = lerp(p, side, step(facing.y, max(facing.x, facing.z)));
        }
        // A finer level than the GPU would pick: seen at a shallow angle it
        // picks by the longer way across a pixel, and the grain blurs away.
        grain = uTextureArray.SampleBias(uTextureArraySampler, float3(p, layer), kSharper).a;
        if (uVariant == 2)
        {
            const float2 aside = -uLightDirection[0].xz * (kBumpReach / span);
            relief =
                (grain - uTextureArray.SampleBias(uTextureArraySampler, float3(p + aside, layer), kSharper).a) * kBump;
        }
    }
    else if (uVariant != 0 && (uTextures & 2) != 0)
    {
        const float4 share = saturate(float4(1.0 - colour.a - lies.b - lies.a, colour.a, lies.b, lies.a));
        float4 layers = uTexture2.SampleBias(uTexture2Sampler, world.xz / span, kSharper);
        if (uVariant == 2)
        {
            const float2 aside = -uLightDirection[0].xz * (kBumpReach / span);
            relief = dot(share, layers - uTexture2.SampleBias(uTexture2Sampler, world.xz / span + aside, kSharper)) *
                     kBump;
        }
        const float sideMask = uParams.y;
        if (sideMask > 0.5)
        {
            // From the side, for the layers that ask, where the ground is
            // steeper than it is flat: across x or z, whichever it faces
            // more.
            const float3 facing = abs(f.normal);
            const float2 side = facing.x > facing.z ? world.zy : world.xy;
            const float4 fromSide = uTexture2.Sample(uTexture2Sampler, side / (span * 1.6));
            const float4 asks = fmod(floor(sideMask / float4(1.0, 2.0, 4.0, 8.0)), 2.0);
            layers = lerp(layers, fromSide, asks * step(facing.y, max(facing.x, facing.z)));
        }
        grain = dot(share, layers);
    }

    // Snowy as the scene's weather says (deki-3d's SnowOn), settled
    // by the map's finer normal, so its edge follows the ground and not the
    // mesh's corners; wet, the light is already darker and the sheen comes
    // with the haze.
    // Wet where the scene's water laps it (deki-3d's uWaterLevel): darker
    // from the water line down, as wet sand is, fading out up the beach
    // (water.shader draws its bed as dark). No snow lies on the wet ground,
    // nor under the water.
    const float dry = saturate((f.position.y - uWaterLevel) / kWetAbove);
    const float wet = 1.0 - dry;
    const float3 albedo = SnowOn(colour.rgb * (kShadeRange * 2.0 * grain), SnowLevel(n) * dry, grain);
    return float4(albedo * GroundLight(f, n, relief) * (1.0 - 0.32 * wet), 1.0);
}
