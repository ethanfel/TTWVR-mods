import * as T from "/three.module.min.js";
import {bodyRegion, bloodMaterial} from "/injuries.js";

const tripCounter = document.getElementById("trip");
async function refreshTrip() {
    try {
        const response = await fetch("/trip", {cache:"no-store", signal:AbortSignal.timeout(2000)});
        const metres = response.ok ? await response.json() : null;
        tripCounter.hidden = !Number.isFinite(metres);
        if (!tripCounter.hidden) tripCounter.textContent = (metres / 1000).toFixed(3) + " km";
    } catch {
        tripCounter.hidden = true;
    } finally {
        setTimeout(refreshTrip, 1000);
    }
}
refreshTrip();

const canvas = document.querySelector("canvas");
const renderer = new T.WebGLRenderer({canvas, alpha:true, antialias:true, powerPreference:"low-power"});
renderer.setClearColor(0,0);
renderer.setPixelRatio(Math.min(devicePixelRatio,1.5));
const scene = new T.Scene();
const camera = new T.OrthographicCamera(-65,65,75,-75,.1,600);
camera.position.set(0,65,250);
camera.lookAt(0,65,0);
scene.add(new T.HemisphereLight(0xfff3dd,0xa3aeb4,1.85));
const key = new T.DirectionalLight(0xffedd2,2);
key.position.set(-90,155,140); scene.add(key);
const rim = new T.DirectionalLight(0xa4d3ff,1.0);
rim.position.set(70,110,-65); scene.add(rim);
const model = new T.Group(); scene.add(model);
const initial = await (await fetch("/wanderer.json")).json();
const bones = new Map();
const boneList = initial.bones.map(({name,at}) => {
    const bone = new T.Bone();
    bone.name=name; bone.position.fromArray(at); bones.set(name,bone);
    return bone;
});
for (const {name,parent,at} of initial.bones) {
    const bone=bones.get(name);
    if (parent) {
        const origin=initial.bones.find(item=>item.name===parent).at;
        bone.position.set(at[0]-origin[0],at[1]-origin[1],at[2]-origin[2]);
        bones.get(parent).add(bone);
    } else model.add(bone);
}
model.updateMatrixWorld(true);
const skeleton=new T.Skeleton(boneList);
const bindMatrix=new T.Matrix4();
const regions=boneList.map(bone=>bodyRegion(bone.name));
const blood={value:new Float32Array(boneList.length)};
let body=null;
async function pollBody() {
    try {
        const r=await fetch("/body",{cache:"no-store",signal:AbortSignal.timeout(1500)});
        body=r.ok ? await r.json() : null;
    } catch { body=null; }
    setTimeout(pollBody,400);
}
pollBody();
async function outfitMeshes(pack) {
    const group=new T.Group();
    const textures=new Map();
    await Promise.all(Object.entries(pack.textures).map(async ([name,data])=>{
        const texture=await new T.TextureLoader().loadAsync(data);
        texture.colorSpace=T.SRGBColorSpace; texture.flipY=false;
        texture.anisotropy=Math.min(4,renderer.capabilities.getMaxAnisotropy());
        textures.set(name,texture);
    }));
    for (const part of pack.parts) {
        const geometry=new T.BufferGeometry();
        geometry.setAttribute("position",new T.Float32BufferAttribute(part.pos,3));
        geometry.setAttribute("uv",new T.Float32BufferAttribute(part.uv,2));
        geometry.setAttribute("skinIndex",new T.Uint16BufferAttribute(part.joints,4));
        geometry.setAttribute("skinWeight",new T.Float32BufferAttribute(part.weights,4));
        geometry.setIndex(part.indices); geometry.computeVertexNormals();
        const material=new T.MeshStandardMaterial({map:textures.get(part.tex),roughness:.92,
            alphaTest:part.hair?.32:0, color:part.tint ?? (part.hair?0x624733:0xffffff), side:T.DoubleSide});
        bloodMaterial(material,part,blood);
        const mesh=new T.SkinnedMesh(geometry,material);
        mesh.name=part.name; mesh.bind(skeleton, bindMatrix); mesh.frustumCulled=false;
        group.add(mesh);
    }
    return {group,textures};
}
let visibleOutfit=null;
let outfitVersion="";
let outfitNeedsRender=false;
async function refreshOutfit() {
    try {
        const status=await fetch("/outfit-version",{cache:"no-store",signal:AbortSignal.timeout(3000)});
        if (!status.ok) return;
        const version=await status.text();
        if (version && version!==outfitVersion) {
            const response=await fetch("/outfit.json",{cache:"no-store",signal:AbortSignal.timeout(8000)});
            if (!response.ok) return;
            const pack=await response.json();
            if (!pack.parts?.length) return;
            const next=await outfitMeshes(pack);
            model.add(next.group);
            if (visibleOutfit) {
                model.remove(visibleOutfit.group);
                for (const mesh of visibleOutfit.group.children) {
                    mesh.geometry.dispose(); mesh.material.dispose();
                }
                for (const tex of visibleOutfit.textures.values()) tex.dispose();
            }
            visibleOutfit=next;
            outfitVersion=version;
            outfitNeedsRender=true;
        }
    } catch (error) { console.warn("Avatar outfit update:",error.message); }
}
await refreshOutfit();
if (!visibleOutfit) {
    visibleOutfit=await outfitMeshes(initial);
    model.add(visibleOutfit.group);
}
async function pollOutfit() {
    await refreshOutfit();
    setTimeout(pollOutfit,1000);
}
setTimeout(pollOutfit,1000);
initial.parts.length=0; initial.textures={};
const chains = [
    ["L UpperArm","L Forearm",[.19,-.97,.12]],["L Forearm","L Hand",[.07,-.96,.27]],
    ["R UpperArm","R Forearm",[-.19,-.97,.12]],["R Forearm","R Hand",[-.07,-.96,.27]],
    ["L Thigh","L Calf",[.07,-.99,.05]],["L Calf","L Foot",[.015,-.99,-.05]],
    ["R Thigh","R Calf",[-.07,-.99,.05]],["R Calf","R Foot",[-.015,-.99,-.05]]
].map(([name,child,neutral])=>({bone:bones.get(name),rest:bones.get(child).position.clone().normalize(),
                                length:bones.get(child).position.length(), neutral:new T.Vector3(...neutral).normalize(),
                                direction:new T.Vector3(...neutral).normalize(), measured:new T.Vector3(...neutral),
                                lastSeen:-Infinity}));
