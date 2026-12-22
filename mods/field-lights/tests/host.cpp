// SPDX-License-Identifier: GPL-3.0-only
// Windows-only fixture. Map the real TTWVR.dll without starting it, install the
// controller hooks and run the native holster maths through the replaced call.
#include "../src/Input.cpp"
#include <cstdio>
#define CHECK(expr) do { if (!(expr)) { std::printf("FAIL line %d: %s\n", __LINE__, #expr); return 1; } } while (false)

int main(int argc,char** argv) {
    CHECK(argc==2 && LoadLibraryExA(argv[1],nullptr,DONT_RESOLVE_DLL_REFERENCES));
    CHECK(input::install([](const char* line){std::puts(line);}));
    auto& h=input::host;
    auto site=h.base+h.layout->holsters.basisCall;
    CHECK(site+5+world::field<int>(site,1)==reinterpret_cast<unsigned char*>(&input::basis));
    // One sphere 20 cm ahead of the body origin, in game units.
    const float sphere[4]={0,.2f,0,.15f}; const float units=70.f;
    std::memcpy(h.base+h.layout->holsters.slots,sphere,sizeof sphere);
    std::memcpy(h.base+h.layout->holsters.units,&units,sizeof units);
    input::nativeBasis=[](world::Ptr,input::Vec*,input::Vec*){return true;};
    input::watchHolsters(true);
    input::Vec origin{100,200,300},angles{};
    CHECK(input::basis(nullptr,&origin,&angles) && input::lastCenters);
    auto c=input::centers[0];
    std::printf("center %.2f %.2f %.2f\n",c.x,c.y,c.z);
    CHECK(c.valid() && std::abs((c-origin).length()-.2f*units)<.01f);
    h.base[h.layout->primary.active]=1; int hand=1; std::memcpy(h.base+h.layout->primary.hand,&hand,4);
    auto item=reinterpret_cast<unsigned char*>(0x1234); std::memcpy(h.base+h.layout->primary.object,&item,4);
    CHECK(controller::heldObject(h,1)==item && !controller::heldObject(h,0));
    h.base[h.layout->rtReady]=1; CHECK(input::rtReady());
    h.base[h.layout->holsters.editStates+24]=1; CHECK(input::editing());
    std::puts("PASS field light hooks, holster centers, held object and ray tracing state");
}
