# Átvehető bejegyzések a közös `docs/agent-workflow/traps.md` naplóhoz

Az alábbi, statikus bizonyítékkal igazolt csapdák közvetlenül átvehetők a Helix gyökér `docs/agent-workflow/traps.md` naplójába (az audit során a fő repó naplóját szándékosan nem módosítottuk).

---

<!-- helix-entry cod-sp-spawner-missing-count-rt-get -->
## cod-sp-spawner-missing-count-rt-get — A hiányzó `count` mezőt a GSC már a spawn előtt olvassa

- **Hatókör** — CoD1 SP `actor_*` spawnerek (`src/cod/gsc/vm.c` `rt_get`, `src/cod/sgame.c` `sp_spawn_from_spawner`)
- **Megállapítás** — A 33 gyári SP BSP-ben az 1918 `actor_*` spawner sablon (`spawnflags & 1`) közül 1214-nél hiányzik a `count` kulcs. Ha csak a C-oldali `sp_spawn_from_spawner` ad 1-es alapértéket, a `vm.c` `rt_get()` viszont `undefined`-ot ad, akkor a `maps/_spawner.gsc:306` (`while (self.count > 0)`) ciklusa azonnal hamisra értékelődik és a spawner sosem hívja meg a `doSpawn()`-t.
- **Bizonyíték** — `docs/gsc-sp-entities/spawners.tsv` (1214/1918 spawner 24 pályán); `build/unpacked assets/maps/_spawner.gsc:306,993`; Gemini `build-gemini-sp/src/cod/gsc/vm.c:2074–2079` (`b8d5bb6`) vs. Research `src/cod/gsc/vm.c` `rt_get`.
- **Megelőző ellenőrzés** — A `vm.c` `rt_get()` és a C spawnkód azonos alapértéket (`1`) adjon hiányzó `count` esetén az `actor_*` + `spawnflags & 1` sablonokra, és teszteld külön a hiányzó, az explicit `"0"`, valamint a már 0-ra fogyasztott `count` esetet.

<!-- helix-entry cod-sp-animscripts-init-level-only -->
## cod-sp-animscripts-init-level-only — Az `animscripts/init.gsc` második fele per-actor `self`-re ír

- **Hatókör** — CoD1 SP AI inicializálás (`src/cod/sgame.c`, `animscripts/init.gsc`)
- **Megállapítás** — Az `animscripts/init.gsc::main()` egyszeri `level` (`-1`) futtatása feltölti a globális `anim.*` táblákat, de a függvény 95–133. sora `self`-re írja a `self.anim_StopCowering = ::DoNothing`, `self.anim_pose`, `self.anim_gunHand` és `RefillClip()` állapotokat. Ha ezt nem futtatják az egyes AI entitásokon, a per-actor animációs mezők `undefined`-ok maradnak.
- **Bizonyíték** — `build/unpacked assets/animscripts/init.gsc:26–133`; `helix-gsc-sp-tmp/src/cod/sgame.c:1010` és `build-gemini-sp/src/cod/sgame.c:1027` (`gsc_runtime_start(..., "animscripts/init.gsc", ..., "main", -1)`).
- **Megelőző ellenőrzés** — Globális és per-entitás inicializáló szkripteket szét kell választani: az `animscripts/init.gsc` `self`-re író inicializálása minden élő és frissen spawnolt `actor_*`-on lefusson az `aitype` után.

<!-- helix-entry cod-sp-stalingrad-hillgroup-array-index -->
## cod-sp-stalingrad-hillgroup-array-index — A `script_hillgroup` stringként töri meg a Stalingrad egész-indexű tömbbejárását

- **Hatókör** — CoD1 SP GSC VM `rt_get()` numerikus mezőtábla (`src/cod/gsc/vm.c`)
- **Megállapítás** — A Stalingrad pályán 36 spawner használ `script_hillgroup` (`0..4`) kulcsot. A `maps/stalingrad.gsc:3043–3050` ezzel indexel egy tömböt (`newspawners[spawners[i].script_hillgroup]`), majd `for (i = 0; i < newspawners.size; i++)` egész indexekkel járja be. Mivel a VM külön tárolja a szöveges és egész tömbkulcsokat, a numerikus táblából hiányzó `script_hillgroup` miatt `newspawners[i]` `undefined` lesz.
- **Bizonyíték** — `docs/gsc-sp-entities/keys.tsv` (`script_hillgroup`, 36/36 integer, mindkét `rt_get` táblából hiányzik); `build/unpacked assets/maps/stalingrad.gsc:3043–3050`.
- **Megelőző ellenőrzés** — Minden BSP-kulcsnál, amelyet a GSC tömbindexként és `0..size-1` ciklussal használ, ellenőrizd a `vm.c` `rt_get()` típuskonverzióját (miközben a számjegyekből álló neveket, pl. `script_chain`/`script_noteworthy`, hagyd stringként).

<!-- helix-entry cod-sp-friendlychain-multi-start -->
## cod-sp-friendlychain-multi-start — A `trigger_friendlychain` több kezdőpontra mutathat, az első BSP-találat zsákutca lehet

- **Hatókör** — CoD1 SP friendly chain (`src/cod/sgame.c` `triggers_frame`, `sp_chain_destination`)
- **Megállapítás** — A `triggers_frame` csak `nids[0]`-t menti `g->friendly_chain_node`-ba. Burnville `auto681` esetén az első BSP-találat egy `target` nélküli `node_pathnode`, míg a valódi lánc a második találattól (`node_cover_left->auto686`) indul; Berlin `auto402` és Chateau `auto335` szintén két kezdőpontot ad.
- **Bizonyíték** — `docs/gsc-sp-entities/chain-starts.tsv` (`burnville:auto681`, `berlin:auto402`, `chateau:auto335`); `helix-gsc-sp-tmp/src/cod/sgame.c:2390` és `build-gemini-sp/src/cod/sgame.c:2440`.
- **Megelőző ellenőrzés** — A `trigger_friendlychain` tárolja az összes illeszkedő kezdőpontot, és a BFS-t az összes kezdőpontból indítsa; teszteld megfordított BSP-sorrenddel is.

<!-- helix-entry cod-sp-kar98k-scoped-classname-remap -->
## cod-sp-kar98k-scoped-classname-remap — A `weapon_kar98k_scoped` kimaradt a BSP fegyvernév-átnevezésből

- **Hatókör** — CoD1 SP BSP → HXMAP konverter (`src/cod/bsp/helix.c`)
- **Megállapítás** — A `bsp/helix.c:747` csak `kar98ksniper` → `kar98k_sniper` leképezést végez, a gyári SP BSP-kben (`dam`, `dawnville`) viszont `weapon_kar98k_scoped` szerepel, ami így hibás `"kar98k_scoped"` fegyvernévvel konvertálódik.
- **Bizonyíték** — `docs/gsc-sp-entities/classes.tsv` (`weapon_kar98k_scoped`, `dam:1, dawnville:1`); `helix-gsc-sp-tmp/src/cod/bsp/helix.c:745–750` és `build-gemini-sp/src/cod/bsp/helix.c:745–750`.
- **Megelőző ellenőrzés** — A `bsp/helix.c` fegyvernév-tábláját mindig a gyári `classes.tsv` `weapon_*` listája ellen ellenőrizd.
