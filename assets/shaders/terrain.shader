// One way to draw a Terrain (deki-terrain): each layer's photo where it
// lies, blended by the corners' paint, lit by its shape map. Set it as the
// Shader of the Mesh beside the Terrain; any other shader can draw a
// terrain too, from what the Terrain gives it:
//
//   f.albedo   the colour each corner's layers mix to, with the ground's
//              patches and shade, blended between the corners (the vertex
//              colour: what a build without a GPU draws)
//   f.data0    each corner's layers, a share each, adding up to 1, blended
//   f.data1    between the corners: layer 0 in f.data0.x, layer 3 in
//              f.data0.w, layer 4 in f.data1.x, up to layer 7
//   uTexture1  the shape map: which way the ground faces, its normal's x and
//              z as 0 to 1 (rg), how much its crags' hollows darken it,
//              over 1.25 (b), and the layer pick: smooth noise in blobs a
//              few metres across, each value as common as any other, to
//              choose one layer by where several lie (a). Texel i of a side
//              is at i / 1023 of the ground, as a corner's u is. Finer
//              than a piece of the mesh far off is, so the ground is lit the
//              same at any distance
//   uTextureArray  each layer's photo, an image a layer by its number,
//              against the photo's own average colour, halved: 0.5 where it
//              is its average (uTextures bit 6 says it is there)
//   uTexture3  to uTexture6: the Terrain's Shader textures
//
// This one reads:
//
//   uVariant   the Terrain's Detail, written into the program: 0 the
//              layers' colours and the shape map's light alone, 1 with each
//              layer's photo close by, 2 with the photos' relief as well
//   uParams.x  how many units a photo spans on the ground (0: 6)
//
// A pixel reads one photo, two near the wavy edge where layers meet, and
// none far off, so the one-core GPU of a small handheld keeps up. Its
// colours, light and shares are half (16-bit where the GPU has it, twice
// as fast); where it is and its photos' uvs stay float. Which
// layers a pixel takes are picked by their shares against the shape map's
// layer pick; their colours blend smoothly, as the corners' colour has them.

static const float kMapSide = 1024.0;   // TerrainTextures.h's kShapeMapSide
static const float kShadeRange = 1.25;  // kGroundShadeRange
static const float kDetailNear = 40.0;  // metres: the photos in full up to here
static const float kDetailFar = 140.0;  // and gone from here on, where their repeats would show
static const float kEdge = 0.15;        // the layers' window, in shares, either side of the layer pick
static const float kTrim = 0.02;        // taken off each share first: a corner's rounding leaves no room
static const float kPhotoSide = 512.0;  // TerrainTextures.h's kLayerTextureSide
static const float kSharper = -0.8;     // mip levels finer the photos are read, for ground seen at a shallow angle
static const float kBumpReach = 0.05;   // how far towards the light a photo is read again for its relief, in metres
static const float kBump = 1.4;         // how much a photo's relief turns the strongest light
static const float kWetAbove = 0.22;    // how far above the scene's water the ground is wet, in metres

// The light on ground facing `n`. Vertex lit, the shading model's light from
// the corners, with the strongest light's share there swapped for its share
// here from the shape map's normal: the small rises and dips catch the sun
// as the finest ground would, whatever level of detail draws it, and the
// GPU works out one light a pixel rather than every one. Lit any other way,
// the shading model's light as it is.
half3 GroundLight(Fragment f, half3 n, half relief)
{
    half3 light = f.light;
    if (uShading != 1 || uHasNormals == 0)
    {
        return light;
    }
    // The strongest light is the first; a directional one shines the same
    // way everywhere, so the swap is exact.
    if (uLightCount > 0 && uLightPosition[0].w < 0.5)
    {
        const half3 toward = half3(-uLightDirection[0].xyz);
        // The photos' relief with it: where the ground's fine detail rises
        // away from the light it is darker, where it faces it lighter.
        const half change = max(dot(n, toward), half(0.0)) - max(dot(f.normal, toward), half(0.0)) + relief;
        // In its shadow, if it casts one, as much as reaches here, from the
        // shading model rather than a shadow read of its own (the clouds'
        // shade in); without a shadow, under the clouds' shade.
        const float map = uLightCone[0].z;
        const half reach = map > 1.5 ? f.shadow.y : (map > 0.5 ? f.shadow.x : f.clouds);
        light += half3(uLightColor[0].rgb) * (change * reach);
    }
    return clamp(light, half(0.0), half(2.0));
}

