// One way to draw a Terrain (deki-terrain): each layer's photo where it
// lies, blended by the corners' paint, lit by its shape map. Set it as the
// Shader of the Mesh beside the Terrain; any other shader can draw a
// terrain too, from what the Terrain gives it:
//
//   f.albedo   the colour each corner's layers mix to, with the ground's
//              patches and shade, blended between the corners (the vertex
//              colour: what a build without a GPU draws). Its alpha is 1 on
//              the ground; on the foot of what stands in it, drawn as the
//              ground (TerrainComponent::GroundCoat), how much of the
//              ground shows there
//   f.data0    each corner's layers, a share each, adding up to 1, blended
//   f.data1    between the corners: layer 0 in f.data0.x, layer 3 in
//              f.data0.w, layer 4 in f.data1.x, up to layer 7. On a foot
//              drawn as the ground, f.data1.w is how far over the ground
//              it is there, over kCoatAbove, and layer 7's share is what
//              the others leave
//   uTexture1  the shape map: which way the ground faces, its normal's x and
//              z as 0 to 1 (rg), how much its crags' hollows darken it,
//              over 1.25 (b), and the layer pick: smooth noise in blobs a
//              few metres across, each value as common as any other, to
//              choose one layer by where several lie (a). Texel i of a side
//              is at i / 1023 of the ground, as a corner's u is. Finer
//              than a piece of the mesh far off is, so the ground is lit the
//              same at any distance
//   uTexture2  the horizon map: how high the ground round each place rises
//              looking along +x (r), +z (g), -x (b) and -z (a), as the sine
//              of the steepest angle up to it, stored as its square root
//              (TerrainTextures.h's BuildHorizonMap; uTextures bit 1 says it
//              is there: the Terrain's Mountain Shadows)
//   uTextureArray  each layer's photo, an image a layer by its number,
//              against the photo's own average colour, halved: 0.5 where it
//              is its average (uTextures bit 6 says it is there)
//   uTexture3  to uTexture6: the Terrain's Shader textures
//
// This one reads:
//
//   uVariant   the Terrain's Detail, written into the program: 0 the
//              layers' colours and the shape map's light alone, 1 with each
//              layer's photo close by, 2 with the photos' relief as well,
//              and each one over 2 that relief kBumpStep metres further
//              from the eye and no further (TerrainTextures.h's
//              GroundVariant)
//   uParams.x  how many units a photo spans on the ground (0: 6)
//   uParams.y  how far off the photos are drawn, in metres (0: 400)
//   uParams.z  how far across the patches are where a photo is shifted, so
//              its repeats do not line up, in metres (0: 12; under 0 never:
//              the photo repeats as it is)
//
// A pixel reads one photo, two near the wavy edge where layers meet, and
// none past uParams.y, so the one-core GPU of a small handheld keeps up. Its
// colours, light and shares are half (16-bit where the GPU has it, twice
// as fast); where it is and its photos' uvs stay float. Which
// layers a pixel takes are picked by their shares against the shape map's
// layer pick; their colours blend smoothly, as the corners' colour has them.

