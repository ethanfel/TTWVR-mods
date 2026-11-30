// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "GameScript.h"
namespace game {
extern Scripts* api;
struct Action { const char *name,*source; void* compiled{}; };
bool compileActions();
extern Action mode, index, stock, kit, seed, draw, stow, pose, park, release, light, showEmitter, ray, remove,
    attachFlame, removeFlame, swap, retireToken, slots, primaryFavorite, registry, regSize, regRead, regErase, state, readState, battery, repair,
    lampRead, lampWrite, sounds, measure, crosshair, contact, workbench;
template<class... Args> Value call(Action& fn, Args... args) {
    Value result{};
    if (fn.compiled) api->call(fn.compiled,nullptr,nullptr,&result,sizeof...(args),args...);
    return result;
}
}