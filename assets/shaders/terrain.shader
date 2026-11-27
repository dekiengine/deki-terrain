// The ground of a Terrain (deki-terrain), drawn from photos: grass, patches of
// bare earth, rock where it is steep, snow up high and sand at the shore.
// Set it as the Shader of the Mesh beside a Terrain with its four Textures.
//
//   uParams.x  how many units one photo spans on the ground (0: 6)
//   uParams.y  more or less bare earth, -1 to 1 (0: a few patches); the
//              Terrain lays the earth with it when it makes the ground map
//   uParams.z  unused
//
// The Terrain gives it its images (TerrainTextures.h). uTexture1 is the
// ground map, made once from the ground: on its left the ground's colour
// times its shade and how much of it is earth, on its right which way it
// faces and how much of it is rock and snow. uTexture2 is the photos'
// grain: grass, earth, rock and snow a channel each, each photo's brightness
// against its average, so half way is no change.
//
// The ground map gives the ground its colour, and the grain adds each
// photo's pattern as far as its mipmaps keep any: far off it is half way,
// no change. Everything else was worked out when the map was made, so a
// pixel is four reads and a few sums, which the one-core GPU of a small
// handheld keeps up with.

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
        // In its shadow, if it casts one, as much as reaches here. Read from
        // the shading model rather than the map again: a second shadow read
        // here, even one never taken, made the whole shader three times as
        // slow on a Mali-G31.
        const float map = uLightCone[0].z;
        const float reach = map > 1.5 ? f.shadow.y : (map > 0.5 ? f.shadow.x : 1.0);
        light += uLightColor[0].rgb * (change * reach);
    }
    return clamp(light, 0.0, 2.0);
}

float4 Shade(Fragment f)
{
    // Without the Terrain's images, its colours as the shading model draws them.
    if ((uTextures & 3) != 3)
    {
        return f.base;
    }

    // The ground map where this pixel is, between its texels: texel i of a
    // side is at i / (kMapSide - 1) of the ground, as a corner's u is.
    const float2 at = (f.uv * (kMapSide - 1.0) + 0.5) / kMapSide;
    const float4 colour = uTexture1.Sample(uTexture1Sampler, float2(at.x * 0.5, at.y));
    const float4 lies = uTexture1.Sample(uTexture1Sampler, float2(at.x * 0.5 + 0.5, at.y));
    const float2 nxz = lies.rg * 2.0 - 1.0;
    const float3 own = float3(nxz.x, sqrt(saturate(1.0 - dot(nxz, nxz))), nxz.y);
    const float3 n = normalize(mul(uNormalMatrix, float4(own, 0.0)).xyz);

    // Each photo's grain, by how much of the ground here is its layer. Rock
    // from the side the ground faces most, so a cliff is not stretched: a
    // second read, for its channel alone.
    const float3 world = f.position;
    const float span = uParams.x > 0.0 ? uParams.x : 6.0;
    const float2 p = world.xz / span;
    const float3 facing = abs(n);
    const float2 side =
        facing.y >= max(facing.x, facing.z) ? world.xz : (facing.x > facing.z ? world.zy : world.xy);
    const float dirt = colour.a;
    const float rock = lies.b;
    const float snow = lies.a;
    const float grass = saturate(1.0 - dirt - rock - snow);
    const float4 above = uTexture2.Sample(uTexture2Sampler, p);
    const float steep = uTexture2.Sample(uTexture2Sampler, side / (span * 1.6)).b;
    const float grain = above.r * grass + above.g * dirt + steep * rock + above.a * snow;

    const float3 albedo = colour.rgb * (kShadeRange * 2.0 * grain);
    return float4(albedo * GroundLight(f, n), 1.0);
}
