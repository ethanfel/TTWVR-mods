# Renderer integration

In TTWVR 1.1.8 the lamp dump lists both scene nodes under the same reference. The green `NiPointLight` also has a submitted `L` row. The red `NiSpotLight` has none. Compare each node pointer in the `P` table with the source pointer in the `L` table. Pointer values change on each run. [Standalone probe rows](evidence/standalone-1.1.8.tsv)

## Proposed change

1. In the game-side light collector, recognize a switched-on `NiSpotLight`. Read the updated world position and beam axis after the parent’s transform has been applied. Preserve its color, intensity and range. The JIP layout exposes `direction`, `innerSpotAngle`, `outerSpotAngle` and `spotExponent`. Verify the axis sign and angle units with the rotating fixture. [Runtime field definitions](https://github.com/jazzisparis/JIP-LN-NVSE/blob/5a30ac4356ea0e93b9ff357b5031b1e420240a4d/internal/netimmerse.h#L2142)
2. Carry a spot type, unit world-space axis and the cosines of the inner and outer half angles across the game-to-RT boundary. Update the producer and consumer together, using the same coordinate conversion as lamp positions. Use the lens position as the light origin. Where the renderer selects lights for a surface, its existing radius test gives a conservative bound for the cone.
3. In the RT lighting pass, take the dot product of the beam axis and the normalized vector from the lens to the shading point. Weight is one inside the inner cone and zero outside the outer cone. Interpolate smoothly in between. Apply this weight to this lamp’s contribution before accumulation, along with the existing distance attenuation and shadow visibility. Keep point lights on their current path. [Reference HLSL](reference/spotlight.hlsli)
4. Include the lamp type, world axis and cone parameters in `rt lampdump` so the game-side transform and submitted data can be compared while turning the fixture.

## Acceptance in a headset

- The dump includes both fixture nodes as submitted lights. The red lamp produces a bounded patch with a soft edge. The green lamp illuminates in every direction.
- Hold the emitting position fixed and rotate its parent 180°, then back. The red patch leaves the wall and returns. Check the same patch in both eyes while moving the headset. The green light remains independent.
- Sweep the red cone across an open doorway. The frame and the wall beyond receive light at their respective distances. An opaque closed door blocks direct light behind it. Check a regular point light and the Pip-Boy light after the change. The flare uses a point light. If it still disappears when the player steps onto Megaton’s metal sheet, track that separately from the torch cone.

The sample HLSL covers the angular weight. The TTWVR maintainer can integrate it at the point where the renderer evaluates direct lighting. A successful lamp-list check establishes submission. The rotation and occlusion checks establish that the submission behaves as a spotlight.
