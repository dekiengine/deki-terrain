// The water of the Water component (deki-terrain): a level sheet that
// mirrors the scene, is clear in the shallows and its own colour in the
// deep, runs into the ground at its edge, and ripples.
//
// What the Water gives it:
//
//   uParams.x  how rough the surface is, 0 to 1
//   uParams.y  how long a ripple is, in metres
//   uParams.z  what it reflects: 1 the scene's mirror image, 2 the frame
//              before (Screen), 3 the reflection probe, 0 a painted sky
//              (Off); plus 4 for the Stylized style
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
// ripples move where each pixel reads it. Reflecting the Screen, it reads
// the frame before instead (deki-3d's uLastFrame, ScreenReflection): no
// second drawing of the scene, only what was on the screen. Off, a sky
// painted from the light's colours (the haze's at the horizon, which a Sky
// gives, the ambient light's overhead), with the land round the water a
// darker band under the far shore, and more of its own colour. Its own colour is lit by the shading model's
// light, darker in the shade of clouds and of what stands between the sun
// and it, where no sun glints either; what it mirrors keeps its own light.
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
static const float kFoamNear = 50.0;  // metres: the foam in full up to here
static const float kFoamFar = 160.0;  // and gone from here on
static const float kSwash = 0.07;  // how far down the beach the edge draws back as it laps, in metres of height
// Off: how low the mirrored line of sight runs (the sine of its angle) where
// it meets the land round the water instead of the sky: up to some 8 degrees,
// the hills round a lake. Between the two it fades.
static const float kBankLow = 0.02;
static const float kBankHigh = 0.14;
// What the water at `position` reflects, read from the frame before (the
// Screen reflection) and its depth, as games do: the level mirror's line of
// sight is followed from the water in growing steps, each looked up where
// the frame before had it, until it passes behind what was drawn there;
// a few halvings find where, and that place's colour is what shows. What
// it passes far behind (a tree between the eye and the lake) is in front
// of it, not met, and it goes on.
//
// Where it meets nothing on the screen: what the line of sight reaches
// taken to be far off and read there, if what was drawn there lay beyond
// the water (past the frame's left or right edge, as while the camera
// turns, the nearest column stands in: the land round a lake runs on
// sideways); else, off the top and with no frame yet, `sky`.
// `bend`: how much the ripples turn the line of sight, across (x) and up
// and down (y).
// Few steps, each a read of the depth: a handheld's GPU pays for every one
// on every pixel of water, and a lake filling the screen with eleven steps
// and three halvings cost a Mali-G31 tens of milliseconds a frame.
static const int kReflectSteps = 4;   // growing to kReflectFar
static const float kReflectShows = 0.12;  // how much it mirrors before the frame is read for it
static const float kReflectFar = 800.0;  // metres: as far as a step goes
static const float kReflectThick = 0.7;  // met: what was drawn lies no nearer than this share of the way
static const float kReflectAbove = 0.25;  // metres above the water the march starts at

// Where `place` lay in the frame before's depth buffer (0 near, 1 far), as
// the depth it holds; 0 behind its eye. Compared as they are: turned back
// into metres, values this close to 1 lose too much to rounding.
float LastFrameDepthOf(float3 place)
{
    const float4 c = mul(uLastFrameAt, float4(place, 1.0));
    return c.w > 0.0 ? c.z / c.w * 0.5 + 0.5 : 0.0;
}

