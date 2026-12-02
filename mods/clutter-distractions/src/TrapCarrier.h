// SPDX-License-Identifier: GPL-3.0-only
#pragma once
namespace trap {
// The condition-specific inventory forms carry all the weight.
// Save the hotkey before taking away the placement tool. Native hotkeys live
// on inventory instances, so a newly granted tool needs its assignment back.
constexpr char grantCarrier[]=R"(ref tool
ref stock
int remember
int copies
int tools
int slot
begin Function {tool stock remember}
 let copies := player.GetItemCount stock
 let tools := player.GetItemCount tool
 if eval tools && (remember || !copies)
  let slot := 1
  while slot <= 8 && (GetHotkeyItem slot) != tool
   let slot += 1
  loop
  if slot > 8
   let slot := 0
  endif
  if eval slot != (player.AuxVarGetFlt "_TTWVRTrapHolster")
   player.AuxVarSetFlt "_TTWVRTrapHolster" slot
  endif
 endif
 if eval copies > 0 && !tools
  player.AddItem tool 1 1
  let slot := player.AuxVarGetFlt "_TTWVRTrapHolster"
  if eval slot >= 1 && slot <= 8
   if eval !(GetHotkeyItem slot)
    SetHotkey slot tool
   endif
  endif
  SetFunctionValue tool
 elseif eval !copies && tools
  player.RemoveItem tool tools 1
  SetFunctionValue stock
 else
  SetFunctionValue copies
 endif
end)";

constexpr char bestStock[]=R"(ref stock
ref item
int i
begin Function {stock}
 let i := ListGetCount stock
 while i > 0
  let i -= 1
  let item := ListGetNthForm stock i
  if player.GetItemCount item
   SetFunctionValue item
   return
  endif
 loop
end)";

// The player can deposit the placement tool once per click. Move one existing
// stock item to the same box, then discard the weightless inventory shortcut.
constexpr char storeCarrier[]=R"(ref box
ref tool
ref item
int tokens
int before
begin Function {box tool item}
 let tokens := box.GetItemCount tool
 if tokens < 1
  return
 endif
 if eval item
  let before := player.GetItemCount item
  player.RemoveItemTarget item box 1
  if eval player.GetItemCount item == before
   return
  endif
 endif
 box.RemoveItem tool tokens 1
 SetFunctionValue 1
end)";

constexpr char placeCarrier[]=R"(ref tool
ref stock
ref item
ref cellRef
int fx
int fy
int fz
int count
int latched
int yaw16
float px
float py
float pz
float highZ
float lowZ
float hit
float yaw
begin Function {tool stock fx fy fz latched yaw16}
 if eval player.GetEquippedWeapon != tool || !player.IsWeaponOut
  return
 endif
 let count := player.GetItemCount stock
 if count < 1
  return
 endif
 let px := fx / 16.0
 let py := fy / 16.0
 let pz := fz / 16.0
 let highZ := pz + 10
 let lowZ := pz - 8
 let hit := GetP2PRayCastRange px py highZ px py lowZ 6
 if eval hit > 0 && lowZ + hit + 3 > pz
  let pz := lowZ + hit + 3
 endif
 let cellRef := player.GetParentCell
 let item := PlaceAtCell stock 1 cellRef px py pz
 if eval !item
  return
 endif
 if latched
  let yaw := yaw16 / 16.0
 else
  let yaw := player.GetAngle Z + 90
 endif
 item.SetAngle Z yaw
 item.SetPosEx px py pz
 player.RemoveItem stock 1 1
 if eval player.GetItemCount stock != (count - 1)
  item.Disable
  item.MarkForDelete
  return
 endif
 if latched
  item.AuxVarSetFlt "_TTWVRClutterPlaced" 2
 endif
 ; TTWVR owns the inventory equip for a holster draw. Sheathe the carrier
 ; after placement without removing its equipped inventory instance.
 player.HolsterWeapon
 SetFunctionValue item
end)";
}
