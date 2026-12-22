// SPDX-License-Identifier: GPL-3.0-only
#ifdef NDEBUG
#undef NDEBUG
#endif
#include "FlareLight.cpp"
#include <cassert>

template<class T> void put(Ptr p,unsigned offset,const T& value) { std::memcpy(p+offset,&value,sizeof value); }
static Ptr __fastcall asNode(Ptr self,void*) { return self; }
int main(int argc,char** argv) {
    assert(argc==3);
    auto unsupported=reinterpret_cast<Ptr>(LoadLibraryExA(argv[2],nullptr,DONT_RESOLVE_DLL_REFERENCES));
    assert(unsupported && !install(unsupported));
    FreeLibrary(reinterpret_cast<HMODULE>(unsupported));
    auto renderer=reinterpret_cast<Ptr>(LoadLibraryExA(argv[1],nullptr,DONT_RESOLVE_DLL_REFERENCES));
    assert(renderer && install(renderer) && !install(renderer));
    auto target=reinterpret_cast<Copy>(renderer+layout->copyCall+5+get<int>(renderer,layout->copyCall+1));
    assert(target==copyLights);

    BYTE ref[0x68]{}, form[0x20]{}, loaded[0x20]{}, root[0xb0]{}, vtable[20]{}, point[0x100]{}, other[0x100]{};
    unsigned id=0x19000821;
    float room=1; gain=&room; flareId=id;
    put(ref,4,BYTE(0x3a)); put(ref,0x20,Ptr(form)); put(ref,0x64,Ptr(loaded));
    put(loaded,0x14,Ptr(root)); put(root,0,Ptr(vtable)); put(vtable,12,&asNode);
    Ptr children[]={point,other};
    put(root,0xa0,static_cast<Ptr*>(children)); put(root,0xa4,uint16_t(2)); put(root,0xa6,uint16_t(2));
    put(point,0,uintptr_t(0x109dd0c)); put(point,4,LONG(1)); put(other,0,uintptr_t(12345));
    put(form,0xc,id+1); collect(ref); assert(pending.empty());
    put(form,0xc,id); collect(ref); collect(ref);
    assert(pending.size()==1 && get<LONG>(point,4)==2); publish();

    Lamp rows[]={{{10,20,30},540,{3.5f,1.3f,.50f},4,1,{}},
                 {{11,22,33},540,{3.5f,1.3f,.50f},4,1,{}}};
    Lamp original[2],output[2]; std::memcpy(original,rows,sizeof rows);
    put(renderer,layout->lamps,static_cast<Lamp*>(rows));
    put(renderer,layout->lamps+4,rows+2);
    // Construct a one-item MSVC bucket using the same hash and lookup routines the real collector uses.
    BYTE end[16]{}, entry[16]{}; Ptr buckets[16];
    std::fill(std::begin(buckets),std::end(buckets),Ptr(end));
    put(end,0,Ptr(entry)); put(end,4,Ptr(entry)); put(entry,0,Ptr(end)); put(entry,4,Ptr(end));
    put(entry,8,Ptr(point)); put(entry,12,1);
    Ptr key=point; auto hash=hashNode(&key);
    buckets[2*(hash&7)]=buckets[2*(hash&7)+1]=entry;
    auto table=renderer+layout->map;
    put(table,4,Ptr(end)); put(table,8,1u); put(table,12,static_cast<Ptr*>(buckets)); put(table,24,7u);
    assert(rowFor(point)==1 && rowFor(other)==-1);
    for (float v : {.05f,.15f,.5f,1.f,1.5f,.15f}) {
        room=v;
        assert(target(output,rows,sizeof rows)==output);
        assert(!std::memcmp(rows,original,sizeof rows) && !std::memcmp(output,rows,sizeof(Lamp)));
        Lamp expected=rows[1];
        for (auto& color : expected.rgb) color/=room;
        assert(!std::memcmp(&output[1],&expected,sizeof(Lamp)) && matched==1);
        for (size_t c=0;c<3;++c) {
            // Helper linearization and encoding followed by the game's RT gain, isolated source.
            const float light=std::pow(.75f*output[1].rgb[c],2.2f);
            const float wall=std::pow(light,1.f/2.2f)*room;
            assert(std::fabs(wall-.75f*rows[1].rgb[c])<.00002f);
        }
    }
    put(entry,12,-1); target(output,rows,sizeof rows);
    assert(!std::memcmp(rows,output,sizeof rows) && !matched);
    clearSources(); assert(get<LONG>(point,4)==1 && publishedCount==0);
    put(entry,12,1); target(output,rows,sizeof rows); assert(!std::memcmp(rows,output,sizeof rows));
    std::puts("PASS real upload callback, native node index, exact emitter selection, unchanged other lamps, 5-150% brightness, and unload.");
    return 0;
}
