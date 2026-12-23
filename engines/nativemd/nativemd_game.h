/*
 * What differs between the games of nativemd-hedge, for the module (nativemd_module.cpp).
 * Each module links one game: both games' C uses the same names.
 *
 * SPDX-License-Identifier: MIT (this file)
 */
#ifndef RSDKAIR_NATIVEMD_GAME_H
#define RSDKAIR_NATIVEMD_GAME_H

#include <nativemd/nativemd.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct RsdkairNmdGame {
    const char *id;        /* the catalog's id (src/core/catalog.cpp) */
    const char *title;
    const char *rom;       /* the ROM's file name in the data folder */
    const nmd_game *game;
    int smoothing;         /* the default picture smoothing (nmd_set_smoothing) */
    void (*mods_defaults)(void);                   /* the players' defaults (s1-play, s2-play) */
    void (*mods_from_args)(int argc, char **argv); /* argv[0] is skipped */
} RsdkairNmdGame;

extern const RsdkairNmdGame rsdkair_nmd_game;

#ifdef __cplusplus
}
#endif

#endif
