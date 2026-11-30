// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "RackGeometry.h"
#include <array>
#include <cstring>
#include <memory>
#include <mutex>
#include <unordered_map>

namespace rack {
struct HandActions { XrAction gripPose{}, squeeze{}; };
using PairActions = std::array<HandActions,2>;
struct CornerBindings {
    std::mutex lock;
    std::unordered_map<XrPath,PairActions> profiles;
};
struct CornerApi {
    PFN_xrSuggestInteractionProfileBindings suggest{};
    PFN_xrStringToPath path{};
    PFN_xrPathToString name{};
    PFN_xrGetCurrentInteractionProfile profile{};
    PFN_xrCreateActionSpace actionSpace{};
    PFN_xrGetActionStateFloat value{};
    PFN_xrGetActionStateBoolean button{};
    std::shared_ptr<CornerBindings> bindings;

    void remember(XrInstance instance,const XrInteractionProfileSuggestedBinding& info) const {
        PairActions pair{};
        for(uint32_t i=0;i<info.countSuggestedBindings;++i) {
            const auto& binding=info.suggestedBindings[i];
            char text[XR_MAX_PATH_LENGTH]{};uint32_t length=0;
            if(XR_FAILED(name(instance,binding.binding,sizeof(text),&length,text))) continue;
            const char* component;
            unsigned side;
            if(!std::strncmp(text,"/user/hand/left/input/",22)) { side=0;component=text+22; }
            else if(!std::strncmp(text,"/user/hand/right/input/",23)) { side=1;component=text+23; }
            else continue;
            if(!std::strcmp(component,"grip/pose")) pair[side].gripPose=binding.action;
            if(!std::strcmp(component,"squeeze/value") || !std::strcmp(component,"squeeze/click") ||
               !std::strcmp(component,"squeeze/force")) pair[side].squeeze=binding.action;
        }
        std::lock_guard hold(bindings->lock);
        bindings->profiles[info.interactionProfile]=pair;
    }
};
struct HandSample {
    XrVector3f point{};
    float squeeze=-1;
    bool tracked=false;
};
struct CornerHand {
    XrPath hand{};
    XrAction poseAction{};
    XrSpace space{};
    XrTime nextTry=0;

    HandSample read(int side,const CornerApi& api,XrSession session,XrSpace stage,XrTime time,
                    PFN_xrLocateSpace locate,PFN_xrDestroySpace destroy) {
        HandSample sample;
        if(!api.bindings || !hand) return sample;
        XrInteractionProfileState state{XR_TYPE_INTERACTION_PROFILE_STATE};
        if(XR_FAILED(api.profile(session,hand,&state))) return sample;
        HandActions actions{};
        {
            std::lock_guard hold(api.bindings->lock);
            auto it=api.bindings->profiles.find(state.interactionProfile);
            if(it!=api.bindings->profiles.end()) actions=it->second[side];
        }
        if(poseAction!=actions.gripPose) {
            if(space) destroy(space);
            space=XR_NULL_HANDLE;poseAction=actions.gripPose;nextTry=0;
        }
        if(!poseAction || !actions.squeeze) return sample;
        if(!space && time>=nextTry) {
            XrActionSpaceCreateInfo ci{XR_TYPE_ACTION_SPACE_CREATE_INFO};
            ci.action=poseAction;ci.subactionPath=hand;ci.poseInActionSpace.orientation.w=1;
            if(XR_FAILED(api.actionSpace(session,&ci,&space))) {
                space=XR_NULL_HANDLE;nextTry=time+1000000000;
            }
        }
        XrActionStateGetInfo get{XR_TYPE_ACTION_STATE_GET_INFO};
        get.action=actions.squeeze;get.subactionPath=hand;
        XrActionStateFloat level{XR_TYPE_ACTION_STATE_FLOAT};
        auto r=api.value(session,&get,&level);
        if(r==XR_SUCCESS && level.isActive && std::isfinite(level.currentState)) sample.squeeze=level.currentState;
        if(r==XR_ERROR_ACTION_TYPE_MISMATCH) {
            XrActionStateBoolean down{XR_TYPE_ACTION_STATE_BOOLEAN};
            if(api.button(session,&get,&down)==XR_SUCCESS && down.isActive) sample.squeeze=down.currentState?1.f:0.f;
        }
        XrSpaceLocation loc{XR_TYPE_SPACE_LOCATION};
        constexpr auto flags=XR_SPACE_LOCATION_POSITION_VALID_BIT|XR_SPACE_LOCATION_POSITION_TRACKED_BIT;
        if(space && locate(space,stage,time,&loc)==XR_SUCCESS && (loc.locationFlags&flags)==flags) {
            sample.point=loc.pose.position;
            sample.tracked=std::isfinite(sample.point.x+sample.point.y+sample.point.z);
        }
        return sample;
    }
};

// The chosen grip is just inside the wall-side post. Height comes from STAGE.
// A second grip along the rear rail can supply yaw directly.
struct CornerHold {
    bool released=false;
    int holding=0;
    XrTime since=0, last=0;
    Anchor first{};
    bool mark(const HandSample (&hands)[2],const XrPosef& head,const Shape& shape,float inset,
              XrTime time,Anchor& result) {
        if(last && (time<=last || time-last>200000000)) {holding=0;released=false;}
        last=time;
        bool available=false, open=true;
        int mask=0;
        for(int i=0;i<2;++i) {
            if(hands[i].squeeze<0) continue;
            available=true;
            if(hands[i].squeeze>.25f) open=false;
            if(hands[i].squeeze>=.75f) mask|=1<<i;
        }
        if(available && open) released=true;
        if(!released || !mask) {holding=0;return false;}
        for(int i=0;i<2;++i) if((mask&(1<<i)) && !hands[i].tracked) {holding=0;return false;}
        int side=mask==2?1:0;
        auto p=hands[side].point;
        const auto& q=head.orientation;
        float yaw=std::atan2(2*(q.x*q.z+q.w*q.y),1-2*(q.x*q.x+q.y*q.y));
        if(mask==3) {
            float dx=hands[1].point.x-p.x, dz=hands[1].point.z-p.z;
            float span=std::hypot(dx,dz);
            if(span<.35f || span>shape.width+.08f) {holding=0;return false;}
            yaw=std::atan2(-dz,dx);
        } else if(std::abs(2*(q.y*q.z-q.w*q.x))>.55f) {holding=0;return false;}
        // From the inside contact point to the center, in rack axes.
        Anchor point{p.x,p.z,yaw};
        auto center=translate(point,(side?-1.f:1.f)*(shape.width/2-inset),0,shape.depth/2-inset);
        Anchor candidate{center.x,center.z,yaw};
        float dx=head.position.x-p.x, dz=head.position.z-p.z;
        float behind=dx*std::sin(yaw)+dz*std::cos(yaw);
        float across=(dx*std::cos(yaw)-dz*std::sin(yaw))*(side?-1.f:1.f);
        if(!std::isfinite(center.x+center.z+yaw+behind+across) || behind<.08f || behind>shape.depth+.1f ||
           across<.08f || across>shape.width+.1f) {holding=0;return false;}
        if(mask!=holding || std::hypot(first.x-center.x,first.z-center.z)>.025f ||
           std::abs(std::remainder(first.yaw-yaw,6.2831853f))>.055f) {
            holding=mask;since=time;first=candidate;return false;
        }
        if(time-since<800000000) return false;
        result=candidate;return true;
    }
};
}
