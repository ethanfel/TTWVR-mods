// SPDX-License-Identifier: GPL-3.0-only
#define NOMINMAX
#define XR_USE_PLATFORM_WIN32
#define XR_USE_GRAPHICS_API_D3D11
#include "Panel.h"
#include "Practice.h"
#include "BodyHeading.h"
#include "Hover.h"
#include <wrl/client.h>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <iostream>

using Microsoft::WRL::ComPtr;
using namespace reach;
int selfTest();
static constexpr XrPosef identity{{0,0,0,1},{0,0,0}};

struct Runtime {
    XrInstance instance{};
    XrSystemId system{};
    XrSession session{};
    XrSpace room{}, view{}, hands[2]{};
    XrPath handPaths[2]{};
    XrActionSet set{};
    XrAction pose{}, squeeze{}, reviewTrigger{}, feedback{};
    bool reportedHapticError[2]{};
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    XrEnvironmentBlendMode blend{XR_ENVIRONMENT_BLEND_MODE_OPAQUE};

    void connect() {
        XrInstanceCreateInfo ci{XR_TYPE_INSTANCE_CREATE_INFO};
        std::strcpy(ci.applicationInfo.applicationName,"TTWVR Holster Reach");
        ci.applicationInfo.apiVersion=XR_MAKE_VERSION(1,0,0);
        const char* extension=XR_KHR_D3D11_ENABLE_EXTENSION_NAME;
        ci.enabledExtensionCount=1; ci.enabledExtensionNames=&extension;
        XR_CHECK(xrCreateInstance(&ci,&instance));
        XrInstanceProperties props{XR_TYPE_INSTANCE_PROPERTIES};
        XR_CHECK(xrGetInstanceProperties(instance,&props));
        std::cout << "OpenXR runtime: " << props.runtimeName << std::endl;
    }
    void graphics() {
        XrSystemGetInfo info{XR_TYPE_SYSTEM_GET_INFO}; info.formFactor=XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY;
        XrResult found=xrGetSystem(instance,&info,&system);
        if(found==XR_ERROR_FORM_FACTOR_UNAVAILABLE)
            throw std::runtime_error("The OpenXR runtime currently has no headset available.");
        XR_CHECK(found);
        uint32_t count;
        XR_CHECK(xrEnumerateEnvironmentBlendModes(instance,system,XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO,0,&count,nullptr));
        std::vector<XrEnvironmentBlendMode> modes(count);
        XR_CHECK(xrEnumerateEnvironmentBlendModes(instance,system,XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO,count,&count,modes.data()));
        if (std::find(modes.begin(),modes.end(),blend)==modes.end()) blend=modes.at(0);
        PFN_xrGetD3D11GraphicsRequirementsKHR required{};
        XR_CHECK(xrGetInstanceProcAddr(instance,"xrGetD3D11GraphicsRequirementsKHR",reinterpret_cast<PFN_xrVoidFunction*>(&required)));
        XrGraphicsRequirementsD3D11KHR req{XR_TYPE_GRAPHICS_REQUIREMENTS_D3D11_KHR};
        XR_CHECK(required(instance,system,&req));
        ComPtr<IDXGIFactory1> factory;
        if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(factory.GetAddressOf())))) throw std::runtime_error("DXGI unavailable.");
        ComPtr<IDXGIAdapter1> adapter;
        for (UINT i=0; SUCCEEDED(factory->EnumAdapters1(i,adapter.ReleaseAndGetAddressOf())); ++i) {
            DXGI_ADAPTER_DESC1 desc{};
            if(SUCCEEDED(adapter->GetDesc1(&desc)) && desc.AdapterLuid.HighPart==req.adapterLuid.HighPart &&
                desc.AdapterLuid.LowPart==req.adapterLuid.LowPart) break;
            adapter.Reset();
        }
        if (!adapter) throw std::runtime_error("The VR runtime's graphics adapter could not be found.");
        D3D_FEATURE_LEVEL level{};
        HRESULT hr=D3D11CreateDevice(adapter.Get(),D3D_DRIVER_TYPE_UNKNOWN,nullptr,0,nullptr,0,D3D11_SDK_VERSION,
                                     device.GetAddressOf(),&level,context.GetAddressOf());
        if (FAILED(hr)||level<req.minFeatureLevel) throw std::runtime_error("Could not initialize the headset's D3D11 adapter.");
        XrGraphicsBindingD3D11KHR binding{XR_TYPE_GRAPHICS_BINDING_D3D11_KHR};
        binding.device=device.Get();
        XrSessionCreateInfo ci{XR_TYPE_SESSION_CREATE_INFO}; ci.next=&binding; ci.systemId=system;
        XR_CHECK(xrCreateSession(instance,&ci,&session));
        XrReferenceSpaceCreateInfo space{XR_TYPE_REFERENCE_SPACE_CREATE_INFO}; space.poseInReferenceSpace=identity;
        space.referenceSpaceType=XR_REFERENCE_SPACE_TYPE_LOCAL;
        XR_CHECK(xrCreateReferenceSpace(session,&space,&room));
        space.referenceSpaceType=XR_REFERENCE_SPACE_TYPE_VIEW;
        XR_CHECK(xrCreateReferenceSpace(session,&space,&view));
    }
    XrPath path(const std::string& str) {
        XrPath p; XR_CHECK(xrStringToPath(instance,str.c_str(),&p)); return p;
    }
    XrAction action(const char* name,XrActionType type) {
        XrActionCreateInfo a{XR_TYPE_ACTION_CREATE_INFO};
        std::strcpy(a.actionName,name); std::strcpy(a.localizedActionName,name);
        a.actionType=type; a.countSubactionPaths=2; a.subactionPaths=handPaths;
        XrAction result; XR_CHECK(xrCreateAction(set,&a,&result)); return result;
    }
    void inputs() {
        XrActionSetCreateInfo create{XR_TYPE_ACTION_SET_CREATE_INFO};
        std::strcpy(create.actionSetName,"reaches"); std::strcpy(create.localizedActionSetName,"Holster reaches");
        XR_CHECK(xrCreateActionSet(instance,&create,&set));
        handPaths[0]=path("/user/hand/left"); handPaths[1]=path("/user/hand/right");
        pose=action("hand_pose",XR_ACTION_TYPE_POSE_INPUT); squeeze=action("grip",XR_ACTION_TYPE_FLOAT_INPUT);
        reviewTrigger=action("review_trigger",XR_ACTION_TYPE_FLOAT_INPUT);
        feedback=action("holster_feedback",XR_ACTION_TYPE_VIBRATION_OUTPUT);
        const std::pair<const char*,const char*> profiles[]={
            {"oculus/touch_controller","value"},{"valve/index_controller","value"},
            {"htc/vive_controller","click"},{"microsoft/motion_controller","click"}};
        for (auto [profile,input] : profiles) {
            std::vector<XrActionSuggestedBinding> binds;
            for (auto side : sides) {
                std::string base="/user/hand/"+std::string(side)+"/input/";
                binds.push_back({feedback,path("/user/hand/"+std::string(side)+"/output/haptic")});
                binds.push_back({pose,path(base+"grip/pose")});
                binds.push_back({squeeze,path(base+"squeeze/"+input)});
                binds.push_back({reviewTrigger,path(base+"trigger/value")});
            }
            XrInteractionProfileSuggestedBinding suggest{XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING};
            suggest.interactionProfile=path(std::string("/interaction_profiles/")+profile);
            suggest.countSuggestedBindings=uint32_t(binds.size()); suggest.suggestedBindings=binds.data();
            XrResult result=xrSuggestInteractionProfileBindings(instance,&suggest);
            if (result!=XR_ERROR_PATH_UNSUPPORTED) XR_CHECK(result);
        }
        XrSessionActionSetsAttachInfo attach{XR_TYPE_SESSION_ACTION_SETS_ATTACH_INFO};
        attach.countActionSets=1; attach.actionSets=&set;
        XR_CHECK(xrAttachSessionActionSets(session,&attach));
        for (int h=0;h<2;++h) {
            XrActionSpaceCreateInfo ci{XR_TYPE_ACTION_SPACE_CREATE_INFO};
            ci.action=pose; ci.subactionPath=handPaths[h]; ci.poseInActionSpace=identity;
            XR_CHECK(xrCreateActionSpace(session,&ci,&hands[h]));
        }
    }
    void pulse(int hand) {
        XrHapticActionInfo info{XR_TYPE_HAPTIC_ACTION_INFO};
        info.action=feedback;
        info.subactionPath=handPaths[hand];
        XrHapticVibration tap{XR_TYPE_HAPTIC_VIBRATION};
        tap.duration=45000000; // 45 ms
        tap.amplitude=.6f;
        tap.frequency=XR_FREQUENCY_UNSPECIFIED;
        XrResult result=xrApplyHapticFeedback(session,&info,reinterpret_cast<const XrHapticBaseHeader*>(&tap));
        if (XR_FAILED(result) && !reportedHapticError[hand]) {
            std::cerr << "Holster pulse unavailable on " << sides[hand] << " controller (" << result << ")." << std::endl;
            reportedHapticError[hand]=true;
        }
    }
    ~Runtime() {
        for(auto h:hands) if(h) xrDestroySpace(h);
        if(view) xrDestroySpace(view);
        if(room) xrDestroySpace(room);
        if(session) xrDestroySession(session);
        if(set) xrDestroyActionSet(set);
        if(instance) xrDestroyInstance(instance);
    }
};
static std::string sessionId() {
    SYSTEMTIME t; GetLocalTime(&t);
    char id[64];
    std::snprintf(id,sizeof(id),"%04u%02u%02u-%02u%02u%02u-%03u-%lu",t.wYear,t.wMonth,t.wDay,t.wHour,t.wMinute,t.wSecond,t.wMilliseconds,GetCurrentProcessId());
    return id;
}
static Point point(XrVector3f p) { return {p.x,p.y,p.z}; }
static bool tracked(const XrSpaceLocation& loc,XrSpaceLocationFlags flags) {
    return (loc.locationFlags & flags)==flags;
}

