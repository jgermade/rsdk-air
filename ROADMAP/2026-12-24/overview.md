# rsdk-air — nativeMD on every platform (2026-12-24)

Follows [`../2026-12-23/overview.md`](../2026-12-23/overview.md); the plans it lists still apply.

## Done

- v0.0.8: the RSDK / nativeMD choice and the `roms/` folder; nativeMD on Linux, macOS, Android.
- nativeMD on Windows, on the branches of nativemd and rsdk-air.
- The launcher remembers the last version played.

## Next

```mermaid
gantt
    title nativeMD on every platform
    dateFormat YYYY-MM-DD
    excludes weekends
    section Merge
    nativemd's Windows branch, then move the pin  :m1, 2026-12-28, 1d
    rsdk-air's branch and a release               :m2, after m1, 1d
    section Verify by playing
    Android device (both games, touch, sound)     :v1, after m2, 2d
    Windows and macOS (sound, pads)               :v2, after m2, 2d
    Real Data.rsdk files and SonicDefinitive.md   :v3, after m2, 1d
```

## Risks

- `third_party/nativemd` is pinned to a commit of a branch until nativemd is merged; after a
  squash, keep that branch until the pin moves.
- Nobody has listened to the sound on Windows, macOS or Android yet.
