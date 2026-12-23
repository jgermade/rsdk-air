# rsdk-air — nativemd and the game files folder (2026-12-23)

Adds to [`../2026-11-20/overview.md`](../2026-11-20/overview.md),
[`../2026-11-21/overview.md`](../2026-11-21/overview.md) and
[`../2026-11-22/in-game-menu.md`](../2026-11-22/in-game-menu.md), which still apply.

## Goals

- Sonic 1 and Sonic 2 offer two versions on one cover: **RSDK** (RSDKv4) and **nativeMD**
  (the Mega Drive game, nativemd-hedge's C on the nativemd engine).
- One folder for the player's files, `<data folder>/roms/`, each with a name of its own;
  `games/<id>/` stays as the fallback.

## Done

- Modules `nativemd_sonic1` and `nativemd_sonic2` (Linux built and played; Android compiled).
- The version choice in the picker, for keyboard, pad, mouse and touch.
- `roms/`, with engine ABI 5 (`data_file`), and Sonic 1 Definitive's sprites from it.

## Next

```mermaid
gantt
    title nativemd in rsdk-air
    dateFormat YYYY-MM-DD
    excludes weekends
    section Upstream
    Merge nativemd's asm coroutines, move the pin :u1, 2026-12-28, 1d
    section Verify
    Android device (both games, touch)            :v1, after u1, 2d
    macOS build and run                           :v2, after u1, 1d
    Real Data.rsdk files from roms/               :v3, after u1, 1d
    section Windows
    Coroutine back end in nativemd                :w1, after v1, 3d
    MSVC build of both games                      :w2, after w1, 4d
```

## Risks

- `third_party/nativemd` is pinned to a commit of a branch. If that branch is squashed or
  deleted before the pin moves, fresh clones cannot fetch it.
- MSVC has never compiled nativemd-hedge's C.
