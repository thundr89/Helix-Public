# `hxcod_sp` — A 147 BSP-entitásosztály szemantikai auditja

Ez a dokumentum a 295 SP GSC natív hívás auditja mellé elkészített, teljes körű **147 BSP-entitásosztályos** szemantikai audit a Call of Duty (2003, 1.5 retail) egyjátékos (33 gyári SP pálya, 70 923 entitáspéldány, 174 BSP-mező) korpuszára. A soronkénti, gépileg ellenőrzött nyilvántartás a [`semantic-audit.tsv`](semantic-audit.tsv) fájlban, a rangsorolt javítási terv a [`remediation-plan.md`](remediation-plan.md) fájlban, a közös naplóba átvehető csapdák pedig a [`traps-proposed.md`](traps-proposed.md) fájlban találhatók.

---

## 1. Vizsgált verziók és bizonyítéktípusok

| Komponens | Könyvtár | Commit / Ág | Helyi eltérés |
|---|---|---|---|
| **Research SDK** | `C:\Users\tothd\Desktop\helix-gsc-sp-tmp` | `55d177b` (`codex/gsc-sp-corpus`) | 5 módosított fájl (`src/cod/gsc/cod1_natives.inc`, `src/cod/gsc/vm.c`, `src/cod/sgame.c`, `src/cod/sp_queries.inc`, `tests/cod_sp_endpoints_test.c` — Sprint 1–4C, 6/6 CTest zöld) |
| **Research Host** | `C:\Users\tothd\Desktop\helix-gsc-host-tmp` | `2ffef8f` | Tiszta (`CONTENTS_MONSTERCLIP` definiálva `clipmap.hpp:16`, de `hxmap_loader` nem parsolja) |
| **Gemini SDK** | `C:\Users\tothd\Desktop\idTech3-4\build-gemini-sp` | `1c273f9` | Tiszta (tartalmazza `1c273f9` monsterclip, `31d9f1e` BFS friendlychain, `b8d5bb6` spawner count=1, `9e3bdee` deleted→undef) |
| **Gemini Host** | `C:\Users\tothd\Desktop\idTech3-4\build-gemini-host` | `ca3596b` | Tiszta (`src/map/hxmap_loader.cpp:30,1133` parsolja a `contents monsterclip`-et) |
| **Elsődleges adat** | `c:\Users\tothd\Desktop\idTech3-4\build\unpacked assets` | 33 SP `.bsp` (IBSP v59), 113 `aitype/*.gsc`, `animscripts/**/*.gsc`, `maps/*.gsc` | Statikus korpusz-elemzés (játék/playtest nem indult) |

**Bizonyítéktípusok jelölése:**
- **Statikus bizonyíték:** gyári `.bsp` entitáslumpok, `maps/*.gsc`, `aitype/*.gsc`, `animscripts/*.gsc`, valamint mindkét SDK és host C/C++ forráskódja.
- **Szintetikus bizonyíték:** `tests/cod_sp_endpoints_test.c` (`anim_case 0–23`, `legacy` és `linked` VM profilok; 6/6 CTest zöld a Research ágon). Az `OK` minősítés kizárólag a leírt és igazolt életciklusra vonatkozik; sikeres linkelés nem bizonyít pályateljesítést.

---

## 2. Vezetői összefoglaló (147 / 147 BSP-osztály)

A `tests/validate_sp_entity_audit.py` ellenőrző futtatása alapján mind a **147 pozitív BSP-darabszámú osztály** 1:1 arányban szerepel a `semantic-audit.tsv`-ben (a MAP-only 148. osztály külön mellékletben szerepel):

| Státusz | Research (`55d177b+local`) | Gemini (`1c273f9`) | Fő okok |
|---|---:|---:|---|
| **`OK`** | **26** | **26** | `worldspawn`, `info_player_start`, `info_null`, `info_notnull`, `misc_model`, `script_origin`, `script_model`, `node_scripted`, `trigger_use`, `trigger_hurt`, `trigger_lookat`, `item_health*` (3), 12 db `weapon_*` |
| **`PARTIAL`** | **43** | **115** | `actor_*` (per-actor `animscripts/init.gsc` hiánya), `node_*` (11-ből csak 3 traverse `animscript`, cover AI), `trigger_multiple/once` (`VEHICLE` bit 4), `trigger_damage` (sebzéstípus-maszkok), `info_vehicle_node*`, `misc_mg42`/`misc_turret`, `script_brushmodel`, `light`, Research `script_vehicle` |
| **`MISSING`** | **4** | **4** | `script_vehicle_collmap` (42×), `func_door_rotating` (3×), `info_grenade_hint` (541×), `corona` (421×) |
| **`BUG`** | **74** | **2** | **Research:** 72 db `actor_*` (hiányzó `count` spawner bug `vm.c`-ben), `trigger_friendlychain` (`nids[0]` + 1-ágú lánc), `weapon_kar98k_scoped`. **Gemini:** `script_vehicle` (jármű/torony no-op stubok `sgame.c:4425–4446`), `weapon_kar98k_scoped`. |

