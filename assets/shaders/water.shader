// The water of the Water component (deki-terrain): a level sheet that
// mirrors the scene, is clear in the shallows and its own colour in the
// deep, runs into the ground at its edge, and ripples.
//
// What the Water gives it:
//
//   uParams.x  how rough the surface is, 0 to 1
//   uParams.y  how long a ripple is, in metres
//   uParams.z  1 for the Stylized style
//   uColor     the water's own colour in the deep (rgb); how deep the eye
//              sees into it, a sixteenth of the metres (a)
//   uVariant   which part of the water this is and what it reflects, as
//              part + 3 * reflects. The part: 0 the film at its edge, 1 the
//              shallows, 2 the deep. What it reflects: 1 the scene's mirror
//              image, 2 the frame before (Screen), 3 the reflection probe,
//              4 nothing at all (None), 0 a painted sky (Off). Written into
//              the program, so each holds only its own reflection.
//   uTexture1  the bed under the water, laid across the Terrain (f.uv is
//              the place on the ground): the ground's own colour there
//              (rgb), and how deep it lies (a, DepthOf): over kWaterLine
//              the square root of a sixteenth of the metres, under it how
//              high the ground stands above the water, so the shore runs
//              smoothly between texels. Not given in the deep.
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
//
// Colours, light and shares are half (16-bit where the GPU has it); places,
// distances, the reflection's steps and the sun's glint are float.

static const float kFilm = 0.18;   // WaterComponent.cpp's kFilm: how deep the film at the edge goes, in metres
static const float kFoamNear = 50.0;  // metres: the foam in full up to here
static const float kFoamFar = 160.0;  // and gone from here on
static const float kSwash = 0.05;  // how far down the beach the edge draws back as it laps, in metres of height
// How deep it still is where it has faded out at the shore, in metres: the
// level sheet meets the ground's triangles in a zigzag, which shows unless it
// is gone a little before it gets there.
static const float kShoreMargin = 0.03;
static const float kWaterLine = 16.0 / 255.0;  // WaterComponent.cpp's kWaterLine, as a share of the alpha
static const float kDryRange = 0.5;  // and its kDryRange, in metres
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

// How deep the water is, in metres, where the bed's image has alpha `a`
// (WaterComponent.cpp's DepthByte): the ground's height above it, negative,
// where it is dry.
half DepthOf(half a)
{
    if (a <= half(kWaterLine))
    {
        return (a - half(kWaterLine)) * half(kDryRange / kWaterLine);
    }
    const half root = (a - half(kWaterLine)) * half(1.0 / (1.0 - kWaterLine));
    return root * root * half(16.0);
}

