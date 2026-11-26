// The ground of a Terrain (deki-terrain), drawn from photos: grass, patches of
// bare earth, rock where it is steep, snow up high and sand at the shore.
// Set it as the Shader of the Mesh beside a Terrain with its four Textures.
//
//   uParams.x  how many units one photo spans on the ground (0: 6)
//   uParams.y  more or less bare earth, -1 to 1 (0: a few patches)
//   uParams.z  unused
//
// The Terrain gives one image 2048 x 1024 (TerrainTextures.h). Its left half
// holds the photos, each in a quarter with a border of itself round it. Its
// right half is the ground's surface, from its finest heights: the normal's
// x and z, the shade (0 to 1 for 0 to 1.25), and the snow less the sand (0 to
// 1 for -1 to 1). A corner's u and v say where on the ground it is, 0 to 1.
// The ground is lit and laid from the surface, not from the corners, so it
// looks the same at every level of detail the Terrain draws it at.

static const float kCore = 448.0;    // a photo's side, in texels
static const float kPad = 32.0;      // the border round it
static const float kFinest = 32.0;   // a texel of the sixth mipmap, the smallest read, in texels
static const float2 kTexel = float2(1.0 / 2048.0, 1.0 / 1024.0);
static const float2 kGrass = float2(0.0, 0.0);
static const float2 kDirt = float2(0.25, 0.0);
static const float2 kRock = float2(0.0, 0.5);
static const float2 kSnow = float2(0.25, 0.5);

// One photo at `p`, in photos (it repeats every 1), and how fast p changes
// across the pixel. Read no smaller than the sixth mipmap, whose texels the
// border still covers; smaller than that on the screen, it fades to the
// photo's average colour, as a smaller mipmap would show it, so far ground
// does not show the photo's repeats.
float3 Photo(float2 layer, float2 p, float2 dx, float2 dy)
{
    const float2 at = layer + (kPad + frac(p) * kCore) * kTexel;
    float2 gx = dx * kCore;
    float2 gy = dy * kCore;
    const float most = max(length(gx), length(gy));
    const float far = saturate(log2(max(most / kFinest, 1.0)) * 0.6);
    if (most > kFinest)
    {
        gx *= kFinest / most;
        gy *= kFinest / most;
    }
    const float3 near = uTexture.SampleGrad(uTextureSampler, at, gx * kTexel, gy * kTexel).rgb;
    if (far <= 0.0)
    {
        return near;
    }
    // The image's ninth mipmap has two texels a side to each photo; between them, its average.
    const float3 average = uTexture.SampleLevel(uTextureSampler, layer + float2(0.125, 0.25), 8.0).rgb;
    return lerp(near, average, far);
}

// The same photo twice, at two sizes and turned, so its repeats do not line up.
float3 Untiled(float2 layer, float2 p, float2 dx, float2 dy)
{
    const float2x2 turn = float2x2(0.8, -0.6, 0.6, 0.8);
    const float3 a = Photo(layer, p, dx, dy);
    const float3 b = Photo(layer, mul(turn, p) * 0.37 + 0.31, mul(turn, dx) * 0.37, mul(turn, dy) * 0.37);
    return lerp(a, b, 0.4);
}

float Hash(float2 p)
{
    p = frac(p * float2(123.34, 456.21));
    p += dot(p, p + 45.32);
    return frac(p.x * p.y);
}

// Value noise, 0 to 1.
float Value(float2 p)
{
    const float2 i = floor(p);
    const float2 f = frac(p);
    const float2 u = f * f * f * (f * (f * 6.0 - 15.0) + 10.0);
    return lerp(lerp(Hash(i), Hash(i + float2(1.0, 0.0)), u.x),
                lerp(Hash(i + float2(0.0, 1.0)), Hash(i + float2(1.0, 1.0)), u.x), u.y);
}

// Two octaves of it, the second turned, so no square of its grid shows.
float Noise(float2 p)
{
    const float2x2 turn = float2x2(0.8, -0.6, 0.6, 0.8);
    return Value(p) * 0.65 + Value(mul(turn, p) * 2.03 + 17.1) * 0.35;
}

float4 Shade(Fragment f)
{
    // Without the Terrain's image, its colours as the shading model draws them.
    if (uTexMode == 0)
    {
        return f.base;
    }

    // The surface where this pixel is, between its texels; smaller mipmaps far off.
    const float2 cell = f.uv * 1023.0;
    const float2 surfaceAt = (float2(1024.0, 0.0) + cell + 0.5) * kTexel;
    const float4 surface = uTexture.SampleGrad(uTextureSampler, surfaceAt, ddx(cell) * kTexel, ddy(cell) * kTexel);
    const float2 nxz = surface.rg * 2.0 - 1.0;
    const float3 own = float3(nxz.x, sqrt(saturate(1.0 - dot(nxz, nxz))), nxz.y);
    const float3 n = normalize(mul(uNormalMatrix, float4(own, 0.0)).xyz);
    const float shade = surface.b * 1.25;
    const float snowLessSand = surface.a * 2.0 - 1.0;

    const float span = uParams.x > 0.0 ? uParams.x : 6.0;
    const float3 world = f.position;
    const float2 p = world.xz / span;
    const float2 dx = ddx(p);
    const float2 dy = ddy(p);

    // What the ground is here.
    const float slope = 1.0 - n.y;
    const float broad = Noise(world.xz / 31.0);
    const float fine = Noise(world.xz / 7.0);
    const float rock = smoothstep(0.22, 0.38, slope + (fine - 0.5) * 0.12);
    const float snow = saturate(snowLessSand);
    const float sand = saturate(-snowLessSand);
    const float earth = smoothstep(0.62, 0.8, broad * 0.65 + fine * 0.35 + uParams.y * 0.3) * (1.0 - rock);

    // Grass, lighter and yellower in patches.
    float3 albedo = Untiled(kGrass, p, dx, dy) * lerp(float3(0.9, 0.95, 1.0), float3(1.12, 1.08, 0.86), broad);
    if (earth + sand > 0.001)
    {
        float3 dirt = Photo(kDirt, p * 0.8, dx * 0.8, dy * 0.8);
        dirt = lerp(dirt, dirt * float3(1.35, 1.22, 0.95), sand);
        albedo = lerp(albedo, dirt, saturate(earth + sand));
    }
    if (rock > 0.001)
    {
        // From the sides and from above, each by how much the slope faces it,
        // so neither a cliff nor a gentler slope is stretched.
        float3 facing = abs(n);
        facing = facing * facing * facing * facing + 0.001;
        facing /= facing.x + facing.y + facing.z;
        const float rockSpan = span * 1.6;
        const float2 zy = world.zy / rockSpan;
        const float2 xy = world.xy / rockSpan;
        const float2 xz = world.xz / rockSpan;
        float3 stone = Photo(kRock, zy, ddx(zy), ddy(zy)) * facing.x + Photo(kRock, xy, ddx(xy), ddy(xy)) * facing.z;
        if (facing.y > 0.01)
        {
            stone += Photo(kRock, xz, ddx(xz), ddy(xz)) * facing.y;
        }
        albedo = lerp(albedo, stone, rock);
    }
    if (snow > 0.001)
    {
        // A little grey, so lit snow is not white paper.
        albedo = lerp(albedo, Photo(kSnow, p * 0.5, dx * 0.5, dy * 0.5) * 0.82, snow);
    }

    const float3 light = LightAt(world, n);
    return float4(albedo * light * shade, 1.0);
}
