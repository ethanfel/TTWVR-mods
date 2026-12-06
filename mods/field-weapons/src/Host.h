// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "Motion.h"
namespace host {
using Ptr = unsigned char*;
struct Input { bool tracked, grip, keep; };
// TTWVR 1.1.8 and 1.1.9 use this value type when transferring a gun between hands.
struct ReloadState {
    int live{};
    unsigned char magazine{1}, padding[3]{};
    int magazineRounds{};
    unsigned char chamber{}, slideLocked{}, slideForward{}, triggerLatch{};
    float action{};
    unsigned char actionFlags[4]{1,1,1,0};
    int spent{};
    unsigned char chambers[16]{};
    int chamberIndex{};
    unsigned char openFlags[4]{};

    // TTWVR marks a detachable magazine as absent during ejection. A saved
    // weapon can then retain at most its chambered round.
    bool reconcileMagazine() {
        if (magazine || live<=1) return false;
        magazine=1;
        magazineRounds=live-(chamber ? 1 : 0);
        return true;
    }
};
static_assert(sizeof(ReloadState)==0x34);
bool readReload(Ptr gun,ReloadState& state);
bool installChamberCheck(bool (*tracksWeapon)(Ptr));
bool rememberReload(Ptr gun,Ptr ammo,const ReloadState& state,int numberedSlot=0);
bool readHolsterReload(Ptr gun,int numberedSlot,unsigned& ammoID,ReloadState& state);
bool rememberEmptyHolster(Ptr gun,Ptr ammo,int numberedSlot,const ReloadState& state);
void applyReload(Ptr player,Ptr gun);
#ifdef FIELD_WEAPONS_CLASSIC
inline constexpr bool classicEdition=true;
#else
inline constexpr bool classicEdition=false;
#endif
bool connect();
bool enableClassicDrops();
bool enableWornMelee();
void setWornFist(int hand,Ptr form);
bool primaryHolster(int hand,int slot);
bool pouchSpot(Ptr pc,Vec& center,float& radius);
bool reloadHandBusy(Ptr pc,int hand,Ptr gun);
bool pairFist(int hand,Ptr fist,Ptr gun);
struct FistPull { Ptr primary{},form{},stack{}; int hand{-1},slot{}; };
FistPull takeFistPull();
void finishFistStow(int hand);
bool fistReach(int hand,float& physicalCm,float& wristCm,float& headToGripCm);
void gripOpened(int hand);
void forgetReleasedFavourite(int slot,Ptr form);
const char* version();
bool nativeDrops();
using NativePickup=void (*)(Ptr world, bool taken);
using NativeEquip=bool (__cdecl*)(Ptr,Ptr,Ptr);
bool observeNativeInventory(NativePickup onPickup,NativeEquip deferEquip);
bool restoreNativeWeapon(Ptr player,Ptr gun,Ptr stack);
bool emptyNativeMagazine(Ptr player,Ptr gun,Ptr ammo);
struct Drop { unsigned reference{}, base{}; Vec velocity{}; int slot{}; unsigned pickedReference{}; };
// Drain releases observed on TTWVR's physics path on the NVSE game thread.
using DropBatch=std::array<Drop,16>;
unsigned drainDrops(DropBatch& out);
void resetDrops();
bool observeReloadSlots(int (*slotForWornCopy)(Ptr));
bool observeHolsters();
using PouchLog=void (*)(const char*,...);
bool observePouchReturns(PouchLog trace=nullptr);
unsigned takePouchReturn(unsigned kind);
int recentHolster(int hand);
int recentFistDraw(int hand,Ptr form);
int holsterAt(Ptr player,int hand);
int returnHolsterAt(Ptr player,int hand,bool releasing);
void forgetHolsters();
bool timedInputActive();
Input input(int hand);
Ptr held(int hand);
enum class Handoff { none, native, atGrip };
int explicitDrawHand();
Handoff handoff(Ptr pc,Ptr gun,int from,bool returningToHolster);
unsigned pullingReference(int hand);
bool catchLoose(Ptr pc,int hand,Ptr ref);
bool pose(int hand,Vec& point,Vec& angles);
bool take(int hand);
bool draw(int hand, Ptr weapon);
int drawHand();
}