float4 Shade(Fragment f)
{
    const bool stylized = uParams.z > 0.5;
    const int part = uVariant % 3;
    const int reflects = uVariant / 3;
    const bool mirrors = reflects == 1;
    const bool screen = reflects == 2;
    const bool probe = reflects == 3;
    const bool nothing = reflects == 4;
    const float3 eyeward = uEye - f.position;
    const float nearness = rsqrt(dot(eyeward, eyeward));
    const half rough = half(uParams.x);
    const half3 own = half3(uColor.rgb);
    const half3 ambient = half3(uAmbient) * half(1.5);
    const half3 haze = uHaze.a > 0.0 ? half3(uHaze.rgb) : ambient;
    // Ripples: the image of them read twice, at two sizes neither a whole
    // multiple of the other, the second turned a quarter round, each
    // drifting its own way, so no row of them repeats. Far
    // away, where a pixel holds many, its coarser copies even them out.
    // Only the surface's tilt, which is all a mirror shows.
    const float2 q = f.position.xz / max(uParams.y, 0.1);
    const float t = uTime;
    const half4 first = half4(uTexture2.Sample(uTexture2Sampler, q * 0.21 + t * float2(0.031, 0.017)));
    const half4 second =
        half4(uTexture2.Sample(uTexture2Sampler, float2(q.y, -q.x) * 0.127 + t * float2(-0.019, 0.027)));
    // In patches, as a breeze ruffles some of a lake and leaves the rest.
    const half2 tilt = (first.rg + second.rg - half(1.0)) * (rough * (half(0.092) + half(0.172) * second.a));

    // What is under the surface, before any light: the water's own colour
    // in the deep. Nearer the shore, how deep it is here, and the bed
    // showing through it.
    half3 under = own;
    half depth = half(16.0);
    if (part != 2)
    {
        // (Read where the pixel is: read aside by the ripples' tilt, so the
        // bed wavers, cost a Mali-G31 0.4 M cycles a frame.)
        const half4 bed = half4(uTexture1.Sample(uTexture1Sampler, f.uv));
        depth = DepthOf(bed.a);
        // How much of the way to where the bed is lost to sight: three
        // times as deep as the eye sees clearly.
        const half down = saturate(depth / max(half(uColor.a) * half(48.0), half(0.15)));
        // How much of the bed the water lets through: all at the shore,
        // none from there on.
        const half through = (half(1.0) - down) * (half(1.0) - down) * (half(1.0) - down);
        // The light the ripples gather on the bed: the first reading's
        // net of bright lines, whole, brighter and fainter along them as
        // the second's drifts across. (Only where both had a line, the net
        // was cut into pieces.)
        const half lines = first.b * (half(0.3) + second.b);
        // Wet, the bed is darker than the dry ground the image holds
        // (terrain.shader's wet shore).
        const half3 lit = bed.rgb * (half(0.68) + lines * rough * half(0.7));
        // The water's colour: pale over the sand, its own in the deep.
        const half3 pale = own * half(0.35) + half3(0.10h, 0.36h, 0.34h);
        under = lerp(lerp(pale, own, down), lit, through);
        if (stylized)
        {
            // Clear water that takes colour as it deepens: turquoise over
            // the sand, its own colour from where the bed is lost. The bed
            // shows through tinted, never paler than it is (a pale shore
            // colour laid over it looked milky).
            // A quarter of the way to grey, so it sits among the land's soft
            // colours rather than standing out of them.
            const half3 kLuma = half3(0.2126h, 0.7152h, 0.0722h);
            const half3 shallow = saturate(own * half3(0.9h, 1.1h, 1.0h) + half3(0.04h, 0.08h, 0.04h));
            half3 body = lerp(shallow, own, smoothstep(half(0.1), half(0.75), down));
            body = lerp(body, half3(dot(body, kLuma), dot(body, kLuma), dot(body, kLuma)), half(0.25));
            const half3 seen = bed.rgb * half(0.72) * lerp(half3(1.0h, 1.0h, 1.0h), shallow * half(1.15), half(0.5));
            under = lerp(body, seen, through * half(0.9));
            // The light the ripples gather on the bed: soft, in the water's
            // colour, only where the bed shows. (Hard white lines looked cut
            // out of paper.)
            under += shallow * (smoothstep(half(0.4), half(0.8), lines) * half(0.15) * rough * through);
        }
    }

    // Stylized, the ripples shade its own colour as the sun falls on them:
    // lighter where one leans to the sun, darker where it leans away, and a
    // little lighter still on the ones that face it most. Light on the
    // surface, not a reflection: it shows reflecting nothing too.
    if (stylized && uLightCount > 0 && uLightPosition[0].w < 0.5)
    {
        const half facing = dot(tilt, half2(-uLightDirection[0].xz)) * half(2.0);
        under *= half(1.0) + clamp(facing, half(-0.12), half(0.12)) +
                 smoothstep(half(0.1), half(0.16), facing) * half(0.05);
    }

    // How much it mirrors: nearly all at a grazing angle (Fresnel), by the
    // level surface so it does not glitter.
    const half away = half(1.0 - saturate(eyeward.y * nearness));
    const half away2 = away * away;
    // Less where the breeze ruffles it: the patches show darker, the
    // water's own colour, among the smooth ones that mirror.
    // How far each ripple leans to the eye or away: one that leans away
    // mirrors more, which is what draws the ripples on open water.
    const half lean = dot(tilt, half2(eyeward.xz * nearness));
    half mirror = saturate(min(half(0.02) + half(0.98) * away2 * away2, half(0.92)) *
                               (half(1.0) - half(0.3) * second.a * rough) -
                           lean * half(0.8));

    // The sky's colour at the horizon.
    half3 sky = haze * half(0.85);
    // Off, nothing of the scene is drawn for it: a sky painted from the
    // light's colours, pale at the horizon and deeper overhead, warmer
    // towards the sun; and, where the mirrored line of sight runs low, the
    // land round the water, a darker band under the far shore. The ripples
    // bend both, so the band's edge wavers.
    half bank = half(0.0);
    if (!mirrors && !screen && !probe && !nothing)
    {
        const half rise = half(eyeward.y * nearness) - lean * half(0.35) + tilt.x * half(0.04);
        half3 horizon = haze;
        if (uHaze.a > 0.0)
        {
            const half sunward = half(saturate(dot(-eyeward * nearness, uHazeToward)));
            horizon = lerp(horizon, half3(uHazeSun), sunward * sunward);
        }
        const half3 overhead = lerp(horizon, ambient, half(0.55)) * half(0.8);
        sky = lerp(horizon * half(0.9), overhead, smoothstep(half(0.0), half(0.5), rise));
        bank = half(1.0) - smoothstep(half(kBankLow), half(kBankHigh), rise);
        // Lit as the water is, so at night it is as dark as the land it
        // stands for (unlit, the far shore's band glowed in the dark).
        const half3 land = lerp(own * half(0.4) * f.light, half3(uAmbientGround), half(0.25));
        sky = lerp(sky, land, bank * half(0.85));
        // A painted sky is less than a true one: more of the water's own
        // colour shows, the deep blue across the middle of a lake.
        mirror *= lerp(half(0.7), half(1.0), bank);
    }
    if (mirrors)
    {
        // What the mirror shows behind this pixel, moved as the ripples'
        // tilt bends the line of sight: much less across than up and down,
        // which is why a mirror image in water is drawn out towards the
        // eye; and less towards the horizon, where the image ends.
        const float2 bend = float2(tilt.x * half(0.2), lean * half(0.7));
        // Read a texel of the image nearer the eye than the pixel: at the
        // far shore the image ends, and between its texels what is past
        // its end would show as a bright line.
        sky = half3(MirrorAt(f.pixel - float2(0.0, 2.5), bend * min((1.0 - away) * 6.0, 1.0)));
    }
    else if (probe)
    {
        // The probe's view the way the level mirror's line of sight goes,
        // turned by the ripples as the mirror image is.
        const float3 ahead = normalize(f.position - uEye);
        const float3 across = normalize(float3(-ahead.z, 0.0, ahead.x) + float3(1e-4, 0.0, 0.0));
        const float2 bend = float2(tilt.x * half(0.2), -lean * half(0.25)) * min((1.0 - away) * 6.0, 1.0);
        const half4 seen =
            half4(ProbeAt(float3(ahead.x, abs(ahead.y), ahead.z) + across * bend.x + float3(0.0, bend.y, 0.0)));
        sky = lerp(sky, seen.rgb, seen.a);
    }
    else if (screen && mirror > half(kReflectShows))
    {
        // Only where it shows: looking down at the water near the eye, it
        // mirrors little and its own colour is most of it. A lake filling a
        // handheld's screen paid for every pixel of it.
        // Faded in over the next twentieth, so no line shows where it starts.
        const float2 bend = float2(tilt.x * half(0.2), -lean * half(0.25)) * min((1.0 - away) * 6.0, 1.0);
        sky = lerp(sky, half3(ScreenReflection(f.position, sky, bend)),
                   saturate((mirror - half(kReflectShows)) * half(20.0)));
    }
    // In the clouds' shade and in shadow its own colour and foam darken, a
    // little: light scattered in the water keeps its colour in shade, so it
    // gets back three quarters of the sun the shadow took (taking the sky's
    // light alone made a dark, oily patch). How much sun reaches it comes
    // with the fragment, read once by the mesh's own lighting.
    const half sunReach = min(f.shadow.x, f.clouds);
    half3 light = f.light;
    const bool sun = uLightCount > 0 && uLightPosition[0].w < 0.5;
    if (sun)
    {
        light += half3(uLightColor[0].rgb) *
                 (half(saturate(-uLightDirection[0].y) * uCloudThrough) * (half(1.0) - sunReach) * half(0.75));
    }
    // The sun's glint where the ripples turn its light to the eye: only
    // where the mirrored line of sight is near the sun's. Turned in 32 bits:
    // eight times a dot near 1, 16 bits would draw the glint in rings.
    if (sun && !nothing)
    {
        const float3 toEye = eyeward * nearness;
        const float3 n = float3(tilt.x, 1.0, tilt.y);
        const float3 mirrored = 2.0 * dot(toEye, n) * n - toEye;
        const half turned = half(saturate(dot(mirrored, -uLightDirection[0].xyz) * 8.0 - 7.0));
        const half turned2 = turned * turned;
        // Only where the mirror shows the sky: where it shows a hill, the
        // sun is behind the hill. Round a sun that low the sky is brighter
        // than the hills against it, so the hill shows as darker than the
        // haze at the horizon.
        half clear = half(1.0) - bank;
        if (mirrors || screen || probe)
        {
            const half3 kLuma = half3(0.2126h, 0.7152h, 0.0722h);
            clear = saturate((dot(sky, kLuma) / max(dot(haze, kLuma), half(0.001)) - half(0.55)) * half(4.0));
        }
        const half glint = turned2 * turned2 * turned2;
        sky += half3(uLightColor[0].rgb) *
               ((stylized ? step(half(0.35), glint) * half(1.3) : glint * half(1.6)) * clear * sunReach);
    }
    if (stylized)
    {
        // A softer mirror, leaning a little to the sky's colour at the
        // horizon, and more of the water's own colour.
        sky = lerp(sky, haze, half(0.15));
        mirror *= half(0.8);
    }

    // Lit as the ground is, under what it mirrors: in full from 25 cm deep,
    // as at its edge it is a film over the ground.
    if (part != 2)
    {
        mirror *= saturate(depth * half(4.0));
    }
    // Reflecting nothing, its own colour and the bed through it, taking the
    // colour of the sky at the horizon far off and at a low angle, as the
    // land fades into the haze: no image of anything, only the colour.
    const half3 water =
        nothing ? lerp(under * light, haze, away2 * away2 * half(0.55)) : lerp(under * light, sky, mirror);
    if (part != 0)
    {
        return float4(water, 1.0);
    }

    // In the film at the edge, which is laid over the ground. The water
    // laps up the beach, as far as the sheet lies, and draws back, only a
    // little out of step along the shore; the ground it leaves is wet (the
    // terrain's shader darkens it along the water line).
    const half lap = half(0.5 + 0.5 * sin(t * 0.8 + first.a * 1.5));
    const half reach = depth - half(kShoreMargin) - half(kSwash) * (half(1.0) - lap);
    // It comes in with its depth, so it and the ground run into each other;
    // whole by the film's depth however far it has drawn back, as the
    // solid water beside the film is.
    const half covers = saturate(reach / half(kFilm - kSwash - kShoreMargin));
    // The foam fades out far off: there a line a few centimetres deep is
    // thinner than a pixel and breaks into dashes along the shore.
    const half foamShows = half(1.0 - smoothstep(kFoamNear, kFoamFar, 1.0 / nearness));
    if (stylized)
    {
        // A thin soft line where it laps the sand, clear water past it, and
        // a line of foam out from the shore that runs in and out with the
        // lap and breaks into pieces along it, so the water has an edge to
        // it rather than stopping at the ground.
        const half edge = step(half(0.0), reach) * (half(1.0) - smoothstep(half(0.0), half(0.018), reach)) * half(0.5);
        const half pieces = smoothstep(half(0.3), half(0.85), first.b + second.b * half(0.5));
        const half ring = (half(1.0) - smoothstep(half(0.003), half(0.016), abs(reach - (half(0.05) + half(0.02) * lap)))) *
                          pieces * half(0.45);
        const half painted = max(edge, ring) * foamShows;
        // Off-white, a little of the water's colour in it: pure white was
        // the brightest thing on the screen.
        const half3 foamColour = light * lerp(half3(0.92h, 0.95h, 0.95h), under, half(0.15));
        return float4(lerp(water, foamColour, painted), max(covers, painted));
    }
    // Foam along its edge: one soft line the whole way round, there all
    // the time, a little thicker as the water runs up the beach. (Coming
    // and going with the lap, it showed in pieces that began and ended.)
    const half edge = saturate(reach * half(25.0)) * saturate(half(1.0) - reach / half(0.1));
    const half foam = edge * edge * (half(0.3) + half(0.2) * lap + half(0.15) * first.a) * foamShows;
    return float4(lerp(water, light * half(0.95), foam), max(covers, foam));
}
