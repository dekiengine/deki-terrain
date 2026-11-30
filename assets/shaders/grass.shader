// The grass of the Grass component (deki-terrain): it sways the blades.
//
// What the Grass gives it:
//
//   uParams.x  how far the wind bends a blade's tip, in metres
//
// A blade's root has a normal a unit long and its tip one twice as long (the
// shading model makes both a unit long again): how much of the wind a corner
// takes. Gusts cross the field as two waves at an angle to each other, so no
// row of blades moves alike.
float3 Displace(float3 position, float3 normal)
{
    const float tip = length(normal) - 1.0;
    const float gust = sin(position.x * 0.31 + position.z * 0.17 + uTime * 1.3) +
                       0.6 * sin(position.x * 0.83 - position.z * 0.59 + uTime * 2.1);
    const float bend = tip * uParams.x * gust;
    return position + float3(bend, 0.0, bend * 0.6);
}
