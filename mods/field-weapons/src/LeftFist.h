// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "Game.h"
namespace leftfist {
bool install(game::Ptr host);
bool matches(game::Ptr weapon);
bool supports(game::Ptr weapon);
bool pair(int hand,game::Ptr glove,game::Ptr gun);
void update(game::Ptr player);
void select(game::Ptr weapon,bool rebuild);
#ifdef FIELD_WEAPONS_HOST_TEST
void useTestModels();
#endif
}
