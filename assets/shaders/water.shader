// The water of the Water component (deki-terrain): a level sheet that
// mirrors the scene, is clear in the shallows and its own colour in the
// deep, breaks in foam along the shore, ripples and glints.
//
// What the Water gives it:
//
//   uParams.x  how rough the surface is, 0 to 1
//   uParams.y  how long a ripple is, in metres
//   uParams.z  how far away what it mirrors is taken to be, in metres; 0 to
//              mirror the sky's colour alone
//   uColor     the water's own colour in the deep (rgb); how deep the eye
//              sees into it, a sixteenth of the metres (a)
//   uTexture1  how deep the water is over the ground, across the sheet: in
//              alpha the square root of a sixteenth of the metres, 0 at the
//              shore and where the ground stands above it. Not given
//              (uTextures bit 0) where there is no ground under it: deep
//              everywhere.
//
// It mirrors the frame before this one (uLastFrame), looked up where the
// mirrored line of sight leads, so hills, trees and clouds show in it
// without being drawn twice. Where that leads off the screen, and on a GPU's
// first frame, the sky's colour: the ambient light's overhead and the haze's
// at the horizon (a Sky gives both). Its own colour is lit by the shading
// model's light, so it takes shadows and the clouds' shade.
//
// It is laid over the ground under it: its alpha is how much of itself shows,
// the rest the bed seen through it.

float4 Shade(Fragment f)
{
    const float3 toEye = normalize(uEye - f.position);
    // How deep the water is here.
    float depth = 16.0;
    if ((uTextures & 1) != 0)
    {
        const float root = uTexture1.Sample(uTexture1Sampler, f.uv).a;
        depth = root * root * 16.0;
    }
    // Ripples: two sets of waves crossing, each moving its own way. Only the
    // surface's tilt, which is all a mirror shows.
    const float2 p = f.position.xz * (6.2831853 / max(uParams.y, 0.1));
    const float t = uTime;
    const float2 tilt = float2(sin(p.x + p.y * 0.6 + t * 1.3) + sin(p.x * 2.3 - p.y * 1.1 - t * 1.9) * 0.5,
                               sin(p.y * 1.2 - p.x * 0.5 + t * 1.1) + sin(p.y * 2.7 + p.x * 0.9 + t * 2.3) * 0.5);
    // Calmer far away, where a pixel holds many ripples.
    const float distance = length(uEye - f.position);
    const float rough = uParams.x * 0.11 / (1.0 + distance * 0.05);
    const float3 n = normalize(float3(tilt.x * rough, 1.0, tilt.y * rough));

    // How much it mirrors: nearly all at a grazing angle (Fresnel), by the
    // level surface so it does not glitter. None at the very edge, where
    // the water is a film over the sand.
    const float away = 1.0 - saturate(toEye.y);
    const float away2 = away * away;
    const float mirror = min(0.02 + 0.98 * away2 * away2 * away, 0.92) * saturate(depth * 5.0);

    // The sky where the mirrored line of sight goes: the horizon's colour
    // low down, the sky's light overhead.
    const float3 mirrored = reflect(-toEye, n);
    const float3 overhead = uAmbient * 1.5;
    const float3 horizon = uHaze.a > 0.0 ? uHaze.rgb : overhead;
    float3 sky = lerp(horizon * 0.85, overhead, saturate(mirrored.y * 1.6));
    if (uParams.z > 0.0)
    {
        // What it mirrors, that far along the mirrored line of sight. A
        // ripple bends that line much less across than up and down, which
        // is why a mirror image in water is drawn out towards the eye; and
        // never below the water, where a ripple's tilt can send it.
        const float3 calm = reflect(-toEye, normalize(float3(n.x * 0.25, 1.0, n.z * 0.25)));
        const float3 up = float3(calm.x, max(lerp(calm.y, mirrored.y, 0.35), 0.02), calm.z);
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

    // Its own colour, lit as the ground is: clear and pale over the sand,
    // its own in the deep. And how much of the bed shows through it.
    const float clear = max(uColor.a * 16.0, 0.05);
    const float thick = 1.0 - exp(-depth / clear);
    const float3 pale = uColor.rgb * 0.35 + float3(0.10, 0.36, 0.34);
    const float3 body = lerp(pale, uColor.rgb, saturate(depth / (clear * 2.5))) * f.light;
    const float bed = (1.0 - mirror) * (1.0 - thick);

    // The sun's glint where the ripples turn its light to the eye.
    float3 glint = float3(0.0, 0.0, 0.0);
    if (uLightCount > 0 && uLightPosition[0].w < 0.5)
    {
        const float3 toSun = -uLightDirection[0].xyz;
        const float turned = saturate(dot(mirrored, toSun));
        const float turned4 = turned * turned * turned * turned;
        const float turned32 = turned4 * turned4 * turned4 * turned4 * turned4 * turned4 * turned4 * turned4;
        const float map = uLightCone[0].z;
        const float reach = map > 1.5 ? f.shadow.y : (map > 0.5 ? f.shadow.x : f.clouds);
        glint = uLightColor[0].rgb * (turned32 * turned32 * reach * 1.5 * saturate(depth * 2.0));
    }

    // Foam where it laps the shore: a band at the waterline that comes and
    // goes, broken along its length, and a fainter line of the last wave
    // running in behind it.
    const float along = sin(p.x * 0.9 + p.y * 1.3) + sin(p.x * 2.1 - p.y * 1.7 + t * 0.6);
    const float lap = 0.5 + 0.5 * sin(t * 0.9 + along * 0.8);
    const float band = 0.10 + 0.22 * lap;
    const float edge = saturate(1.0 - depth / band);
    const float wave = saturate(sin(depth * 14.0 + t * 1.6 + along) * 2.0 - 1.2) * saturate(1.0 - depth / 0.9);
    const float foam = saturate(edge * (0.75 + 0.25 * along) + wave * 0.45) * saturate(depth * 40.0);

    // What shows of the water itself, and its colour there: the rest is the
    // bed, already drawn.
    const float shows = 1.0 - bed;
    const float3 water = (body * ((1.0 - mirror) * thick) + sky * mirror + glint) / max(shows, 0.02);
    return float4(lerp(water, f.light * 0.95, foam), max(shows, foam));
}
