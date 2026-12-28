# CoD SP pályaentitások és a Gemini ág eredményei

A vizsgált Gemini SDK az 1c273f9, a kutatási SDK a 22577b8 öt helyileg módosított fájllal. A táblázatok a vizsgált munkapéldányokra érvényesek. A kutatási ág nem commitolt módosításai nélkül a kulcstábla eltér. A vizsgálat statikus, a játékot nem indítja el.

## Mit fed le a leltár?

A 33 BSP-ben 147 különböző classname és 174 mezőnév szerepel. A 33 visszaállított MAP-ban 148 osztály és 178 mezőnév van. A MAP-only osztály a credits egy actor_axis_snow_wehrmacht_soldier_gewehr43 példánya. A két ábrázolás ugyanabból az adatból származhat. A GSC-ből később létrehozott objektumok és az ütközési felületek nincsenek ezekben a darabszámokban.

- [Osztályok pályánként](classes.tsv)
- [Mezők, értékalakok és a két rt_get típuslistája](keys.tsv)
- [Hiányzó count az actor_* spawnereken](spawners.tsv)
- [Közös targetname-ek legalább egy node_* találattal](shared-targets.tsv)
- [A trigger_friendlychain kezdőpontjai BSP-sorrendben](chain-starts.tsv)
- [A node_negotiation_begin animscript értékei](traversal.tsv)

## Átvételi állapot

| Terület | Kutatási ág | Gemini ág | Még ellenőrizendő |
|---|---|---|---|
| Numerikus mezők | 84 kulcs, a másik ág mind a 63 kulcsát tartalmazza | 63 kulcs | A script_scatter a kutatásban int, Geminiben float. Mind a 33 BSP-érték egész szám. A script_exploder és a script_vehiclegroup mindkét ágban int. A kutatási 20. végpontpróba ellenőrzi a lekérdezést. |
| Spawner count | A tényleges spawn alapértéke 1, a közvetlen GSC mezőolvasásból hiányzik ugyanez az alapérték | Az rt_get is 1-et ad hiányzó count esetén az actor_* sablonon, a 14. tesztben ellenőrzik | Az 1918 alacsony spawnflags bitű actor_* közül 1214 érintett 24 pályán. A maps/_spawner.gsc 306. és 993. sorában a ciklus a mezőt már a spawn előtt olvassa. Külön tesztelendő a hiányzó, a nulla és a már elfogyasztott count. |
| Navigáció | A pontlistára az eredeti koordináta kerül, csak a node_scripted ágon van külön talajkeresés | A node_* pontokat talajra igazítja a lista feltöltése előtt. A node_pathnode testhelyzetjelzőit is vizsgálja | A kutatási guggolási korlátozást meg kell őrizni. A Gemini wall_dive megközelítése feltétel nélkül álló testhelyzetre vált. |
| Baráti útvonal | Az sp_chain_destination egy találatot követ | A további ágakat szélességi kereséssel járja be | Mindkét ág csak egy kezdőpontot tárol. A bejárási sorrendből számolt eltolás nem garantál szomszédos gráfpontot. |
| Átkelés | Három típus külön felismerése a mozgási ciklusban | Ugyanaz a három típus | A wall_dive, ladder_up és ladder_down mellett Burnville-ben 19 fence_climb, 12 jump_down_56 és 2 window szerepel. A kezdőpont és a hozzá tartozó végpont közötti mozgást külön kell igazolni. |
| Monsterclip | Hiányzik a Gemini BSP-konverziója és az AI 49-es maszkja | Az SDK kiírja a tartalomtípust, a ca3596b host feldolgozza | Ez ütközési tartalom, osztálynév-leltárból nem igazolható. A teljes BSP → host → AI útvonalat együtt kell ellenőrizni. |
| Törölt entitás | Nincs meg a Gemini rt_invoke_native módosítása | A törölt objektumot undefined argumentummá alakítja. Az isAlive vizsgálata a 14. eset része | A széles hatás miatt külön tesztelendő a lekérdezés és a módosító hívás. |

## Újonnan azonosított kockázatok

A 246 trigger_friendlychain közül három eleve több találatra mutat. A BSP és a MAP azonos sorrendben adta a két kezdőpontot mindhárom esetben.

| Pálya | Cél | Első folytatás | Második folytatás |
|---|---|---|---|
| Burnville | auto681 | nincs | auto686 |
| Berlin | auto402 | auto395 | auto399 |
| Chateau | auto335 | auto331 | auto336 |

A kutatási sgame.c 2390. és a Gemini sgame.c 2440. sora csak a nids[0] értékét menti. Burnville-ben az első BSP-találat kiválasztása zsákutcába vezetne. A host tényleges sorrendje és az elakadás helye nincs igazolva. Pathfinderben az auto1445 és auto1516 a lánc belsejében ágazik el. Ezeket a kezdőpontokkal együtt, megfordított bejárási sorrenddel is érdemes tesztelni. Az összes megosztott név közül 218 tartalmaz node_* elemet, ezek közül 90 csoportban együtt van továbbvezető és target nélküli entitás. Nem mind baráti útvonal.

A Stalingrad 36 script_hillgroup mezője 0–4 közötti egész alakú érték. A maps/stalingrad.gsc 3043–3050. sora ezzel indexel, majd egész indexekkel járja be a tömböt. A mező mindkét rt_get numerikus táblájából hiányzik. A VM külön tárolja a szöveges és egész indexeket. A nyers BSP-olvasás után ez lehetséges eltérés, az esetleges korábbi scriptfelülírást külön kell ellenőrizni. Egy számjegyekből álló név önmagában nem indok típusváltásra.

## Ismétlés

A kutatási Helix-Public gyökeréből, a második SDK munkapéldányának megadásával.

~~~sh
python -B tests/gsc_sp_entities.py "<adatgyökér>" "<Gemini SDK>" docs/gsc-sp-entities
~~~

A keys.tsv integer, fraction és other oszlopai a nyers BSP-értékek alakját számolják. A kötőjel a numerikus táblából hiányzó kulcsot jelöli. A táblabejegyzés nem bizonyít teljes futásidejű viselkedést. A mezőt más kódút vagy GSC-értékadás is kezelheti.
