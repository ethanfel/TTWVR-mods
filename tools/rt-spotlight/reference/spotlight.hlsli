// SPDX-License-Identifier: GPL-3.0-only
#ifndef FIELD_LIGHTS_SPOTLIGHT_HLSLI
#define FIELD_LIGHTS_SPOTLIGHT_HLSLI

// axis is the unit beam direction in the renderer's world space.
// Supply cosines of half angles, with cosInner >= cosOuter.
// Call for spotlights only. Shading and shadow visibility stay with the caller.
float SpotlightWeight(float3 lightToSurface, float3 axis, float cosInner, float cosOuter)
{
    float lengthSquared = dot(lightToSurface, lightToSurface);
    if (lengthSquared <= 0.0)
        return 0.0;

    float cosTheta = dot(lightToSurface * rsqrt(lengthSquared), axis);
    if (cosInner <= cosOuter)
        return step(cosOuter, cosTheta);

    return smoothstep(cosOuter, cosInner, cosTheta);
}

#endif
