# Helix-Public

GPL-licensed **asset adapters** and **subgame modules** for the [Helix](https://github.com/thundr89/Helix) engine.

The Helix engine core is proprietary. This public repository contains the GPL archive adapters and subgame modules (`.dll` / `.so`) that communicate with the host exclusively through the public Helix C ABI (`iasset_plugin.h`, `iclient_game.h`, `iserver_game.h`).

Retail game archives and assets are never bundled; players supply their own local game installations. Missing adapter binaries cause the engine to warn rather than crash.

## Standalone archive adapters

| Target | Archives | Status |
|---|---|---|
| `hxfs_wad` | Doom / GoldSrc WAD1 / WAD2 / WAD3 | in tree |
| `hxfs_pak` | Quake 1 / 2 / GoldSrc PAK | in tree |
| `hxfs_pk3` | Quake 3 / Enemy Territory / CoD PK3 (ZIP) | in tree |
| `hxfs_pk4` | Doom 3 / Quake 4 PK4 (ZIP) | in tree |
| `hxfs_iwd` | Call of Duty IWD (ZIP) | in tree |
| `hxfs_ff` | CoD FastFile (IW3 / WaW / IW4, PC + Xenon) | in tree |

Load directly on the command line:

```sh
helix --asset-plugin hxfs_wad.dll gfx.wad
helix --asset-plugin hxfs_pak.dll pak0.pak
helix --asset-plugin hxfs_pk3.dll pak0.pk3
helix --asset-plugin hxfs_pk4.dll pak000.pk4
helix --asset-plugin hxfs_iwd.dll iw_00.iwd
helix --asset-plugin hxfs_ff.dll english.ff
```

Or declare in `{game}/gameinfo.txt`:

```
asset_plugin "hxfs_wad.dll" "gfx.wad"
asset_plugin "hxfs_pak.dll" "pak0.pak"
asset_plugin "hxfs_pk3.dll" "pak0.pk3"
asset_plugin "hxfs_pk4.dll" "pak000.pk4"
asset_plugin "hxfs_iwd.dll" "iw_00.iwd"
asset_plugin "hxfs_ff.dll" "english.ff"
```

## Subgame packs & modules

| Subgame | Game dir | Targets | Notes & Guide |
|---|---|---|---|
| **Call of Duty (2003) MP** | `hxcod` | `hxfs_cod`, `cod_sgame` | PK3/BSP/XModel/XAnim/GSC VM/bots. Default map `mp_harbor` (offline bots only). See [`hxcod/README.md`](hxcod/README.md). |
| **Call of Duty (2003) SP** | `hxcod_sp` | `hxfs_cod_sp`, `cod_sgame_sp` | Shared CoD codebase built with `COD_SINGLEPLAYER=1`. Default map `training` (`training` and `us_intro` confirmed). See [`hxcod_sp/README.md`](hxcod_sp/README.md). |
| **Counter-Strike 1.6** | `cs16` | `hxfs_cs16`, `cs16_sgame`, `cs16_cgame`, `cs16_pack` | GoldSrc BSP/MDL/WAD/SPR, weapons, buy menu, offline bots. Default map `de_dust2` (offline bots only). See [`cs16/README.md`](cs16/README.md). |
| **Call of Duty 4** | `cod4` | `hxfs_cod4`, `cod4_sgame`, `cod4_cgame`, `cod4_net_adapter` | FastFile/IWD/BSP/IWI wavelet decoder, GSC runtime, menus, opt-in net adapter. |
| **True Combat (ET 2.60b)** | `hxtc` | `hxfs_tc` | Enemy Territory PK3/BSP asset adapter. |
| **DOOM / DOOM II** | `doom` | `hxfs_doom`, `doom_sgame` | WAD map/texture adapter and server module (`src/doom/gameinfo.txt`). |
| **Half-Life 1** | `hl1` | `hl1_pack`, `hl1_sgame` | GoldSrc pack adapter and server module (`src/hl1/gameinfo.txt`). |

Shared components in `src/`:
- `src/common/hxfs_cache.c` — shared tamper-resistant subgame asset cache
- `src/iw/` — shared IW BSP, shader, sound, XAnim, and menu parsers
- `src/goldsrc/` — shared GoldSrc BSP, MDL, miptex, PAK, sky, SPR, walk, WAD, and gametype support
- `src/zip/` — shared ZIP reader (store + deflate)

## Build & test

Requires a C99 compiler, CMake ≥ 3.16, and `zlib` (`find_package(ZLIB REQUIRED)`).

```sh
cmake -B build -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
ctest --test-dir build --output-on-failure
```

- **`HELIX_ENGINE_INCLUDE`** (default: `..`) — path to the Helix SDK headers containing `helix/fs/iasset_plugin.h` (and `iclient_game.h` / `iserver_game.h`). Override with `-DHELIX_ENGINE_INCLUDE=...` when building outside `include/helix-public`.
- **`HELIX_ENGINE_BUILD`** (default: `../../build`) — target Helix build directory where built modules, `gameinfo.txt` manifests, and UI files are deployed automatically after build.

The host searches `{exe_dir}`, `{exe_dir}/{game}`, `{game}`, and `.` for shared libraries (`.dll` on Windows, `.so` on Unix/Linux).

### Targeted builds & launch examples

```sh
# Call of Duty (2003) single-player
cmake --build build --config Release --target hxfs_cod_sp cod_sgame_sp
helix --game hxcod_sp

# Call of Duty (2003) multiplayer (offline bots)
cmake --build build --config Release --target hxfs_cod cod_sgame
helix --game hxcod

# Counter-Strike 1.6 (offline bots)
cmake --build build --config Release --target hxfs_cs16 cs16_sgame cs16_cgame cs16_pack
helix --game cs16
```

For Call of Duty (2003) packs (`hxcod` / `hxcod_sp`), set `HELIX_COD_ROOT` to your retail installation's `Main` directory if automatic discovery does not find it. For `cs16`, place your own `cstrike` (and optionally `valve`) folder inside `cs16/`.

## Format notes

- **WAD**: lumps are exposed as lowercase virtual paths (`maps/e1m1/things`, `textures/conchars`).
- **PAK / PK3 / PK4 / IWD**: preserve archive paths (`maps/e1m1.bsp`, `images/loadscreen.iwi`), lowercased with `\` normalized to `/`. PK3, PK4, and IWD share the ZIP reader (store + deflate).
- **FastFile (`hxfs_ff`)**: selects a profile from magic + version (LE or BE) for extra header size, zlib vs 64 KiB raw-deflate blocks, and IW3 12-byte vs IW4 16-byte rawfiles. Signed `IWffs100` wrappers are skipped (hashes/RSA are not verified). Virtual files include `zone.bin`, `ff.profile`, and scanned rawfiles (`.gsc`, `.cfg`, …); IW4 inner-zlib rawfiles are inflated on read. Later encrypted CoD FastFiles (IW5+) are not supported.

## Documentation & licensing

- Additional technical notes live in [`docs/`](docs/): CoD4 multiplayer import, CoD4 script runtime, linked GSC runtime, and GoldSrc/CS 1.6 design notes.
- Licensed under GPL (see [`LICENSE`](LICENSE)).
- The CoD4 IWI wavelet decoder (`src/cod4/cod4_iwi_wavelet.c`) is adapted from OpenAssetTools under GNU GPL v3 (see [`COPYING.OpenAssetTools.GPL-3.0.txt`](COPYING.OpenAssetTools.GPL-3.0.txt) and [`docs/third-party-openassettools-wavelet.md`](docs/third-party-openassettools-wavelet.md)).

---

## Magyar összefoglaló

A Helix motormag zárt forrású. Ez a nyilvános repó a **GPL licencű asset adapterek és aljáték-modulok** helye, amelyek kizárólag a publikus Helix C ABI-n (`iasset_plugin.h`, `iclient_game.h`, `iserver_game.h`) keresztül kommunikálnak a motorral.

- **Önálló archívum-adapterek:** `hxfs_wad` (WAD1/2/3), `hxfs_pak` (PAK), `hxfs_pk3` (PK3), `hxfs_pk4` (PK4), `hxfs_iwd` (IWD) és `hxfs_ff` (CoD FastFile: IW3/WaW/IW4 PC+Xenon; IW5+ titkosított FF nem támogatott).
- **Aljáték-csomagok és modulok:**
  - **Call of Duty (2003) MP (`hxcod`):** `hxfs_cod`, `cod_sgame` — offline, botokkal (`hxcod/README.md`).
  - **Call of Duty (2003) SP (`hxcod_sp`):** `hxfs_cod_sp`, `cod_sgame_sp` — `training` és `us_intro` igazolt (`hxcod_sp/README.md`).
  - **Counter-Strike 1.6 (`cs16`):** `hxfs_cs16`, `cs16_sgame`, `cs16_cgame`, `cs16_pack` — offline, botokkal (`cs16/README.md`).
  - **Call of Duty 4 (`cod4`):** `hxfs_cod4`, `cod4_sgame`, `cod4_cgame`, `cod4_net_adapter`.
  - **True Combat (`hxtc`):** `hxfs_tc`.
  - **DOOM / DOOM II (`doom`):** `hxfs_doom`, `doom_sgame`.
  - **Half-Life 1 (`hl1`):** `hl1_pack`, `hl1_sgame`.
- Az eredeti játékfájlok nem részei a repónak, azokat a saját telepítésedből kell biztosítani.
