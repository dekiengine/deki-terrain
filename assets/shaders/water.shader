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
//              tilts (rg, half for level), the net of light ripples gather
//              on the bed (b), and where a breeze ruffles it, which also
//              sets the foam along the shore out of step (a)
//
// It mirrors the scene's mirror image (deki-3d's uMirror), which is drawn
// for it before the frame, at half the frame's size: the hills, trees and
// clouds as a level mirror at its height shows them, from any angle. The
// ripples move where each pixel reads it. With Mirror Scene off, the sky's
// colour at the horizon (the haze's, which a Sky gives; the ambient
// light's without one). Its own colour is lit by the shading model's
// light. The Water has no shadow fall on it, which what it mirrors would
// hide.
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

static const float kFilm = 0.3;    // WaterComponent.cpp's kFilm: how deep the film at the edge goes, in metres
static const float kSwash = 0.07;  // how far down the beach the edge draws back as it laps, in metres of height

float4 Shade(Fragment f)
{
    const float3 eyeward = uEye - f.position;
    const float nearness = rsqrt(dot(eyeward, eyeward));
    // Ripples: the image of them read twice, at two sizes neither a whole
    // multiple of the other, the second turned a quarter round, each
    // drifting its own way, so no row of them repeats. Far
    // away, where a pixel holds many, its coarser copies even them out.
    // Only the surface's tilt, which is all a mirror shows.
    const float2 q = f.position.xz / max(uParams.y, 0.1);
    const float t = uTime;
    const float4 first = uTexture2.Sample(uTexture2Sampler, q * 0.21 + t * float2(0.031, 0.017));
    const float4 second = uTexture2.Sample(uTexture2Sampler, float2(q.y, -q.x) * 0.127 + t * float2(-0.019, 0.027));
    // In patches, as a breeze ruffles some of a lake and leaves the rest.
    const float2 tilt = (first.rg + second.rg - 1.0) * (uParams.x * (0.092 + 0.172 * second.a));

    // What is under the surface, before any light: the water's own colour
    // in the deep. Nearer the shore, how deep it is here, and the bed
    // showing through it.
    float3 under = uColor.rgb;
    float depth = 16.0;
    if (uVariant != 2)
    {
        // (Read where the pixel is: read aside by the ripples' tilt, so the
        // bed wavers, cost a Mali-G31 0.4 M cycles a frame.)
        const float4 bed = uTexture1.Sample(uTexture1Sampler, f.uv);
        depth = bed.a * bed.a * 16.0;
        // How much of the way to where the bed is lost to sight: three
        // times as deep as the eye sees clearly.
        const float down = saturate(depth / max(uColor.a * 48.0, 0.15));
        // How much of the bed the water lets through: all at the shore,
        // none from there on.
        const float through = (1.0 - down) * (1.0 - down) * (1.0 - down);
        // The light the ripples gather on the bed: the first reading's
        // net of bright lines, whole, brighter and fainter along them as
        // the second's drifts across. (Only where both had a line, the net
        // was cut into pieces.)
        const float lines = first.b * (0.3 + second.b);
        // Wet, the bed is darker than the dry ground the image holds
        // (terrain.shader's wet shore).
        const float3 lit = bed.rgb * (0.68 + lines * uParams.x * 0.7);
        // The water's colour: pale over the sand, its own in the deep.
        const float3 pale = uColor.rgb * 0.35 + float3(0.10, 0.36, 0.34);
        under = lerp(lerp(pale, uColor.rgb, down), lit, through);
    }

    // How much it mirrors: nearly all at a grazing angle (Fresnel), by the
    // level surface so it does not glitter.
    const float away = 1.0 - saturate(eyeward.y * nearness);
    const float away2 = away * away;
    // Less where the breeze ruffles it: the patches show darker, the
    // water's own colour, among the smooth ones that mirror.
    // How far each ripple leans to the eye or away: one that leans away
    // mirrors more, which is what draws the ripples on open water.
    const float lean = dot(tilt, eyeward.xz) * nearness;
    float mirror = saturate(min(0.02 + 0.98 * away2 * away2, 0.92) * (1.0 - 0.3 * second.a * uParams.x) - lean * 0.8);

    // The sky's colour at the horizon.
    float3 sky = (uHaze.a > 0.0 ? uHaze.rgb : uAmbient * 1.5) * 0.85;
    if (uParams.z > 0.0)
    {
        // What the mirror shows behind this pixel, moved as the ripples'
        // tilt bends the line of sight: much less across than up and down,
        // which is why a mirror image in water is drawn out towards the
        // eye; and less towards the horizon, where the image ends.
        const float2 bend = float2(tilt.x * 0.2, lean * 0.7);
        // Read a texel of the image nearer the eye than the pixel: at the
        // far shore the image ends, and between its texels what is past
        // its end would show as a bright line.
        sky = MirrorAt(f.pixel - float2(0.0, 2.5), bend * min((1.0 - away) * 6.0, 1.0));
    }
    // The sun's glint where the ripples turn its light to the eye: only
    // where the mirrored line of sight is near the sun's.
    if (uLightCount > 0 && uLightPosition[0].w < 0.5)
    {
        const float3 toEye = eyeward * nearness;
        const float3 n = float3(tilt.x, 1.0, tilt.y);
        const float3 mirrored = 2.0 * dot(toEye, n) * n - toEye;
        const float turned = saturate(dot(mirrored, -uLightDirection[0].xyz) * 8.0 - 7.0);
        const float turned2 = turned * turned;
        sky += uLightColor[0].rgb * (turned2 * turned2 * turned2 * 1.6);
    }

    // Lit as the ground is, under what it mirrors: in full from 25 cm deep,
    // as at its edge it is a film over the ground.
    if (uVariant != 2)
    {
        mirror *= saturate(depth * 4.0);
    }
    const float3 water = lerp(under * f.light, sky, mirror);
    if (uVariant != 0)
    {
        return float4(water, 1.0);
    }

    // In the film at the edge, which is laid over the ground. The water
    // laps up the beach, as far as the sheet lies, and draws back, only a
    // little out of step along the shore; the ground it leaves is wet (the
    // terrain's shader darkens it along the water line).
    const float lap = 0.5 + 0.5 * sin(t * 0.8 + first.a * 1.5);
    const float reach = depth - kSwash * (1.0 - lap);
    // It comes in with its depth, so it and the ground run into each other;
    // whole by the film's depth however far it has drawn back, as the
    // solid water beside the film is.
    const float covers = saturate(reach / (kFilm - kSwash));
    // Foam along its edge: one soft line the whole way round, there all
    // the time, a little thicker as the water runs up the beach. (Coming
    // and going with the lap, it showed in pieces that began and ended.)
    const float edge = saturate(reach * 25.0) * saturate(1.0 - reach / 0.1);
    const float foam = edge * edge * (0.3 + 0.2 * lap + 0.15 * first.a);
    return float4(lerp(water, f.light * 0.95, foam), max(covers, foam));
}
