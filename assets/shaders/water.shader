// The water of the Water component (deki-terrain): a level sheet that
// mirrors the sky, shows its own colour looking down, ripples and glints.
//
// What the Water gives it:
//
//   uParams.x  how rough the surface is, 0 to 1
//   uParams.y  how long a ripple is, in metres
//   uColor     the water's own colour
//
// The sky it mirrors is the scene's: the ambient light's colour overhead and
// the haze's colour at the horizon (a Sky gives both). Its own colour is lit
// by the shading model's light, so it takes shadows and the clouds' shade.

float4 Shade(Fragment f)
{
    const float3 toEye = normalize(uEye - f.position);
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

    // How much it mirrors: nearly all at a grazing angle (Fresnel).
    const float facing = saturate(dot(n, toEye));
    const float away = 1.0 - facing;
    const float away2 = away * away;
    // Never all of it: far water keeps some of its own colour, as a lake
    // does with hills mirrored in it.
    const float mirror = min(0.03 + 0.97 * away2 * away2 * away, 0.72);

    // The sky where the mirrored line of sight goes: the horizon's colour
    // low down, the sky's light overhead.
    const float3 mirrored = reflect(-toEye, n);
    const float3 overhead = uAmbient * 1.5;
    const float3 horizon = uHaze.a > 0.0 ? uHaze.rgb : overhead;
    const float3 sky = lerp(horizon * 0.85, overhead, saturate(mirrored.y * 1.6));

    // Its own colour, lit as the ground is; the sun's glint where the
    // ripples turn its light to the eye.
    float3 colour = lerp(uColor.rgb * f.light, sky, mirror);
    if (uLightCount > 0 && uLightPosition[0].w < 0.5)
    {
        const float3 toSun = -uLightDirection[0].xyz;
        const float glint = saturate(dot(mirrored, toSun));
        const float glint4 = glint * glint * glint * glint;
        const float glint32 = glint4 * glint4 * glint4 * glint4 * glint4 * glint4 * glint4 * glint4;
        const float map = uLightCone[0].z;
        const float reach = map > 1.5 ? f.shadow.y : (map > 0.5 ? f.shadow.x : f.clouds);
        colour += uLightColor[0].rgb * (glint32 * glint32 * reach * 1.5);
    }
    return float4(colour, 1.0);
}