static const float kMapSide = 1024.0;   // TerrainTextures.h's kShapeMapSide
static const float kShadeRange = 1.25;  // kGroundShadeRange
static const float kReach = 400.0;      // metres: how far off the photos are drawn when uParams.y is 0
static const float kFadeFrom = 0.6;     // the share of that from which they fade to the layers' colours
// Far off a photo is finer than the pixels and blurs to its average. So from
// kWideFrom metres on it is laid kWide times larger, on all the ground by
// kWideTo: its brushwork is still there to see on a hill across the valley.
static const float kWideFrom = 40.0;
static const float kWideTo = 110.0;
static const float kWide = 6.0;
static const float kWideLevels = 2.585;  // log2(kWide): the mip levels finer a photo laid larger is read
static const float kEdge = 0.15;        // the layers' window, in shares, either side of the layer pick
static const float kCoatEdge = 3.0;     // how much sharper a coat's edge is drawn than its corners' alpha fades
static const float kCoatGrain = 3.0;    // how far the ground's light and dark moves that edge
static const float kCoatAbove = 2.0;    // TerrainTextures.h's kCoatAbove: how far over the ground a coat's f.data1.w of 1 is
static const float kCoatLean = 0.25;    // the least a coat's surface counts as facing up: one leaning over further is drawn as this
static const float kTrim = 0.02;        // taken off each share first: a corner's rounding leaves no room
static const float kPhotoSide = 512.0;  // TerrainTextures.h's kLayerTextureSide
static const float kSharper = -0.8;     // mip levels finer the photos are read, for ground seen at a shallow angle
static const float kBumpReach = 0.05;   // how far towards the light a photo is read again for its relief, in metres
static const float kBump = 1.4;         // how much a photo's relief turns the strongest light
static const float kBumpLevel = 4.0;    // the mip level from which a photo has no relief left: its texels are wider than the step
static const float kBumpStep = 3.0;     // TerrainTextures.h's kReliefStep: the metres each uVariant over 2 draws the relief further
static const float kBumpFade = 0.4;     // the last share of that distance over which the relief fades out
static const float kWetAbove = 0.22;    // how far above the scene's water the ground is wet, in metres
static const float kHorizonSide = 512.0;  // TerrainTextures.h's kHorizonMapSide
// The photos' copies (PhotoCopies): how far across the layer pick's blobs
// are (TerrainTextures.cpp's kPickMetres), how far across the patches each
// copy fills are when uParams.z is 0, in metres, how many copies there are,
// how much of a patch, at its edge, blends into the next, and how much
// the lighter copy leads there.
static const float kPickMetres = 3.0;
static const float kCopyMetres = 12.0;
static const float kCopies = 4.0;
static const float kCopyBlend = 0.15;
static const float kCopyContrast = 3.0;
static const float kDusk = 0.03;        // the sine of the angle over which a light goes behind a mountain
// How far round the eye the sun's shadow maps shade the ground, in metres
// (deki-3d's Mesh3DPass.cpp: the near map 150, the far one 600), and over
// how much the horizon map takes over before that.
static const float kNearMapReach = 150.0;
static const float kFarMapReach = 600.0;
static const float kMapsHandOver = 100.0;

// How much of a directional light coming from `toward` (world space, unit)
// the mountains round the pixel at `uv`, `away` from the eye, leave it, 0
// to 1, from the horizon map: its four ways weighed by how the light lies
// between them. 1 without the map, and where the shadow maps have the
// ground's own shadow: the map is read only past them.
half SeenOverHorizon(float2 uv, float3 toward, float away)
{
    const float maps = uShadowMaps == 3 ? kFarMapReach : (uShadowMaps > 0 ? kNearMapReach : 0.0);
    const float past = saturate((away - maps + kMapsHandOver) / kMapsHandOver);
    if ((uTextures & 2) == 0 || past <= 0.0)
    {
        return half(1.0);
    }
    // In the terrain's own space, which the map's ways are of.
    const float3 own = mul(toward, (float3x3)uNormalMatrix);
    const float4 ways = max(float4(own.x, own.z, -own.x, -own.z), 0.0) / max(abs(own.x) + abs(own.z), 1e-4);
    const float2 at = (uv * (kHorizonSide - 1.0) + 0.5) / kHorizonSide;
    // Its finest level: read only by some pixels, it has no level of its own.
    half horizon = dot(half4(uTexture2.SampleLevel(uTexture2Sampler, at, 0.0)), half4(ways));
    horizon *= horizon;
    return lerp(half(1.0), smoothstep(horizon - half(kDusk), horizon + half(kDusk), half(own.y)), half(past));
}

