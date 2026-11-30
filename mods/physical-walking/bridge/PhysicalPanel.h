// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <winsock2.h>
#include <windows.h>
#include <d3d11.h>
#include <wrl/client.h>
#define XR_USE_PLATFORM_WIN32
#define XR_USE_GRAPHICS_API_D3D11
#include <openxr_platform.h>
#include <array>
#include <vector>
#include <stdexcept>
#include <string>
#include <algorithm>
#include <cstdio>

namespace lab {
inline void check(XrResult result,const char* where) {
    if (XR_FAILED(result)) throw std::runtime_error(std::string(where)+" (OpenXR "+std::to_string(result)+")");
}
inline void gpu(HRESULT result,const char* where) {
    if (FAILED(result)) throw std::runtime_error(std::string(where)+" (HRESULT "+std::to_string(result)+")");
}
using Microsoft::WRL::ComPtr;

struct Panel {
    static constexpr int width=640, panelH=320, floorH=192, markerY=panelH+floorH, markerH=64, height=markerY+markerH;
    HDC dc=nullptr;
    HBITMAP bmp=nullptr;
    HFONT font=nullptr;
    HGDIOBJ oldBmp=nullptr,oldFont=nullptr;
    unsigned* bits=nullptr;
    std::vector<unsigned> upload=std::vector<unsigned>(width*height);
    XrSwapchain chain=XR_NULL_HANDLE;
    std::vector<XrSwapchainImageD3D11KHR> images;
    bool bgra=false;
    void open(XrSession session) {
        uint32_t n=0;
        check(xrEnumerateSwapchainFormats(session,0,&n,nullptr),"query image formats");
        std::vector<int64_t> formats(n);
        check(xrEnumerateSwapchainFormats(session,n,&n,formats.data()),"image formats");
        int64_t chosen=0;
        for (auto candidate : {DXGI_FORMAT_B8G8R8A8_UNORM_SRGB,DXGI_FORMAT_R8G8B8A8_UNORM_SRGB,
                               DXGI_FORMAT_B8G8R8A8_UNORM,DXGI_FORMAT_R8G8B8A8_UNORM})
            if (std::find(formats.begin(),formats.end(),candidate)!=formats.end()) {chosen=candidate;break;}
        if (!chosen) throw std::runtime_error("No compatible RGBA swapchain format");
        bgra=chosen==DXGI_FORMAT_B8G8R8A8_UNORM_SRGB || chosen==DXGI_FORMAT_B8G8R8A8_UNORM;
        XrSwapchainCreateInfo ci{XR_TYPE_SWAPCHAIN_CREATE_INFO};
        ci.usageFlags=XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT|XR_SWAPCHAIN_USAGE_TRANSFER_DST_BIT;
        ci.format=chosen;ci.width=width;ci.height=height;ci.sampleCount=ci.arraySize=ci.faceCount=ci.mipCount=1;
        check(xrCreateSwapchain(session,&ci,&chain),"create meter texture");
        check(xrEnumerateSwapchainImages(chain,0,&n,nullptr),"query meter images");
        images.assign(n,{XR_TYPE_SWAPCHAIN_IMAGE_D3D11_KHR});
        check(xrEnumerateSwapchainImages(chain,n,&n,reinterpret_cast<XrSwapchainImageBaseHeader*>(images.data())),"meter images");
        BITMAPINFO info{};info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);info.bmiHeader.biWidth=width;
        info.bmiHeader.biHeight=-height;info.bmiHeader.biPlanes=1;info.bmiHeader.biBitCount=32;
        dc=CreateCompatibleDC(nullptr);
        bmp=CreateDIBSection(dc,&info,DIB_RGB_COLORS,reinterpret_cast<void**>(&bits),nullptr,0);
        if (!dc || !bmp || !bits) throw std::runtime_error("Could not create the meter canvas");
        oldBmp=SelectObject(dc,bmp);
        font=CreateFontA(-28,0,0,0,FW_MEDIUM,0,0,0,ANSI_CHARSET,0,0,ANTIALIASED_QUALITY,0,"Segoe UI");
        oldFont=SelectObject(dc,font);SetBkMode(dc,TRANSPARENT);SetTextColor(dc,RGB(233,239,243));
        fill(0,panelH,width,markerY,RGB(31,39,44));
        for (int i=0;i<=8;++i) {
            int y=panelH+floorH*i/8;
            fill(width*i/8,panelH,width*i/8+3,markerY,RGB(82,128,117));
            fill(0,y,width,std::min(y+2,markerY),RGB(82,128,117));
        }
        const char* names[]{"START","RIGHT","BACK","LEFT"};
        const COLORREF colors[]{RGB(40,99,80),RGB(106,76,26),RGB(89,59,88),RGB(43,78,112)};
        for (int i=0;i<4;++i) {
            RECT box{i*width/4,markerY,(i+1)*width/4,height};
            fill(box.left,box.top,box.right,box.bottom,colors[i]);
            DrawTextA(dc,names[i],-1,&box,DT_CENTER|DT_VCENTER|DT_SINGLELINE);
        }
    }
    void fill(int x,int y,int r,int b,COLORREF color) {
        RECT area{x,y,r,b};SetDCBrushColor(dc,color);FillRect(dc,&area,static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
    }
    void label(int x,int y,const char* s) { TextOutA(dc,x,y,s,lstrlenA(s)); }
    void meter(int y,const char* name,double value,COLORREF color) {
        char buf[96];std::snprintf(buf,sizeof(buf),"%s   %.2f",name,value);label(18,y,buf);
        fill(286,y+7,612,y+27,RGB(50,62,68));
        fill(286,y+7,286+int(326*std::clamp(value,0.,1.)),y+27,color);
    }
    void draw(ID3D11DeviceContext* context,const char* mode,double head,float cam,float result,
              double metres,double headingDegrees,const char* status) {
        fill(0,0,width,panelH,RGB(21,29,35));label(18,12,mode);
        meter(62,"Headset",head,RGB(99,183,225));meter(110,"Webcam",cam,RGB(205,165,89));
        meter(158,"Output",result,RGB(91,205,147));
        char buf[96];std::snprintf(buf,sizeof(buf),"Test lane   %.1f m      Heading   %+.0f deg",metres,headingDegrees);label(18,218,buf);label(18,268,status);
        GdiFlush();
        for (size_t i=0;i<upload.size();++i) {
            unsigned p=bits[i];
            upload[i]=0xff000000u | (bgra ? p : (p&0xff00u)|((p&0xffu)<<16)|((p>>16)&0xffu));
        }
        uint32_t index=0;
        XrSwapchainImageAcquireInfo ai{XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO};
        check(xrAcquireSwapchainImage(chain,&ai,&index),"acquire meter image");
        XrSwapchainImageWaitInfo wi{XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};wi.timeout=XR_INFINITE_DURATION;
        check(xrWaitSwapchainImage(chain,&wi),"wait for meter image");
        context->UpdateSubresource(images.at(index).texture,0,nullptr,upload.data(),width*4,0);
        context->Flush();
        XrSwapchainImageReleaseInfo ri{XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};
        check(xrReleaseSwapchainImage(chain,&ri),"release meter image");
    }
    ~Panel() {
        if (chain) xrDestroySwapchain(chain);
        if (dc && oldBmp) SelectObject(dc,oldBmp);
        if (dc && oldFont) SelectObject(dc,oldFont);
        if (font) DeleteObject(font);
        if (bmp) DeleteObject(bmp);
        if (dc) DeleteDC(dc);
    }
};
}
