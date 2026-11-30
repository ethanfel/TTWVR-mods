// SPDX-License-Identifier: GPL-3.0-only
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include "PhysicalPanel.h"
#include "PhysicalGait.h"
#include "OriginalSettings.h"
#include "TestLane.h"
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>

using lab::check;
namespace {
double seconds() {return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();}
std::uint64_t unixUs() {
    FILETIME ft;GetSystemTimePreciseAsFileTime(&ft);
    ULARGE_INTEGER n;n.LowPart=ft.dwLowDateTime;n.HighPart=ft.dwHighDateTime;
    return (n.QuadPart-116444736000000000ULL)/10;
}
struct Camera {
    SOCKET fd=INVALID_SOCKET;
    walk::Axis axis;
    void open() {
        WSADATA w{};
        if (WSAStartup(MAKEWORD(2,2),&w)) throw std::runtime_error("Winsock startup failed");
        fd=socket(AF_INET,SOCK_DGRAM,IPPROTO_UDP);
        sockaddr_in addr{};addr.sin_family=AF_INET;addr.sin_addr.s_addr=htonl(INADDR_LOOPBACK);addr.sin_port=htons(37946);
        BOOL exclusive=TRUE;u_long nonblocking=1;
        if (fd==INVALID_SOCKET || setsockopt(fd,SOL_SOCKET,SO_EXCLUSIVEADDRUSE,reinterpret_cast<char*>(&exclusive),sizeof(exclusive)) ||
            bind(fd,reinterpret_cast<sockaddr*>(&addr),sizeof(addr)) || ioctlsocket(fd,FIONBIO,&nonblocking))
            throw std::runtime_error("Camera test port 37946 is unavailable");
    }
    void read(std::uint64_t now) {
        if (fd==INVALID_SOCKET) return;
        char packet[64];
        for (int i=0;i<64;++i) {
            int n=recv(fd,packet,sizeof(packet),0);
            if (n==SOCKET_ERROR) break;
            axis.packet(packet,n,unixUs(),now);
        }
    }
    ~Camera() {if (fd!=INVALID_SOCKET) {closesocket(fd);WSACleanup();}}
};
struct Runtime {
    XrInstance instance=XR_NULL_HANDLE;
    XrSystemId system=XR_NULL_SYSTEM_ID;
    XrSession session=XR_NULL_HANDLE;
    XrSpace local=XR_NULL_HANDLE, view=XR_NULL_HANDLE;
    lab::ComPtr<ID3D11Device> device;
    lab::ComPtr<ID3D11DeviceContext> context;
    XrActionSet actions=XR_NULL_HANDLE;
    XrAction direction=XR_NULL_HANDLE;
    XrPath path(const char* name) {
        XrPath id=XR_NULL_PATH;
        check(xrStringToPath(instance,name,&id),"resolve controller path");
        return id;
    }
    void bindDirection() {
        XrActionSetCreateInfo set{XR_TYPE_ACTION_SET_CREATE_INFO};
        std::strcpy(set.actionSetName,"walking");
        std::strcpy(set.localizedActionSetName,"Walking");
        check(xrCreateActionSet(instance,&set,&actions),"create walking action set");
        XrActionCreateInfo a{XR_TYPE_ACTION_CREATE_INFO};
        std::strcpy(a.actionName,"direction");
        std::strcpy(a.localizedActionName,"Travel direction");
        a.actionType=XR_ACTION_TYPE_VECTOR2F_INPUT;
        check(xrCreateAction(actions,&a,&direction),"create direction action");
        XrActionSuggestedBinding stick{direction,path("/user/hand/left/input/thumbstick")};
        for (const char* profile : {"/interaction_profiles/oculus/touch_controller",
                                    "/interaction_profiles/microsoft/motion_controller",
                                    "/interaction_profiles/valve/index_controller"}) {
            XrInteractionProfileSuggestedBinding binding{XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING};
            binding.interactionProfile=path(profile);
            binding.countSuggestedBindings=1;binding.suggestedBindings=&stick;
            const auto result=xrSuggestInteractionProfileBindings(instance,&binding);
            if (result!=XR_ERROR_PATH_UNSUPPORTED) check(result,"bind left thumbstick");
        }
        XrSessionActionSetsAttachInfo attach{XR_TYPE_SESSION_ACTION_SETS_ATTACH_INFO};
        attach.countActionSets=1;attach.actionSets=&actions;
        check(xrAttachSessionActionSets(session,&attach),"attach walking actions");
    }
    XrVector2f readDirection() {
        XrActiveActionSet active{actions,XR_NULL_PATH};
        XrActionsSyncInfo sync{XR_TYPE_ACTIONS_SYNC_INFO};
        sync.countActiveActionSets=1;sync.activeActionSets=&active;
        const auto r=xrSyncActions(session,&sync);
        if (r==XR_SESSION_NOT_FOCUSED) return {};
        check(r,"sync left thumbstick");
        XrActionStateGetInfo input{XR_TYPE_ACTION_STATE_GET_INFO};input.action=direction;
        XrActionStateVector2f value{XR_TYPE_ACTION_STATE_VECTOR2F};
        check(xrGetActionStateVector2f(session,&input,&value),"read left thumbstick");
        return value.isActive ? value.currentState : XrVector2f{};
    }
    void connect() {
        const char* ext=XR_KHR_D3D11_ENABLE_EXTENSION_NAME;
        XrInstanceCreateInfo ci{XR_TYPE_INSTANCE_CREATE_INFO};
        std::strcpy(ci.applicationInfo.applicationName,"Webcam Walk - Physical test");
        ci.applicationInfo.apiVersion=XR_MAKE_VERSION(1,0,0);
        ci.enabledExtensionCount=1;ci.enabledExtensionNames=&ext;
        check(xrCreateInstance(&ci,&instance),"create OpenXR instance");
        XrSystemGetInfo si{XR_TYPE_SYSTEM_GET_INFO};si.formFactor=XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY;
        check(xrGetSystem(instance,&si,&system),"connect the headset to the active OpenXR runtime");
        XrInstanceProperties props{XR_TYPE_INSTANCE_PROPERTIES};
        check(xrGetInstanceProperties(instance,&props),"read runtime");std::cout<<"Runtime: "<<props.runtimeName<<std::endl;
    }
    XrSpace space(XrReferenceSpaceType type) {
        XrReferenceSpaceCreateInfo ci{XR_TYPE_REFERENCE_SPACE_CREATE_INFO};ci.referenceSpaceType=type;
        ci.poseInReferenceSpace.orientation.w=1;XrSpace s=XR_NULL_HANDLE;
        check(xrCreateReferenceSpace(session,&ci,&s),"create tracking space");return s;
    }
    void start() {
        PFN_xrGetD3D11GraphicsRequirementsKHR requirements=nullptr;
        check(xrGetInstanceProcAddr(instance,"xrGetD3D11GraphicsRequirementsKHR",reinterpret_cast<PFN_xrVoidFunction*>(&requirements)),"query D3D11");
        XrGraphicsRequirementsD3D11KHR req{XR_TYPE_GRAPHICS_REQUIREMENTS_D3D11_KHR};
        check(requirements(instance,system,&req),"D3D11 requirements");
        lab::ComPtr<IDXGIFactory1> factory;lab::gpu(CreateDXGIFactory1(IID_PPV_ARGS(&factory)),"DXGI factory");
        lab::ComPtr<IDXGIAdapter1> adapter;
        for (UINT i=0;;++i) {
            auto hr=factory->EnumAdapters1(i,adapter.ReleaseAndGetAddressOf());
            if (hr==DXGI_ERROR_NOT_FOUND) throw std::runtime_error("Headset GPU not found");
            lab::gpu(hr,"enumerate GPU");DXGI_ADAPTER_DESC1 desc{};lab::gpu(adapter->GetDesc1(&desc),"GPU details");
            if (std::memcmp(&req.adapterLuid,&desc.AdapterLuid,sizeof(LUID))==0) break;
        }
        D3D_FEATURE_LEVEL level{};
        lab::gpu(D3D11CreateDevice(adapter.Get(),D3D_DRIVER_TYPE_UNKNOWN,nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                                  nullptr,0,D3D11_SDK_VERSION,&device,&level,&context),"create headset graphics device");
        if (level<req.minFeatureLevel) throw std::runtime_error("Headset GPU feature level too low");
        XrGraphicsBindingD3D11KHR binding{XR_TYPE_GRAPHICS_BINDING_D3D11_KHR};binding.device=device.Get();
        XrSessionCreateInfo ci{XR_TYPE_SESSION_CREATE_INFO};ci.next=&binding;ci.systemId=system;
        check(xrCreateSession(instance,&ci,&session),"start headset test session");
        local=space(XR_REFERENCE_SPACE_TYPE_LOCAL);view=space(XR_REFERENCE_SPACE_TYPE_VIEW);
    }
    ~Runtime() {
        if (view) xrDestroySpace(view);
        if (local) xrDestroySpace(local);
        if (session) xrDestroySession(session);
        if (actions) xrDestroyActionSet(actions);
        if (instance) xrDestroyInstance(instance);
    }
};

int test(bool both,bool directed,bool probe,double limit,const std::string& stopFile) {
    Runtime xr;xr.connect();if (probe) return 0;
    Camera cam;if (both) cam.open();
    xr.start();
    if (directed) xr.bindDirection();
    lab::Panel panel;panel.open(xr.session);
    const char* name=directed ? "Original" : both ? "Combined" : "Physical";
    walk::OriginalWalking original;
    const auto options=directed ? walk::readOriginalOptions() : walk::OriginalOptions{};
    std::filesystem::create_directories("recordings/physical");
    auto path="recordings/physical/walk-"+std::to_string(unixUs())+".csv";
    std::ofstream log(path);if (!log) throw std::runtime_error("Could not open the physical test log");
    log<<"tick_ms,time_s,head_y,neck_y,tracked,eligible,head_hz,head_axis,camera_axis,camera_evidence,camera_lease,combined_axis,output,distance_m,mode,segment,heading_valid,heading_deg,east_m,north_m,gait_build,stick_x,stick_y,move_x,move_y,sprint_requested,sprint_fraction\n"<<std::flush;
    std::cout<<"Physical gait build "<<walk::PhysicalGait::build<<", mode "<<name<<"\nTrace: "<<path<<"\nPress Esc on the PC to finish."<<std::endl;
    XrSessionState state=XR_SESSION_STATE_UNKNOWN;
    bool running=false,done=false,hasImage=false,exiting=false;
    double start=seconds(),lastDraw=-1,lastFrame=-1,originX=0,originY=0,originZ=0,nextFlush=start+1;
    XrTime recenterAt=0;
    lab::TestLane lane;
    walk::PhysicalGait gait;walk::CombinedGait fusion;
    while (!done) {
        XrEventDataBuffer ev{XR_TYPE_EVENT_DATA_BUFFER};XrResult er;
        while ((er=xrPollEvent(xr.instance,&ev))==XR_SUCCESS) {
            if (ev.type==XR_TYPE_EVENT_DATA_INSTANCE_LOSS_PENDING) done=true;
            if (ev.type==XR_TYPE_EVENT_DATA_REFERENCE_SPACE_CHANGE_PENDING) {
                const auto& change=reinterpret_cast<const XrEventDataReferenceSpaceChangePending&>(ev);
                if (change.referenceSpaceType==XR_REFERENCE_SPACE_TYPE_LOCAL) recenterAt=change.changeTime;
            }
            if (ev.type==XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED) {
                state=reinterpret_cast<const XrEventDataSessionStateChanged&>(ev).state;
                if (state==XR_SESSION_STATE_READY) {
                    XrSessionBeginInfo begin{XR_TYPE_SESSION_BEGIN_INFO};
                    begin.primaryViewConfigurationType=XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
                    check(xrBeginSession(xr.session,&begin),"begin session");running=true;
                } else if (state==XR_SESSION_STATE_STOPPING) {
                    check(xrEndSession(xr.session),"end session");running=false;done=true;
                } else if (state==XR_SESSION_STATE_EXITING || state==XR_SESSION_STATE_LOSS_PENDING) done=true;
            }
            ev={XR_TYPE_EVENT_DATA_BUFFER};
        }
        check(er,"poll headset events");
        if (done) break;
        if (!exiting && ((GetAsyncKeyState(VK_ESCAPE)&0x8000) || (limit>0 && seconds()-start>=limit) ||
                         (!stopFile.empty() && std::filesystem::exists(stopFile)))) {
            exiting=true;
            if (running) check(xrRequestExitSession(xr.session),"request exit");
            else break;
            limit=0;
        }
        if (!running) {Sleep(8);continue;}
        XrFrameWaitInfo wi{XR_TYPE_FRAME_WAIT_INFO};XrFrameState frame{XR_TYPE_FRAME_STATE};
        check(xrWaitFrame(xr.session,&wi,&frame),"wait frame");XrFrameBeginInfo bi{XR_TYPE_FRAME_BEGIN_INFO};
        check(xrBeginFrame(xr.session,&bi),"begin frame");
        XrSpaceLocation loc{XR_TYPE_SPACE_LOCATION};check(xrLocateSpace(xr.view,xr.local,frame.predictedDisplayTime,&loc),"locate headset");
        constexpr XrSpaceLocationFlags flags=XR_SPACE_LOCATION_POSITION_VALID_BIT|XR_SPACE_LOCATION_POSITION_TRACKED_BIT|XR_SPACE_LOCATION_ORIENTATION_VALID_BIT;
        const bool tracked=(loc.locationFlags&flags)==flags, eligible=tracked && state==XR_SESSION_STATE_FOCUSED;
        if (recenterAt && frame.predictedDisplayTime>=recenterAt) {
            lane.placed=false;gait={};fusion={};original={};lastFrame=-1;recenterAt=0;
        }
        const double t=frame.predictedDisplayTime*1.e-9;
        auto& p=loc.pose.position;auto& q=loc.pose.orientation;
        const float quat[]{q.x,q.y,q.z,q.w};
        double height=tracked ? walk::neckHeight(p.y,quat) : 0.;
        const auto stick=directed && state==XR_SESSION_STATE_FOCUSED ? xr.readDirection() : XrVector2f{};
        const auto step=directed ? original.sample(t,p.y,stick.x,stick.y,eligible,options) : walk::DirectedStep{};
        double head=directed ? step.intensity : gait.sample(t,height,eligible);
        const auto tick=GetTickCount64();cam.read(tick);cam.axis.apply(0,0,eligible,tick);
        bool lease=eligible && !cam.axis.needsNeutral && tick<cam.axis.until;
        float camera=lease ? cam.axis.value : 0.f;
        float combined=directed ? 0.f : fusion.sample(t,cam.axis,head,eligible,tick);
        const walk::MovementStick move=directed ? step.stick : walk::MovementStick{0.f,both ? combined : static_cast<float>(head)};
        const float output=std::hypot(move.x,move.y);
        const double metresPerSecond=1.8*walk::sprintTuning(true,step.sprintFraction,false).multiplier;
        const bool wasPlaced=lane.placed;
        const bool headingValid=tracked && (wasPlaced || eligible) && lane.face(quat);
        if (!wasPlaced && lane.placed) {originX=p.x;originY=p.y-1.6;originZ=p.z;}
        if (eligible && lastFrame>=0) lane.advance(move.y*metresPerSecond,t-lastFrame,move.x*metresPerSecond);
        lastFrame=eligible ? t : -1;
        const double headingDegrees=lane.heading*180/lab::TestLane::pi;
        log<<tick<<','<<std::fixed<<std::setprecision(6)<<t<<','<<p.y<<','<<height<<','<<tracked<<','<<eligible<<','<<gait.rate<<','<<head<<','<<camera<<','<<int(cam.axis.evidence)<<','<<lease<<','<<combined<<','<<output<<','<<lane.distance<<','<<(directed ? "original" : both ? "combined" : "physical")<<','<<lane.segment<<','<<headingValid<<','<<headingDegrees<<','<<lane.east<<','<<lane.north<<','<<walk::PhysicalGait::build<<','<<stick.x<<','<<stick.y<<','<<move.x<<','<<move.y<<','<<step.sprint<<','<<step.sprintFraction<<'\n';
        if (seconds()>=nextFlush) {log.flush();nextFlush=seconds()+1;}
        XrCompositionLayerQuad hud{XR_TYPE_COMPOSITION_LAYER_QUAD}, floor{XR_TYPE_COMPOSITION_LAYER_QUAD};
        std::array<XrCompositionLayerQuad,4> markers{};
        std::array<const XrCompositionLayerBaseHeader*,6> layers{};unsigned count=0;
        if (frame.shouldRender) {
            if (!hasImage || t-lastDraw>=.08) {
                const char* status=!eligible ? "Waiting for focused headset tracking" :
                    directed ? "March and point the left stick. Center it to stop." :
                    both && !lease ? "Waiting for armed RTMW3D" : !gait.prepared ? "Stand still briefly" : "March to move. Plant your feet to stop.";
                panel.draw(xr.context.Get(),directed ? "Original (stick-directed)" : both ? "Combined walking" : "Physical walking",head,camera,output,lane.distance,headingDegrees,status);
                hasImage=true;lastDraw=t;
            }
            if (lane.placed) {
                const double yaw=-lane.startYaw;
                const float sy=std::sin(yaw*.5),cy=std::cos(yaw*.5),h=.70710678f;
                const double east=std::remainder(lane.east,.75),north=std::remainder(lane.north,.75);
                floor.space=xr.local;floor.eyeVisibility=XR_EYE_VISIBILITY_BOTH;floor.size={6,6};
                floor.pose.orientation={-cy*h,sy*h,sy*h,cy*h};
                floor.pose.position={float(originX-std::cos(yaw)*east+std::sin(yaw)*north),float(originY),
                                     float(originZ+std::sin(yaw)*east+std::cos(yaw)*north)};
                floor.subImage={panel.chain,{{0,panel.panelH},{panel.width,panel.floorH}},0};
                layers[count++]=reinterpret_cast<const XrCompositionLayerBaseHeader*>(&floor);

                // Room-fixed compass signs sit below the head-locked meters.
                for (int i=0;i<4;++i) {
                    const double angle=lane.startYaw+i*lab::TestLane::pi/2;
                    auto& m=markers[i];m.type=XR_TYPE_COMPOSITION_LAYER_QUAD;
                    m.space=xr.local;m.eyeVisibility=XR_EYE_VISIBILITY_BOTH;m.size={1.0f,.4f};
                    m.pose.orientation={0,float(-std::sin(angle/2)),0,float(std::cos(angle/2))};
                    m.pose.position={float(originX+3*std::sin(angle)),float(originY+.95),float(originZ-3*std::cos(angle))};
                    m.subImage={panel.chain,{{i*panel.width/4,panel.markerY},{panel.width/4,panel.markerH}},0};
                    layers[count++]=reinterpret_cast<const XrCompositionLayerBaseHeader*>(&m);
                }
            }
            hud.space=xr.view;hud.eyeVisibility=XR_EYE_VISIBILITY_BOTH;hud.pose.orientation.w=1;
            hud.pose.position={0,.12f,-1.7f};hud.size={1.03f,.515f};
            hud.subImage={panel.chain,{{0,0},{panel.width,panel.panelH}},0};
            layers[count++]=reinterpret_cast<const XrCompositionLayerBaseHeader*>(&hud);
        }
        XrFrameEndInfo end{XR_TYPE_FRAME_END_INFO};end.displayTime=frame.predictedDisplayTime;
        end.environmentBlendMode=XR_ENVIRONMENT_BLEND_MODE_OPAQUE;end.layerCount=count;end.layers=layers.data();
        check(xrEndFrame(xr.session,&end),"submit test lane");
    }
    std::cout<<"Test lane: "<<lane.distance<<" m, trace "<<path<<std::endl;
    return 0;
}
}
int main(int argc,char** argv) {
    bool both=false,directed=false,physical=false,probe=false;double limit=0;std::string stopFile;
    try {
        for (int i=1;i<argc;++i) {
            std::string arg=argv[i];
            if (arg=="--combined") both=true;
            else if (arg=="--original") directed=true;
            else if (arg=="--physical") physical=true;
            else if (arg=="--probe") probe=true;
            else if (arg=="--stop-file" && i+1<argc) stopFile=argv[++i];
            else if (arg=="--seconds" && i+1<argc) limit=std::stod(argv[++i]);
            else throw std::runtime_error("Options: --original, --physical or --combined, --probe, --seconds N");
        }
        if (int(both)+int(directed)+int(physical)>1) throw std::runtime_error("Choose one walking mode.");
        return test(both,!both && !physical,probe,limit,stopFile);
    } catch(const std::exception& e) { std::cerr<<"Physical Walking Test: "<<e.what()<<std::endl;return 1; }
}
