// SPDX-License-Identifier: GPL-3.0-only
#include <cstdio>
#include <initializer_list>
#include "Actions.h"
namespace game {
Scripts* api;
#define ACTION(key,script) Action key{#key,script}
ACTION(mode,"begin Function {}\n if eval (GetActiveMenuMode == 0 || GetActiveMenuMode == 1004) && !player.GetDead\n  SetFunctionValue 1\n endif\nend");
ACTION(index,"begin Function {}\n SetFunctionValue (GetModIndex \"TTWVRFieldLights.esp\")\nend");
ACTION(stock,"ref item\nbegin Function {item}\n SetFunctionValue (player.GetItemCount item)\nend");
ACTION(kit,R"(ref torch
ref flare
ref cellItem
int includeTorch
begin Function {torch flare cellItem includeTorch}
 if eval !(player.AuxVarGetFlt "_FieldLightsTestKit1")
  player.AddItem flare 5 1
  if includeTorch
   player.AddItem torch 1 1
   player.AddItem cellItem 2 1
  endif
  player.AuxVarSetFlt "_FieldLightsTestKit1" 1
 endif
end)");
ACTION(seed,R"(ref box
ref lamp
ref flare
ref batteryForm
int includeTorch
begin Function {box lamp flare batteryForm includeTorch}
 if eval box && (box.GetParentCell == player.GetParentCell) && !(box.AuxVarGetFlt "_FieldLightsStock1")
  box.AddItem flare 3 1
  if includeTorch
   box.AddItem lamp 1 1
   box.AddItem batteryForm 1 1
  endif
  box.AuxVarSetFlt "_FieldLightsStock1" 1
 endif
end)");
ACTION(retireToken,R"(ref token
int count
begin Function {token}
 let count := player.GetItemCount token
 if count > 0
  player.RemoveItem token count 1
 endif
end)");
ACTION(primaryFavorite,"int slot\nbegin Function {slot}\n SetFunctionValue (GetHotkeyItem slot)\nend");
ACTION(slots,R"(ref token
ref item
int slot
begin Function {token item}
 if eval (player.GetItemCount item) && !(player.GetItemCount token)
  player.AddItem token 1 1
 endif
 let slot := 1
 while slot <= 8
  if eval (GetHotkeyItem slot) == token
   SetFunctionValue slot
   return
  endif
  let slot += 1
 loop
end)");
ACTION(draw,R"(ref item
ref placedBase
ref parent
ref made
int px
int py
int pz
int n
int last
int isTorch
begin Function {item px py pz isTorch placedBase}
 let n := player.GetItemCount item
 if n < 1
  return
 endif
 let parent := player.GetParentCell
 let made := PlaceAtCell placedBase 1 parent (px / 16.0) (py / 16.0) (pz / 16.0)
 if eval !made
  return
 endif
 player.RemoveItem item 1 1
 if eval (player.GetItemCount item) != n - 1
  made.Disable
  made.MarkForDelete
  return
 endif
 let last := (player.AuxVarSize "_FieldLightsCharge") - 1
 if eval isTorch && last >= 0
  made.AuxVarSetFlt "_FieldLightsState1" 0
  made.AuxVarSetFlt "_FieldLightsState1" (player.AuxVarGetFlt "_FieldLightsCharge" last) 1
  made.AuxVarSetFlt "_FieldLightsState1" (player.AuxVarGetFlt "_FieldLightsWear" last) 2
  player.AuxVarErase "_FieldLightsCharge" last
  player.AuxVarErase "_FieldLightsWear" last
 endif
 SetFunctionValue made
end)");
ACTION(stow,R"(ref item
ref base
int isTorch
int n
begin Function {item base isTorch}
 let n := player.GetItemCount base
 player.AddItem base 1 1
 if eval (player.GetItemCount base) != n + 1
  return
 endif
 if isTorch
  player.AuxVarSetFlt "_FieldLightsCharge" (item.AuxVarGetFlt "_FieldLightsState1" 1) -1
  player.AuxVarSetFlt "_FieldLightsWear" (item.AuxVarGetFlt "_FieldLightsState1" 2) -1
 endif
 item.Disable
 item.MarkForDelete
 SetFunctionValue 1
end)");
ACTION(pose,R"(ref item
int x
int y
int z
int pitch
int roll
int yaw
int freeze
begin Function {item x y z pitch roll yaw freeze}
 if freeze
  item.SetCollProp "FieldLight" 8 5
 endif
 item.SetAngleEx (pitch / 16.0) (roll / 16.0) (yaw / 16.0)
 item.SetPosEx (x / 16.0) (y / 16.0) (z / 16.0)
end)");
ACTION(park,R"(ref item
begin Function {item}
 item.SetCollProp "FieldLight" 8 5
 item.SetCollLayer "FieldLight" 15
end)");
ACTION(release,R"(ref item
int vx
int vy
int vz
begin Function {item vx vy vz}
 item.SetCollLayer "FieldLight" 10
 item.SetCollProp "FieldLight" 8 3
 SetFunctionValue (item.SetLinearVelocity "FieldLight" (vx / 16.0) (vy / 16.0) (vz / 16.0))
end)");
ACTION(light,R"(ref base
ref lamp
ref parent
int x
int y
int z
begin Function {base parent lamp x y z}
 if eval !lamp
  let lamp := PlaceAtCell base 1 parent (x / 16.0) (y / 16.0) (z / 16.0)
 elseif eval (lamp.GetParentCell) != parent
  lamp.MoveToCell parent (x / 16.0) (y / 16.0) (z / 16.0)
 else
  lamp.SetPosEx (x / 16.0) (y / 16.0) (z / 16.0)
 endif
 SetFunctionValue lamp
end)");
ACTION(attachFlame,"ref item\nbegin Function {item}\n SetFunctionValue (AttachModel item 3 \"FieldLight|FieldLights\\FlareFire.nif\")\nend");
ACTION(removeFlame,"ref item\nbegin Function {item}\n item.RemoveNifBlock \"FLFuseEffect\"\nend");
ACTION(showEmitter,"ref item\nbegin Function {item}\n item.Enable\nend");
ACTION(ray,R"(int x
int y
int z
int dx
int dy
int dz
begin Function {x y z dx dy dz}
 SetFunctionValue (GetP2PRayCastRange (x / 16.0) (y / 16.0) (z / 16.0) (dx / 16.0) (dy / 16.0) (dz / 16.0) 6)
end)");
ACTION(remove,"ref item\nbegin Function {item}\n item.Disable\n item.MarkForDelete\nend");
ACTION(swap,"ref item\nref base\nbegin Function {item base}\n item.SetBaseForm base\nend");
ACTION(registry,"ref item\nbegin Function {item}\n SetFunctionValue (player.AuxVarSetRef \"_FieldLightsWorld1\" item -1)\nend");
ACTION(regSize,"begin Function {}\n SetFunctionValue (player.AuxVarSize \"_FieldLightsWorld1\")\nend");
ACTION(regRead,"int i\nbegin Function {i}\n SetFunctionValue (player.AuxVarGetRef \"_FieldLightsWorld1\" i)\nend");
ACTION(regErase,"int i\nbegin Function {i}\n player.AuxVarErase \"_FieldLightsWorld1\" i\nend");
ACTION(state,R"(ref item
int flags
int charge
int wear
begin Function {item flags charge wear}
 item.AuxVarSetFlt "_FieldLightsState1" flags
 item.AuxVarSetFlt "_FieldLightsState1" charge 1
 item.AuxVarSetFlt "_FieldLightsState1" wear 2
end)");
ACTION(readState,R"(ref item
int i
begin Function {item i}
 if eval (item.AuxVarSize "_FieldLightsState1") > i
  SetFunctionValue (item.AuxVarGetFlt "_FieldLightsState1" i)
 else
  SetFunctionValue -1
 endif
end)");
ACTION(battery,R"(ref supply
int n
begin Function {supply}
 let n := player.GetItemCount supply
 if n > 0
  player.RemoveItem supply 1 1
  SetFunctionValue ((player.GetItemCount supply) == n - 1)
 endif
end)");
ACTION(workbench,R"(ref target
ref bench
begin Function {bench}
 let target := GetCrosshairRef
 if eval target && (target.GetDistance player) < 160
  SetFunctionValue ((target.GetBaseObject) == bench)
 endif
end)");
ACTION(repair,R"(ref scrap
begin Function {scrap}
 if player.GetItemCount scrap
  player.RemoveItem scrap 1 1
  SetFunctionValue 1
 endif
end)");
ACTION(lampRead,R"(ref item
int slot
begin Function {item slot}
 SetFunctionValue (item.AuxVarGetRef "_FieldLightsEmitter1" slot)
end)");
ACTION(lampWrite,R"(ref item
ref lamp
int slot
int n
begin Function {item slot lamp}
 let n := item.AuxVarSize "_FieldLightsEmitter1"
 while n <= slot
  item.AuxVarSetFlt "_FieldLightsEmitter1" 0 -1
  let n += 1
 loop
 if eval lamp
  item.AuxVarSetRef "_FieldLightsEmitter1" lamp slot
 else
  item.AuxVarSetFlt "_FieldLightsEmitter1" 0 slot
 endif
end)");
ACTION(sounds,"ref item\nref sfx\nbegin Function {item sfx}\n item.PlaySound3D sfx\nend");
ACTION(measure,R"(ref who
int mode
begin Function {mode}
 if mode == 0
  SetFunctionValue (player.GetActorLightAmount)
  return
 endif
 let who := GetCrosshairRef
 if eval who && who.IsActor
  if mode == 1
   SetFunctionValue (who.GetDetectionValue player)
  else
   SetFunctionValue who
  endif
 endif
end)");
ACTION(crosshair,"begin Function {}\n SetFunctionValue (GetCrosshairRef)\nend");
ACTION(contact,"ref item\nbegin Function {item}\n SetFunctionValue (ar_Size (item.GetContactRefs))\nend");
bool compileActions() {
    for(auto fn:{&mode,&index,&stock,&kit,&seed,&draw,&stow,&pose,&park,&release,&light,&attachFlame,&removeFlame,&showEmitter,&ray,&remove,&swap,
                 &retireToken,&slots,&primaryFavorite,&registry,&regSize,&regRead,&regErase,&state,&readState,&battery,&repair,
                 &lampRead,&lampWrite,&sounds,&measure,&crosshair,&contact,&workbench}) {
        fn->compiled=api->compile(fn->source);
        if(!fn->compiled) {
            if(auto f=std::fopen("TTWVRFieldLights.log","a")){std::fprintf(f,"compile_failed=%s\n",fn->name);std::fclose(f);}
            return false;
        }
    }
    return true;
}
}