float3 ScreenReflection(float3 position, float3 sky, float2 bend)
{
    const float3 ahead = normalize(position - uEye);
    const float3 across = normalize(float3(-ahead.z, 0.0, ahead.x) + float3(1e-4, 0.0, 0.0));
    const float3 ray =
        normalize(float3(ahead.x, abs(ahead.y), ahead.z) + across * bend.x + float3(0.0, bend.y, 0.0));
    if (mul(uLastFrameAt, float4(position, 1.0)).w <= 0.0)
    {
        return sky;  // no frame yet, or the water was behind its eye
    }

    // From where the line of sight is a hand's width above the water: at a
    // grazing angle, nearer than that it is too close to the surface to tell
    // from it, and the water reflected itself in a bright line at the far
    // shore.
    float t = max(1.5, kReflectAbove / max(ray.y, 1e-3));
    const float grow = pow(max(kReflectFar / t, 1.0), 1.0 / float(kReflectSteps - 1));
    float before = 0.0;
    float beforeGap = 0.0;  // how far in front of what was drawn the step before was, in depth
    for (int i = 0; i < kReflectSteps; ++i)
    {
        const float3 at = position + ray * t;
        const float4 c = mul(uLastFrameAt, float4(at, 1.0));
        if (c.w <= 0.0)
        {
            break;
        }
        const float2 screen = c.xy / c.w;
        if (abs(screen.x) > 1.0 || screen.y > 1.0)
        {
            break;  // off the frame: nothing more to meet on it
        }
        const float2 uv = screen * 0.5 + 0.5;
        const float scene = uLastFrameDepth.SampleLevel(uLastFrameDepthSampler, uv, 0.0).r;
        // Behind what was drawn there, and not far behind it: met. Far
        // behind, it is passing behind something in front, and goes on.
        const float rayDepth = c.z / c.w * 0.5 + 0.5;
        if (scene < rayDepth && scene > LastFrameDepthOf(lerp(uEye, at, kReflectThick)))
        {
            // Between the step before and this one, where the line of sight
            // and what was drawn cross, by how far each was from the other.
            const float gap = rayDepth - scene;
            const float k = i > 0 ? beforeGap / max(beforeGap + gap, 1e-6) : 1.0;
            const float4 m = mul(uLastFrameAt, float4(position + ray * lerp(before, t, k), 1.0));
            const float2 hitUv = m.xy / max(m.w, 1e-4) * 0.5 + 0.5;
            return uLastFrame.SampleLevel(uLastFrameSampler, saturate(hitUv), 0.0).rgb;
        }
        before = t;
        beforeGap = max(scene - rayDepth, 0.0);
        t *= grow;
    }

    // Met nothing. Far off along the line of sight, where the frame before
    // had nothing in front of the water.
    const float4 clip = mul(uLastFrameAt, float4(ray, 0.0));
    if (clip.w <= 0.0)
    {
        return sky;
    }
    float2 screen = clip.xy / clip.w;
    screen.x = clamp(screen.x, -0.99, 0.99);  // a texel in from the sides
    const float above = saturate((1.0 - screen.y) * 8.0);
    const float2 uv = saturate(screen * 0.5 + 0.5);
    const float3 colour = uLastFrame.SampleLevel(uLastFrameSampler, uv, 0.0).rgb;
    const float beyond =
        uLastFrameDepth.SampleLevel(uLastFrameDepthSampler, uv, 0.0).r > LastFrameDepthOf(position) ? 1.0 : 0.0;
    return lerp(sky, colour, above * beyond);
}