half Brightness(half3 c)
{
    return dot(c, half3(0.299h, 0.587h, 0.114h));
}

// The mip level the photos are read at, where `laid` is: a little finer
// than the GPU would pick, as seen at a shallow angle it picks by the longer
// way across a pixel and the photo blurs away. Worked out once, where every
// pixel runs it: inside a branch that some pixels of a 2x2 block take and
// others do not, the GPU's own level is undefined, and the edges where
// layers meet showed as thin lines.
float PhotoLevel(float2 laid)
{
    const float2 texels = laid * kPhotoSide;
    const float2 across = ddx(texels);
    const float2 down = ddy(texels);
    return 0.5 * log2(max(max(dot(across, across), dot(down, down)), 1e-8)) + kSharper;
}

// Layer `layer`'s photo at `laid`, at mip level `level` (PhotoLevel).
half3 LayerPhoto(float2 laid, float layer, float level)
{
    return half3(uTextureArray.SampleLevel(uTextureArraySampler, float3(laid, layer), level).rgb);
}

// How much of each layer's photo a pixel draws: layer 0 in low.x, layer 7
// in high.w, adding up to 1. Laid end to end by their shares, the layers are
// read over a window kEdge either side of the shape map's layer pick, smooth
// noise over the ground, each weighing as much of the window as it covers:
// so a layer with 30% of the ground at a place takes 30% of it there, in
// blobs with a wavy edge, one layer away from an edge and those either side
// blended across it. A layer comes into the window or leaves it at no
// weight, so nothing jumps. Each share is first trimmed by kTrim, so the
// byte or two a corner's rounding leaves on other layers takes no room.
struct LayerWeights
{
    half4 low;
    half4 high;
};

LayerWeights WeighLayers(half4 low, half4 high, half pick)
{
    low = max(low - half(kTrim), half(0.0));
    high = max(high - half(kTrim), half(0.0));
    const half4 lowRun = half4(low.x, low.x + low.y, low.x + low.y + low.z, low.x + low.y + low.z + low.w);
    const half4 highRun =
        lowRun.w + half4(high.x, high.x + high.y, high.x + high.y + high.z, high.x + high.y + high.z + high.w);
    const half total = max(highRun.w, half(0.001));
    const half at = pick * total;
    const half before = max(at - half(kEdge), half(0.0));
    const half after = min(at + half(kEdge), total);
    // Each layer's stretch, from the running share before it to its own.
    const half4 lowStart = half4(half(0.0), lowRun.xyz);
    const half4 highStart = half4(lowRun.w, highRun.xyz);
    LayerWeights weights;
    const half unit = half(1.0) / max(after - before, half(0.001));
    weights.low = max(min(lowRun, after) - max(lowStart, before), half(0.0)) * unit;
    weights.high = half4(0.0h, 0.0h, 0.0h, 0.0h);
    // Layers 4 to 7 only where they lie: most terrains have fewer.
    if (highRun.w > lowRun.w)
    {
        weights.high = max(min(highRun, after) - max(highStart, before), half(0.0)) * unit;
    }
    return weights;
}

// Adds layer `layer`'s photo by `weight`, when it has any, and its relief
// when `bumps`: its brightness, which stands in for height, here against a
// step towards the strongest light at `there`. Each layer's own relief, by
// the same weight as its photo: the blended photo against one layer's a step
// away read as a bump along every edge between layers, a bright band.
void AddLayer(half weight, float layer, float2 laid, float2 there, float level, bool bumps, inout half3 photo,
              inout half relief)
{
    if (weight > half(0.0))
    {
        const half3 read = LayerPhoto(laid, layer, level);
        photo += read * weight;
        if (bumps)
        {
            relief += (Brightness(read) - Brightness(LayerPhoto(there, layer, level))) * weight;
        }
    }
}

