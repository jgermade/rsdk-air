/* Sonic 1 for the nativemd module (nativemd_game.h). SPDX-License-Identifier: MIT */
#include "nativemd_game.h"
#include "sonic1.h"

const RsdkairNmdGame rsdkair_nmd_game = {
    .id = "sonic1md",
    .title = "Sonic 1 (Mega Drive)",
    .rom = "sonic1.bin",
    .game = &sonic1_game,
    .smoothing = 0,
    .mods_defaults = s1_mods_play_defaults,
    .mods_from_args = s1_mods_from_args,
};