float4 Shade(Fragment f)
{
    const bool stylized = uParams.z > 3.5;
    const float reflects = uParams.z - (stylized ? 4.0 : 0.0);
    const bool mirrors = reflects > 0.5 && reflects < 1.5;
    const bool screen = reflects > 1.5 && reflects < 2.5;
    const bool probe = reflects > 2.5;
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
        if (stylized)
        {
            const float3 shore = float3(0.52, 0.80, 0.76);
            const float3 mid = lerp(uColor.rgb, shore, 0.45);
            // A soft fade from the shore's colour into the deep's, no bands.
            const float outer = smoothstep(0.0, 0.45, down);
            const float deep = smoothstep(0.2, 0.85, down);
            under = lerp(lerp(shore, mid, outer), uColor.rgb, deep);
            under = lerp(under, lerp(bed.rgb, shore, 0.45), (1.0 - outer) * 0.55);
            // The light the ripples gather, as flat white lines.
            under += smoothstep(0.55, 0.6, lines) * 0.18 * (1.0 - deep) * uParams.x;
        }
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
    // Off, nothing of the scene is drawn for it: a sky painted from the
    // light's colours, pale at the horizon and deeper overhead, warmer
    // towards the sun; and, where the mirrored line of sight runs low, the
    // land round the water, a darker band under the far shore. The ripples
    // bend both, so the band's edge wavers.
    float bank = 0.0;
    if (!mirrors && !screen && !probe)
    {
        const float rise = eyeward.y * nearness - lean * 0.35 + tilt.x * 0.04;
        float3 horizon = uHaze.a > 0.0 ? uHaze.rgb : uAmbient * 1.5;
        if (uHaze.a > 0.0)
        {
            const float sunward = saturate(dot(-eyeward * nearness, uHazeToward));
            horizon = lerp(horizon, uHazeSun, sunward * sunward);
        }
        const float3 overhead = lerp(horizon, uAmbient * 1.5, 0.55) * 0.8;
        sky = lerp(horizon * 0.9, overhead, smoothstep(0.0, 0.5, rise));
        bank = 1.0 - smoothstep(kBankLow, kBankHigh, rise);
        const float3 land = lerp(uColor.rgb * 0.4, uAmbientGround, 0.25);
        sky = lerp(sky, land, bank * 0.85);
        // A painted sky is less than a true one: more of the water's own
        // colour shows, the deep blue across the middle of a lake.
        mirror *= lerp(0.7, 1.0, bank);
    }
    if (mirrors)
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
    else if (probe)
    {
        // The probe's view the way the level mirror's line of sight goes,
        // turned by the ripples as the mirror image is.
        const float3 ahead = normalize(f.position - uEye);
        const float3 across = normalize(float3(-ahead.z, 0.0, ahead.x) + float3(1e-4, 0.0, 0.0));
        const float2 bend = float2(tilt.x * 0.2, -lean * 0.25) * min((1.0 - away) * 6.0, 1.0);
        const float4 seen = ProbeAt(float3(ahead.x, abs(ahead.y), ahead.z) + across * bend.x + float3(0.0, bend.y, 0.0));
        sky = lerp(sky, seen.rgb, seen.a);
    }
    else if (screen && mirror > kReflectShows)
    {
        // Only where it shows: looking down at the water near the eye, it
        // mirrors little and its own colour is most of it. A lake filling a
        // handheld's screen paid for every pixel of it.
        // Faded in over the next twentieth, so no line shows where it starts.
        sky = lerp(sky,
                   ScreenReflection(f.position, sky, float2(tilt.x * 0.2, -lean * 0.25) * min((1.0 - away) * 6.0, 1.0)),
                   saturate((mirror - kReflectShows) * 20.0));
    }
    // In the clouds' shade and in shadow its own colour and foam darken, a
    // little: light scattered in the water keeps its colour in shade, so it
    // gets back three quarters of the sun the shadow took (taking the sky's
    // light alone made a dark, oily patch). How much sun reaches it comes
    // with the fragment, read once by the mesh's own lighting.
    const float sunReach = min(f.shadow.x, f.clouds);
    float3 light = f.light;
    if (uLightCount > 0 && uLightPosition[0].w < 0.5)
    {
        light += uLightColor[0].rgb * (saturate(-uLightDirection[0].y) * uCloudThrough * (1.0 - sunReach) * 0.75);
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
        // Only where the mirror shows the sky: where it shows a hill, the
        // sun is behind the hill. Round a sun that low the sky is brighter
        // than the hills against it, so the hill shows as darker than the
        // haze at the horizon.
        float clear = 1.0 - bank;
        if (mirrors || screen || probe)
        {
            const float3 kLuma = float3(0.2126, 0.7152, 0.0722);
            const float3 horizon = uHaze.a > 0.0 ? uHaze.rgb : uAmbient * 1.5;
            clear = saturate((dot(sky, kLuma) / max(dot(horizon, kLuma), 1e-3) - 0.55) * 4.0);
        }
        const float glint = turned2 * turned2 * turned2;
        sky += uLightColor[0].rgb * ((stylized ? step(0.35, glint) * 1.3 : glint * 1.6) * clear * sunReach);
    }
    if (stylized)
    {
        // A softer mirror, leaning a little to the sky's colour at the
        // horizon.
        sky = lerp(sky, uHaze.a > 0.0 ? uHaze.rgb : uAmbient * 1.5, 0.15);
        mirror *= 0.9;
    }

    // Lit as the ground is, under what it mirrors: in full from 25 cm deep,
    // as at its edge it is a film over the ground.
    if (uVariant != 2)
    {
        mirror *= saturate(depth * 4.0);
    }
    float3 water = lerp(under * light, sky, mirror);
    if (stylized)
    {
        // White streaks along the ripples' crests, fading into the distance.
        const float crest = first.b * (0.3 + second.b);
        water += light * (smoothstep(0.62, 0.66, crest) * 0.22 * uParams.x * (1.0 - 0.7 * away));
    }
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
    // The foam fades out far off: there a line a few centimetres deep is
    // thinner than a pixel and breaks into dashes along the shore.
    const float foamShows = 1.0 - smoothstep(kFoamNear, kFoamFar, 1.0 / nearness);
    if (stylized)
    {
        // A solid band of foam at the edge, and a thin line outside it that
        // runs in and out with the lap.
        const float band = step(0.0, reach) * (1.0 - smoothstep(0.03, 0.07, reach)) * 0.85;
        const float ring = 1.0 - smoothstep(0.008, 0.02, abs(reach - (0.15 + 0.05 * lap)));
        const float painted = max(band, ring * 0.5) * foamShows;
        return float4(lerp(water, light * 1.05, painted), max(covers, painted));
    }
    // Foam along its edge: one soft line the whole way round, there all
    // the time, a little thicker as the water runs up the beach. (Coming
    // and going with the lap, it showed in pieces that began and ended.)
    const float edge = saturate(reach * 25.0) * saturate(1.0 - reach / 0.1);
    const float foam = edge * edge * (0.3 + 0.2 * lap + 0.15 * first.a) * foamShows;
    return float4(lerp(water, light * 0.95, foam), max(covers, foam));
}