**Prioritás szerinti bontás:** `P0: 74` · `P1: 26` · `P2: 18` · `P3: 5` · `P4: 24`.

---

## 3. A 7 kiemelt terület részletes vizsgálata

### 3.1. `actor_*` — Hiányzó `count` mező és spawner vs. katona életciklus
- **Statikus bizonyíték:** A 33 BSP-ben 89 `actor_*` osztály (mind a 89-hez megvan a gyári `aitype/<nev>.gsc`), 1918 spawner sablon (`spawnflags & 1`), amelyből **1214 db-nak (72 osztály, 24 pálya) nincs `count` mezője** a BSP-ben. A `maps/_spawner.gsc:306` (`while (self.count > 0)`) és `:993` a `count` mezőt **már a `doSpawn()` / `stalingradSpawn()` hívás előtt** olvassa.
- **Research (`BUG`):** `src/cod/sgame.c:2266` (`sp_spawn_from_spawner`) 1-es alapértékkel dolgozik hiányzó `count` esetén, de `src/cod/gsc/vm.c` (`rt_get`) `undefined`-ot ad vissza → `while (self.count > 0)` azonnal hamis, a 1214 spawner egyetlen hulláma sem indul el a `_spawner.gsc`-ből. Emellett a Research `vm.c` nem alakítja a törölt entitást `undefined`-dá `rt_invoke_native`-ban.
- **Gemini (`PARTIAL`):** `src/cod/gsc/vm.c:2074–2079` (`b8d5bb6`) `actor_*` + `spawnflags & 1` esetén `1`-et ad hiányzó `count`-ra, `vm.c:2129` (`9e3bdee`) pedig a törölt entitást `undefined`-dá alakítja. Viszont az explicit `count "0"` és a már 0-ra csökkentett `count` (VM mező felülírja a BSP-t) külön regressziós tesztet igényel mindkét VM-profilban.

### 3.2. AI inicializálás (`animscripts/init.gsc`)
- **Statikus bizonyíték:** A gyári `animscripts/init.gsc:26–91` első fele globális (`if (!isDefined(anim.NotFirstTime))` → `anim.PutGunInHand`, `InitPoseMovementFunctions`, `initWeaponList`), a második fele (`:95–133`) viszont **per-actor `self`-re ír**: `self.anim_pose = "stand"`, `self.anim_gunHand = "none"`, `animscripts\shared::PutGunInHand("right")`, `self.anim_StopCowering = ::DoNothing`, `self animscripts\weaponList::RefillClip()`, `self.ramboChance`.
- **Mindkét ág (`PARTIAL`):** `Research sgame.c:1010` és `Gemini sgame.c:1027` egyaránt csak egyszer, **`self = -1` (`level`)** kontextusban futtatja az `animscripts/init.gsc::main()`-t! Így a globális `anim.*` táblák létrejönnek, de **egyetlen élő vagy frissen spawnolt AI sem kapja meg a per-actor `self.anim_StopCowering`, `self.anim_pose`, `self.anim_gunHand` és `RefillClip()` inicializálást** (az egyedi `aitype/*.gsc` csak modellt/fegyvernevet/HP-t állít).

### 3.3. `trigger_friendlychain` — Több kezdőpont és belső elágazások
- **Statikus bizonyíték (`chain-starts.tsv`):** 246 `trigger_friendlychain`-ből 3 eleve 2 kezdőpontra mutat (`burnville:auto681` → `[node_pathnode->-, node_cover_left->auto686]`; `berlin:auto402` → `[auto395, auto399]`; `chateau:auto335` → `[auto331, auto336]`). `pathfinder`-ben az `auto1445` és `auto1516` a lánc belsejében ágazik el megosztott `targetname`-mel.
- **Research (`BUG`):** `sgame.c:2390` csak `nids[0]`-t menti (`g->friendly_chain_node = nids[0]`), **és** `sp_chain_destination` (`sgame.c:1156`) csak egyetlen `host_find(..., 1)` következő csomópontot követ (megszakad `auto1445/auto1516`-nál), továbbá 1200u-nál játékos-követésre esik vissza.
- **Gemini (`PARTIAL`):** `sp_chain_destination` (`sgame.c:1182`, `31d9f1e`) BFS-sel bejárja a belső elágazásokat és eltávolította a játékos-követési fallbacket, **de** `sgame.c:2440` továbbra is csak `nids[0]`-t menti — így `burnville:auto681`-nél az első BSP-találat (`node_pathnode` target nélkül) zsákutcába viszi a teljes osztagot.

