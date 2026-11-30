// SPDX-License-Identifier: GPL-3.0-only
// Windows integration test. A real D3D11 device and a small downstream XR compositor
// exercise the installed DLL's negotiation, UDP alignment and stereo submission.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <winsock2.h>
#include <windows.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include <wrl/client.h>
#define XR_USE_PLATFORM_WIN32
#define XR_USE_GRAPHICS_API_D3D11
#include <openxr_platform.h>
#include <openxr_loader_negotiation.h>
#include "RackGeometry.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <vector>
#include <string>

namespace {
// Minimal xNVSE startup surface. The renderer checks the same INI that the game sees.
struct Message {const char* sender; unsigned type,length; void* data;};
using Listener=void (__cdecl*)(Message*);
Listener listener=nullptr;
bool __cdecl registered(unsigned,const char*,Listener fn) {listener=fn;return true;}
struct Messages { unsigned version; decltype(&registered) listen; } msgs{1,registered};
void __cdecl noop() {}
void* scriptTable[6]={reinterpret_cast<void*>(noop),nullptr,nullptr,nullptr,nullptr,reinterpret_cast<void*>(noop)};
void* __cdecl query(unsigned i) { return i==6?static_cast<void*>(scriptTable):i==2?static_cast<void*>(&msgs):nullptr; }
unsigned __cdecl handle() { return 1; }
struct NVSE { unsigned version,runtime,editor,isEditor;void *add,*opcode;decltype(&query) queryInterface;decltype(&handle) pluginHandle; };
ID3D11Device* device; ID3D11DeviceContext* context; ID3D11Texture2D* texture;
DXGI_FORMAT rackFormat=DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
bool tracked=true, stageChange=false, stageAvailable=true;
bool gripTracked[2]{true,true};
float pressure[2]{};
XrVector3f grips[2]{};
const char* const paths[]={"","/user/hand/left","/user/hand/right",
    "/user/hand/left/input/grip/pose","/user/hand/right/input/grip/pose",
    "/user/hand/left/input/squeeze/value","/user/hand/right/input/squeeze/value"};
XrResult XRAPI_CALL stringPath(XrInstance,const char* s,XrPath* path){
    for(unsigned i=1;i<7;i++) if(!std::strcmp(s,paths[i])) {*path=i;return XR_SUCCESS;}
    return XR_ERROR_PATH_UNSUPPORTED;
}
XrResult XRAPI_CALL pathString(XrInstance,XrPath p,unsigned cap,unsigned* n,char* out){
    assert(p>0 && p<7);*n=std::strlen(paths[p])+1;assert(cap>=*n);std::memcpy(out,paths[p],*n);return XR_SUCCESS;
}
XrResult XRAPI_CALL profile(XrSession,XrPath hand,XrInteractionProfileState* state){
    assert(hand==1 || hand==2);state->interactionProfile=41;return XR_SUCCESS;
}
XrResult XRAPI_CALL suggestBindings(XrInstance,const XrInteractionProfileSuggestedBinding*){return XR_SUCCESS;}
XrResult XRAPI_CALL getFloat(XrSession,const XrActionStateGetInfo* i,XrActionStateFloat* v){
    assert(i->action==21 && (i->subactionPath==1 || i->subactionPath==2));
    v->isActive=XR_TRUE;v->currentState=pressure[i->subactionPath-1];return XR_SUCCESS;
}
XrResult XRAPI_CALL getButton(XrSession,const XrActionStateGetInfo*,XrActionStateBoolean*){return XR_ERROR_ACTION_TYPE_MISMATCH;}
XrTime changeTime=0;
bool changeValid=false;
XrPosef changePose{{0,0,0,1},{}};
unsigned submitted=0, created=0, released=0, spaces=0, capacity=16;
XrPosef head{{0,0,0,1},{1,1.65f,2}};
XrPosef stored[7]{};
XrSpace submittedSpace[7]{};
XrExtent2Df sizes[7]{};
XrRect2Di tiles[7]{};
XrResult XRAPI_CALL instance(const XrInstanceCreateInfo*,const XrApiLayerCreateInfo*,XrInstance* h){*h=1;return XR_SUCCESS;}
XrResult XRAPI_CALL destroyInstance(XrInstance){return XR_SUCCESS;}
XrResult XRAPI_CALL session(XrInstance,const XrSessionCreateInfo*,XrSession* h){*h=2;return XR_SUCCESS;}
XrResult XRAPI_CALL destroySession(XrSession){return XR_SUCCESS;}
XrResult XRAPI_CALL properties(XrInstance,XrSystemId,XrSystemProperties* p){p->graphicsProperties.maxLayerCount=capacity;return XR_SUCCESS;}
XrResult XRAPI_CALL space(XrSession,const XrReferenceSpaceCreateInfo* i,XrSpace* h){
    if(i->referenceSpaceType==XR_REFERENCE_SPACE_TYPE_STAGE && !stageAvailable) return XR_ERROR_REFERENCE_SPACE_UNSUPPORTED;
    *h=i->referenceSpaceType==XR_REFERENCE_SPACE_TYPE_STAGE?3:4;spaces++;return XR_SUCCESS;
}
XrResult XRAPI_CALL actionSpace(XrSession,const XrActionSpaceCreateInfo* i,XrSpace* space){
    assert(i->action==20 && (i->subactionPath==1 || i->subactionPath==2));
    assert(i->poseInActionSpace.orientation.w==1);*space=8+i->subactionPath;++spaces;return XR_SUCCESS;
}
XrResult XRAPI_CALL freeSpace(XrSpace){--spaces;return XR_SUCCESS;}
XrResult XRAPI_CALL locate(XrSpace a,XrSpace b,XrTime,XrSpaceLocation* v){
    assert(b==3);
    if(a==9 || a==10) {unsigned side=a-9;v->pose={{0,0,0,1},grips[side]};
        v->locationFlags=gripTracked[side]?15:0;return XR_SUCCESS;}
    assert(a==4);v->locationFlags=tracked?15:0;v->pose=head;return XR_SUCCESS;
}
XrResult XRAPI_CALL formats(XrSession,uint32_t n,uint32_t* count,int64_t* f){
    *count=1;if(n) *f=rackFormat;return XR_SUCCESS;
}
XrResult XRAPI_CALL chain(XrSession,const XrSwapchainCreateInfo* i,XrSwapchain* h){
    assert(i->createFlags==XR_SWAPCHAIN_CREATE_STATIC_IMAGE_BIT);
    D3D11_TEXTURE2D_DESC d{};d.Width=i->width;d.Height=i->height;d.MipLevels=d.ArraySize=1;
    d.Format=DXGI_FORMAT(i->format);d.SampleDesc.Count=1;d.BindFlags=D3D11_BIND_SHADER_RESOURCE;
    assert(SUCCEEDED(device->CreateTexture2D(&d,nullptr,&texture)));*h=5;++created;return XR_SUCCESS;
}
XrResult XRAPI_CALL freeChain(XrSwapchain){texture->Release();texture=nullptr;return XR_SUCCESS;}
XrResult XRAPI_CALL images(XrSwapchain,uint32_t n,uint32_t* count,XrSwapchainImageBaseHeader* out){
    *count=1;if(n) reinterpret_cast<XrSwapchainImageD3D11KHR*>(out)->texture=texture;return XR_SUCCESS;
}
XrResult XRAPI_CALL acquire(XrSwapchain,const XrSwapchainImageAcquireInfo*,uint32_t* i){*i=0;return XR_SUCCESS;}
XrResult XRAPI_CALL wait(XrSwapchain,const XrSwapchainImageWaitInfo*){return XR_SUCCESS;}
XrResult XRAPI_CALL release(XrSwapchain,const XrSwapchainImageReleaseInfo*){++released;return XR_SUCCESS;}
XrResult XRAPI_CALL end(XrSession,const XrFrameEndInfo* f){
    assert(f->layers[0]->type==XR_TYPE_COMPOSITION_LAYER_PROJECTION);submitted=f->layerCount;
    for(unsigned i=1;i<submitted;++i){
        auto q=reinterpret_cast<const XrCompositionLayerQuad*>(f->layers[i]);
        assert(q->layerFlags==XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT);
        assert(q->type==XR_TYPE_COMPOSITION_LAYER_QUAD && q->eyeVisibility==XR_EYE_VISIBILITY_BOTH);
        if(q->space==4) {
            assert(q->subImage.imageRect.offset.x==2*rack::tile+4 && q->pose.position.z<0);
        } else assert(q->space==3);
        submittedSpace[i-1]=q->space;
        assert(q->subImage.swapchain==5 && q->size.width>0);stored[i-1]=q->pose;sizes[i-1]=q->size;tiles[i-1]=q->subImage.imageRect;
    }
    return XR_SUCCESS;
}
XrResult XRAPI_CALL poll(XrInstance,XrEventDataBuffer* e){
    if(!stageChange) return XR_EVENT_UNAVAILABLE;
    stageChange=false;auto* change=reinterpret_cast<XrEventDataReferenceSpaceChangePending*>(e);
    change->type=XR_TYPE_EVENT_DATA_REFERENCE_SPACE_CHANGE_PENDING;change->session=2;
    change->referenceSpaceType=XR_REFERENCE_SPACE_TYPE_STAGE;change->changeTime=changeTime;
    change->poseValid=changeValid;change->poseInPreviousSpace=changePose;return XR_SUCCESS;
}
XrResult XRAPI_CALL api(XrInstance,const char* name,PFN_xrVoidFunction* f){
#define ENTRY(n,fn) if(!std::strcmp(name,n)){*f=reinterpret_cast<PFN_xrVoidFunction>(fn);return XR_SUCCESS;}
    ENTRY("xrSuggestInteractionProfileBindings",suggestBindings) ENTRY("xrStringToPath",stringPath)
    ENTRY("xrPathToString",pathString) ENTRY("xrGetCurrentInteractionProfile",profile)
    ENTRY("xrCreateActionSpace",actionSpace) ENTRY("xrGetActionStateFloat",getFloat)
    ENTRY("xrGetActionStateBoolean",getButton)
    ENTRY("xrDestroyInstance",destroyInstance) ENTRY("xrCreateSession",session) ENTRY("xrDestroySession",destroySession)
    ENTRY("xrEndFrame",end) ENTRY("xrPollEvent",poll) ENTRY("xrCreateReferenceSpace",space) ENTRY("xrDestroySpace",freeSpace)
    ENTRY("xrLocateSpace",locate) ENTRY("xrGetSystemProperties",properties) ENTRY("xrEnumerateSwapchainFormats",formats)
    ENTRY("xrCreateSwapchain",chain) ENTRY("xrDestroySwapchain",freeChain) ENTRY("xrEnumerateSwapchainImages",images)
    ENTRY("xrAcquireSwapchainImage",acquire) ENTRY("xrWaitSwapchainImage",wait) ENTRY("xrReleaseSwapchainImage",release)
#undef ENTRY
    *f=nullptr;return XR_ERROR_FUNCTION_UNSUPPORTED;
}
// Blend real samples from the uploaded atlas over two known scene colors.
// Dark-minus-light contrast isolates alpha from the tint used for the line.
void checkRackBlend(float opacity) {
    using Microsoft::WRL::ComPtr;
    const char shader[]=R"(
        Texture2D<float4> atlas;
        float4 vs(uint i : SV_VertexID) : SV_Position {
            return float4(i==1 ? 3 : -1, i==2 ? -3 : 1, 0, 1);
        }
        float4 ps(float4 p : SV_Position) : SV_Target {
            static const int2 texels[6]={int2(192,5),int2(960,764),int2(4,960),int2(0,192),int2(10,400),int2(192,576)};
            return atlas.Load(int3(texels[(int)p.x],0));
        })";
    ComPtr<ID3DBlob> vsCode,psCode;
    assert(SUCCEEDED(D3DCompile(shader,sizeof(shader),nullptr,nullptr,nullptr,"vs","vs_4_0",0,0,&vsCode,nullptr)));
    assert(SUCCEEDED(D3DCompile(shader,sizeof(shader),nullptr,nullptr,nullptr,"ps","ps_4_0",0,0,&psCode,nullptr)));
    ComPtr<ID3D11VertexShader> vs;
    ComPtr<ID3D11PixelShader> ps;
    assert(SUCCEEDED(device->CreateVertexShader(vsCode->GetBufferPointer(),vsCode->GetBufferSize(),nullptr,&vs)));
    assert(SUCCEEDED(device->CreatePixelShader(psCode->GetBufferPointer(),psCode->GetBufferSize(),nullptr,&ps)));
    ComPtr<ID3D11ShaderResourceView> atlas;
    assert(SUCCEEDED(device->CreateShaderResourceView(texture,nullptr,&atlas)));
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width=6;desc.Height=desc.ArraySize=desc.MipLevels=desc.SampleDesc.Count=1;
    desc.Format=DXGI_FORMAT_R32G32B32A32_FLOAT;desc.BindFlags=D3D11_BIND_RENDER_TARGET;
    ComPtr<ID3D11Texture2D> target,readback;
    ComPtr<ID3D11RenderTargetView> view;
    assert(SUCCEEDED(device->CreateTexture2D(&desc,nullptr,&target)));
    assert(SUCCEEDED(device->CreateRenderTargetView(target.Get(),nullptr,&view)));
    desc.Usage=D3D11_USAGE_STAGING;desc.BindFlags=0;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    assert(SUCCEEDED(device->CreateTexture2D(&desc,nullptr,&readback)));
    D3D11_BLEND_DESC blend{};auto& rt=blend.RenderTarget[0];
    rt.BlendEnable=TRUE;rt.SrcBlend=rt.SrcBlendAlpha=D3D11_BLEND_ONE;
    rt.DestBlend=rt.DestBlendAlpha=D3D11_BLEND_INV_SRC_ALPHA;rt.BlendOp=rt.BlendOpAlpha=D3D11_BLEND_OP_ADD;
    rt.RenderTargetWriteMask=D3D11_COLOR_WRITE_ENABLE_ALL;
    ComPtr<ID3D11BlendState> state;assert(SUCCEEDED(device->CreateBlendState(&blend,&state)));
    D3D11_VIEWPORT viewport{0,0,6,1,0,1};context->RSSetViewports(1,&viewport);
    context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    context->VSSetShader(vs.Get(),nullptr,0);context->PSSetShader(ps.Get(),nullptr,0);
    context->PSSetShaderResources(0,1,atlas.GetAddressOf());
    context->OMSetRenderTargets(1,view.GetAddressOf(),nullptr);context->OMSetBlendState(state.Get(),nullptr,~0u);
    float black[6]{},coverage[6]{};
    for(float background:{0.f,.60f}) {
        float scene[]={background,background,background,1};
        context->ClearRenderTargetView(view.Get(),scene);context->Draw(3,0);
        context->CopyResource(readback.Get(),target.Get());D3D11_MAPPED_SUBRESOURCE mapped{};
        assert(SUCCEEDED(context->Map(readback.Get(),0,D3D11_MAP_READ,0,&mapped)));
        for(int i=0;i<6;i++){
            const float* rgb=static_cast<const float*>(mapped.pData)+4*i;
            if(background==0) {
                black[i]=rgb[1];
                // The ordinary line tint's green channel is ~0.084 in linear light.
                if(i<2) assert(std::abs(rgb[1]-.0844f*opacity)<.0021f);
                if(opacity>0 && i==2) assert(rgb[0]>rgb[2]);
            } else coverage[i]=1-(rgb[1]-black[i])/background;
        }
        context->Unmap(readback.Get(),0);
    }
    for(int i=0;i<3;++i) assert(std::abs(coverage[i]-opacity)<.0021f);
    assert(std::abs(1-(1-coverage[3])*(1-coverage[3])-opacity)<.0041f);
    assert(std::abs(coverage[4])<.0001f && black[4]==0);
    assert(std::abs(coverage[5]-opacity)<.0021f);
    std::printf("GPU blend: opacity=%.3f frame/top/post=%.4f/%.4f/%.4f line_green_over_black=%.5f format=%u\n",
                opacity,coverage[0],coverage[1],coverage[2],black[0],unsigned(rackFormat));
    context->ClearState();
}
void sendPacket(SOCKET sock,const char* data,int length) {
    sockaddr_in addr{};addr.sin_family=AF_INET;addr.sin_port=htons(37942);addr.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
    assert(sendto(sock,data,length,0,reinterpret_cast<sockaddr*>(&addr),sizeof(addr))==length);
}
void sendAnchor(SOCKET sock,unsigned id,std::uint64_t generation=0){
    char packet[32]="RKA1";FILETIME ft;GetSystemTimePreciseAsFileTime(&ft);
    ULARGE_INTEGER v;v.LowPart=ft.dwLowDateTime;v.HighPart=ft.dwHighDateTime;
    auto stamp=(v.QuadPart-116444736000000000ULL)/10;float xy[]={.20f,-.10f};
    std::memcpy(packet+4,&id,4);std::memcpy(packet+8,&stamp,8);std::memcpy(packet+16,xy,8);
    if(generation) {
        std::memcpy(packet,"RKB2",4);std::memcpy(packet+24,&generation,8);
    }
    sendPacket(sock,packet,generation?32:24);
}
}
int main(int argc,char** argv){
    assert(argc==2 || argc==3);bool cameraReplay=argc==3 && !std::strcmp(argv[2],"--camera-replay");bool handTest=argc==3 && !std::strcmp(argv[2],"--hand-corner");
    bool commandTest=argc==3 && !std::strcmp(argv[2],"--footprint-command");
    bool footprint=commandTest || (argc==3 && !std::strcmp(argv[2],"--footprint"));
    bool active=argc==2 || cameraReplay || handTest || footprint;HMODULE dll=LoadLibraryA(argv[1]);assert(dll);
    auto raw=GetProcAddress(dll,"xrNegotiateLoaderApiLayerInterface");assert(raw);
    PFN_xrNegotiateLoaderApiLayerInterface negotiate;std::memcpy(&negotiate,&raw,sizeof(raw));
    XrNegotiateLoaderInfo loader{XR_LOADER_INTERFACE_STRUCT_LOADER_INFO,XR_LOADER_INFO_STRUCT_VERSION,sizeof(loader),1,1,XR_MAKE_VERSION(1,0,0),XR_CURRENT_API_VERSION};
    XrNegotiateApiLayerRequest la{XR_LOADER_INTERFACE_STRUCT_API_LAYER_REQUEST,XR_API_LAYER_INFO_STRUCT_VERSION,sizeof(la)};
    // Run from a temporary working directory with the opt-in INI installed.
    assert(GetPrivateProfileIntA("RackGhost","Enabled",0,".\\Data\\NVSE\\Plugins\\TTWVRWebcamWalk.ini")==unsigned(active));
    SetEnvironmentVariableW(L"XR_ENABLE_API_LAYERS",L"XR_APILAYER_existing");
    NVSE nv{1,0x040020d0,0,0,nullptr,nullptr,query,handle};
    bool (__cdecl* load)(NVSE*){};auto loadRaw=GetProcAddress(dll,"NVSEPlugin_Load");
    std::memcpy(&load,&loadRaw,sizeof(load));assert(load && load(&nv));
    wchar_t names[512]{};GetEnvironmentVariableW(L"XR_ENABLE_API_LAYERS",names,512);
    assert(wcsstr(names,L"XR_APILAYER_existing"));
    assert((wcsstr(names,L"XR_APILAYER_TTWVR_webcam_rack")!=nullptr)==active);
    assert(negotiate(&loader,"XR_APILAYER_TTWVR_webcam_rack",&la)==XR_SUCCESS);
    XrApiLayerNextInfo link{};link.nextGetInstanceProcAddr=api;link.nextCreateApiLayerInstance=instance;
    XrApiLayerCreateInfo create{};create.nextInfo=&link;XrInstance inst{};XrInstanceCreateInfo ii{XR_TYPE_INSTANCE_CREATE_INFO};
    assert(la.createApiLayerInstance(&ii,&create,&inst)==XR_SUCCESS);
    auto resolve=[&](const char* name,auto& fp){PFN_xrVoidFunction p{};assert(la.getInstanceProcAddr(inst,name,&p)==XR_SUCCESS);std::memcpy(&fp,&p,sizeof(fp));};
    PFN_xrCreateSession cs;PFN_xrDestroySession ds;PFN_xrEndFrame ef;PFN_xrPollEvent pe;PFN_xrDestroyInstance di;
    resolve("xrCreateSession",cs);resolve("xrDestroySession",ds);resolve("xrEndFrame",ef);resolve("xrPollEvent",pe);resolve("xrDestroyInstance",di);
    assert(SUCCEEDED(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_WARP,nullptr,0,nullptr,0,D3D11_SDK_VERSION,&device,nullptr,&context)));
    XrGraphicsBindingD3D11KHR b{XR_TYPE_GRAPHICS_BINDING_D3D11_KHR};b.device=device;
    XrSessionCreateInfo si{XR_TYPE_SESSION_CREATE_INFO};si.next=&b;si.systemId=1;XrSession s{};assert(cs(inst,&si,&s)==XR_SUCCESS);
    XrCompositionLayerProjection game{XR_TYPE_COMPOSITION_LAYER_PROJECTION};
    auto layer=reinterpret_cast<const XrCompositionLayerBaseHeader*>(&game);
    XrFrameEndInfo frame{XR_TYPE_FRAME_END_INFO};frame.displayTime=11;frame.layerCount=1;frame.layers=&layer;
    auto submit=[&](unsigned count){assert(ef(s,&frame)==XR_SUCCESS);assert(submitted==count);};
    submit(1);
    if(!active) {
        assert(created==0 && spaces==0 && ds(s)==XR_SUCCESS && di(inst)==XR_SUCCESS);
        context->Release();device->Release();
        std::puts("Disabled INI: existing layer settings and original submission preserved.");
        return 0;
    }
    if(handTest || footprint) {
        PFN_xrSuggestInteractionProfileBindings registerBindings;
        resolve("xrSuggestInteractionProfileBindings",registerBindings);
        XrActionSuggestedBinding bindings[]={{20,3},{20,4},{21,5},{21,6}};
        XrInteractionProfileSuggestedBinding bp{XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING};
        bp.interactionProfile=41;bp.countSuggestedBindings=4;bp.suggestedBindings=bindings;
        assert(registerBindings(inst,&bp)==XR_SUCCESS);
        Message loaded{"NVSE",8,0,reinterpret_cast<void*>(1)};assert(listener);listener(&loaded);
        if(footprint) {
            const char* ini=".\\Data\\NVSE\\Plugins\\TTWVRWebcamWalk.ini";
            auto frames=[&](int count,unsigned layers) {
                for(int i=0;i<count;++i){frame.displayTime+=20000000;submit(layers);}
            };
            rack::Anchor base{2,-3,.63f};
            auto pair=[&](float lx,float lz,float rx,float rz){
                grips[0]=rack::translate(base,lx,1.05f,lz);grips[1]=rack::translate(base,rx,1.16f,rz);
            };
            auto squeeze=[&](bool down){pressure[0]=pressure[1]=down?1.f:0.f;};
            head.position=rack::translate(base,0,1.65f,.60f);
            head.orientation=rack::yawRotation(-2.f);
            pair(-.49f,0,.49f,0);squeeze(true);frames(52,3);
            int firstBand=tiles[0].offset.x;frames(17,3);assert(tiles[0].offset.x!=firstBand);
            squeeze(false);frames(2,3);squeeze(true);frames(40,3);frames(1,6);
            assert(std::abs(stored[0].position.x-grips[0].x)<.0002f);
            frames(50,6); // Holding continuously cannot confirm the next pair.
            squeeze(false);frames(1,6);squeeze(true);frames(45,6); // Same pair is rejected.
            char record[128]{};GetPrivateProfileStringA("RackGhostFit","InteriorV1","",record,sizeof(record),ini);
            assert(!record[0]);squeeze(false);frames(1,6);
            // Player has turned around, so the controllers are reversed; front is asymmetric.
            pair(.47f,1.41f,-.51f,1.45f);
            gripTracked[1]=false;squeeze(true);frames(45,5);gripTracked[1]=true;frames(50,6);
            squeeze(false);frames(1,6);squeeze(true);frames(40,6);frames(1,6);
            assert(submittedSpace[4]==4 && tiles[4].offset.y==rack::tile+200+76);
            // Check the actual GPU atlas. Each of the three lines contains bright glyphs.
            {D3D11_TEXTURE2D_DESC desc{};texture->GetDesc(&desc);desc.Usage=D3D11_USAGE_STAGING;
             desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;desc.BindFlags=0;
             ID3D11Texture2D* staging=nullptr;assert(SUCCEEDED(device->CreateTexture2D(&desc,nullptr,&staging)));
             context->CopyResource(staging,texture);D3D11_MAPPED_SUBRESOURCE m{};
             assert(SUCCEEDED(context->Map(staging,0,D3D11_MAP_READ,0,&m)));
             for(int panel=0;panel<2;++panel) for(int line=0;line<3;++line){unsigned white=0,dark=0;
                 for(int y=0;y<23;++y) for(int x=0;x<tiles[4].extent.width;++x) {
                     auto row=static_cast<const unsigned char*>(m.pData)+(rack::tile+200+76*panel+3+23*line+y)*m.RowPitch;
                     auto v=row[4*(tiles[4].offset.x+x)];white+=v>180;dark+=v<30;
                 }
                 assert(white>70 && dark>1000);
             }
             context->Unmap(staging,0);staging->Release();}
            // The saved footprint stays visible while the player marks the overhead bar.
            pair(-.42f,.85f,.44f,.90f);grips[0].y=1.93f;grips[1].y=1.99f;
            frames(50,7);
            char top[192]{};
            auto readTop=[&](){return GetPrivateProfileStringA("RackGhostFit","TopBarV1","",top,sizeof(top),ini);};
            assert(!readTop()); // Entering with grips already held only previews the segment.
            squeeze(false);frames(1,7);squeeze(true);frames(18,7);
            gripTracked[0]=false;frames(2,6);gripTracked[0]=true;frames(45,7);
            assert(!readTop());squeeze(false);frames(1,7);squeeze(true);frames(40,7);
            assert(!readTop());frames(1,7);assert(readTop());
            // Verify against independently transformed endpoints, including the tilt.
            auto checkBar=[&](){
                auto a=rack::translate(base,-.42f,1.93f,.85f),b=rack::translate(base,.44f,1.99f,.90f);
                auto p=stored[5].position;auto q=stored[5].orientation;float len=sizes[5].width;
                assert(std::abs(p.x-(a.x+b.x)/2)+std::abs(p.y-(a.y+b.y)/2)+std::abs(p.z-(a.z+b.z)/2)<.0002f);
                assert(std::abs(len*(1-2*(q.y*q.y+q.z*q.z))-(b.x-a.x))<.0002f);
                assert(std::abs(len*2*(q.x*q.y+q.z*q.w)-(b.y-a.y))<.0002f);
                assert(std::abs(len*2*(q.x*q.z-q.y*q.w)-(b.z-a.z))<.0002f);
                assert(tiles[5].offset.y==2*rack::tile-6);
            };
            checkBar();assert(submittedSpace[4]==3);
            auto closeEnough=[](float a,float b){return std::abs(a-b)<.0003f;};
            auto check=[&](){
                auto left=rack::translate(base,-.50f,1.02f,.725f);
                auto front=rack::translate(base,-.02f,1.02f,1.43f);
                assert(closeEnough(stored[0].position.x,left.x) && closeEnough(stored[0].position.z,left.z));
                assert(closeEnough(stored[3].position.x,front.x) && closeEnough(stored[3].position.z,front.z));
                assert(closeEnough(sizes[2].width,.98f) && closeEnough(sizes[3].width,std::hypot(.98f,.04f)));
                assert(closeEnough(sizes[0].width,std::hypot(.02f,1.45f)));
            };
            check();
            changeTime=frame.displayTime+20000000;stageChange=changeValid=true;
            constexpr float quarterTurn=1.57079632679f;
            changePose={rack::yawRotation(quarterTurn),{.35f,.15f,-.25f}};
            XrEventDataBuffer changeEvent{XR_TYPE_EVENT_DATA_BUFFER};assert(pe(inst,&changeEvent)==XR_SUCCESS);
            base={-(base.z+.25f),base.x-.35f,base.yaw-quarterTurn,base.y-.15f};
            head.position=rack::translate(base,0,1.65f,.6f);frames(1,7);check();checkBar();
            GetPrivateProfileStringA("RackGhostFit","InteriorV1","",record,sizeof(record),ini);assert(record[0]);
            assert(ds(s)==XR_SUCCESS && !spaces && !texture);
            // A new room has a different origin/yaw and only the rear pair is sampled.
            assert(cs(inst,&si,&s)==XR_SUCCESS);base={-.8f,1.2f,-.9f};
            head.position=rack::translate(base,0,1.65f,.5f);pair(-.35f,0,.35f,0);
            squeeze(false);frames(1,3);squeeze(true);frames(50,3); // Saved width mismatch.
            squeeze(false);frames(1,3);pair(.49f,0,-.49f,0);squeeze(true);frames(40,3);frames(1,7);
            pair(-.35f,.45f,.35f,.46f);frames(5,7);check();checkBar();
            if(commandTest){
                // Isolated loopback test, run only when the real game is closed.
                SOCKET client=socket(AF_INET,SOCK_DGRAM,IPPROTO_UDP);assert(client!=INVALID_SOCKET);
                DWORD timeout=1000;setsockopt(client,SOL_SOCKET,SO_RCVTIMEO,reinterpret_cast<char*>(&timeout),sizeof(timeout));
                auto status=[&](const char* tag,unsigned count){
                    char probe[8]="RKQ2";unsigned cookie=12345;std::memcpy(probe+4,&cookie,4);
                    sendPacket(client,probe,8);frames(1,count);char out[16]{};
                    assert(recv(client,out,16,0)==16 && !std::memcmp(out,tag,4) && !std::memcmp(out+4,probe+4,4));
                    std::uint64_t gen;std::memcpy(&gen,out+8,8);return gen;
                };
                auto gen=status("RKTD",7);
                char req[16]="RKTR";req[4]=1;std::memcpy(req+8,&gen,8);
                sendPacket(client,req,16);frames(1,6);check();assert(status("RKTP",6)!=gen);
                assert(GetPrivateProfileIntA("RackGhostFit","TopBarRetry",0,ini)==1 && submittedSpace[4]==4);
                // The reported failure: lose the floor origin during a requested redo,
                // then return to the rear posts while the previous bar is still on disk.
                pair(-.49f,0,.49f,0);squeeze(false);
                changeTime=frame.displayTime+20000000;changeValid=false;stageChange=true;
                XrEventDataBuffer lost{XR_TYPE_EVENT_DATA_BUFFER};assert(pe(inst,&lost)==XR_SUCCESS);
                frames(1,4);assert(submittedSpace[2]==4 && tiles[2].offset.y==rack::tile+200);
                squeeze(true);frames(40,4);frames(1,6);assert(status("RKTP",6));check();
                // Also exit while waiting. On restart, the saved old bar must not finish the retry.
                closesocket(client);assert(ds(s)==XR_SUCCESS && !spaces && !texture);
                assert(cs(inst,&si,&s)==XR_SUCCESS);squeeze(false);frames(1,4);
                squeeze(true);frames(40,4);frames(1,6);assert(submittedSpace[4]==4 && readTop());
                client=socket(AF_INET,SOCK_DGRAM,IPPROTO_UDP);assert(client!=INVALID_SOCKET);
                setsockopt(client,SOL_SOCKET,SO_RCVTIMEO,reinterpret_cast<char*>(&timeout),sizeof(timeout));
                status("RKTP",6);
                squeeze(false);frames(1,6);pair(-.42f,.85f,.44f,.90f);grips[0].y=1.93f;grips[1].y=1.99f;
                squeeze(true);frames(41,7);status("RKTD",7);checkBar();assert(submittedSpace[4]==3);
                assert(GetPrivateProfileIntA("RackGhostFit","TopBarRetry",1,ini)==0);
                // Upgrade a profile with a saved footprint and top bar, then move only its rear upright.
                WSADATA clientNet{};assert(WSAStartup(MAKEWORD(2,2),&clientNet)==0);
                auto readFit=[&](const char* key) {
                    char value[192]{};
                    GetPrivateProfileStringA("RackGhostFit",key,"",value,sizeof(value),ini);
                    return std::string(value);
                };
                const auto originalFit=readFit("InteriorV1"),originalTop=readFit("TopBarV1");
                assert(!originalFit.empty() && !originalTop.empty());
                assert(WritePrivateProfileStringA("RackGhost","MeasureRearPost","1",ini));
                auto placeRearCorners=[&](unsigned pending,unsigned completed){
                    pair(-.49f,0,.49f,0);squeeze(false);frames(1,pending);
                    squeeze(true);frames(40,pending);frames(1,completed);
                };
                auto stack=[&](float depth){
                    grips[0]=rack::translate(base,.09f,1.20f,depth+.01f);
                    grips[1]=rack::translate(base,.07f,.89f,depth-.01f);
                };
                auto checkPost=[&](unsigned i,float depth){
                    auto p=rack::translate(base,.08f,1.02f,depth);
                    assert(submittedSpace[i]==3 && tiles[i].offset.x==0 && tiles[i].offset.y==2*rack::tile);
                    assert(closeEnough(stored[i].position.x,p.x) && closeEnough(stored[i].position.z,p.z));
                    assert(closeEnough(stored[i].position.y,p.y) && closeEnough(sizes[i].height,2.04f));
                };
                assert(ds(s)==XR_SUCCESS && cs(inst,&si,&s)==XR_SUCCESS);
                placeRearCorners(3,7);status("RKPP",7);checkBar();
                assert(submittedSpace[4]==4 && tiles[4].offset.y==2*rack::tile+4);
                stack(-.60f);frames(46,8);assert(readFit("RearPostV1").empty()); // still holding from last step
                squeeze(false);frames(1,8);squeeze(true);frames(12,8);
                gripTracked[1]=false;frames(1,7);gripTracked[1]=true;frames(43,8);
                assert(readFit("RearPostV1").empty());
                squeeze(false);frames(1,8);squeeze(true);frames(41,8);
                auto originalPost=readFit("RearPostV1");assert(!originalPost.empty());
                auto postGen=status("RKPD",8);checkBar();checkPost(6,-.60f);
                char redo[16]="RKRR";redo[4]=1;std::memcpy(redo+8,&postGen,8);
                sendPacket(client,redo,16);frames(1,8);status("RKPP",8);
                assert(GetPrivateProfileIntA("RackGhostFit","RearPostRetry",0,ini)==1);
                // Reopen before finishing the retry, then verify it resumes in a shifted room.
                assert(ds(s)==XR_SUCCESS && cs(inst,&si,&s)==XR_SUCCESS);
                base={.65f,-1.1f,.50f};head.position=rack::translate(base,0,1.65f,.5f);
                placeRearCorners(4,7);status("RKPP",7);checkBar();
                stack(-.42f);squeeze(false);frames(1,8);squeeze(true);frames(41,8);
                status("RKPD",8);checkPost(6,-.42f);
                assert(readFit("RearPostV1")!=originalPost && readFit("InteriorV1")==originalFit && readFit("TopBarV1")==originalTop);
                assert(GetPrivateProfileIntA("RackGhostFit","RearPostRetry",1,ini)==0);
                // A smaller layer budget keeps the physical upright and the saved top bar.
                assert(ds(s)==XR_SUCCESS);capacity=7;assert(cs(inst,&si,&s)==XR_SUCCESS);
                placeRearCorners(3,7);status("RKPD",7);checkPost(4,-.42f);checkBar();capacity=16;
                char originalOpacity[32]{};
                GetPrivateProfileStringA("RackGhost","Opacity","0.055",originalOpacity,sizeof(originalOpacity),ini);
                struct BlendCase { const char* opacity; DXGI_FORMAT format; };
                for(auto test:{BlendCase{"0.055",DXGI_FORMAT_R8G8B8A8_UNORM_SRGB},
                               BlendCase{"0",DXGI_FORMAT_R8G8B8A8_UNORM_SRGB},
                               BlendCase{"0.20",DXGI_FORMAT_B8G8R8A8_UNORM},
                               BlendCase{"0.055",DXGI_FORMAT_B8G8R8A8_UNORM_SRGB},
                               BlendCase{"0.055",DXGI_FORMAT_R8G8B8A8_UNORM}}){
                    assert(ds(s)==XR_SUCCESS);rackFormat=test.format;
                    assert(WritePrivateProfileStringA("RackGhost","Opacity",test.opacity,ini));
                    assert(cs(inst,&si,&s)==XR_SUCCESS);placeRearCorners(3,8);
                    checkRackBlend(std::strtof(test.opacity,nullptr));
                }
                rackFormat=DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
                assert(WritePrivateProfileStringA("RackGhost","Opacity",originalOpacity,ini));
                assert(WritePrivateProfileStringA("RackGhost","MeasureRearPost","0",ini));
                closesocket(client);
                WSACleanup();
                std::puts("Rear upright passed: offset, tracking loss, persistent retry, saved geometry and layer budget.");
            }
            assert(ds(s)==XR_SUCCESS && !spaces && !texture);
            // Reuse a saved footprint with both controller rectangles suppressed.
            assert(WritePrivateProfileStringA("RackGhost","ShowHandMarkers","0",ini));
            assert(WritePrivateProfileStringA("RackGhostFit","TopBarV1",nullptr,ini));assert(!readTop());
            assert(cs(inst,&si,&s)==XR_SUCCESS);pair(-.49f,0,.49f,0);
            squeeze(false);frames(8,1);squeeze(true);frames(40,1);frames(1,6);check();
            pair(-.25f,.55f,.30f,.62f);gripTracked[0]=gripTracked[1]=false;
            frames(4,6);check();
            assert(WritePrivateProfileStringA("RackGhost","ShowHandMarkers",nullptr,ini));
            char reread[128]{};GetPrivateProfileStringA("RackGhostFit","InteriorV1","",reread,sizeof(reread),ini);
            assert(!std::strcmp(reread,record));
            assert(ds(s)==XR_SUCCESS && !spaces && !texture && di(inst)==XR_SUCCESS);
            context->Release();device->Release();
            std::puts("Interior footprint passed: pending markers, captured rear edge, rejected duplicate, tracking loss, four measured corners, tilted overhead clearance bar and rear-only reuse in a new room.");
            return 0;
        }
        rack::Anchor expected{2.f,-3.f,.63f};
        for(int mask:{1,2,3}) {
            if(mask!=1) assert(cs(inst,&si,&s)==XR_SUCCESS);
            head.position=rack::translate(expected,0,1.67f,0);
            head.orientation=rack::yawRotation(mask==3?-1.f:expected.yaw);
            grips[0]=rack::translate(expected,-.575f+.06f,1.1f,-.55f+.06f);
            grips[1]=rack::translate(expected,mask==3?.05f:.575f-.06f,1.35f,-.55f+.06f);
            const int side=mask==2?1:0;
            auto frames=[&](int count,unsigned layers){
                for(int i=0;i<count;++i) {frame.displayTime+=20000000;submit(layers);}
            };
            pressure[0]=pressure[1]=1;frames(55,1); // Already squeezing on entry.
            pressure[0]=pressure[1]=0;frames(2,1);
            pressure[0]=float(mask&1);pressure[1]=float((mask>>1)&1);
            gripTracked[side]=false;frames(45,1);gripTracked[side]=true;
            frames(40,1);frames(1,7);
            assert(std::hypot(stored[4].position.x-expected.x,stored[4].position.z-expected.z)<.001f);
            assert(std::abs(stored[4].position.y-.008f)<.0001f);
            auto rotation=rack::yawRotation(expected.yaw);
            assert(std::abs(stored[2].orientation.y-rotation.y)<.001f);
            grips[side].x+=.35f;frames(55,7);
            assert(std::abs(stored[4].position.x-expected.x)<.001f);
            assert(ds(s)==XR_SUCCESS && !spaces && !texture);
        }
        assert(di(inst)==XR_SUCCESS);context->Release();device->Release();
        std::puts("Controller rack: left and right corner, two-hand rail heading, tracking loss, grip release and fixed stereo position passed.");
        return 0;
    }
    if(cameraReplay) {
        Message loaded{"NVSE",8,0,reinterpret_cast<void*>(1)};assert(listener);listener(&loaded);
        auto deadline=GetTickCount64()+35000;
        while(GetTickCount64()<deadline && submitted==1) {
            ++frame.displayTime;
            assert(ef(s,&frame)==XR_SUCCESS);
            Sleep(8);
        }
        bool aligned=submitted==7 && created==1 && released==1;
        std::printf("External tracker stereo submission: %s, center XZ %.3f %.3f\n",
                    aligned?"accepted":"timed out",stored[4].position.x,stored[4].position.z);
        assert(ds(s)==XR_SUCCESS && di(inst)==XR_SUCCESS);
        context->Release();device->Release();
        return aligned?0:1;
    }
    WSADATA ws;assert(!WSAStartup(MAKEWORD(2,2),&ws));SOCKET client=socket(AF_INET,SOCK_DGRAM,IPPROTO_UDP);
    DWORD timeout=1000;setsockopt(client,SOL_SOCKET,SO_RCVTIMEO,reinterpret_cast<const char*>(&timeout),sizeof(timeout));
    auto queryRoom=[&](unsigned layers,bool needsAlignment)->std::uint64_t{
        char probe[8]="RKQ2";std::uint32_t cookie=6793;
        std::memcpy(probe+4,&cookie,4);sendPacket(client,probe,8);submit(layers);
        char status[16]{};int n=recv(client,status,sizeof(status),0);
        if(!needsAlignment){assert(n==SOCKET_ERROR && WSAGetLastError()==WSAETIMEDOUT);return 0;}
        assert(n==16 && !std::memcmp(status,"RKN2",4) && !std::memcmp(status+4,probe+4,4));
        std::uint64_t generation;std::memcpy(&generation,status+8,8);assert(generation);return generation;
    };
    queryRoom(1,false); // Projected title menu with a tracked headset.
    Message loaded{"NVSE",8,0,reinterpret_cast<void*>(1)};assert(listener);listener(&loaded);
    auto firstRoom=queryRoom(1,true);
    sendAnchor(client,7,firstRoom);submit(7);
    char ack[8];assert(recv(client,ack,8,0)==8 && !std::memcmp(ack,"RKO1",4));
    queryRoom(7,false);
    assert(created==1 && released==1);auto center=stored[4].position;
    char cm[32];GetPrivateProfileStringA("RackGhost","CenterRightCm","0",cm,sizeof(cm),
                                         ".\\Data\\NVSE\\Plugins\\TTWVRWebcamWalk.ini");
    float offset=.01f*std::strtof(cm,nullptr);
    assert(std::abs(center.x-(.77f+offset))<.001 && std::abs(center.z-2.11f)<.001);
    head.position.x+=.35f;head.orientation=rack::yawRotation(1.4f);submit(7);
    assert(center.x==stored[4].position.x && center.z==stored[4].position.z);
    D3D11_TEXTURE2D_DESC desc;texture->GetDesc(&desc);desc.Usage=D3D11_USAGE_STAGING;desc.BindFlags=0;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    ID3D11Texture2D* copy=nullptr;assert(SUCCEEDED(device->CreateTexture2D(&desc,nullptr,&copy)));
    context->CopyResource(copy,texture);D3D11_MAPPED_SUBRESOURCE map{};assert(SUCCEEDED(context->Map(copy,0,D3D11_MAP_READ,0,&map)));
    char configured[32]{};
    GetPrivateProfileStringA("RackGhost","Opacity","0.055",configured,sizeof(configured),".\\Data\\NVSE\\Plugins\\TTWVRWebcamWalk.ini");
    float opacity=std::strtof(configured,nullptr);
    int outlineAlpha=std::lround(255*opacity);
    unsigned ink=0,amber=0;
    for(UINT y=0;y<desc.Height;y++) for(UINT x=0;x<desc.Width;x++){
        auto alpha=static_cast<unsigned char*>(map.pData)[y*map.RowPitch+4*x+3];
        auto rgb=static_cast<unsigned char*>(map.pData)+y*map.RowPitch+4*x;
        assert(!alpha || alpha==outlineAlpha);
        if(alpha && rgb[0]>rgb[1]){
            assert(x>=2*rack::tile && y<rack::tile);
            assert(std::abs(int(x)-5*rack::tile/2)<rack::tile/24);
            assert(rgb[0]>rgb[1] && rgb[1]>rgb[2]);
            ++amber;
        } else if(alpha){assert(alpha==outlineAlpha);++ink;}
    }
    assert(amber>300 && ink>1000 && ink<desc.Height*desc.Width/10);context->Unmap(copy,0);copy->Release();
    tracked=false;submit(1);tracked=true;submit(7);
    auto queueChange=[&](XrTime at,bool valid,XrPosef pose) {
        stageChange=true;changeTime=at;changeValid=valid;changePose=pose;
        XrEventDataBuffer event{XR_TYPE_EVENT_DATA_BUFFER};assert(pe(inst,&event)==XR_SUCCESS);
    };
    const XrPosef identity{{0,0,0,1},{}};
    XrPosef previous[6];std::copy_n(stored,6,previous);
    // The two notifications arrive before either new origin takes effect.
    queueChange(15,true,{rack::yawRotation(1.57079633f),{.4f,.05f,-.3f}});
    queueChange(16,true,identity);
    frame.displayTime=14;submit(7);assert(stored[4].position.x==center.x);
    for(XrTime t:{15,16}) {
        frame.displayTime=t;submit(7);
        for(int i=0;i<6;++i) {
            auto before=previous[i].position, after=stored[i].position;
            assert(std::abs(.4f+after.z-before.x)<.001f);
            assert(std::abs(.05f+after.y-before.y)<.001f);
            assert(std::abs(-.3f-after.x-before.z)<.001f);
        }
    }
    queryRoom(7,false);
    queueChange(18,false,identity);queueChange(20,false,identity);
    frame.displayTime=18;submit(1);
    auto newRoom=queryRoom(1,true);assert(newRoom!=firstRoom);
    frame.displayTime=20;assert(queryRoom(1,true)==newRoom);
    sendAnchor(client,8,firstRoom);submit(1); // Delayed sample from the old room.
    sendAnchor(client,7);submit(1);sendAnchor(client,8);submit(7);
    assert(created==1 && released==1);assert(ds(s)==XR_SUCCESS && !texture && !spaces);
    stageAvailable=false;assert(cs(inst,&si,&s)==XR_SUCCESS);submit(1);assert(ds(s)==XR_SUCCESS);
    assert(di(inst)==XR_SUCCESS);context->Release();device->Release();closesocket(client);WSACleanup();
    std::printf("Windows D3D11 rack test passed: %u faint pixels; both eyes, room anchor, tracking loss, recenter and passthrough verified.\n",ink);
}