const destination=new T.Vector3(),parentRotation=new T.Quaternion(),targetRotation=new T.Quaternion();
let latest=null,received=0,trackerSleeping=false;
async function poll(){
    const started=performance.now();
    try {
        const response=await fetch("/pose",{cache:"no-store",signal:AbortSignal.timeout(800)});
        if(!response.ok) throw Error("Pose unavailable");
        const p=await response.json();
        trackerSleeping=p.sleeping===true;
        latest=p.tracked && p.limbs?.length===8?p:null;
        received=started;
    } catch { latest=null; }
    setTimeout(poll,trackerSleeping ? 500 : Math.max(8,33-(performance.now()-started)));
}
poll();
const feet=[bones.get("L Foot"),bones.get("R Foot")];
const ground=feet[0].getWorldPosition(destination).y;
const walk=initial.walk;
const clipDir=new T.Vector3(),nextDir=new T.Vector3(),joint=new T.Vector3();
const headEuler=new T.Euler(), xAxis=new T.Vector3(1,0,0);
let phase=0,walkWeight=0,stepTime=.55;
const limp=[0,0];

// A shoulder can occlude the far arm in profile. Keep the elbow around the
// outside of the jacket and route cross-body reaches in front of its surface.
function clearTorso(chain, side, upper) {
    chain.bone.getWorldPosition(joint);
    model.worldToLocal(joint);
    const length=chain.length;
    const y=joint.y+destination.y*length;
    if (y<60 || y>110) return;
    const x=side*(joint.x+destination.x*length);
    if (upper && x<14 && joint.z+destination.z*length<8) {
        destination.x=side*(14-side*joint.x)/length;
    } else if (!upper && x<13) {
        const front=4+8*(1-T.MathUtils.smoothstep(Math.abs(x),0,13));
        destination.z=Math.max(destination.z,(front-joint.z)/length);
    }
    destination.normalize();
}

