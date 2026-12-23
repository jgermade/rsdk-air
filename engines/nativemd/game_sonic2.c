/* Sonic 2 for the nativemd module (nativemd_game.h). SPDX-License-Identifier: MIT */
#include "nativemd_game.h"
#include "sonic2.h"

const RsdkairNmdGame rsdkair_nmd_game = {
    .id = "sonic2md",
    .title = "Sonic 2 (Mega Drive)",
    .rom = "sonic2.bin",
    .game = &sonic2_game,
    .smoothing = 1, /* soft edges, as s2-play */
    .mods_defaults = s2_mods_play_defaults,
    .mods_from_args = s2_mods_from_args,
};
