// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "OriginalWalking.h"
#include "PhysicalGait.h"
#include <windows.h>
#include <cstdlib>
#include <cwctype>
#include <string>

namespace walk {
inline constexpr wchar_t gameIni[]=L".\\Data\\NVSE\\Plugins\\TTWVRPhysicalWalking.ini";

inline std::wstring userIni(const wchar_t* name) {
    wchar_t local[MAX_PATH]{};
    const DWORD n=GetEnvironmentVariableW(L"LOCALAPPDATA",local,MAX_PATH);
    if (!n || n>=MAX_PATH) return {};
    return std::wstring(local)+L"\\WebcamWalk\\"+name;
}

inline Mode readGameMode() {
    wchar_t mode[32]{};
    const auto preference=userIni(L"walking.ini");
    if (!preference.empty())
        GetPrivateProfileStringW(L"Walking",L"Mode",L"",mode,32,preference.c_str());
    if (!*mode) GetPrivateProfileStringW(L"Walking",L"Mode",L"",mode,32,gameIni);
    if (!*mode) GetPrivateProfileStringW(L"Walking",L"Mode",L"",mode,32,L".\\Data\\NVSE\\Plugins\\TTWVRWebcamWalk.ini");
    if (!lstrcmpiW(mode,L"Physical")) return Mode::Physical;
    if (!lstrcmpiW(mode,L"Webcam")) return Mode::Webcam;
    if (!lstrcmpiW(mode,L"Combined")) return Mode::Combined;
    return Mode::Original;
}

inline OriginalOptions readOriginalOptions(const wchar_t* installedIni=nullptr) {
    OriginalOptions o;
    const std::wstring path=installedIni && GetFileAttributesW(installedIni)!=INVALID_FILE_ATTRIBUTES
        ? std::wstring(installedIni) : userIni(L"original-walking.ini");
    if (path.empty()) return o;
    auto number=[&](const wchar_t* key, double fallback, double lower, double upper) {
        wchar_t buffer[64]{}, *end=nullptr;
        const auto count=GetPrivateProfileStringW(L"Original",key,L"",buffer,64,path.c_str());
        if (!count || count>=63) return fallback;
        const double value=std::wcstod(buffer,&end);
        if (end==buffer) return fallback;
        while (std::iswspace(*end)) ++end;
        return !*end && std::isfinite(value) && value>=lower && value<=upper ? value : fallback;
    };
    o.velocitySensitivity=number(L"VelocitySensitivity",o.velocitySensitivity,.01,25.);
    o.minimumMotion=number(L"MinimumHeadMotion",o.minimumMotion,0.,5.);
    o.stickDeadzone=number(L"StickDeadzone",o.stickDeadzone,0.,.95);
    o.strideSmoothing=number(L"StrideSmoothingMs",o.strideSmoothing*1000.,0.,600.)/1000.;
    o.autoSprint=number(L"AutoSprint",o.autoSprint,0.,1.)==1.;
    o.gradualSprint=number(L"GradualSprint",o.gradualSprint,0.,1.)==1.;
    o.sprintConsumesAP=number(L"SprintConsumesAP",o.sprintConsumesAP,0.,1.)==1.;
    o.fullSprintPace=number(L"FullSprintPace",o.fullSprintPace,1.1,8.);
    o.sprintVelocity=number(L"SprintVelocity",o.sprintVelocity,0.,50.);
    o.sprintDelay=number(L"SprintDelayMs",0.,0.,5000.)/1000.;
    return o;
}
}