### 3.4. `node_*` — Talajra igazítás, testhelyzet-korlátozás, `goalradius`, átkelések (`traversal.tsv`)
- **Talajra igazítás és `node_pathnode` testhelyzet:** Research `sgame.c:1019` csak `node_scripted`-et igazítja talajra és nem vizsgálja a `node_pathnode` `spawnflags` bit 2/3/4 (`DONT_STAND=4`, `DONT_CROUCH=8`, `DONT_PRONE=16`) értékeit. Gemini `sgame.c:1036` minden `node_*`-ot talajra igazít (`+0.125u`) és `sgame.c:5218`-ban érvényesíti a bit 2/3/4 testhelyzet-korlátokat.
- **Kockázat Geminiben:** `Gemini sgame.c:5243` `node_negotiation_begin` + `wall_dive` közelítésekor feltétel nélkül `a->stance = 0`-ra (álló) vált, figyelmen kívül hagyva a guggolási korlátozást (`@stances`, Research `anim_case 15`).
- **`node_negotiation_begin` → `end` lefedettség:** Mindkét ág (`Research sgame.c:1297`, `Gemini sgame.c:1332`) csak **3 típust** ismer fel (`wall_dive`, `ladder_up`, `ladder_down`) a 33 BSP-ben szereplő **11 `animscript` típusból** (343 pár). Hiányzik: `jump_down_56` (95×), `fence_climb` (75×), `jump_down_96` (36×), `jump_over_high_wall` (26×), `step_up` (20×), `window` (17×), `step_down` (10×), `jump_across_72` (7×), `stairs_up`/`stairs_down` (2–2×).

### 3.5. Járművek (`script_vehicle`, `script_vehicle_collmap`, `info_vehicle_node*`) és `truckride` `getent`
- **Keresési tartományok:** Mindkét ág `vm.c:3230`-ban helyesen szétválasztja a `getVehicleNode`/`getVehicleNodeArray` (`info_vehicle_node`, `info_vehicle_node_rotate`) és a `getEnt`/`getEntArray` keresési tartományait.
- **Ág-eltérés (`script_vehicle`):** Research Sprint 3-ban (`sgame.c:4560–4670`, `anim_case 20`) kiváltotta a `setSpeed`, `resumeSpeed`, `setWaitSpeed`, `setSwitchNode`, `playerLinkTo`, `fireTurret`, `setTurretTargetEnt`/`Vec`, `clearTurretTarget` no-opokat; Geminiben (`1c273f9`) ezek a `sgame.c:4425–4446` üres `return 1;` blokkban maradtak (`BUG`).
- **`script_vehicle_collmap` (42×):** Mindkét ágban **`MISSING`** — a brush entitás csak `runtime_only 1` rekordként kerül ki, nincs mozgó jármű-ütközési kötés.
- **`truckride.gsc` újrakeresés (`getent("player_vehicle", "targetname")`):** A `maps/truckride.gsc:13, 123, 174, 400` többször, `wait`/`waittill` után keresi újra `player_vehicle`-t. Ha egy `script_vehicle` törlődik (`delete()`) vagy `rt_find_entities` közben új entitás kap azonos `targetname`-et, `vm.c` `rt_find_entities` a törölt objektumot kiszűri (`o->deleted`), de Research-ben a már meglévő GSC változóban tárolt törölt referenciát `rt_invoke_native` még nem alakítja `undefined`-dá (ellentétben Geminivel `9e3bdee`). Emellett `trigger_multiple`/`trigger_once` `spawnflags` bit 4 (`VEHICLE = 16`, 551 példány `tankdrive*`/`truckride` pályákon) még egyik ágban sincs bekötve a `script_vehicle` pozíció-átfedésre!

### 3.6. Mezőtípusok (`script_hillgroup`, `script_scatter`, `script_exploder`, `script_vehiclegroup`)
- **`script_hillgroup` (`stalingrad`, 36 db, értékek `0..4`):** A `maps/stalingrad.gsc:3043–3050` `newspawners[spawners[i].script_hillgroup] = []` kifejezéssel indexel, majd `for (i = 0; i < newspawners.size; i++)` **egész számmal** járja be. A `script_hillgroup` **mindkét ág `vm.c` `rt_get()` numerikus táblájából hiányzik** → string kulcsként (`"0".."4"`) kerül a GSC tömbbe, amelyet a VM külön `nstrings` táblában tárol az egész `items[i]` indexektől → a `newspawners[i]` bejárás `undefined`-ot ad és a Stalingrad roham-spawner ciklus megtörik!
- **`script_scatter` (`stalingrad`, 33 db, mind egész):** Research `int`, Gemini `float`. Mindkét szám-típus kompatibilis az aritmetikával, de a típus-egységesítés (`int`) ajánlott.
- **`script_exploder` (875 db) és `script_vehiclegroup` (200 db):** Mindkét ágban `int`-ként konvertálódnak (`Research` Sprint 3, `Gemini 75896c2`).
- **További hiányzó numerikus kulcsok (`keys.tsv`):** `goalradius` (13×), `leftarc`/`rightarc`/`toparc`/`bottomarc`/`convergencetime` (turret ívek), `maxrange`, `maxsightdistsqrd`, `script_minradius`, `script_chaintarget`. Fontos: a számjegyekből álló szöveges nevek (`script_noteworthy` 40 db, `script_chain` 34 db, `targetname` 1 db) **nem** kerülhetnek numerikus táblába!

