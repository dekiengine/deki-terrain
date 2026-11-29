// The water of the Water component (deki-terrain): a level sheet that
// mirrors the scene, is clear in the shallows and its own colour in the
// deep, runs into the ground at its edge, and ripples.
//
// What the Water gives it:
//
//   uParams.x  how rough the surface is, 0 to 1
//   uParams.y  how long a ripple is, in metres
//   uParams.z  above 0 to mirror the scene; 0 to mirror the sky's colour
//              alone
//   uColor     the water's own colour in the deep (rgb); how deep the eye
//              sees into it, a sixteenth of the metres (a)
//   uVariant   which part of the water this is: 0 the film at its edge,
//              1 the shallows, 2 the deep
//   uTexture1  the bed under the water, laid across the Terrain (f.uv is
//              the place on the ground): the ground's own colour there
//              (rgb), and how deep it lies (a): the square root of a
//              sixteenth of the metres, 0 at the shore and where the ground
//              stands above the water. Not given in the deep.
//   uTexture2  the ripples, an image that repeats: which way the surface
//              tilts (rg, half for level), what breaks the foam up along
//              the shore (b) and where a breeze ruffles it (a)
//
// It mirrors the frame before this one (uLastFrame), looked up where the
// mirrored line of sight leads, so hills, trees and clouds show in it
// without being drawn twice. What it mirrors is taken to be far away:
// the place on the screen then comes from the line's direction alone, which
// on a small GPU is a good part cheaper than from a point along it. Where
// the line leads off the screen, and on a GPU's first frame, the sky's
// colour at the horizon (the haze's, which a Sky gives; the ambient light's
// without one). Its own colour is lit by the shading model's light. The
// Water has no shadow fall on it, which what it mirrors would hide.
//
// It draws the bed under it itself, and is solid: the GPU then need not
// draw the ground there, which on a small one costs more than the water.
// Only in the film at its very edge is it laid over the ground, and fades
// into it there. The bed is lost to sight three times as deep as the eye
// sees clearly. Each part's program holds only its own way through here
// (uVariant): the deep's is the shortest.
//
// The bed is one image, and so one read, on purpose: with a fifth image
// read in the shallows a Mali-G31 drew a lake filling the screen a fifth
// slower.

static const float kFilm = 0.3;  // WaterComponent.cpp's kFilm: how deep the film at the edge goes, in metres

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
        const float4 bed = uTexture1.Sample(uTexture1Sampler, f.uv);
        depth = bed.a * bed.a * 16.0;
        // How much of the way to where the bed is lost to sight: three
        // times as deep as the eye sees clearly.
        const float down = saturate(depth / max(uColor.a * 48.0, 0.15));
        // How much of the bed the water lets through: all at the shore,
        // none from there on.
        const float through = (1.0 - down) * (1.0 - down) * (1.0 - down);
        // The water's colour: pale over the sand, its own in the deep.
        const float3 pale = uColor.rgb * 0.35 + float3(0.10, 0.36, 0.34);
        under = lerp(lerp(pale, uColor.rgb, down), bed.rgb, through);
    }

    const float3 eyeward = uEye - f.position;
    const float nearness = rsqrt(dot(eyeward, eyeward));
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
    // In patches, as a breeze ruffles some of a lake and leaves the rest.
    const float2 tilt = (first.rg + second.rg - 1.0) * (uParams.x * (0.092 + 0.172 * second.a));

    // How much it mirrors: nearly all at a grazing angle (Fresnel), by the
    // level surface so it does not glitter.
    const float away = 1.0 - saturate(eyeward.y * nearness);
    const float away2 = away * away;
    float mirror = min(0.02 + 0.98 * away2 * away2, 0.92);

    // The sky's colour at the horizon.
    float3 sky = (uHaze.a > 0.0 ? uHaze.rgb : uAmbient * 1.5) * 0.85;
    if (uParams.z > 0.0)
    {
        // The mirrored line of sight: the eye's turned over, and never
        // below level, where a ripple's tilt can send it. A ripple bends it
        // much less across than up and down (a quarter as much here, of
        // twice the tilt), which is why a mirror image in water is drawn
        // out towards the eye.
        const float lift = max(eyeward.y + dot(tilt, eyeward.xz), 0.0);
        const float3 line = float3(0.5 * lift * tilt.x - eyeward.x, lift, 0.5 * lift * tilt.y - eyeward.z);
        // Where that led in the frame before, for something far away. It
        // runs off the top of the screen, where the sky's colour takes
        // over; at the sides the frame's last column stands in, nearer
        // right than the sky's colour is. Nowhere while there is no frame
        // (uLastFrameAt all zero), or behind the eye.
        const float4 clip = mul(uLastFrameAt, float4(line, 0.0));
        const float near = 1.0 / max(clip.w, 0.001);
        const float inside = saturate((clip.w - abs(clip.y)) * (8.0 * near));
        const float3 seen = uLastFrame.SampleLevel(uLastFrameSampler, clip.xy * (0.5 * near) + 0.5, 0.0).rgb;
        sky = lerp(sky, seen, inside);
    }

    // Lit as the ground is, under what it mirrors: in full from 60 cm deep,
    // as at its edge it is a film over the ground.
    if (uVariant != 2)
    {
        mirror *= saturate(depth * 1.67);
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
