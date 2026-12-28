# `hxcod_sp` — 147 BSP-entitásosztály Rangsorolt Javítási Terv (`P0 → P4`)

Alapja: **[`semantic-audit.md`](semantic-audit.md)** és **[`semantic-audit.tsv`](semantic-audit.tsv)** (147/147 BSP-osztály ellenőrizve, `tests/validate_sp_entity_audit.py` PASS).
Cél: a Research (`55d177b+local`) és Gemini (`1c273f9`) ágak legjobb részeinek egyesítése és a közös, több pályát érintő entitás-hiányosságok regressziós tesztekkel védett megszüntetése.

---

## P0 — Kampánytörő hibák (azonnali prioritás)

### P0.1. `actor_*` hiányzó `count` alapérték (`vm.c` `rt_get`, 72 osztály, 1214 spawner, 24 pálya)
- **Érintett ág:** Research (`55d177b+local`). (Geminiben `b8d5bb6` már tartalmazza.)
- **Előfeltétel:** BSP-ben `actor_*` entitás `spawnflags & 1` bittel, `count` kulcs nélkül; `maps/_spawner.gsc:306` `while (self.count > 0)`.
- **Javítás:** `vm.c` `rt_get()`-ben hiányzó `count` kulcsnál `actor_*` + `(atoi(sf) & 1)` esetén térjen vissza `make_int(1)`-gyel (a már beállított `count = 0` VM mezőt vagy explicit BSP `"count" "0"` értéket NE írja felül!).
- **Várt eredmény:** Hiányzó `count` → `1`, explicit `"0"` → `0`, első `doSpawn()` után → `0` (nem spawnol végtelenül).
- **Regressziós próba:** `cod_sp_endpoints_test` mindkét VM-profilban (`legacy` + `linked`): 3 spawner tesztelése (hiányzó `count`, explicit `0`, és fogyasztott `1 → 0`).

### P0.2. `trigger_friendlychain` több kezdőpont + belső elágazás (`burnville:auto681`, `berlin:auto402`, `chateau:auto335`, `pathfinder:auto1445/1516`)
- **Érintett ág:** Mindkét ág (`nids[0]` hiba mindkettőben; Research-ben a belső BFS is hiányzik).
- **Előfeltétel:** `trigger_friendlychain` olyan `target`-re mutat, amelyre 2+ `node_*` illeszkedik, és az első BSP-találat zsákutca (`burnville:auto681`).
- **Javítás:**
  1. `triggers_frame`-ben (`sgame.c:2390`/`2440`) egyetlen `int friendly_chain_node` helyett tároljuk az összes illeszkedő kezdőpontot (`int friendly_chain_starts[8], friendly_chain_start_count`) vagy a `targetname` stringet.
  2. `sp_chain_destination`-ben (Gemini BFS alapjára építve) minden kezdőpontot vegyünk fel a BFS kezdősorába, és `offset`-et a lánc mélysége/irányított távolsága mentén számoljuk (játékos-követési fallback nélkül).
- **Várt eredmény:** Megfordított entitás-találati sorrend esetén is minden elágazás (`auto686`, `auto395/399`, `auto331/336`, `auto1445/1516`) elérhető marad.
- **Regressziós próba:** Szintetikus lánc-teszt normál és megfordított BSP-sorrenddel `auto681` és `auto1445` mintára.

### P0.3. `script_vehicle` no-op stubok átvétele Geminibe + törölt entitás (`deleted → undefined`) átvétele Research-be
- **Érintett ág:** Gemini (`script_vehicle` no-opok `sgame.c:4425–4446`), Research (`vm.c:2129` `deleted → undefined` `9e3bdee`).
- **Előfeltétel:** Járműves pálya (`carride`, `truckride`, `tankdrive*`), ahol `setSpeed`/`resumeSpeed`/`setWaitSpeed`/`setSwitchNode`/`playerLinkTo`/`fireTurret` fut, és törölt entitásra `isAlive(ent)` hívódik.
- **Javítás:** Research Sprint 3 jármű/torony implementációinak merge-elése + Gemini `9e3bdee` (`deleted → undefined`) átvétele Research `vm.c`-be (külön ellenőrizve, hogy lekérdezés `isAlive`/`isDefined` false-t ad, módosító hívás pedig nem omlik össze).
- **Várt eredmény:** Mindkét ág egységesen kezeli a járműveket és a törölt entitás-referenciákat.
- **Regressziós próba:** `anim_case 20` + törölt entitás `isAlive`/`isDefined`/`doDamage` teszt `legacy` és `linked` profilban.