// The light on ground facing `n`. Vertex lit, the shading model's light from
// the corners, with the strongest light's share there swapped for its share
// here from the shape map's normal: the small rises and dips catch the sun
// as the finest ground would, whatever level of detail draws it, and the
// GPU works out one light a pixel rather than every one. Behind a mountain
// (SeenOverHorizon) its share there is taken away. Lit any other way, the
// shading model's light as it is; and on a coat, whose corners are those of
// what it lies on: it is lit as that is, a rock's dark side to the ground.
half3 GroundLight(Fragment f, half3 n, half relief, float away)
{
    half3 light = f.light;
    if (uShading != 1 || uHasNormals == 0 || uLaidOver != 0)
    {
        return light;
    }
    // The strongest light is the first; a directional one shines the same
    // way everywhere, so the swap is exact.
    if (uLightCount > 0 && uLightPosition[0].w < 0.5)
    {
        const half3 toward = half3(-uLightDirection[0].xyz);
        const half seen = SeenOverHorizon(f.uv, -uLightDirection[0].xyz, away);
        // The photos' relief with it: where the ground's fine detail rises
        // away from the light it is darker, where it faces it lighter.
        const half change = (Facing(dot(n, toward)) + relief) * seen - Facing(dot(f.normal, toward));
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

// Where a pixel reads the photos, here (`first`) and a step towards the
// strongest light (`firstThere`), and where it reads the next copy of them
// (`second`, `secondThere`), blended towards it by `blend`.
struct Copies
{
    float2 first;
    float2 firstThere;
    float2 second;
    float2 secondThere;
    half blend;
};

// Copy `which` of the photo laid at `laid`, here and a step `toward` the
// strongest light from it: the photo mirrored either way or both, and
// shifted. The shifts and mirrors step by the golden ratio and its kin, as
// far apart as they can be; copy 0 is the photo as it is.
void Copy(float which, float2 laid, float2 toward, out float2 here, out float2 there)
{
    const float2 mirror = 1.0 - 2.0 * step(0.5, frac(which * float2(0.569840, 0.432015)));
    here = laid * mirror + frac(which * float2(0.618034, 0.754878));
    there = here + toward * mirror;
}

// A photo laid again and again shows its repeats in rows from afar. So the
// ground is split into patches, each with its own copy of the photo, blended
// into the next at their edge: the patches are bands of the layer pick's
// noise, read again magnified so its blobs are `metres` across, so they are
// wavy and never in rows. A pixel away from a patch's edge reads one copy,
// and works out only that one. Worked out once a pixel, for every layer.
Copies PhotoCopies(float2 at, float2 laid, float2 toward, float metres)
{
    Copies copies;
    copies.first = laid;
    copies.firstThere = laid + toward;
    copies.second = copies.first;
    copies.secondThere = copies.firstThere;
    copies.blend = half(0.0);
    if (metres < 0.0)
    {
        return copies;
    }
    const float scale = kPickMetres / (metres > 0.0 ? metres : kCopyMetres);
    // Somewhere else on the map than the pick itself, so the two do not
    // follow each other.
    const float noise = uTexture1.SampleLevel(uTexture1Sampler, at * scale + 0.37, 0.0).a;
    const float band = noise * kCopies;
    const float which = floor(band);
    copies.blend = half(smoothstep(1.0 - kCopyBlend, 1.0, band - which));
    Copy(which, laid, toward, copies.first, copies.firstThere);
    if (copies.blend > half(0.0))
    {
        Copy(which + 1.0, laid, toward, copies.second, copies.secondThere);
    }
    return copies;
}

// Layer `layer`'s photo where `copies` has it, at mip level `level`
// (PhotoLevel), its height in the alpha (BuildLayerTextures). Where two
// copies meet, the one that stands higher takes over first, so the edge
// keeps the photos' shapes rather than a faded mix of both. In `shown` the
// height of the copy that shows most there, alone, and in `there` where to
// read that copy a step towards the light: its relief stands for both, for
// one read rather than two.
half4 LayerPhoto(Copies copies, float layer, float level, out half shown, out float2 there)
{
    half4 read = half4(0.0h, 0.0h, 0.0h, 0.0h);
    if (copies.blend < half(1.0))
    {
        read = half4(uTextureArray.SampleLevel(uTextureArraySampler, float3(copies.first, layer), level));
    }
    shown = read.a;
    there = copies.firstThere;
    if (copies.blend > half(0.0))
    {
        const half4 next = half4(uTextureArray.SampleLevel(uTextureArraySampler, float3(copies.second, layer), level));
        const half lead = (next.a - read.a) * half(kCopyContrast) * copies.blend * (half(1.0) - copies.blend) * half(4.0);
        const half mixed = saturate(copies.blend + lead);
        if (mixed > half(0.5))
        {
            shown = next.a;
            there = copies.secondThere;
        }
        read = lerp(read, next, mixed);
    }
    return read;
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
// when `bumps`: its height here against a step towards the strongest light
// (LayerPhoto's there), so a side that faces the light is lit and one that
// faces away is dark, wherever the light stands. Each
// layer's own relief, by the same weight as its photo: the blended photo
// against one layer's a step away read as a bump along every edge between
// layers, a bright band.
void AddLayer(half weight, float layer, Copies copies, float level, bool bumps, inout half3 photo,
              inout half relief)
{
    if (weight > half(0.0))
    {
        half shown;
        float2 there;
        photo += LayerPhoto(copies, layer, level, shown, there).rgb * weight;
        if (bumps)
        {
            const half stepped = half(uTextureArray.SampleLevel(uTextureArraySampler, float3(there, layer), level).a);
            relief += (shown - stepped) * weight;
        }
    }
}

// How much of the ground shows in a pixel: all of it, but where it is laid
// over what stands in it (TerrainComponent::GroundCoat) as much as the
// corners' alpha says. The edge is drawn sharper than the corners carry it,
// and `grain`, the ground's own light and dark there against 0.5, moves it:
// the ground ends in its photo's shapes, not in a haze. Written out of a
// program for the ground itself (uLaidOver is).
half Shows(Fragment f, half grain)
{
    if (uLaidOver == 0)
    {
        return half(1.0);
    }
    return saturate((f.albedo.a - half(0.5)) * half(kCoatEdge) + (grain - half(0.5)) * half(kCoatGrain) + half(0.5));
}

// Where on the ground the photos are read for a pixel: where it is. On a
// coat, as far along the ground from where its surface meets it as the
// pixel is up that surface: the ground, folded up what stands in it. Read
// from above, a photo on a steep side would be drawn out in streaks.
float2 PhotoPlace(Fragment f)
{
    if (uLaidOver == 0)
    {
        return f.position.xz;
    }
    // Up a side leaning back by its normal's y, a height of 1 is that much
    // along the ground already.
    const float above = float(f.data1.w) * kCoatAbove;
    return f.position.xz - float2(f.normal.xz) * (above / max(1.0 + float(f.normal.y), kCoatLean));
}

float4 Shade(Fragment f)
{
    // Without the shape map, the terrain's colours as the shading model
    // draws them.
    if ((uTextures & 1) == 0)
    {
        return float4(f.base.rgb, Shows(f, half(0.5)));
    }
    // In a mirror image (water's), the corners' colour under the shading
    // model's light: the photos and the finer light are lost in a small
    // image bent by ripples, and cost as much there as here.
    if (uInMirror != 0)
    {
        return float4(SnowOn(f.albedo.rgb, SnowLevel(f.normal), half(0.5)) * f.light, Shows(f, half(0.5)));
    }

    // The shape map where this pixel is, between its texels.
    const float2 at = (f.uv * (kMapSide - 1.0) + 0.5) / kMapSide;
    const half4 shape = half4(uTexture1.Sample(uTexture1Sampler, at));
    // Which way the surface faces: a coat as what it lies on does, the
    // ground as the shape map has it.
    half3 n = f.normal;
    half4 high = f.data1;
    if (uLaidOver == 0)
    {
        const half2 nxz = shape.rg * half(2.0) - half(1.0);
        const half3 own = half3(nxz.x, sqrt(saturate(half(1.0) - dot(nxz, nxz))), nxz.y);
        // Unit already, and the normal matrix only turns it.
        n = mul(half3x3((float3x3)uNormalMatrix), own);
    }
    else
    {
        high.w = saturate(half(1.0) - dot(f.data0, half4(1.0h, 1.0h, 1.0h, 1.0h)) - dot(high.xyz, half3(1.0h, 1.0h, 1.0h)));
    }

    // The layers' photo, half way (its average, no change) where there is
    // none, and its relief (Detail High).
    half3 photo = half3(0.5h, 0.5h, 0.5h);
    half relief = half(0.0);
    const float3 world = f.position;
    const float away = length(uEye - world);
    const float span = uParams.x > 0.0 ? uParams.x : 6.0;
    const float reach = uParams.y > 0.0 ? uParams.y : kReach;
    const float2 fine = PhotoPlace(f) / span;
    const float fineLevel = PhotoLevel(fine);
    if (uVariant != 0 && (uTextures & 64) != 0 && away < reach)
    {
        const LayerWeights weights = WeighLayers(f.data0, high, shape.a);
        // Laid larger from kWideFrom on (kWide): in the layer pick's blobs,
        // more of them the further off, so a pixel still reads one photo
        // and the two sizes meet along wavy edges, as layers do.
        const bool wide = smoothstep(kWideFrom, kWideTo, away) > float(shape.a);
        const float2 laid = wide ? fine / kWide : fine;
        const float level = wide ? fineLevel - kWideLevels : fineLevel;
        // Its patches as much larger, so each still shows a whole photo.
        const float patches = uParams.z >= 0.0 && wide ? (uParams.z > 0.0 ? uParams.z : kCopyMetres) * kWide : uParams.z;
        const float2 toward = -uLightDirection[0].xz * (kBumpReach / span);
        // The relief only where the photo is fine enough to have any: far
        // off, or seen at a shallow angle, a step towards the light stays
        // inside one of its texels, and the read would change nothing. Nor
        // on a coat, lit as what it lies on, nor past `nearby`, where a
        // device that cannot afford it everywhere stops it.
        const float nearby = float(uVariant - 2) * kBumpStep;
        const bool bumps = uVariant >= 2 && uLaidOver == 0 && !wide && level < kBumpLevel && (uVariant == 2 || away < nearby);
        const Copies copies = PhotoCopies(at, laid, toward, patches);
        photo = half3(0.0h, 0.0h, 0.0h);
        const half4 most = max(weights.low, weights.high);
        // In half a weight of 1 can come out a little under it.
        if (max(max(most.x, most.y), max(most.z, most.w)) > half(0.99))
        {
            // Most of the ground: one layer fills the window. Which one, as
            // its weight is 1 and the others 0.
            const half layer = dot(weights.low, half4(0.0h, 1.0h, 2.0h, 3.0h)) +
                               dot(weights.high, half4(4.0h, 5.0h, 6.0h, 7.0h));
            AddLayer(half(1.0), float(round(layer)), copies, level, bumps, photo, relief);
        }
        else
        {
            AddLayer(weights.low.x, 0.0, copies, level, bumps, photo, relief);
            AddLayer(weights.low.y, 1.0, copies, level, bumps, photo, relief);
            AddLayer(weights.low.z, 2.0, copies, level, bumps, photo, relief);
            AddLayer(weights.low.w, 3.0, copies, level, bumps, photo, relief);
            AddLayer(weights.high.x, 4.0, copies, level, bumps, photo, relief);
            AddLayer(weights.high.y, 5.0, copies, level, bumps, photo, relief);
            AddLayer(weights.high.z, 6.0, copies, level, bumps, photo, relief);
            AddLayer(weights.high.w, 7.0, copies, level, bumps, photo, relief);
        }
        // Towards where they end the photos fade to the layers' colours alone.
        const half far = half(smoothstep(reach * kFadeFrom, reach, away));
        photo = lerp(photo, half3(0.5h, 0.5h, 0.5h), far);
        relief *= half(kBump) * (half(1.0) - far) * half(saturate(kBumpLevel - level));
        if (uVariant > 2)
        {
            relief *= half(saturate((nearby - away) / (nearby * kBumpFade)));
        }
    }

    // Snowy as the scene's weather says (deki-3d's SnowOn), settled by the
    // shape map's normal, so its edge follows the ground and not the mesh's
    // corners; on a coat, by what it lies on. Wet where the scene's water laps it (deki-3d's uWaterLevel):
    // darker from the water line down, as wet sand is, fading out up the
    // beach (water.shader draws its bed as dark). No snow lies on the wet
    // ground, nor under the water.
    const half dry = half(saturate((world.y - uWaterLevel) / kWetAbove));
    const half wet = half(1.0) - dry;
    // Twice the photo times the corners' colour is the photo again, with the
    // ground's patches and shade.
    const half3 ground = f.albedo.rgb * (shape.b * half(kShadeRange * 2.0)) * photo;
    const half3 albedo = SnowOn(ground, SnowLevel(n) * dry, Brightness(photo));
    return float4(albedo * GroundLight(f, n, relief, away) * (half(1.0) - half(0.32) * wet),
                  Shows(f, Brightness(photo)));
}
