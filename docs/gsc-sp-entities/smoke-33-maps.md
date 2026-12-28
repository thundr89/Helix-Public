# CoD1 SP 33-pályás 8-képkockás füstteszt összehasonlító jelentés (`gemini/gsc-sp-v2`)

- **Host:** `helix-cod.exe` (`gemini/gsc-sp-v2` `febb3f5` — `monsterclip` + `TAG_EYE` csatolt fejmodell feloldás)
- **Baseline (`v2` kiinduló):** `Helix-Public` `94183ba`
- **Aktuális (`v2` batch):** `script_namenumber` string-megőrzés (`vm.c`), játékos `origin`/`angles` írás (`sgame.c`), hiányzó cut-modell `setModel` warning (`sgame.c`), `scene_fx_path()` whitespace-trim (`sgame.c`)
- **Mérési mátrix:** 33 SP pálya × 2 VM-mód (`legacy` = `runtime scheduled`, `linked` = `prepared`) = **66 futás**, mindegyik `--frames 8`
- **Nyers TSV:** [`smoke-33-maps.tsv`](smoke-33-maps.tsv)

## 1. Összesítő összehasonlítás (Baseline `v2` vs. Aktuális `v2` batch)

> A korábbi jelentés összegző sora hibásan 9 676 szálat és 46 objective-et írt; az alábbi táblázat a nyers TSV/JSON alapján pontosított (**9 511 szál**, **48 objective** / profil) baseline értékeket tartalmazza.

| Metrika (profilonként, 33 pálya) | Baseline `v2` (`94183ba`) legacy / linked | Aktuális `v2` batch legacy / linked | Változás |
|---|---:|---:|---:|
| `rc=0` és `sim_frames=8` | 33/33 / 33/33 | 33/33 / 33/33 | 0 |
| Összeomlás / timeout | 0 / 0 | 0 / 0 | 0 |
| `errors=0` pályák száma | 30/33 / 30/33 | **32/33** / **32/33** | **+2** |
| Teljesen tiszta (`errors=0` és 0 hiba-sor) pályák | 28/33 / 28/33 | **32/33** / **32/33** | **+4** |
| Összes `GSC SP init` hiba (`errors`) | 5 / 5 | 34 / 34 | +29 (mind `stalingrad` downstream) |
| Összes aktív szál (`threads`) | 9511 / 9511 | **9875** / **9875** | **+364** |
| Összes objective (`objectives`) | 48 / 48 | **49** / **49** | **+1** (`pavlov`) |
| `legacy` vs `linked` állapot-paritás (threads/errors/obj) | 33/33 (100%) | 33/33 (100%) | változatlan |

## 2. A 4 célzott javítás hatása

| Pálya | Baseline `v2` (`94183ba`) | Aktuális `v2` batch | Magyarázat |
|---|---|---|---|
| `pegasusday` | `err=3`, `thr=324`, `obj=1` | **`err=0`, `thr=330`, `obj=1`** | `script_namenumber` kikerült `vm.c` `int_keys[]`-ből (korpuszaudit: 14× string-összehasonlítás, 0× numerikus). Beal (`"1"`), Thorne (`"2"`) és Watson (`"3"`) ténylegesen kiválasztódik, `magic_bullet_shield` elindul (+6 szál). |
| `credits` | `err=0`, `err_lines=1`, `thr=102`, `obj=0` | **`err=0`, `err_lines=0`, `thr=102`, `obj=0`** | `scene_field()` játékos (`entity <= -3`) `origin` és `angles` írási útvonala `imp->player_state` felé kötve. |
| `pavlov` | `err=1`, `err_lines=1`, `thr=210`, `obj=0` | **`err=0`, `err_lines=0`, `thr=301`, `obj=1`** | `maps/_utility.gsc:427` (`precache("xmodel/head_blane")`) a retail pakokból kivágott modellre hív `setModel`-t. VFS-ellenőrzéssel explicit `GSC SP warning: setModel missing model 'xmodel/head_blane'` naplózódik elnyelés nélkül, `main()` végigfut (+91 szál, +1 objective). |
| `airfield` | `err=0`, `err_lines=1` (`GSC FX precache failed`), `thr=169`, `obj=1` | **`err=0`, `err_lines=0`, `thr=169`, `obj=1`** | `scene_fx_path()` trimmeli a vezető/záró whitespace-t (`loadfx("fx/tagged/stukka_boom1.efx ")` a `_condor.gsc`/`_stuka.gsc`-ből). |
| `stalingrad` | `err=1`, `err_lines=1`, `thr=864`, `obj=0` | `err=34`, `thr=1131`, `obj=0` | A `level.player.origin` írás megjavult, ezért a szkript továbbjutott a Volga-csónakos inicializálásba (+267 szál), ami felszínre hozott 34 új downstream `setflaggedanimknobrestart` (5 arg, ent 2661..2692) hibát — ez a következő `v2` kör célpontja. |

