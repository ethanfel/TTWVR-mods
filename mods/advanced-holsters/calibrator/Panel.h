// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <windows.h>
#include <d3d11.h>
#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

inline void checkXr(XrResult result, const char* call) {
    if (XR_FAILED(result)) throw std::runtime_error(std::string(call)+" failed ("+std::to_string(result)+")");
}
#define XR_CHECK(call) checkXr((call),#call)

class Panel {
    static constexpr int width=1280, height=560;
    HDC dc{};
    HBITMAP bitmap{};
    HFONT font{}, heading{};
    HGDIOBJ originalBitmap{}, originalFont{};
    std::uint32_t* pixels{};
    XrSwapchain chain{};
    std::vector<XrSwapchainImageD3D11KHR> images;
    bool swapColors{};
    std::string last;
public:
    XrCompositionLayerQuad layer{XR_TYPE_COMPOSITION_LAYER_QUAD};
    void create(XrSession session,XrSpace view) {
        uint32_t count;
        XR_CHECK(xrEnumerateSwapchainFormats(session,0,&count,nullptr));
        std::vector<int64_t> formats(count);
        XR_CHECK(xrEnumerateSwapchainFormats(session,count,&count,formats.data()));
        int64_t chosen = 0;
        for (auto f : formats) {
            if (f==DXGI_FORMAT_B8G8R8A8_UNORM_SRGB || f==DXGI_FORMAT_B8G8R8A8_UNORM ||
                f==DXGI_FORMAT_R8G8B8A8_UNORM || f==DXGI_FORMAT_R8G8B8A8_UNORM_SRGB) {chosen=f;break;}
        }
        if (!chosen) throw std::runtime_error("No supported 8-bit panel format.");
        swapColors=chosen==DXGI_FORMAT_R8G8B8A8_UNORM || chosen==DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
        XrSwapchainCreateInfo ci{XR_TYPE_SWAPCHAIN_CREATE_INFO};
        ci.usageFlags=XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT; ci.format=chosen;
        ci.sampleCount=ci.faceCount=ci.arraySize=ci.mipCount=1;
        ci.width=width; ci.height=height;
        XR_CHECK(xrCreateSwapchain(session,&ci,&chain));
        XR_CHECK(xrEnumerateSwapchainImages(chain,0,&count,nullptr));
        images.assign(count,{XR_TYPE_SWAPCHAIN_IMAGE_D3D11_KHR});
        XR_CHECK(xrEnumerateSwapchainImages(chain,count,&count,reinterpret_cast<XrSwapchainImageBaseHeader*>(images.data())));
        layer.space=view; layer.eyeVisibility=XR_EYE_VISIBILITY_BOTH;
        layer.subImage.swapchain=chain; layer.subImage.imageRect.extent={width,height};
        layer.pose.orientation.w=1; layer.pose.position={0,.04f,-1.45f}; layer.size={1.16f,.5075f};
        dc=CreateCompatibleDC(nullptr);
        BITMAPINFO info{}; info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);
        info.bmiHeader.biWidth=width; info.bmiHeader.biHeight=-height;
        info.bmiHeader.biPlanes=1; info.bmiHeader.biBitCount=32; info.bmiHeader.biCompression=BI_RGB;
        bitmap=CreateDIBSection(dc,&info,DIB_RGB_COLORS,reinterpret_cast<void**>(&pixels),nullptr,0);
        if (!dc || !bitmap) throw std::runtime_error("Could not create the instruction panel.");
        originalBitmap=SelectObject(dc,bitmap);
        font=CreateFontA(-42,0,0,0,FW_NORMAL,0,0,0,DEFAULT_CHARSET,0,0,ANTIALIASED_QUALITY,0,"Segoe UI");
        heading=CreateFontA(-53,0,0,0,FW_SEMIBOLD,0,0,0,DEFAULT_CHARSET,0,0,ANTIALIASED_QUALITY,0,"Segoe UI");
        originalFont=SelectObject(dc,font);
        SetBkMode(dc,TRANSPARENT);
    }
    void update(ID3D11DeviceContext* context,const std::string& message) {
        if (message==last) return;
        RECT rect{0,0,width,height};
        HBRUSH bg=CreateSolidBrush(RGB(22,28,30));
        FillRect(dc,&rect,bg); DeleteObject(bg);
        SetTextColor(dc,RGB(246,192,109)); SelectObject(dc,heading);
        rect={54,39,width-45,112}; DrawTextA(dc,"Holster reach",-1,&rect,DT_LEFT|DT_NOPREFIX);
        SetTextColor(dc,RGB(239,244,237)); SelectObject(dc,font);
        rect={54,133,width-45,height-20}; DrawTextA(dc,message.c_str(),-1,&rect,DT_LEFT|DT_WORDBREAK|DT_NOPREFIX);
        GdiFlush();
        for (int i=0;i<width*height;++i) {
            auto c=pixels[i];
            pixels[i]=0xff000000u|(swapColors? ((c&255)<<16)|(c&0xff00)|((c>>16)&255) : c);
        }
        uint32_t index;
        XrSwapchainImageAcquireInfo ac{XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO};
        XR_CHECK(xrAcquireSwapchainImage(chain,&ac,&index));
        XrSwapchainImageWaitInfo wait{XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO}; wait.timeout=XR_INFINITE_DURATION;
        XR_CHECK(xrWaitSwapchainImage(chain,&wait));
        context->UpdateSubresource(images[index].texture,0,nullptr,pixels,width*4,0);
        context->Flush();
        XrSwapchainImageReleaseInfo rel{XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};
        XR_CHECK(xrReleaseSwapchainImage(chain,&rel));
        last=message;
    }
    ~Panel() {
        if(dc && originalFont) SelectObject(dc,originalFont);
        if(dc && originalBitmap) SelectObject(dc,originalBitmap);
        if(font) DeleteObject(font);
        if(heading) DeleteObject(heading);
        if(bitmap) DeleteObject(bitmap);
        if(dc) DeleteDC(dc);
        if(chain) xrDestroySwapchain(chain);
    }
};

