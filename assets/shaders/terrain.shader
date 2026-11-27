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
//   uTexture3  to uTexture6: the Terrain's Shader textures.
//
// This one reads:
//
//   uParams.x  how many units one photo spans on the ground (0: 6)
//   uParams.y  the layers laid from the side where the ground is steep, so a
//              cliff is not stretched: 1 the first, 2 the second, 4 the
//              third, 8 the fourth, added up (0: none)
//
// Everything the ground map holds was worked out when the terrain was baked,
// so a pixel is a few reads and a few sums, which the one-core GPU of a
// small handheld keeps up with.

static const float kMapSide = 1024.0;   // TerrainTextures.h's kGroundMapSide
static const float kShadeRange = 1.25;  // kGroundShadeRange

// The light on ground facing `n`. Vertex lit, the shading model's light from
// the corners, with the strongest light's share there swapped for its share
// here from the map's finer normal: the small rises and dips catch the sun
// as the finest ground would, whatever level of detail draws it, and the
// GPU works out one light a pixel rather than every one. Lit any other way,
// the shading model's light as it is.
float3 GroundLight(Fragment f, float3 n)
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
        const float change = max(dot(n, toward), 0.0) - max(dot(f.normal, toward), 0.0);
        // In its shadow, if it casts one, as much as reaches here, from the
        // shading model rather than a shadow read of its own.
        const float map = uLightCone[0].z;
        const float reach = map > 1.5 ? f.shadow.y : (map > 0.5 ? f.shadow.x : 1.0);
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
    const float4 lies = uTexture1.Sample(uTexture1Sampler, float2(at.x * 0.5 + 0.5, at.y));
    const float2 nxz = lies.rg * 2.0 - 1.0;
    const float3 own = float3(nxz.x, sqrt(saturate(1.0 - dot(nxz, nxz))), nxz.y);
    const float3 n = normalize(mul(uNormalMatrix, float4(own, 0.0)).xyz);

    // Each base layer's grain, by how much of it lies here; half way where
    // the terrain bakes none.
    float grain = 0.5;
    if ((uTextures & 2) != 0)
    {
        const float4 share = saturate(float4(1.0 - colour.a - lies.b - lies.a, colour.a, lies.b, lies.a));
        const float span = uParams.x > 0.0 ? uParams.x : 6.0;
        const float3 world = f.position;
        float4 layers = uTexture2.Sample(uTexture2Sampler, world.xz / span);
        const float sideMask = uParams.y;
        if (sideMask > 0.5)
        {
            // From the side the ground faces most, for the layers that ask.
            const float3 facing = abs(n);
            const float2 side =
                facing.y >= max(facing.x, facing.z) ? world.xz : (facing.x > facing.z ? world.zy : world.xy);
            const float4 fromSide = uTexture2.Sample(uTexture2Sampler, side / (span * 1.6));
            const float4 asks = fmod(floor(sideMask / float4(1.0, 2.0, 4.0, 8.0)), 2.0);
            layers = lerp(layers, fromSide, asks);
        }
        grain = dot(share, layers);
    }

    const float3 albedo = colour.rgb * (kShadeRange * 2.0 * grain);
    return float4(albedo * GroundLight(f, n), 1.0);
}
