// Blood follows bind-space skin weights, so a stain travels with the same patch of armor.
export function bodyRegion(name) {
    if (name === "Head") return "head";
    if (name === "Pelvis" || name === "Spine2") return "torso";
    const match = /^([LR]) (UpperArm|Forearm|Hand|Thigh|Calf|Foot)$/.exec(name);
    if (!match) return null;
    const arm = ["UpperArm", "Forearm", "Hand"].includes(match[2]);
    return (match[1] === "L" ? "left" : "right") + (arm ? "Arm" : "Leg");
}

export function bloodMaterial(material, part, uniform) {
    if (part.role === "weapon" || part.hair || /(?:^|[\\/])(weapons|eyes|mouth)(?:[\\/]|$)/i.test(part.tex)) return;
    material.onBeforeCompile = shader => {
        shader.uniforms.limbDamage = uniform;
        shader.vertexShader = `uniform float limbDamage[${uniform.value.length}];
varying float wound;
varying vec3 restPoint;
` + shader.vertexShader.replace("#include <begin_vertex>", `#include <begin_vertex>
restPoint = position;
wound = dot(skinWeight, vec4(limbDamage[int(skinIndex.x)], limbDamage[int(skinIndex.y)],
                             limbDamage[int(skinIndex.z)], limbDamage[int(skinIndex.w)]));`);
        shader.fragmentShader = `varying float wound;
varying vec3 restPoint;
float stainHash(vec3 p) {
    p = fract(p * vec3(.1031,.1030,.0973));
    p += dot(p,p.yxz+33.33);
    return fract((p.x+p.y)*p.z);
}
float stainNoise(vec3 p) {
    vec3 base=floor(p), f=fract(p);
    f=f*f*(3.0-2.0*f);
    return mix(mix(mix(stainHash(base),stainHash(base+vec3(1,0,0)),f.x),
                   mix(stainHash(base+vec3(0,1,0)),stainHash(base+vec3(1,1,0)),f.x),f.y),
               mix(mix(stainHash(base+vec3(0,0,1)),stainHash(base+vec3(1,0,1)),f.x),
                   mix(stainHash(base+vec3(0,1,1)),stainHash(base+vec3(1)),f.x),f.y),f.z);
}
` + shader.fragmentShader.replace("#include <map_fragment>", `#include <map_fragment>
if (wound > 0.001) {
    vec3 p = restPoint*vec3(.14,.10,.15);
    float pattern = .65*stainNoise(p) + .23*stainNoise(p*3.1) + .12*stainNoise(p*10.3);
    float mask = smoothstep(.73-.28*wound,.80-.28*wound,pattern)*smoothstep(.0,.28,wound);
    vec3 fabric = diffuseColor.rgb;
    vec3 stain = vec3(.095,.006,.003) * (.50+dot(fabric,vec3(.3,.55,.15))) + fabric*.16;
    diffuseColor.rgb = mix(fabric,stain,mask*.92);
}`);
    };
}