### P0.4. `script_hillgroup` numerikus konverzió (`stalingrad`, 36 entitás)
- **Érintett ág:** Mindkét ág (`vm.c` `rt_get()`).
- **Előfeltétel:** `maps/stalingrad.gsc:3043–3050` (`newspawners[spawners[i].script_hillgroup]` + `for (i = 0; i < newspawners.size; i++)`).
- **Javítás:** `script_hillgroup` felvétele `int_keys[]`-be mindkét ágban, és `script_scatter` egységesítése `int`-re.
- **Várt eredmény:** `newspawners[0..4]` valódi egész tömbindexekre kerül, `newspawners[i].size` > 0.
- **Regressziós próba:** `spawner.script_hillgroup` tömbindexelés + `for (i = 0; i < arr.size; i++)` bejárás tesztje.

---

## P1 — Magas kockázatú, több pályás játékmeneti hiányosságok

### P1.1. Per-actor `animscripts/init.gsc` inicializálás (89 `actor_*` osztály)
- **Előfeltétel:** Élő vagy `doSpawn()`/`stalingradSpawn()` által létrehozott AI entitás belép bármely `animscripts/*.gsc`-be, amely `self.anim_StopCowering`, `self.anim_pose`, `self.anim_gunHand` mezőt olvas.
- **Javítás:** Az egyszeri `level` (`-1`) futtatás mellett minden új/élő AI entitáson futtassuk le az `animscripts/init.gsc::main()`-t (vagy inicializáljuk a `self.anim_*` és `self.anim_StopCowering = ::DoNothing` mezőket a `sp_actors_init` és `sp_spawn_from_spawner` végén, miután az `aitype` beállította `self.weapon`-t).
- **Várt eredmény:** `isDefined(ai.anim_StopCowering)` és `ai.anim_pose == "stand"` minden aktív AI-n igaz.
- **Regressziós próba:** Spawnolt AI-n `[[self.anim_StopCowering]]()` meghívása hiba nélkül lefut.

### P1.2. `monsterclip` teljes útvonal átvétele Research + host ágba (`1c273f9` + `ca3596b`)
- **Előfeltétel:** AI `monsterclip` brush előtt halad (`SP_AI_CLIP_MASK = 49`).
- **Javítás:** Gemini `bsp/helix.c` (`is_monsterclip` → `contents monsterclip`), host `hxmap_loader.cpp` (`CONTENTS_MONSTERCLIP`) és `sgame.c` (`SP_AI_CLIP_MASK = 49`, hamis kültéri fal-átmászás eltávolítása) átvétele Research-be.
- **Várt eredmény:** AI nem sétál át `clipmonster` falakon, játékos viszont átmehet rajtuk.
- **Regressziós próba:** `monsterclip` brush-sal elválasztott AI trace (`mask=49` blokkol, `mask=17` átenged).

### P1.3. `trigger_multiple` / `trigger_once` `VEHICLE` bit (`spawnflags & 16`, 551 példány)
- **Előfeltétel:** `script_vehicle` áthalad egy `spawnflags=16` vagy `24` (`NOTPLAYER|VEHICLE`) triggeren (`tankdrivecountry`, `tankdrivetown`, `truckride`).
- **Javítás:** `triggers_frame`-ben `(sf & 16)` esetén ellenőrizzük az aktív `script_vehicle` entitások átfedését (`entity_point_touching`), és küldjük a `trigger` notify-t a jármű entitással (`other`).
- **Várt eredmény:** Járműves checkpoint-, csapda- és hullámtriggerek elsülnek a 3 járműves küldetésben.
- **Regressziós próba:** `script_vehicle` áthaladása `sf=24` `trigger_multiple`-ön kiküldi a `trigger(vehicle)` eseményt.

### P1.4. `node_negotiation_begin` → `end` maradék 8 `animscript` típus + `wall_dive` guggolás-tisztelet
- **Előfeltétel:** AI átkel `fence_climb` (75×), `jump_down_56` (95×), `jump_down_96` (36×), `jump_over_high_wall` (26×), `window` (17×), `step_up`/`step_down` (30×), `jump_across_72` (7×), `stairs_up`/`stairs_down` (4×) csomópontpáron.
- **Javítás:** Általános `node_negotiation_begin` → `target` (`node_negotiation_end`) átkelési állapotgép mind a 11 `animscript` típusra (a `wall_dive` ne írja felül feltétel nélkül a `@stances` guggolási korlátot, mint Geminiben `sgame.c:5243`).
- **Várt eredmény:** `burnville`, `dawnville`, `pavlov`, `pegasusday/night` AI-k nem akadnak el kerítéseknél, ablakoknál és leugróknál.
- **Regressziós próba:** `fence_climb`, `jump_down_56`, `window` és guggoló `wall_dive` (`anim_case 15` megőrzése mellett).

