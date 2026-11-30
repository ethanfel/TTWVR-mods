// SPDX-License-Identifier: GPL-3.0-only
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <winsock2.h>
#include <windows.h>
#include <d3d11.h>
#define XR_USE_PLATFORM_WIN32
#define XR_USE_GRAPHICS_API_D3D11
#include <openxr_platform.h>
#include <openxr_loader_negotiation.h>
#include "RackTopBar.h"
#include <array>
#include <deque>
#include <cstdio>
#include <cstring>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <vector>
#include <string>

namespace rack {
constexpr char ini[]=".\\Data\\NVSE\\Plugins\\TTWVRWebcamWalk.ini";
constexpr char layerName[]="XR_APILAYER_TTWVR_webcam_rack";
void trace(const char* line) {
    if (auto f=std::fopen("Data/NVSE/Plugins/TTWVRWebcamWalk.log","ab")) {
        std::fprintf(f,"tick=%llu rack=%s\n",GetTickCount64(),line);std::fclose(f);
    }
}
float setting(const char* name,float fallback,float lo,float hi) {
    char buf[48]{};GetPrivateProfileStringA("RackGhost",name,"",buf,sizeof(buf),ini);
    char* end=nullptr;float v=std::strtof(buf,&end);
    return end!=buf && !*end && std::isfinite(v) && v>=lo && v<=hi?v:fallback;
}
bool enabled() {return GetPrivateProfileIntA("RackGhost","Enabled",0,ini)==1;}
void enableForGame() {
    if (!enabled()) return;
    wchar_t path[MAX_PATH];
    DWORD n=GetFullPathNameW(L"Data\\NVSE\\Plugins\\RackLayer",MAX_PATH,path,nullptr);
    if (!n || n>=MAX_PATH || GetFileAttributesW((std::wstring(path)+L"\\rack.json").c_str())==INVALID_FILE_ATTRIBUTES) {
        trace("manifest_missing");return;
    }
    auto append=[](const wchar_t* key,const wchar_t* item){
        DWORD size=GetEnvironmentVariableW(key,nullptr,0);std::wstring value(size,L'\0');
        if(size) value.resize(GetEnvironmentVariableW(key,value.data(),size));
        if((L";"+value+L";").find(L";"+std::wstring(item)+L";")==std::wstring::npos) {
            if(!value.empty()) value+=L";";
            value+=item;
            SetEnvironmentVariableW(key,value.c_str());
        }
    };
    append(L"XR_API_LAYER_PATH",path);
    append(L"XR_ENABLE_API_LAYERS",L"XR_APILAYER_TTWVR_webcam_rack");
    trace("requested");
}
// Instructions occupy spare atlas regions, independent of the gameplay outline opacity.
constexpr int promptX=2*tile+4, promptY=tile+200, promptWidth=tile-8, promptHeight=76;
constexpr int rearPromptY=2*tile+4;
bool drawPrompts(std::vector<uint32_t>& pixels,bool rear,bool srgb) {
    int panels=rear?3:2;
    HDC dc=CreateCompatibleDC(nullptr);
    if(!dc) return false;
    BITMAPINFO info{};auto& h=info.bmiHeader;h.biSize=sizeof(h);h.biWidth=promptWidth;
    h.biHeight=-panels*promptHeight;h.biPlanes=1;h.biBitCount=32;h.biCompression=BI_RGB;
    void* bits=nullptr;auto bmp=CreateDIBSection(dc,&info,DIB_RGB_COLORS,&bits,nullptr,0);
    auto font=CreateFontW(-19,0,0,0,FW_SEMIBOLD,FALSE,FALSE,FALSE,DEFAULT_CHARSET,
                          OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,ANTIALIASED_QUALITY,DEFAULT_PITCH,L"Segoe UI");
    bool rendered=false;
    if(bmp && bits && font) {
        auto oldBmp=SelectObject(dc,bmp);auto oldFont=SelectObject(dc,font);
        auto data=static_cast<uint32_t*>(bits);std::fill_n(data,panels*promptWidth*promptHeight,0u);
        SetTextAlign(dc,TA_CENTER|TA_TOP);SetTextColor(dc,RGB(255,255,255));SetBkMode(dc,TRANSPARENT);
        const wchar_t* lines[]={L"Mark both back posts",L"Hold both grips for one second",L"Then follow the next prompt",
                                L"Mark the top bar",L"One controller below each end",L"Release, then hold both grips for 1s",
                                L"Mark the rear center post",L"Stack your hands beside the post",L"Release, then hold both grips for 1s"};
        rendered=true;
        for(int row=0;row<panels*3;++row)
            if(!TextOutW(dc,promptWidth/2,(row/3)*promptHeight+3+(row%3)*23,lines[row],lstrlenW(lines[row]))) rendered=false;
        GdiFlush();
        std::array<uint32_t,256> gray;
        for(int i=0;i<256;++i) gray[i]=atlasColor(i,i,i,170+i/3,srgb,false);
        for(int y=0;y<panels*promptHeight;++y) for(int x=0;x<promptWidth;++x) {
            auto value=data[y*promptWidth+x]&255;
            int targetY=y<2*promptHeight?promptY+y:rearPromptY+y-2*promptHeight;
            pixels[targetY*3*tile+promptX+x]=gray[value];
        }
        SelectObject(dc,oldFont);SelectObject(dc,oldBmp);
    }
    if(font) DeleteObject(font);
    if(bmp) DeleteObject(bmp);
    DeleteDC(dc);return rendered;
}
struct Api {
    bool ready=false;
    CornerApi corner;
    PFN_xrGetInstanceProcAddr get{};
    PFN_xrCreateSession create{}; PFN_xrDestroySession destroy{};
    PFN_xrDestroyInstance destroyInstance{}; PFN_xrPollEvent poll{};
    PFN_xrEndFrame end{}; PFN_xrCreateReferenceSpace space{}; PFN_xrDestroySpace freeSpace{};
    PFN_xrLocateSpace locate{}; PFN_xrGetSystemProperties properties{};
    PFN_xrEnumerateSwapchainFormats formats{}; PFN_xrCreateSwapchain chain{};
    PFN_xrDestroySwapchain freeChain{}; PFN_xrEnumerateSwapchainImages images{};
    PFN_xrAcquireSwapchainImage acquire{}; PFN_xrWaitSwapchainImage wait{};
    PFN_xrReleaseSwapchainImage release{};
};
#pragma pack(push,1)
struct Request {char type[4]; std::uint32_t id; std::uint64_t time; float x,z;};
struct Ack {char type[4]; std::uint32_t id;};
struct Status {Ack probe; std::uint64_t generation;};
struct AutoRequest {Request anchor; std::uint64_t generation;};
#pragma pack(pop)
static_assert(sizeof(Request)==24 && sizeof(Ack)==8 && sizeof(Status)==16 && sizeof(AutoRequest)==32);
bool worldLoaded();
std::uint64_t newGeneration() {
    LARGE_INTEGER tick; QueryPerformanceCounter(&tick);
    return static_cast<std::uint64_t>(tick.QuadPart);
}
struct Room {
    Api api; XrInstance instance{}; XrSession session{};
    XrSpace stage{}, view{}; XrSwapchain texture{};
    ID3D11Device* device{};
    SOCKET socket=INVALID_SOCKET;
    bool net=false, uploaded=false, failed=false, anchored=false, reported=false;
    std::uint32_t index=0, maxLayers=0, acceptedId=0;
    std::uint64_t generation=newGeneration();
    struct StageChange { XrTime time; bool valid; XrPosef newInOld; };
    std::deque<StageChange> changes;
    XrTime lastChange=0;
    void scheduleChange(const XrEventDataReferenceSpaceChangePending& event) {
        StageChange change{event.changeTime,event.poseValid==XR_TRUE,{}};
        if(change.valid) change.newInOld=event.poseInPreviousSpace;
        auto at=std::upper_bound(changes.begin(),changes.end(),change.time,
                [](XrTime t,const StageChange& c){return t<c.time;});
        changes.insert(at,change);
    }
    void advanceStage(XrTime displayTime) {
        while(!changes.empty() && changes.front().time<=displayTime) {
            const auto change=changes.front();
            changes.pop_front();
            hold={};bar.interrupt();post.interrupt();
            if(measuredMode && !anchored) {
                measure.restart(measure.full); generation=newGeneration();
            }
            if(anchored) {
                if(change.time>=lastChange && change.valid && rebase(anchor,change.newInOld)) {
                    trace("stage_change_anchor_preserved");
                } else {
                    anchored=reported=false;
                    if(measuredMode) measure.restart(false);
                    generation=newGeneration();
                    trace("stage_change_alignment_lost");
                }
            } else {
                // Several events before reacquisition are one outstanding alignment.
                trace("stage_change_awaiting_alignment");
            }
            lastChange=std::max(change.time,lastChange);
        }
    }
    bool bgra=false,srgb=false;
    Shape shape;
    bool handMode=false, measuredMode=false, haveControls=false;
    bool showHandMarkers=true;
    PostMeasure measure;
    bool fitWriteFailed=false, promptReady=false;
    PartMark bar{RackPart::TopBar}, post{RackPart::RearPost};
    bool saveFitValue(const char* key,const char* data) {
        char readback[192]{};
        return WritePrivateProfileStringA("RackGhostFit",key,data,ini) &&
            GetPrivateProfileStringA("RackGhostFit",key,"",readback,sizeof(readback),ini) &&
            !std::strcmp(readback,data);
    }
    void requestPartRetry(PartMark& part) {
        part.retry=true;
        if(!saveFitValue(part.retryKey(),"1")) trace("part_retry_session_only");
    }
    void placePart(PartMark& part) {
        part.reset();
        if(!part.enabled) return;
        char saved[192]{};
        GetPrivateProfileStringA("RackGhostFit",part.recordKey(),"",saved,sizeof(saved),ini);
        if(!measure.full && !part.retry && part.bar.load(saved,measure.measured,part.kind)) part.ready=true;
        else {
            if(measure.full && saved[0] && !part.retry) requestPartRetry(part);
            part.begin();
        }
    }
    float cornerInset=.06f;
    CornerHand hands[2];
    CornerHold hold{};
    void sampleCorner(const XrPosef& head,XrTime time) {
        if(!worldLoaded()) {hold={};measure.interrupt();bar.interrupt();post.interrupt();return;}
        HandSample sample[2];
        for(int i=0;i<2;++i)
            sample[i]=hands[i].read(i,api.corner,session,stage,time,api.locate,api.freeSpace);
        haveControls=(sample[0].tracked && sample[0].squeeze>=0) || (sample[1].tracked && sample[1].squeeze>=0);
        if(anchored && (bar.pending || post.pending)) {
            auto& part=bar.pending?bar:post;
            if(part.sample(sample,head.position,anchor,measure.measured,time)) {
                char data[192];part.bar.format(data,measure.measured);
                part.writeFailed=fitWriteFailed || !saveFitValue(part.recordKey(),data);
                if(!part.writeFailed && part.retry) {
                    part.writeFailed=!saveFitValue(part.retryKey(),"0");
                    if(!part.writeFailed) part.retry=false;
                }
                if(part.kind==RackPart::TopBar) trace(part.writeFailed?"top_bar_session_only":"top_bar_saved");
                else trace(part.writeFailed?"rear_post_session_only":"rear_post_saved");
            }
            return;
        }
        if(measuredMode) {
            auto result=measure.step(sample,head.position,time);
            if(result==MarkResult::Rear) trace("rear_pair_captured");
            if(result==MarkResult::Retry) trace(measure.rearSet?"front_pair_rejected":"rear_pair_rejected");
            if(result==MarkResult::Complete) {
                anchor=measure.rear;anchored=true;reported=false;
                const auto& f=measure.measured;
                char data[128];std::snprintf(data,sizeof(data),"%.5f %.5f %.5f %.5f %.5f",f.width,f.leftX,f.leftZ,f.rightX,f.rightZ);
                if(measure.full) {
                    fitWriteFailed=!saveFitValue("InteriorV1",data);
                    if(fitWriteFailed) trace("footprint_save_failed");
                    else measure.saved=f;
                }
                char info[192];std::snprintf(info,sizeof(info),"interior_footprint %s rear_width_front_xz=%s",measure.full?"measured":"reused",data);
                trace(info);placePart(bar);placePart(post);
            }
            return;
        }
        if(hold.mark(sample,head,shape,cornerInset,time,anchor)) {
            anchored=true;reported=false;
            char info[160];
            std::snprintf(info,sizeof(info),"hand_corner_set grips=%d center_xz=%.3f,%.3f yaw_rad=%.3f inset_cm=%.1f",
                          hold.holding,anchor.x,anchor.z,anchor.yaw,100.f*cornerInset);
            trace(info);
        }
    }
    Anchor anchor;
    std::mutex lock;
    void close() {
        if(socket!=INVALID_SOCKET) closesocket(socket);
        if(net) WSACleanup();
        for(auto& h:hands) if(h.space) api.freeSpace(h.space);
        if(texture) api.freeChain(texture);
        if(view) api.freeSpace(view);
        if(stage) api.freeSpace(stage);
        if(device) device->Release();
    }
    bool setup(const XrSessionCreateInfo* info) {
        auto mode=GetPrivateProfileIntA("RackGhost","HandCorner",0,ini);
        measuredMode=mode==2;handMode=mode==1 || measuredMode;
        if(measuredMode) {
            showHandMarkers=GetPrivateProfileIntA("RackGhost","ShowHandMarkers",1,ini)!=0;
            if(!showHandMarkers) trace("hand_markers_disabled");
            char saved[128]{};GetPrivateProfileStringA("RackGhostFit","InteriorV1","",saved,sizeof(saved),ini);
            measure.saved.parse(saved);measure.restart(false);shape.interior=true;
            bar.retry=GetPrivateProfileIntA("RackGhostFit",bar.retryKey(),0,ini)!=0;
            post.retry=GetPrivateProfileIntA("RackGhostFit",post.retryKey(),0,ini)!=0;
        }
        cornerInset=.01f*setting("CornerInsetCm",6.f,0.f,15.f);
        if(handMode && api.corner.bindings) {
            api.corner.path(instance,"/user/hand/left",&hands[0].hand);
            api.corner.path(instance,"/user/hand/right",&hands[1].hand);
        }
        shape.rightOffsetM=.01f*setting("CenterRightCm",0,-25.f,25.f);
        shape.opacity=setting("Opacity",.055f,0.f,1.f);
        shape.width=setting("PostWidthM",1.15f,.5f,3.f);
        shape.depth=setting("PostDepthM",1.10f,.5f,3.f);
        shape.height=setting("TopFrameM",2.04f,1.f,3.f);
        shape.pullup=setting("PullupHeightM",2.164f,0,3.f);
        shape.rearPost=GetPrivateProfileIntA("RackGhost","RearCenterPost",1,ini)!=0;
        bar.enabled=measuredMode && shape.pullup>0 && GetPrivateProfileIntA("RackGhost","MeasureTopBar",1,ini)!=0;
        post.enabled=measuredMode && shape.rearPost && GetPrivateProfileIntA("RackGhost","MeasureRearPost",0,ini)!=0;
        if(post.enabled) shape.rearPost=false; // Draw the measured upright in its own plane.
        shape.rail=setting("SideBarHeightM",0,0,shape.height);
        shape.frontBar=setting("FrontBarHeightM",0,0,shape.height);
        for(auto b=static_cast<const XrBaseInStructure*>(info->next);b;b=b->next)
            if(b->type==XR_TYPE_GRAPHICS_BINDING_D3D11_KHR)
                device=reinterpret_cast<const XrGraphicsBindingD3D11KHR*>(b)->device;
        if(!device) return false;
        device->AddRef();
        XrSystemProperties p{XR_TYPE_SYSTEM_PROPERTIES};
        if(XR_FAILED(api.properties(instance,info->systemId,&p))) return false;
        maxLayers=p.graphicsProperties.maxLayerCount;
        XrReferenceSpaceCreateInfo sp{XR_TYPE_REFERENCE_SPACE_CREATE_INFO};
        sp.poseInReferenceSpace.orientation.w=1;sp.referenceSpaceType=XR_REFERENCE_SPACE_TYPE_STAGE;
        if(XR_FAILED(api.space(session,&sp,&stage))) return false;
        sp.referenceSpaceType=XR_REFERENCE_SPACE_TYPE_VIEW;
        if(XR_FAILED(api.space(session,&sp,&view))) return false;
        WSADATA ws{}; if(WSAStartup(MAKEWORD(2,2),&ws)) return false;
        net=true;socket=::socket(AF_INET,SOCK_DGRAM,IPPROTO_UDP);
        BOOL exclusive=TRUE; sockaddr_in addr{};addr.sin_family=AF_INET;
        addr.sin_port=htons(37942);addr.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
        u_long nonblocking=1;
        bool bound=socket!=INVALID_SOCKET &&
            !setsockopt(socket,SOL_SOCKET,SO_EXCLUSIVEADDRUSE,reinterpret_cast<const char*>(&exclusive),sizeof(exclusive)) &&
            !bind(socket,reinterpret_cast<sockaddr*>(&addr),sizeof(addr)) && !ioctlsocket(socket,FIONBIO,&nonblocking);
        if(!bound && socket!=INVALID_SOCKET) {closesocket(socket);socket=INVALID_SOCKET;}
        return bound || handMode;
    }
    bool makeTexture() {
        uint32_t count=0;
        if(XR_FAILED(api.formats(session,0,&count,nullptr)) || !count) return false;
        std::vector<int64_t> formats(count);
        if(XR_FAILED(api.formats(session,count,&count,formats.data()))) return false;
        XrSwapchainCreateInfo c{XR_TYPE_SWAPCHAIN_CREATE_INFO};
        for(auto fmt:{DXGI_FORMAT_R8G8B8A8_UNORM_SRGB,DXGI_FORMAT_B8G8R8A8_UNORM_SRGB,
                      DXGI_FORMAT_R8G8B8A8_UNORM,DXGI_FORMAT_B8G8R8A8_UNORM}) {
            if(std::find(formats.begin(),formats.end(),fmt)==formats.end()) continue;
            c.format=fmt;bgra=fmt==DXGI_FORMAT_B8G8R8A8_UNORM_SRGB || fmt==DXGI_FORMAT_B8G8R8A8_UNORM;
            srgb=fmt==DXGI_FORMAT_R8G8B8A8_UNORM_SRGB || fmt==DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;break;
        }
        if(!c.format) return false;
        c.createFlags=XR_SWAPCHAIN_CREATE_STATIC_IMAGE_BIT;
        c.usageFlags=XR_SWAPCHAIN_USAGE_TRANSFER_DST_BIT|XR_SWAPCHAIN_USAGE_SAMPLED_BIT;
        c.width=3*tile;c.height=(post.enabled?3:2)*tile;c.sampleCount=c.faceCount=c.arraySize=c.mipCount=1;
        if(XR_FAILED(api.chain(session,&c,&texture))) return false;
        XrSwapchainImageAcquireInfo a{XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO};
        return XR_SUCCEEDED(api.acquire(texture,&a,&index));
    }
    bool readyTexture() {
        if(uploaded) return true;
        if(!texture && !makeTexture()) {failed=true;trace("texture_creation_failed");return false;}
        XrSwapchainImageWaitInfo w{XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};
        auto r=api.wait(texture,&w);
        if(r==XR_TIMEOUT_EXPIRED) return false;
        if(XR_FAILED(r)) {failed=true;return false;}
        uint32_t n=0;
        if(XR_FAILED(api.images(texture,0,&n,nullptr)) || index>=n) {failed=true;return false;}
        std::vector<XrSwapchainImageD3D11KHR> images(n,{XR_TYPE_SWAPCHAIN_IMAGE_D3D11_KHR});
        if(XR_FAILED(api.images(texture,n,&n,reinterpret_cast<XrSwapchainImageBaseHeader*>(images.data())))) {failed=true;return false;}
        int height=(post.enabled?3:2)*tile;
        RackColors colors(shape.opacity,srgb,bgra);
        std::vector<uint32_t> pixels(3*tile*height);
        for(int y=0;y<height;++y) for(int x=0;x<3*tile;++x) {
            int id=3*(y/tile)+x/tile;
            if(id<=Overhead || (measuredMode && id==Marker) || (post.enabled && id==Upright)) pixels[y*3*tile+x]=pixel(Face(id),(x%tile+.5f)/tile,(y%tile+.5f)/tile,shape,colors);
        }
        if(bar.enabled || post.enabled) {
            promptReady=drawPrompts(pixels,post.enabled,srgb);
            if(!promptReady) trace("calibration_prompt_texture_unavailable");
        }
        ID3D11DeviceContext* context=nullptr;device->GetImmediateContext(&context);
        context->UpdateSubresource(images[index].texture,0,nullptr,pixels.data(),12*tile,0);
        context->Release();
        XrSwapchainImageReleaseInfo rel{XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};
        if(XR_FAILED(api.release(texture,&rel))) {failed=true;return false;}
        char info[160];
        std::snprintf(info,sizeof(info),"static_texture_ready opacity=%.4f line_alpha=%u post_alpha=%u format=%s_%s blend=premultiplied",
                      shape.opacity,unsigned(colors.line>>24),unsigned(colors.upright>>24),bgra?"BGRA":"RGBA",srgb?"SRGB":"UNORM");
        uploaded=true;trace(info);return true;
    }
    bool receive(const XrPosef& head,sockaddr_in& sender, Request& accepted) {
        if(socket==INVALID_SOCKET) return false;
        FILETIME ft;GetSystemTimePreciseAsFileTime(&ft);
        ULARGE_INTEGER w;w.LowPart=ft.dwLowDateTime;w.HighPart=ft.dwHighDateTime;
        auto now=(w.QuadPart-116444736000000000ULL)/10;
        bool reply=false;
        for(int i=0;i<8;i++) {
            AutoRequest packet{};
            sockaddr_in peer{};int size=sizeof(peer);
            int n=recvfrom(socket,reinterpret_cast<char*>(&packet),sizeof(packet),0,reinterpret_cast<sockaddr*>(&peer),&size);
            if(n==SOCKET_ERROR) break;
            const auto& req=packet.anchor;
            if(peer.sin_addr.s_addr!=htonl(INADDR_LOOPBACK) || !req.id) continue;
            if(n==sizeof(Ack) && !std::memcmp(req.type,"RKQ2",4)) {
                if(worldLoaded() && (handMode || !anchored)) {
                    Status status{{{'R','K','N','2'},req.id},generation};
                    if(handMode) {
                        const char* tag=measuredMode?measure.status():haveControls?"RKHP":"RKHW";
                        if(reported) {
                            if(bar.pending) tag="RKTP";
                            else if(post.pending) tag="RKPP";
                            else if(post.writeFailed) tag="RKPU";
                            else if(bar.writeFailed) tag="RKTU";
                            else if(post.ready) tag=bar.ready?"RKPD":"RKPO";
                            else if(bar.ready) tag="RKTD";
                            else tag=fitWriteFailed?"RKHE":"RKHD";
                        }
                        std::memcpy(status.probe.type,tag,4);
                    }
                    sendto(socket,reinterpret_cast<const char*>(&status),sizeof(status),0,
                           reinterpret_cast<sockaddr*>(&peer),size);
                }
                continue;
            }
            if(handMode) {
                bool topRequest=!std::memcmp(req.type,"RKTR",4);
                if(n==sizeof(Status) && (topRequest || !std::memcmp(req.type,"RKRR",4)) &&
                   req.time==generation && anchored && worldLoaded()) {
                    auto& part=topRequest?bar:post;
                    if(part.enabled) {
                        generation=newGeneration();requestPartRetry(part);part.begin();
                        trace(topRequest?"top_bar_requested":"rear_post_requested");
                    }
                }
                if(n==sizeof(Status) && !std::memcmp(req.type,"RKHR",4) && req.time==generation &&
                   worldLoaded() && (anchored || measuredMode)) {
                    generation=newGeneration();anchored=reported=fitWriteFailed=false;hold={};
                    if(measuredMode) {measure.restart(true);bar.reset();post.reset();}
                    trace("hand_corner_requested");
                }
                continue;
            }
            bool automatic=n==sizeof(AutoRequest) && !std::memcmp(req.type,"RKB2",4);
            bool manual=n==sizeof(Request) && !std::memcmp(req.type,"RKA1",4);
            if(!automatic && !manual) continue;
            if(automatic && (!worldLoaded() || packet.generation!=generation || (anchored && req.id!=acceptedId))) continue;
            if(req.time>now || now-req.time>220000) continue;
            if(!anchored && req.id==acceptedId) continue;
            if(!anchored || req.id!=acceptedId) {
                if(!align(head,req.x,req.z,shape,anchor)) continue;
                anchored=true;reported=false;acceptedId=req.id;
                char info[192];
                std::snprintf(info,sizeof(info),"webcam_anchor_set feet_xz=%.3f,%.3f center_xz=%.3f,%.3f yaw_rad=%.3f right_cm=%.1f",
                              req.x,req.z,anchor.x,anchor.z,anchor.yaw,100.f*shape.rightOffsetM);
                trace(info);
            }
            sender=peer;accepted=req;reply=true;
        }
        return reply;
    }
    XrResult frame(const XrFrameEndInfo* frame) {
        unsigned extra=shape.pullup>0?6:5;
        if(failed || !frame || !frame->layers || frame->layerCount>64-extra || frame->layerCount+extra>maxLayers || frame->displayTime<lastChange)
            return api.end(session,frame);
        advanceStage(frame->displayTime);
        bool world=false;
        for(uint32_t i=0;i<frame->layerCount;i++)
            if(frame->layers[i] && frame->layers[i]->type==XR_TYPE_COMPOSITION_LAYER_PROJECTION) world=true;
        if(!world) {measure.interrupt();bar.interrupt();post.interrupt();return api.end(session,frame);}
        XrSpaceLocation loc{XR_TYPE_SPACE_LOCATION};
        constexpr XrSpaceLocationFlags valid=XR_SPACE_LOCATION_ORIENTATION_TRACKED_BIT|XR_SPACE_LOCATION_POSITION_TRACKED_BIT|
            XR_SPACE_LOCATION_POSITION_VALID_BIT|XR_SPACE_LOCATION_ORIENTATION_VALID_BIT;
        if(XR_FAILED(api.locate(view,stage,frame->displayTime,&loc)) || (loc.locationFlags&valid)!=valid) {
            measure.interrupt();bar.interrupt();post.interrupt();
            return api.end(session,frame);
        }
        sockaddr_in sender{};Request request{};
        bool reply=receive(loc.pose,sender,request);
        if(handMode && (!anchored || bar.pending || post.pending)) sampleCorner(loc.pose,frame->displayTime);
        bool preview=measuredMode && !anchored && worldLoaded() &&
            (measure.rearSet || (showHandMarkers && (measure.visible[0] || measure.visible[1])) ||
             (bar.retry && bar.enabled) || (post.retry && post.enabled));
        if((!anchored && !preview) || !readyTexture()) return api.end(session,frame);
        std::array<XrCompositionLayerQuad,7> quads{};
        std::array<const XrCompositionLayerBaseHeader*,64> layers{};
        std::copy_n(frame->layers,frame->layerCount,layers.begin());
        constexpr float pi=3.14159265f;
        auto face=[&](int i,Face tileId,float x,float y,float z,float angle,float width,float height){
            auto& q=quads[i];q.type=XR_TYPE_COMPOSITION_LAYER_QUAD;q.space=stage;
            q.layerFlags=XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT;
            q.eyeVisibility=XR_EYE_VISIBILITY_BOTH;q.pose.position=translate(anchor,x,y,z);
            float faceYaw=anchor.yaw+angle;
            if(tileId<Floor && (loc.pose.position.x-q.pose.position.x)*std::sin(faceYaw)+
                    (loc.pose.position.z-q.pose.position.z)*std::cos(faceYaw)<0) faceYaw+=pi;
            q.pose.orientation=yawRotation(faceYaw);q.size={width,height};
            q.subImage.swapchain=texture;q.subImage.imageRect={{(tileId%3)*tile,(tileId/3)*tile},{tile,tile}};
            layers[frame->layerCount+i]=reinterpret_cast<const XrCompositionLayerBaseHeader*>(&q);
        };
        auto prompt=[&](int index,int atlasY){
            face(index,Marker,0,0,0,0,.52f,.52f*promptHeight/promptWidth);
            auto& q=quads[index];q.space=view;q.pose={{0,0,0,1},{0,-.18f,-1.10f}};
            q.subImage.imageRect={{promptX,atlasY},{promptWidth,promptHeight}};
        };
        if(preview) {
            unsigned count=0;
            // Solid subrectangles in the spare atlas tile. Only guide markers pulse.
            auto marker=[&](XrVector3f pos,float angle,float w,float h,int band){
                face(count,Marker,0,0,0,0,w,h);
                auto& q=quads[count++];q.pose.position=pos;q.pose.orientation=yawRotation(angle);
                q.subImage.imageRect={{2*tile+band*(tile/8)+2,tile+2},{tile/8-4,tile/2}};
            };
            auto toward=[&](XrVector3f p){return std::atan2(loc.pose.position.x-p.x,loc.pose.position.z-p.z);};
            if(measure.rearSet){
                const auto& a=measure.lastPair[0];const auto& b=measure.lastPair[1];
                for(auto p:measure.lastPair){p.y=shape.height/2;marker(p,toward(p),.009f,shape.height,3);}
                XrVector3f mid{measure.rear.x,(a.y+b.y)/2,measure.rear.z};
                marker(mid,measure.rear.yaw,measure.measured.width,.009f,3);
            }
            float phase=float(frame->displayTime%1600000000)/1600000000.f;
            int band=2+int(5.f*(.5f-.5f*std::cos(2*pi*phase)));
            for(int i=0;i<2;++i) if(showHandMarkers && measure.visible[i]){
                auto p=measure.samples[i];marker(p,toward(p),.022f,.033f,band);
            }
            if(((bar.retry && bar.enabled) || (post.retry && post.enabled)) && !measure.full && promptReady) prompt(count++,promptY);
            auto partial=*frame;partial.layers=layers.data();partial.layerCount+=count;
            return api.end(session,&partial);
        }
        const float h=shape.height;
        float w=shape.width,d=shape.depth,cx=0,cz=0;
        if(measuredMode) {
            const auto& f=measure.measured;
            auto corners=f.corners();
            auto edge=[&](int index,Face id,int start,int end){
                auto a=corners[start],b=corners[end];
                float dx=b.x-a.x,dz=b.z-a.z;
                face(index,id,(a.x+b.x)/2,h/2,(a.z+b.z)/2,std::atan2(-dz,dx),std::hypot(dx,dz),h);
            };
            edge(0,Side,0,3);edge(1,Side,1,2);edge(2,Rear,0,1);edge(3,Front,3,2);
            cx=(f.leftX+f.rightX)/4;cz=(f.leftZ+f.rightZ)/4;
            w=(f.width+f.rightX-f.leftX)/2;d=2*cz;
        } else {
        face(0,Side,-w/2,h/2,0,pi/2,d+.06f,h);face(1,Side,w/2,h/2,0,-pi/2,d+.06f,h);
        face(2,Rear,0,h/2,-d/2,0,w+.06f,h);face(3,Front,0,h/2,d/2,pi,w+.06f,h);
        }
        face(4,Floor,cx,.008f,cz,0,measuredMode?w:w+.06f,d);
        auto yaw=yawRotation(anchor.yaw);constexpr float half=.70710678f;
        quads[4].pose.orientation={-half*yaw.w,half*yaw.y,half*yaw.y,half*yaw.w};
        if(bar.enabled) {
            if(bar.pending && promptReady) prompt(4,promptY+promptHeight);
            extra=5;
            if(bar.ready || bar.preview) {
                const auto& segment=bar.ready?bar.bar:bar.candidate;
                face(5,Marker,0,0,0,0,segment.length(),bar.ready?.018f:.012f);
                auto& q=quads[5];q.pose=barPose(segment,anchor,loc.pose.position);
                int band=2+int(4*(.5f-.5f*std::cos(2*pi*(frame->displayTime%1600000000)/1600000000.f)));
                q.subImage.imageRect=bar.ready?XrRect2Di{{2*tile+2,2*tile-6},{tile-4,4}}:
                                             XrRect2Di{{2*tile+band*(tile/8)+2,tile+2},{tile/8-4,tile/2}};
                extra=6;
            }
        } else if(shape.pullup>0) {
            face(5,Overhead,cx,shape.pullup,cz,0,measuredMode?w:w+.06f,d);
            // The ceiling faces down. Its top image edge points toward the front posts.
            quads[5].pose.orientation={half*yaw.w,half*yaw.y,-half*yaw.y,half*yaw.w};
        }
        if(post.enabled) {
            bool marking=post.pending && !bar.pending;
            if(marking && promptReady) prompt(4,rearPromptY);
            if(post.ready || (marking && post.preview)) {
                int index;
                if(frame->layerCount+extra<std::min(64u,maxLayers)) index=extra++;
                else if(!(marking || bar.pending)) index=4;
                else index=extra>5?5:-1;
                if(index>=0) {
                    const auto& points=(post.ready?post.bar:post.candidate).ends;
                    float x=(points[0].x+points[1].x)/2,z=(points[0].z+points[1].z)/2;
                    auto pos=translate(anchor,x,h/2,z);
                    float yaw=std::atan2(loc.pose.position.x-pos.x,loc.pose.position.z-pos.z);
                    face(index,Upright,x,h/2,z,yaw-anchor.yaw,.052f,h);
                }
            }
        }
        auto submission=*frame; submission.layers=layers.data();submission.layerCount=frame->layerCount+extra;
        auto result=api.end(session,&submission);
        if(result==XR_SUCCESS) {
            if(!reported) {trace("submitted_both_eyes");reported=true;}
            if(reply) {Ack ack{{'R','K','O','1'},request.id};
                sendto(socket,reinterpret_cast<const char*>(&ack),sizeof(ack),0,reinterpret_cast<sockaddr*>(&sender),sizeof(sender));}
        } else if(XR_FAILED(result)) {failed=true;trace("submission_failed_overlay_disabled");}
        return result;
    }
};
std::mutex registry;
PFN_xrGetInstanceProcAddr lastGet=nullptr;
std::unordered_map<XrInstance,Api> instances;
std::unordered_map<XrSession,std::shared_ptr<Room>> rooms;
Api instanceApi(XrInstance h) { std::lock_guard hold(registry);auto i=instances.find(h);return i==instances.end()?Api{}:i->second; }
auto roomFor(XrSession h) { std::lock_guard hold(registry);auto i=rooms.find(h);return i==rooms.end()?std::shared_ptr<Room>{}:i->second; }
XrResult XRAPI_CALL createSession(XrInstance h,const XrSessionCreateInfo* info,XrSession* out) {
    Api a=instanceApi(h);if(!a.create) return XR_ERROR_HANDLE_INVALID;
    auto r=a.create(h,info,out);if(XR_FAILED(r)) return r;
    auto s=std::make_shared<Room>();s->api=a;s->instance=h;s->session=*out;
    s->failed=!enabled() || !s->setup(info);trace(s->failed?"disabled_or_room_unavailable":s->handMode?"waiting_for_hand_corner":"waiting_for_camera_alignment");
    std::lock_guard hold(registry);rooms[*out]=s;return r;
}
XrResult XRAPI_CALL destroySession(XrSession h) {
    auto s=roomFor(h);if(!s) return XR_ERROR_HANDLE_INVALID;
    {std::lock_guard hold(registry);rooms.erase(h);}
    std::lock_guard hold(s->lock);s->close();return s->api.destroy(h);
}
XrResult XRAPI_CALL endFrame(XrSession h,const XrFrameEndInfo* f){
    auto s=roomFor(h);if(!s) return XR_ERROR_HANDLE_INVALID;
    std::lock_guard hold(s->lock);return s->frame(f);
}
XrResult XRAPI_CALL poll(XrInstance h,XrEventDataBuffer* data) {
    Api a=instanceApi(h);if(!a.poll) return XR_ERROR_HANDLE_INVALID;
    auto r=a.poll(h,data);
    if(r==XR_SUCCESS && data->type==XR_TYPE_EVENT_DATA_REFERENCE_SPACE_CHANGE_PENDING) {
        auto e=reinterpret_cast<const XrEventDataReferenceSpaceChangePending*>(data);
        if(e->referenceSpaceType==XR_REFERENCE_SPACE_TYPE_STAGE) {
            if(auto s=roomFor(e->session)) {
                std::lock_guard hold(s->lock);
                if(!s->failed) s->scheduleChange(*e);
            }
        }
    }
    return r;
}
XrResult XRAPI_CALL destroyInstance(XrInstance h) {
    Api a=instanceApi(h);if(!a.destroyInstance) return XR_ERROR_HANDLE_INVALID;
    {std::lock_guard hold(registry);
     for(auto it=rooms.begin();it!=rooms.end();) {
         if(it->second->instance==h) { it->second->close();it=rooms.erase(it); } else ++it;
     }
     instances.erase(h);}
    return a.destroyInstance(h);
}
XrResult XRAPI_CALL suggest(XrInstance h,const XrInteractionProfileSuggestedBinding* info) {
    auto api=instanceApi(h).corner;
    if(!api.suggest) return XR_ERROR_HANDLE_INVALID;
    auto r=api.suggest(h,info);
    if(r==XR_SUCCESS && info && api.bindings) api.remember(h,*info);
    return r;
}
XrResult XRAPI_CALL get(XrInstance h,const char* name,PFN_xrVoidFunction* f) {
    if(!name || !f) return XR_ERROR_VALIDATION_FAILURE;
    if(!std::strcmp(name,"xrGetInstanceProcAddr")) {*f=reinterpret_cast<PFN_xrVoidFunction>(get);return XR_SUCCESS;}
    if(!h) {
        PFN_xrGetInstanceProcAddr downstream;
        {std::lock_guard hold(registry);downstream=lastGet;}
        return downstream?downstream(h,name,f):XR_ERROR_FUNCTION_UNSUPPORTED;
    }
    Api a=instanceApi(h);
    if(!a.get) return XR_ERROR_HANDLE_INVALID;
    auto r=a.get(h,name,f);
    if(XR_FAILED(r)) return r;
    if(!a.ready && std::strcmp(name,"xrDestroyInstance")) return r;
    if(a.corner.bindings && !std::strcmp(name,"xrSuggestInteractionProfileBindings")) *f=reinterpret_cast<PFN_xrVoidFunction>(suggest);
    if(!std::strcmp(name,"xrCreateSession")) *f=reinterpret_cast<PFN_xrVoidFunction>(createSession);
    if(!std::strcmp(name,"xrDestroySession")) *f=reinterpret_cast<PFN_xrVoidFunction>(destroySession);
    if(!std::strcmp(name,"xrDestroyInstance")) *f=reinterpret_cast<PFN_xrVoidFunction>(destroyInstance);
    if(!std::strcmp(name,"xrPollEvent")) *f=reinterpret_cast<PFN_xrVoidFunction>(poll);
    if(!std::strcmp(name,"xrEndFrame")) *f=reinterpret_cast<PFN_xrVoidFunction>(endFrame);
    return r;
}
XrResult XRAPI_CALL create(const XrInstanceCreateInfo* c,const XrApiLayerCreateInfo* chain,XrInstance* h) {
    if(!chain || !chain->nextInfo || !h) return XR_ERROR_INITIALIZATION_FAILED;
    auto link=chain->nextInfo;auto next=*chain;next.nextInfo=link->next;
    auto r=link->nextCreateApiLayerInstance(c,&next,h);if(XR_FAILED(r)) return r;
    Api a{};a.get=link->nextGetInstanceProcAddr;
    auto bind=[&](auto& dest,const char* name) {
        PFN_xrVoidFunction fn{};a.get(*h,name,&fn);std::memcpy(&dest,&fn,sizeof(fn));return fn!=nullptr;
    };
    auto& ca=a.corner;
    if(GetPrivateProfileIntA("RackGhost","HandCorner",0,ini)>0 &&
       bind(ca.suggest,"xrSuggestInteractionProfileBindings") && bind(ca.name,"xrPathToString") &&
       bind(ca.path,"xrStringToPath") && bind(ca.profile,"xrGetCurrentInteractionProfile") &&
       bind(ca.actionSpace,"xrCreateActionSpace") && bind(ca.value,"xrGetActionStateFloat") &&
       bind(ca.button,"xrGetActionStateBoolean")) ca.bindings=std::make_shared<CornerBindings>();
    bool ok=bind(a.destroyInstance,"xrDestroyInstance") && bind(a.create,"xrCreateSession") && bind(a.destroy,"xrDestroySession") &&
        bind(a.end,"xrEndFrame") && bind(a.poll,"xrPollEvent") && bind(a.space,"xrCreateReferenceSpace") &&
        bind(a.freeSpace,"xrDestroySpace") && bind(a.locate,"xrLocateSpace") && bind(a.properties,"xrGetSystemProperties") &&
        bind(a.formats,"xrEnumerateSwapchainFormats") && bind(a.chain,"xrCreateSwapchain") && bind(a.freeChain,"xrDestroySwapchain") &&
        bind(a.images,"xrEnumerateSwapchainImages") && bind(a.acquire,"xrAcquireSwapchainImage") && bind(a.wait,"xrWaitSwapchainImage") &&
        bind(a.release,"xrReleaseSwapchainImage");
    a.ready=ok;
    std::lock_guard hold(registry);lastGet=a.get;instances[*h]=a;
    trace(ok?"layer_loaded":"layer_passthrough");return r;
}
}
extern "C" __declspec(dllexport) XrResult XRAPI_CALL xrNegotiateLoaderApiLayerInterface(
        const XrNegotiateLoaderInfo* l,const char*,XrNegotiateApiLayerRequest* r) {
    if(!l || !r || l->structSize!=sizeof(*l) || r->structSize!=sizeof(*r) ||
       l->structVersion!=XR_LOADER_INFO_STRUCT_VERSION || r->structVersion!=XR_API_LAYER_INFO_STRUCT_VERSION ||
       l->structType!=XR_LOADER_INTERFACE_STRUCT_LOADER_INFO ||
       r->structType!=XR_LOADER_INTERFACE_STRUCT_API_LAYER_REQUEST ||
       l->minInterfaceVersion>1 || l->maxInterfaceVersion<1 || l->maxApiVersion<XR_MAKE_VERSION(1,0,0))
        return XR_ERROR_INITIALIZATION_FAILED;
    r->layerInterfaceVersion=1;r->layerApiVersion=std::min<XrVersion>(l->maxApiVersion,XR_CURRENT_API_VERSION);
    if(r->layerApiVersion<l->minApiVersion) return XR_ERROR_INITIALIZATION_FAILED;
    r->getInstanceProcAddr=rack::get;r->createApiLayerInstance=rack::create;return XR_SUCCESS;
}