## 3. Pályánkénti előtte/utána összehasonlítás (mind a 33 SP pálya)

Mivel `rc`, `sim_frames`, `threads`, `errors` és `objectives` minden pályán 100%-ban megegyezik `legacy` és `linked` módban, a táblázat mindkét profil közös értékeit mutatja (a `legacy` / `linked` eltérő `err_lines` száma `stalingrad`-nál külön jelölve).

| # | Pálya | Base thr | Új thr | Δ thr | Base err | Új err | Base obj | Új obj | Base err_lines | Új err_lines (leg/lnk) | Státusz |
|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---|
| 1 | `airfield` | 169 | 169 | 0 | 0 | 0 | 1 | 1 | 1 | 0 | FIXED |
| 2 | `allied_start` | 8 | 8 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | OK |
| 3 | `berlin` | 362 | 362 | 0 | 0 | 0 | 1 | 1 | 0 | 0 | OK |
| 4 | `brecourt` | 342 | 342 | 0 | 0 | 0 | 1 | 1 | 0 | 0 | OK |
| 5 | `burnville` | 664 | 664 | 0 | 0 | 0 | 1 | 1 | 0 | 0 | OK |
| 6 | `carride` | 414 | 414 | 0 | 0 | 0 | 1 | 1 | 0 | 0 | OK |
| 7 | `chateau` | 420 | 420 | 0 | 0 | 0 | 7 | 7 | 0 | 0 | OK |
| 8 | `credits` | 102 | 102 | 0 | 0 | 0 | 0 | 0 | 1 | 0 | FIXED |
| 9 | `dam` | 373 | 373 | 0 | 0 | 0 | 4 | 4 | 0 | 0 | OK |
| 10 | `dawnville` | 322 | 322 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | OK |
| 11 | `factory` | 313 | 313 | 0 | 0 | 0 | 1 | 1 | 0 | 0 | OK |
| 12 | `hurtgen` | 280 | 280 | 0 | 0 | 0 | 1 | 1 | 0 | 0 | OK |
| 13 | `pathfinder` | 313 | 313 | 0 | 0 | 0 | 1 | 1 | 0 | 0 | OK |
| 14 | `pavlov` | 210 | 301 | +91 | 1 | 0 | 0 | 1 | 1 | 0 | FIXED |
| 15 | `pegasusday` | 324 | 330 | +6 | 3 | 0 | 1 | 1 | 0 | 0 | FIXED |
| 16 | `pegasusnight` | 361 | 361 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | OK |
| 17 | `powcamp` | 333 | 333 | 0 | 0 | 0 | 2 | 2 | 0 | 0 | OK |
| 18 | `railyard` | 240 | 240 | 0 | 0 | 0 | 1 | 1 | 0 | 0 | OK |
| 19 | `redsquare` | 428 | 428 | 0 | 0 | 0 | 1 | 1 | 0 | 0 | OK |
| 20 | `rocket` | 350 | 350 | 0 | 0 | 0 | 6 | 6 | 0 | 0 | OK |
| 21 | `ru_stalingrad` | 8 | 8 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | OK |
| 22 | `sewer` | 352 | 352 | 0 | 0 | 0 | 1 | 1 | 0 | 0 | OK |
| 23 | `ship` | 286 | 286 | 0 | 0 | 0 | 1 | 1 | 0 | 0 | OK |
| 24 | `stalingrad` | 864 | 1131 | +267 | 1 | 34 | 0 | 0 | 1 | 32/1 | UNBLOCKED -> NEW ERR |
| 25 | `tankdrivecountry` | 630 | 630 | 0 | 0 | 0 | 1 | 1 | 0 | 0 | OK |
| 26 | `tankdrivetown` | 318 | 318 | 0 | 0 | 0 | 2 | 2 | 0 | 0 | OK |
| 27 | `training` | 138 | 138 | 0 | 0 | 0 | 11 | 11 | 0 | 0 | OK |
| 28 | `trainstation` | 214 | 214 | 0 | 0 | 0 | 1 | 1 | 0 | 0 | OK |
| 29 | `truckride` | 341 | 341 | 0 | 0 | 0 | 1 | 1 | 0 | 0 | OK |
| 30 | `uk_6ab` | 8 | 8 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | OK |
| 31 | `uk_sas` | 8 | 8 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | OK |
| 32 | `us_intro` | 8 | 8 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | OK |
| 33 | `us_mid` | 8 | 8 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | OK |
| — | **Összesen (profilonként)** | **9511** | **9875** | **+364** | **5** | **34** | **48** | **49** | **4** | **32/1** | **32/33 tiszta** |