float4 Shade(Fragment f)
{
    // Without the shape map, the terrain's colours as the shading model
    // draws them.
    if ((uTextures & 1) == 0)
    {
        return f.base;
    }
    // In a mirror image (water's), the corners' colour under the shading
    // model's light: the photos and the finer light are lost in a small
    // image bent by ripples, and cost as much there as here.
    if (uInMirror != 0)
    {
        return float4(SnowOn(f.albedo.rgb, SnowLevel(f.normal), half(0.5)) * f.light, 1.0);
    }

    // The shape map where this pixel is, between its texels.
    const float2 at = (f.uv * (kMapSide - 1.0) + 0.5) / kMapSide;
    const half4 shape = half4(uTexture1.Sample(uTexture1Sampler, at));
    const half2 nxz = shape.rg * half(2.0) - half(1.0);
    const half3 own = half3(nxz.x, sqrt(saturate(half(1.0) - dot(nxz, nxz))), nxz.y);
    // Unit already, and the normal matrix only turns it.
    const half3 n = mul(half3x3((float3x3)uNormalMatrix), own);

    // The layers' photo, half way (its average, no change) where there is
    // none, and its relief (Detail High).
    half3 photo = half3(0.5h, 0.5h, 0.5h);
    half relief = half(0.0);
    const float3 world = f.position;
    const float away = length(uEye - world);
    const float span = uParams.x > 0.0 ? uParams.x : 6.0;
    const float2 laid = world.xz / span;
    const float level = PhotoLevel(laid);
    if (uVariant != 0 && (uTextures & 64) != 0 && away < kDetailFar)
    {
        const LayerWeights weights = WeighLayers(f.data0, f.data1, shape.a);
        const float2 there = laid + -uLightDirection[0].xz * (kBumpReach / span);
        const bool bumps = uVariant == 2;
        photo = half3(0.0h, 0.0h, 0.0h);
        const half4 most = max(weights.low, weights.high);
        // In half a weight of 1 can come out a little under it.
        if (max(max(most.x, most.y), max(most.z, most.w)) > half(0.99))
        {
            // Most of the ground: one layer fills the window. Which one, as
            // its weight is 1 and the others 0.
            const half layer = dot(weights.low, half4(0.0h, 1.0h, 2.0h, 3.0h)) +
                               dot(weights.high, half4(4.0h, 5.0h, 6.0h, 7.0h));
            AddLayer(half(1.0), float(round(layer)), laid, there, level, bumps, photo, relief);
        }
        else
        {
            AddLayer(weights.low.x, 0.0, laid, there, level, bumps, photo, relief);
            AddLayer(weights.low.y, 1.0, laid, there, level, bumps, photo, relief);
            AddLayer(weights.low.z, 2.0, laid, there, level, bumps, photo, relief);
            AddLayer(weights.low.w, 3.0, laid, there, level, bumps, photo, relief);
            AddLayer(weights.high.x, 4.0, laid, there, level, bumps, photo, relief);
            AddLayer(weights.high.y, 5.0, laid, there, level, bumps, photo, relief);
            AddLayer(weights.high.z, 6.0, laid, there, level, bumps, photo, relief);
            AddLayer(weights.high.w, 7.0, laid, there, level, bumps, photo, relief);
        }
        // Far off it fades to the layers' colours alone.
        const half far = half(smoothstep(kDetailNear, kDetailFar, away));
        photo = lerp(photo, half3(0.5h, 0.5h, 0.5h), far);
        relief *= half(kBump) * (half(1.0) - far);
    }

    // Snowy as the scene's weather says (deki-3d's SnowOn), settled by the
    // shape map's normal, so its edge follows the ground and not the mesh's
    // corners. Wet where the scene's water laps it (deki-3d's uWaterLevel):
    // darker from the water line down, as wet sand is, fading out up the
    // beach (water.shader draws its bed as dark). No snow lies on the wet
    // ground, nor under the water.
    const half dry = half(saturate((world.y - uWaterLevel) / kWetAbove));
    const half wet = half(1.0) - dry;
    // Twice the photo times the corners' colour is the photo again, with the
    // ground's patches and shade.
    const half3 ground = f.albedo.rgb * (shape.b * half(kShadeRange * 2.0)) * photo;
    const half3 albedo = SnowOn(ground, SnowLevel(n) * dry, Brightness(photo));
    return float4(albedo * GroundLight(f, n, relief) * (half(1.0) - half(0.32) * wet), 1.0);
}
