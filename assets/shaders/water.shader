// The water of the Water component (deki-terrain): a level sheet that
// mirrors the scene, is clear in the shallows and its own colour in the
// deep, runs into the ground at its edge, ripples and glints.
//
// What the Water gives it:
//
//   uParams.x  how rough the surface is, 0 to 1
//   uParams.y  how long a ripple is, in metres
//   uParams.z  how far away what it mirrors is taken to be, in metres; 0 to
//              mirror the sky's colour alone
//   uColor     the water's own colour in the deep (rgb); how deep the eye
//              sees into it, a sixteenth of the metres (a)
//   uVariant   which part of the water this is: 0 the film at its edge,
//              1 the shallows, 2 the deep
//   uTexture1  how deep the water is over the ground, laid across the
//              Terrain as its ground map is (f.uv is the place on the
//              ground): in alpha the square root of a sixteenth of the
//              metres, 0 at the shore and where the ground stands above it.
//              Not given in the deep.
//   uTexture2  the ripples, an image that repeats: which way the surface
//              tilts (rg, half for level), what breaks the foam up along
//              the shore (b) and where a breeze ruffles it (a)
//   uTexture3  the Terrain's ground map (terrain.shader says what it holds),
//              for the bed's colour; one sand-coloured texel for a
//              Terrain without one. Not given in the deep.
//
// It mirrors the frame before this one (uLastFrame), looked up where the
// mirrored line of sight leads, so hills, trees and clouds show in it
// without being drawn twice. Where that leads off the screen, and on a GPU's
// first frame, the sky's colour: the ambient light's overhead and the haze's
// at the horizon (a Sky gives both). Its own colour is lit by the shading
// model's light. The Water has no shadow fall on it, which what it mirrors
// would hide.
//
// It draws the bed under it itself, from the ground map, and is solid: the
// GPU then need not draw the ground there, which on a small one costs more
// than the water. Only in the film at its very edge is it laid over the
// ground, and fades into it there. The bed is lost to sight three times as
// deep as the eye sees clearly. Each part's program holds only its own way
// through here (uVariant): the deep's is the shortest.

static const float kMapSide = 1024.0;   // TerrainTextures.h's kGroundMapSide
static const float kShadeRange = 1.25;  // kGroundShadeRange
static const float kFilm = 0.3;         // WaterComponent.cpp's kFilm: how deep the film at the edge goes, in metres