### 3.7. Ütközés (`monsterclip`) — Teljes BSP → Host → AI útvonal
- **Gemini (`1c273f9` + host `ca3596b`) — TELJES:** `src/cod/bsp/helix.c:867,957` kiírja a `contents monsterclip` kulcsot (`cflags & 0x20000` vagy `clipmonster`/`monsterclip` anyagnév alapján), a host `src/map/hxmap_loader.cpp:30,1133` beolvassa `CONTENTS_MONSTERCLIP`-ként, és `sgame.c:1119` (`SP_AI_CLIP_MASK = 49 = 1|16|32`) érvényesíti az AI trace-ekben (és eltávolította a hamis kültéri fal-átmászást).
- **Research (`55d177b+local` + host `2ffef8f`) — HIÁNYOS:** Sem `src/cod/bsp/helix.c`, sem a `2ffef8f` host `hxmap_loader`-e nem kezeli a `monsterclip` brushokat, és `sgame.c:1110,1327` még `mask = 17` (`SOLID | PLAYERCLIP`) értékkel és kültéri fal-átmászással (`cur[2] += 12.f`) dolgozik.

---

## 4. Újonnan azonosított, nem a kiemelt listában szereplő hibák

1. **`weapon_kar98k_scoped` (`BUG` mindkét ágban, `dam:1`, `dawnville:1`):** `src/cod/bsp/helix.c:747` csak `kar98ksniper` → `kar98k_sniper` átnevezést végez; a `weapon_kar98k_scoped` osztályból érvénytelen `"kar98k_scoped"` fegyvernév keletkezik.
2. **`misc_turret` láthatóság és regisztráció (`PARTIAL` mindkét ágban, 24 db):** `src/cod/bsp/helix.c:712` kihagyja a `misc_turret`-et a `render_model 1` feltételből, és `turrets_init` (`sgame.c:2533`/`2583`) kizárólag `misc_mg42`-t gyűjt.
3. **`trigger_multiple`/`trigger_once` `VEHICLE` flag (`spawnflags & 16`, 551 példány):** Sem a Research, sem a Gemini `triggers_frame` nem ellenőrzi a `script_vehicle` entitások átfedését a `VEHICLE`-flages triggerekkel (`tankdrivecountry:407`, `tankdrivetown:122`, `truckride:155`).

---

## 5. Melléklet — MAP-only osztály (kizárva a 147 BSP-osztályból)

| Osztálynév | BSP | MAP | Pálya | Megállapítás |
|---|---:|---:|---|---|
| `actor_axis_snow_wehrmacht_soldier_gewehr43` | 0 | 1 | `credits:1` | Csak a visszaállított `credits.map`-ban szerepel, a gyári 33 `.bsp`-ben 0 példány. A `semantic-audit.tsv` 147 soros halmazából szándékosan kizárva; a `tests/validate_sp_entity_audit.py` külön jelenti. |

---

## 6. Nyitott kérdések (további vizsgálatot igénylő pontok)

1. **`trigger_friendlychain` host-sorrend (`burnville:auto681`):** Statikusan igazolt, hogy mind a BSP, mind a MAP első találata a target nélküli `node_pathnode`; futásidejű teszt szükséges annak eldöntésére, hogy a több-kezdőpontos láncnál a `triggers_frame` tároljon-e kezdőpont-listát (`int friendly_chain_nodes[8]`) és mindegyikből indítson BFS-t.
2. **`script_hillgroup` felülírás:** Ellenőrzendő, hogy a `maps/stalingrad.gsc` bárhol átírja-e `script_hillgroup`-ot a 3043. sor előtt (statikus keresés szerint nem, nyers BSP-kulcsból olvassa).
3. **`func_door_rotating` (`carride:1`, `pathfinder:2`):** Ellenőrzendő a két pálya `.gsc`-jében, hogy játékos-touch/use vagy `rotateYaw` script vezérli-e a 3 ajtót.
4. **Mentés-visszatöltés (`savegame`):** A `sp_save.inc` entitás-sorosítása jelenleg csak a VM állapotot és alap actor-listát menti; a `friendly_chain_node`, aktív `trigger_*` `fired` flagek és `script_vehicle` útvonal-állapot mentése külön vizsgálatot igényel.
