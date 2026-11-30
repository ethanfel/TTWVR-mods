#pragma once
#include "World.h"
namespace input {
struct Hand { bool tracked{},grip{},trigger{},action{}; noise::Vec pos{},angle{}; world::Ptr held{},pulling{}; int slot=-1; };
bool install(void (*log)(const char*));
bool rtReady();
#ifdef FIELD_LIGHTS_SMOKE
void testInputStatus(unsigned& age,unsigned& bits,unsigned& validity,unsigned& poses);
#endif
Hand read(int hand);
void consume(unsigned grips,unsigned triggers,unsigned actions=0);
bool editing();
void watchHolsters(bool active);
using BankForm=int(__cdecl*)(int,int);
void connectBank(BankForm query,unsigned token);
void clearReservations();
void reserveSlot(int hand,int slot,bool primary);
}