float4 Shade(Fragment f)
{
    // What is under the surface, before any light: the water's own colour
    // in the deep. Nearer the shore, first of all (what is worked out early
    // and kept as little is what a small GPU has room for): how deep it is
    // here, and the bed showing through it.
    float3 under = uColor.rgb;
    float depth = 16.0;
    if (uVariant != 2)
    {
        const float root = uTexture1.Sample(uTexture1Sampler, f.uv).a;
        depth = root * root * 16.0;
        // How much of the way to where the bed is lost to sight: three
        // times as deep as the eye sees clearly.
        const float down = saturate(depth / max(uColor.a * 48.0, 0.15));
        // How much of the bed the water lets through: all at the shore,
        // none from there on.
        const float through = (1.0 - down) * (1.0 - down) * (1.0 - down);
        // The bed: the ground's own colour there, from its map.
        const float2 at = (f.uv * (kMapSide - 1.0) + 0.5) / kMapSide;
        const float3 bed = uTexture3.Sample(uTexture3Sampler, float2(at.x * 0.5, at.y)).rgb * kShadeRange;
        // The water's colour: pale over the sand, its own in the deep.
        const float3 pale = uColor.rgb * 0.35 + float3(0.10, 0.36, 0.34);
        under = lerp(lerp(pale, uColor.rgb, down), bed, through);
    }

    const float3 eyeward = uEye - f.position;
    const float nearness = rsqrt(dot(eyeward, eyeward));
    const float3 toEye = eyeward * nearness;
    // Ripples: the image of them read twice, at two sizes neither a whole
    // multiple of the other, the second turned a quarter round and bent by
    // the first, each drifting its own way, so no row of them repeats. Far
    // away, where a pixel holds many, its coarser copies even them out.
    // Only the surface's tilt, which is all a mirror shows.
    const float2 q = f.position.xz / max(uParams.y, 0.1);
    const float t = uTime;
    const float4 first = uTexture2.Sample(uTexture2Sampler, q * 0.21 + t * float2(0.031, 0.017));
    const float4 second = uTexture2.Sample(uTexture2Sampler, float2(q.y, -q.x) * 0.127 + t * float2(-0.019, 0.027) +
                                                             first.rg * 0.08);
    // In patches, as a breeze ruffles some of a lake and leaves the rest;
    // and calmer far away, past 16 metres.
    const float rough = uParams.x * (0.092 + 0.172 * second.a) * min(nearness * 16.0, 1.0);
    const float2 tilt = (first.rg + second.rg - 1.0) * rough;
    // Where the mirrored line of sight goes. The tilt is slight, so the
    // surface's normal is taken as it is, not made a unit long; `facing` is
    // how far the eye is round it.
    const float3 n = float3(tilt.x, 1.0, tilt.y);
    const float facing = dot(toEye, n);
    const float3 mirrored = 2.0 * facing * n - toEye;

    // How much it mirrors: nearly all at a grazing angle (Fresnel), by the
    // level surface so it does not glitter.
    const float away = 1.0 - saturate(toEye.y);
    const float away2 = away * away;
    float mirror = min(0.02 + 0.98 * away2 * away2 * away, 0.92);

    // The sun's glint where the ripples turn its light to the eye: only
    // where the mirrored line of sight is near the sun's.
    float glint = 0.0;
    if (uLightCount > 0 && uLightPosition[0].w < 0.5)
    {
        const float turned = saturate(dot(mirrored, -uLightDirection[0].xyz) * 8.0 - 7.0);
        const float turned2 = turned * turned;
        glint = turned2 * turned2 * turned2 * f.clouds * 1.6;
    }

    // The sky there: the horizon's colour low down, the sky's light overhead.
    const float3 overhead = uAmbient * 1.5;
    const float3 horizon = uHaze.a > 0.0 ? uHaze.rgb : overhead;
    float3 sky = lerp(horizon * 0.85, overhead, saturate(mirrored.y * 1.6));
    if (uParams.z > 0.0)
    {
        // What it mirrors, that far along the mirrored line of sight. A
        // ripple bends that line much less across than up and down, which
        // is why a mirror image in water is drawn out towards the eye; and
        // never below the water, where a ripple's tilt can send it.
        // (A quarter of the way from the level mirror's line to the
        // rippled one across, half way up and down.)
        const float3 up = float3(0.5 * facing * tilt.x - toEye.x, max(facing, 0.02), 0.5 * facing * tilt.y - toEye.z);
        // Where that was in the frame before (as LastFrameAt finds it), but
        // held on the screen from side to side: a mirror image runs off the
        // top of the screen, where the sky's colour takes over, and at the
        // sides the last of it is nearer right than the sky's colour is.
        const float4 clip = mul(uLastFrameAt, float4(f.position + up * uParams.z, 1.0));
        if (clip.w > 0.0)
        {
            const float2 screen = float2(clamp(clip.x / clip.w, -0.98, 0.98), clip.y / clip.w);
            const float inside = saturate((1.0 - abs(screen.y)) * 8.0);
            const float3 seen = uLastFrame.SampleLevel(uLastFrameSampler, screen * 0.5 + 0.5, 0.0).rgb;
            sky = lerp(sky, seen, inside);
        }
    }
    // The glint is mirrored light like the rest.
    sky += uLightColor[0].rgb * glint;

    // Lit as the ground is, under what it mirrors: in full from 60 cm deep,
    // as at its edge it is a film over the ground.
    if (uVariant != 2)
    {
        mirror *= smoothstep(0.0, 0.6, depth);
    }
    const float3 water = lerp(under * f.light, sky, mirror);
    if (uVariant != 0)
    {
        return float4(water, 1.0);
    }

    // In the film at the edge. Where it laps the shore: a thin line in the
    // last centimetres that comes and goes, broken along its length, and
    // faint, so the edge stays soft.
    float foam = 0.0;
    if (depth < 0.12)
    {
        const float lap = 0.5 + 0.5 * sin(t * 0.9 + first.b * 6.0);
        foam = saturate(depth * 30.0) * saturate(1.0 - depth / (0.04 + 0.08 * lap)) * (0.15 + 0.3 * first.b);
    }
    // It is laid over the ground there, and comes in with its depth, so the
    // two run into each other.
    return float4(lerp(water, f.light * 0.95, foam), max(smoothstep(0.0, kFilm, depth), foam));
}