let previous=null,width=0,height=0;
function draw(now){
    if (trackerSleeping && !outfitNeedsRender && width===innerWidth && height===innerHeight) {
        setTimeout(()=>requestAnimationFrame(draw),500);
        return;
    }
    const first=previous===null;
    const dt=first?0:Math.max(0,Math.min(.1,(now-previous)/1000));previous=now;
    const p=now-received<400?latest:null;
    const blend=first?1:1-Math.exp(-dt*(p?15:6));
    const step = p?.stride;
    const moving = walk?.length && step && step[0] > .06;
    const weight = moving ? T.MathUtils.smoothstep(step[0],.06,.34) : 0;
    const smoothing = (rate) => 1-Math.exp(-dt*rate);
    const injuryBlend=first?1:smoothing(9);
    for (let i=0;i<regions.length;i++) {
        const damage=1-(body?.[regions[i]]??100)/100;
        blood.value[i]=T.MathUtils.lerp(blood.value[i],damage,injuryBlend);
    }
    for (const [i,region] of ["leftLeg","rightLeg"].entries()) {
        limp[i]=T.MathUtils.lerp(limp[i],body?.[region]===0?1:0,injuryBlend);
    }
    if (moving) {
        stepTime = T.MathUtils.lerp(stepTime,step[1],smoothing(7));
        const hasSwing = step[2] === 0 || step[2] === 1;
        const observed = hasSwing ? .5*step[2] + step[3]/(2*stepTime) : 0;
        if (walkWeight < .015 && hasSwing) phase = observed;
        let rate = 1/(2*stepTime);
        if (hasSwing) {
            const error = T.MathUtils.euclideanModulo(observed-phase+.5,1)-.5;
            rate *= 1+T.MathUtils.clamp(error*2,-.28,.28);
        }
        phase = (phase + dt*rate)%1;
    }
    walkWeight = T.MathUtils.lerp(walkWeight, weight, smoothing(moving?14:18));
    const sample = phase*(walk?.length || 0);
    const a = walk?.[Math.floor(sample)], b = walk?.[(Math.floor(sample)+1)%walk.length];
    const u = sample%1;
    const yaw=T.MathUtils.clamp(p?.torso[0]??0,-.20,.20);
    model.rotation.y=T.MathUtils.lerp(model.rotation.y,yaw,blend);
    const spine=bones.get("Spine2"),head=bones.get("Head");
    spine.rotation.z=T.MathUtils.lerp(spine.rotation.z,p?.torso[1]??0,blend);
    const angles=p?.head??[0,0,0];
    targetRotation.setFromEuler(headEuler.set(angles[1],T.MathUtils.clamp(angles[0],-.28,.28),angles[2],"YXZ"));
    head.quaternion.slerp(targetRotation,blend);

    for(const [i,chain] of chains.entries()){
        const {bone,rest,neutral,direction}=chain;
        const v=p?.limbs[i];
        if(v) { chain.measured.fromArray(v); chain.lastSeen=now; }
        const visible = p && now-chain.lastSeen<160;
        destination.copy(visible?chain.measured:neutral);
        const side = i%4<2 ? 1 : -1;
        if (i>=4) {
            // Keep each boot under its hip when monocular tracking loses depth.
            destination.x = side*T.MathUtils.clamp(side*destination.x,-.045,.55);
        }
        destination.normalize();
        direction.lerp(destination,first?1:smoothing(visible?19:7)).normalize();
        destination.copy(direction);
        if(a && b) {
            clipDir.fromArray(a.limbs[i]).lerp(nextDir.fromArray(b.limbs[i]),u).normalize();
            // Down by the belt the arms join the gait; raised hands stay player-driven.
            const armSwing = visible ? .62*T.MathUtils.smoothstep(-chains[i-i%2].direction.y,.55,.92)*
                T.MathUtils.smoothstep(-chains[i-i%2+1].measured.y,.30,.85) : 1;
            destination.lerp(clipDir,walkWeight*(i<4?armSwing:1)).normalize();
        }
        if(i<4) {
            const hurt=1-(body?.[i<2?"leftArm":"rightArm"]??100)/100;
            const upper=p?.limbs[i-i%2], fore=p?.limbs[i-i%2+1];
            const resting = !p ? 1 : (upper && fore ?
                T.MathUtils.smoothstep(-upper[1],.78,.94)*T.MathUtils.smoothstep(-fore[1],.55,.88) : 0);
            if(hurt>0 && resting>0) {
                destination.x*=1-.40*hurt*resting;
                if(i%2) destination.z+=.40*hurt*resting;
                destination.normalize();
            }
            clearTorso(chain, side, i%2===0);
        } else {
            const guard=limp[i<6?0:1]*walkWeight;
            if(guard>.0001) {
                destination.z=destination.z*(1-.56*guard)+(i%2?-.13:.13)*guard;
                destination.normalize();
            }
        }
        // Smooth the world direction once. Smoothing each parent-relative joint as
        // well adds a second delay to the calf or forearm whenever its parent moves.
        destination.applyQuaternion(model.quaternion);
        bone.parent.getWorldQuaternion(parentRotation);
        destination.applyQuaternion(parentRotation.invert()).normalize();
        bone.quaternion.setFromUnitVectors(rest,destination);
    }
    for(const [i,foot] of feet.entries()){
        const pitch=a && b ? T.MathUtils.lerp(a.feet[i],b.feet[i],u)*walkWeight : 0;
        targetRotation.setFromAxisAngle(xAxis,pitch*(1-.55*limp[i])).premultiply(model.quaternion);
        foot.parent.getWorldQuaternion(parentRotation);
        foot.quaternion.copy(parentRotation.invert().multiply(targetRotation));
    }
    const lowest=Math.min(...feet.map(foot=>foot.getWorldPosition(destination).y))-model.position.y;
    const hipX=a && b ? T.MathUtils.lerp(a.hips[0],b.hips[0],u) : 0;
    const hipY=a && b ? T.MathUtils.lerp(a.hips[1],b.hips[1],u) : 0;
    model.position.x=(hipX+1.5*(limp[1]-limp[0]))*walkWeight;
    model.position.y=T.MathUtils.lerp(ground-lowest,hipY,walkWeight);
    if(width!==innerWidth || height!==innerHeight){
        width=innerWidth;height=innerHeight;
        renderer.setSize(width,height,false);
        const half=Math.max(73,62*height/Math.max(1,width));
        camera.top=half;camera.bottom=-half;camera.left=-half*width/height;camera.right=-camera.left;
        camera.updateProjectionMatrix();
    }
    renderer.render(scene,camera);
    outfitNeedsRender=false;
    requestAnimationFrame(draw);
}
requestAnimationFrame(draw);