### P1.5. `weapon_kar98k_scoped` átnevezés + `misc_turret` `render_model` és regisztráció
- **Javítás:**
  1. `src/cod/bsp/helix.c:747`: `if (!strcmp(w, "kar98ksniper") || !strcmp(w, "kar98k_scoped")) w = "kar98k_sniper";`
  2. `src/cod/bsp/helix.c:712`: `misc_turret` felvétele a `render_model 1` feltételbe; `sgame.c` `turrets_init` bővítése `misc_turret`-re is; `vm.c` `rt_get()` kiegészítése a turret ív-kulcsokkal (`leftarc`, `rightarc`, `toparc`, `bottomarc`, `convergencetime`, `goalradius`).
- **Regressziós próba:** `weapon_kar98k_scoped` konverzió `weapon="kar98k_sniper"` kimenetet ad; BSP `misc_turret` kap `render_model 1`-et.

---

## P2 — Közepes prioritású funkcionális hiányok

1. **`script_vehicle_collmap` (42×):** `sgame.c` jármű-inicializáláskor a `targetname` / `vehicletype` alapján összekötni a `script_vehicle_collmap` brush entitást a tulajdonos `script_vehicle`-lel (`sp_ent_link_set_ex`), hogy a jármű ütközési doboza együtt mozogjon a modellel.
2. **`trigger_damage` sebzéstípus-maszkok (`spawnflags`):** A CoD1 `cod.def` bitmaszkok (`NO_PISTOL`, `NO_RIFLE`, `NO_GRENADE`, `NO_MELEE`, `NO_SPLASH`) szűrése `sp_notify_ai_shot_triggers` és `radiusDamage` hívásnál.
3. **`func_door_rotating` (3×, `carride`, `pathfinder`):** Alap forgó ajtó-kezelő (`spawnflags` 1=START_OPEN, 2=REVERSE; touch/use/trigger nyitás + `connectPaths`/`disconnectPaths`), előtte döntő ellenőrzés a `carride.gsc` és `pathfinder.gsc`-ben, hogy script vagy motor mozgatja-e őket.
4. **`node_cover_*` / `node_concealment_*` / `node_balcony` / `node_reacquire` (12 osztály):** Gemini-féle globális talajra igazítás (`+0.125u`) és `spawnflags` bit 2/3/4 testhelyzet-kezelés átvétele Research-be; fedezék-irány (`angles`) alapú alap AI testhelyzet.
5. **`info_vehicle_node_rotate` & `lookahead`:** Forgási sebesség és spline `lookahead` simítás bekötése a jármű-útvonalkövetőbe.
6. **`script_brushmodel` `spawnflags=1` (`DYNAMIC_PATH`):** Pályabetöltéskor automatikus kezdeti `disconnectPaths` / `connectPaths` állapot ellenőrzése.

---

## P3–P4 — Vizuális/hangulati elemek és finomhangolás

1. **`info_grenade_hint` (541×):** `sp_grenades.inc` `checkGrenadeThrow` keressen közeli `info_grenade_hint` pontot ablakokon/falakon átívelő dobáshoz.
2. **`corona` (421×):** `bsp/helix.c` exportálja billboard flare/corona entitásként `_color` és `scale` mezőkkel (host/renderer támogatás függvénye — publikus ABI egyeztetés szükséges).
3. **`light` (dinamikus, `sf=16` / `style`):** Kapcsolható fények futásidejű intenzitás-vezérlése.
4. **`weapon_*` / `item_health*` `spawnflags=1` (`SUSPENDED`):** `bsp/helix.c:750,758` csak `!(atoi(spawnflags) & 1)` esetén adjon `"drop_to_floor" "1"`-et, hogy asztalon/ládán lévő fegyverek és elsősegélycsomagok ne essenek át a padlóra.

---

## Bizonytalan esetek — Döntő kísérletek

| Kérdés | Mit kell ellenőrizni / mi dönt? |
|---|---|
| `trigger_friendlychain` `burnville:auto681` első találat | Futtassunk `host_find("targetname", "auto681")` ellenőrzést a konvertált `burnville.hxmap`-on: ha a target nélküli `node_pathnode` az index `0`, a multi-start BFS kötelező P0. |
| `script_hillgroup` felülírás `stalingrad.gsc`-ben | Statikus keresés az összes `script_hillgroup` előfordulásra `maps/stalingrad.gsc`-ben: ha sehol nincs értékadás (`=`), kizárólag nyers BSP-kulcsból jön, így a `vm.c` `int_keys[]` felvétel egyértelműen kötelező. |
| `func_door_rotating` vezérlése (`carride`, `pathfinder`) | Olvassuk ki a 3 entitás `targetname` mezőjét a 2 BSP-ből és keressük meg a 2 `.gsc`-ben: ha nincs `targetname` vagy GSC hivatkozás, motor-vezérelt `use`/touch ajtó; ha van `rotateYaw`, a GSC vezérli. |
| `savegame` entitás-állapot teljessége | `cod_sp_savegame_test` bővítése aktív `friendly_chain_node`, `trigger_once` (`fired=1`) és mozgó `script_vehicle` mentés-visszatöltésével. |