class Exercise {
    Runtime& xr;
    Practice& practice;
    BodyHeading heading;
    bool needFacing=true;
    Grip grips[2], triggers[2];
    Trace traces[2];
    Hover hover[2];
    void clearHand(int h) {
        traces[h].history.clear();
        hover[h]={};
    }
    void clearHands() { clearHand(0); clearHand(1); }
public:
    Exercise(Runtime& r,Practice& p):xr(r),practice(p) {}
    void resetTracking() { practice.interrupt(-1); heading.interrupt(); for(int h=0;h<2;++h) {grips[h]={}; triggers[h]={}; clearHand(h);} }
    void recenter() { resetTracking(); needFacing=true; }
    std::string prompt() const {
        if(needFacing && practice.mode!=Mode::orient)
            return "Tracking space recentered.\nFace forward and squeeze either grip to resume.";
        return practice.prompt();
    }
    void sample(XrTime time) {
        XrActiveActionSet active{xr.set,XR_NULL_PATH};
        XrActionsSyncInfo sync{XR_TYPE_ACTIONS_SYNC_INFO}; sync.countActiveActionSets=1; sync.activeActionSets=&active;
        XrResult synced=xrSyncActions(xr.session,&sync);
        if (synced==XR_SESSION_NOT_FOCUSED) { resetTracking(); return; }
        XR_CHECK(synced);
        XrSpaceLocation head{XR_TYPE_SPACE_LOCATION};
        XR_CHECK(xrLocateSpace(xr.view,xr.room,time,&head));
        if (!tracked(head,XR_SPACE_LOCATION_POSITION_TRACKED_BIT|XR_SPACE_LOCATION_ORIENTATION_TRACKED_BIT)) {
            resetTracking(); return;
        }
        const double now=double(time)*1.e-9;
        const auto q=head.pose.orientation;
        BodyPose body{point(head.pose.position),{},horizontalGaze(-2*(q.x*q.z+q.w*q.y),2*(q.x*q.x+q.y*q.y)-1)};
        std::array<bool,2> edges{}, triggerEdges{}, positions{}, buttons{};
        for(int h=0;h<2;++h) {
            XrActionStateGetInfo get{XR_TYPE_ACTION_STATE_GET_INFO}; get.subactionPath=xr.handPaths[h]; get.action=xr.squeeze;
            XrActionStateFloat button{XR_TYPE_ACTION_STATE_FLOAT}; XR_CHECK(xrGetActionStateFloat(xr.session,&get,&button));
            get.action=xr.reviewTrigger;
            XrActionStateFloat trigger{XR_TYPE_ACTION_STATE_FLOAT}; XR_CHECK(xrGetActionStateFloat(xr.session,&get,&trigger));
            triggerEdges[h]=triggers[h].update(trigger.isActive,trigger.currentState);
            get.action=xr.pose;
            XrActionStatePose state{XR_TYPE_ACTION_STATE_POSE}; XR_CHECK(xrGetActionStatePose(xr.session,&get,&state));
            XrSpaceLocation hand{XR_TYPE_SPACE_LOCATION}; XR_CHECK(xrLocateSpace(xr.hands[h],xr.room,time,&hand));
            positions[h]=state.isActive && tracked(hand,XR_SPACE_LOCATION_POSITION_TRACKED_BIT);
            if(positions[h]) body.hands[h]=point(hand.pose.position);
            buttons[h]=button.isActive;
            edges[h]=grips[h].update(button.isActive,button.currentState);
        }
        if(!needFacing) {
            if(heading.update(body,now)) {
                practice.interrupt(-1);
                clearHands();
            } else if (std::abs(heading.frameCorrection())>1.e-6f) {
                FrameCorrection change(heading.frameCorrection());
                for (auto& trace:traces) trace.adjust(change);
                if (practice.mark) practice.mark->point=change.apply(practice.mark->point);
            }
            for(int h=0;h<2;++h) {
                if(body.hands[h] && buttons[h]) {
                    traces[h].add(now,heading.frame.relative(*body.hands[h],body.head),
                                  heading.radians(),body.gaze,practice.capturing(h)?8.:1.4);
                } else {
                    practice.interrupt(h);
                    clearHand(h);
                }
            }
        }
        for(int h=0;h<2;++h) {
            if (!triggerEdges[h]) continue;
            if (needFacing) {
                if (practice.mode!=Mode::orient || practice.examples.empty() || h!=1 || !heading.align(body,now)) continue;
                needFacing=false;
            }
            if (practice.trigger(h,now)) {
                clearHands();
                return;
            }
        }
        for(int h=0;h<2;++h) {
            bool testing=practice.mode==Mode::test && practice.currentTask().hand==h;
            bool capturing=practice.capturing(h);
            if (needFacing || (!testing && !capturing && practice.mode!=Mode::free)) continue;
            if (!grips[h].armed || (grips[h].down && !edges[h])) {
                if (!capturing) clearHand(h);
                continue;
            }
            if (hover[h].update(practice.examples,h,traces[h],edges[h]) &&
                (!capturing || hover[h].active.slot==practice.currentTask().slot)) xr.pulse(h);
        }
        for(int h=0;h<2;++h) {
            if (!edges[h] || now<practice.acceptAfter) continue;
            if(needFacing) {
                if(!heading.align(body,now)) continue;
                needFacing=false;
                if(practice.mode!=Mode::orient) {practice.acceptAfter=now+.45; break;}
            }
            Mode previous=practice.mode;
            auto trial=practice.index;
            practice.press(h,traces[h],now,positions[h],hover[h].active);
            clearHand(h);
            if (practice.capturing(h)) traces[h].history.push_back(*practice.mark);
            if (practice.mode!=previous || (previous==Mode::test && trial!=practice.index)) clearHand(1-h);
            break;
        }
    }
};
static void run(Runtime& xr,Practice& practice) {
    Panel panel;
    panel.create(xr.session,xr.view);
    Exercise exercise(xr,practice);
    XrSessionState state=XR_SESSION_STATE_UNKNOWN;
    bool running=false, finished=false;
    std::string displayed;
    while (!finished && !practice.exitRequested && !(GetAsyncKeyState(VK_ESCAPE)&0x8000)) {
        XrEventDataBuffer event{XR_TYPE_EVENT_DATA_BUFFER};
        XrResult polled;
        while((polled=xrPollEvent(xr.instance,&event))==XR_SUCCESS) {
            if(event.type==XR_TYPE_EVENT_DATA_INSTANCE_LOSS_PENDING) finished=true;
            if(event.type==XR_TYPE_EVENT_DATA_REFERENCE_SPACE_CHANGE_PENDING) exercise.recenter();
            if(event.type==XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED) {
                state=reinterpret_cast<const XrEventDataSessionStateChanged*>(&event)->state;
                if(state==XR_SESSION_STATE_READY) {
                    XrSessionBeginInfo begin{XR_TYPE_SESSION_BEGIN_INFO}; begin.primaryViewConfigurationType=XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
                    XR_CHECK(xrBeginSession(xr.session,&begin)); running=true;
                } else if(state==XR_SESSION_STATE_STOPPING) {XR_CHECK(xrEndSession(xr.session)); running=false;}
                else if(state==XR_SESSION_STATE_EXITING || state==XR_SESSION_STATE_LOSS_PENDING) finished=true;
                if(state!=XR_SESSION_STATE_FOCUSED) exercise.resetTracking();
            }
            event={XR_TYPE_EVENT_DATA_BUFFER};
        }
        XR_CHECK(polled);
        if(finished) break;
        if(!running) {Sleep(12);continue;}
        XrFrameState frame{XR_TYPE_FRAME_STATE}; XrFrameWaitInfo wait{XR_TYPE_FRAME_WAIT_INFO};
        XR_CHECK(xrWaitFrame(xr.session,&wait,&frame));
        XrFrameBeginInfo begin{XR_TYPE_FRAME_BEGIN_INFO}; XR_CHECK(xrBeginFrame(xr.session,&begin));
        if(state==XR_SESSION_STATE_FOCUSED) exercise.sample(frame.predictedDisplayTime);
        auto message=exercise.prompt();
        if(message!=displayed) { std::cout << "\n" << message << std::endl; displayed=message; }
        const XrCompositionLayerBaseHeader* layer=reinterpret_cast<const XrCompositionLayerBaseHeader*>(&panel.layer);
        XrFrameEndInfo end{XR_TYPE_FRAME_END_INFO}; end.displayTime=frame.predictedDisplayTime; end.environmentBlendMode=xr.blend;
        if(frame.shouldRender) {panel.update(xr.context.Get(),message); end.layerCount=1; end.layers=&layer;}
        XR_CHECK(xrEndFrame(xr.session,&end));
    }
}
int main(int argc,char** argv) {
    try {
        std::string flag=argc>1?argv[1]:"";
        if(flag=="--self-test") return selfTest();
        Runtime xr;
        xr.connect();
        if(flag=="--probe") return 0;
        xr.graphics();
        xr.inputs();
        if(flag=="--check-session") { Panel panel; panel.create(xr.session,xr.view); return 0; }
        const wchar_t* appdata=_wgetenv(L"LOCALAPPDATA");
        if(!appdata) throw std::runtime_error("LOCALAPPDATA is unavailable.");
        Practice practice(fs::path(appdata)/"TTWVR"/"Holster Reach Calibrator");
        practice.openLog(sessionId());
        std::cout << "Results: " << practice.directory << "\nEsc exits." << std::endl;
        run(xr,practice);
    } catch (const std::exception& e) {
        std::cerr << e.what() << std::endl;
        if(argc==1) MessageBoxA(nullptr,(std::string(e.what())+"\n\nConnect the headset in Virtual Desktop, then reopen the calibrator.").c_str(),"Holster Reach Calibrator",MB_ICONERROR);
        return 1;
    }
    return 0;
}

