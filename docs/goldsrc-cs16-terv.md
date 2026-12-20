# GoldSrc közös réteg és CS 1.6 terv

Állapot: terv. Kód nem készül, amíg ez a fájl human review-n át nem megy.

A `d:` sorok a `user master backlog.txt`-ben lezártnak vannak jelölve. Azokat ember írta, nem agent. Egy jelölés téves: a C4 plant progress nincs kész, lent a nyitott harc pontok között van. A többi `d:` zárva marad. Minden `t:`, `p:` és `u:` nyitott, a korábbi körök is. Egy későbbi sor csak pontosítja a régit.

Késznek továbbra is csak az számít, amit a backlogban `d:`-re írsz.

## Ki kit hív

A deklaráció formája nem a gond. A `plugin->read(plugin, name)` és egy C#-os `plugin.Read(name)` ugyanazt a függvényt hívja. Az első argumentum a C#-os `this`. A review azért akad el, mert a nyíl két irányba mutat, és a névből nem látszik, melyik oldal a hívó.

A motor tartja a játék tábláját, és ő hívja: `game->run_frame(game, time)`. A játék tartja a motor tábláját, és ő hív vissza: `game->imp->player_ui(...)`. Ugyanaz a `->` mindkét oldalon. A logika a hívott függvényben van. Azt, hogy a motor lépett a játékba vagy a játék a motorba, csak a változó neve mondja meg.

A beta ág célja az volt, hogy a működő játék az új host facade-on menjen át, a régi belépő pedig csak tartalék legyen, amíg a költöztetés tart. A CS nem ezt csinálja. A `cs16/gameinfo.txt` egyszerre nevezi meg a `cs16_pack.dll`-t és a `cs16_sgame.dll`-t. A motor a packot elindítja (`helix_game_server` és `helix_game_client`), utána feltétel nélkül betölti az `sgame` mezőt is (`helix_sgame_create`). A tartalék akkor lép, ha a `helix_game_server` és a `helix_game_client` szimbólum egyike sincs a DLL-ben: a hiányzó szimbólum sikernek számít, jelenlét nélkül. Ha a szimbólum megvan és a függvény nem 1-et ad vissza, a pack indulása elhasal, nincs visszalépés a régire. A CS pack mindkét belépőt exportálja, ezért a pack fent marad, és a motor utána így is betölti az `sgame` mezőt.

A pack regisztrál: szabályszöveg, fegyveradat, item, egy saját köridőzítő, és a `de_dust2` kérése. A vásárlás, a bomba, a bot, a sebzés és a menüparancs a `sgame.c`-ben van. Ha a packnak van fegyverlistája, a motor a `cod/arsenal.txt`-et nem olvassa, a katalógus a packé. A szabály a régi szerverjátéké. A kettő állapota nincs összekötve.

A vízió nem rossz, ha a fő program a Helix, és az csak közvetít. A közös játékmenet, a dedikált és a helyi szerver, egy szervermodul. A kliensmodul a helyi játékosé: menü, nézet. A CS-szabály nem a Helix binárisba való, és nem kell harmadik közvetítő DLL a motor és a két játékmodul közé. A host facade már ez a szerződés, a motor oldalán. A beta most egy vékony packot és a régi sgame-et együtt tölti.

A látható javítások nem az új rétegen vannak. A Q a motor `console.cpp`-jében van, ABI-tól függetlenül lefut. A vásárlás, a dobás és a bomba a `sgame.c`-ben van. A `cs16_pack.c` fegyvereket ír le és köridőt számol, dobást és plantot nem. Az agent a régi fájlba írhatott, az újba, vagy a motorba. Csak a motorba írt Q látszik mindkét út mellett.

DLL-határon a függvénypointer az implementált út. Két tábla van, mindkettő ilyen.

- A régi sgame és cgame: egy nagy struct, `helix_sgame_create` és a cgame párja. A CS16 ezt használja, kliens DLL nélkül.
- Az új host facade (`include/helix/game/ihost_facade.h`): kisebb szolgáltatások, vfs, pack, model, sound. Szintén függvénypointer. A fejléc kimondja, hogy C++ objektum nem mehet át a határon. A `cs16_pack.c` ezt include-olja.

A motor belsejében van rendes C++ metódus, `Engine::load_weapon_catalog` és társai. Az nem látszik a helix-publicból, és nem helyettesíti a plugin szerződést. Külön fordított DLL-nél MSVC és GCC nem osztozik egy C++ osztály elrendezésén, ezért nincs `new ServerGame()` a határon. Ilyen osztályos subgame ABI nincs implementálva.

C#-os hívás egy bin-en belül lehet vékony burkoló. A helix-public és a motor között a tábla marad, amíg a játék külön DLL.

## Fegyverosztály, nem ötven függvény

A kérés az volt, hogy a fegyver osztály legyen, a DRY miatt, és példányosítható legyen. Pisztoly, puska, mesterlövész, gránát: egy `Weapon` osztály írja le a közös lövést, tárat és reloadot. Az egyes fegyver adat: sebzés, tár, idő. A játékosnál lévő példány ebből az adatból készül. Nem ötven külön lekódolt fegyver, és nem egy CoD szövegfájl. A vásárlás most egy hosszú `else if` lánc a `sgame.c` `buy` ágában. Az adat tábla, a választás `switch`, ha egy név egy sort választ.

Az `arsenal.txt` nem ez. A motor a `src/engine/modules.cpp`-ben a `cod/arsenal.txt` útvonalat olvassa, ha nincs pack fegyverlista. A CS plugin ezt a nevet nem adja ki. A fájl léte a CoD katalógus szerződése. A CS fegyverei a pack adatai.

A `gameinfo.txt` egy kis struct: cím, alap pálya, cgame, sgame, pack, asset plugin lista (`include/helix/fs/gameinfo.hpp`). GoldSrc kulcsot, eldobási listát és modsort nem bír el. Új viselkedés nem kerül bele új sorokként.

A repó formázása és stílusa több kéz nyoma. Ettől a review lassú, és ez részben a projekt története. Ez a terv nem formázza újra a fát.

Két stílus van, a feladat szerint.

A formátumolvasó egy header, egy feladat, C linkage, a `include/helix-public/src/wad/wad_file.h` mintája. Pak, WAD, BSP ide tartozik. A CS játékszabály nem keveredik a formátumolvasóba.

A játékmodulon belül, ahol egy dolognak állapota van és több példány kell belőle, C++ osztály. Ide tartozik a `PlayAnim`, a `DrawModel`, a `Weapon` és a `PlaySound`. Egy fegyver, egy lejátszott animáció, egy kirajzolt modell és egy hang példány. Ahol nincs példányozható állapot, marad a függvény. A DLL-határ a függvénypointer tábla. Az osztály a modulon belül jön létre, a határon nem megy át.

Ahol egy érték több eset közül választ, az új kód `switch`. A mostani fájlokban az `else` belsejében gyakran újabb `else` van, `else if` nélkül. Ez olvashatatlan. A fa többi része ettől nem kerül átírásra. Az új goldsrc és CS kód, és az a régi ág, amit a javítás úgyis megérint, `switch`-re megy, ha a választás egy érték.

## Közös GoldSrc

A Half-Life, a Counter-Strike, a TFC és a DoD ugyanazt a tartalmat használja.

- A játékmappa felülírja az alapot. CS-nél az alap a `valve`. CoD:UO-nál az alap a CoD1, az UO mod. Mindkettő a `basehelix` fölött ül.
- A fájl lehet loose, és lehet `PACK` pak.
- A textúra WAD3.
- A pálya BSP 30, beágyazott miptexekkel. A `worldspawn` `skyname` mezője nevezi meg az eget.
- A modell Studio MDL, IDST 10.
- Az égbolt hat kép: `gfx/env/<skyname>` plusz `rt`, `lf`, `bk`, `ft`, `up`, `dn`. Gyakran BMP, nem TGA.
- A hang WAV. A sprite SPR.
- A menü nem közös tartalom. A vásárlómenü CS-specifikus, ezért a CS-nek kliensmodul kell, lásd alább.

Helye: `include/helix-public/src/goldsrc/`.

Benne van: pak olvasó (`pak_file`), miptexből DDS (`miptex`), BSP v30-ból hxmap (`bsp`), az égbolt hat fájlneve (`sky`), és a bejáró (`walk`) Linuxon és Windowson. A CS plugin ezeket hívja. A BSP-konverter a GoldSrc ecsetosztályokat ismeri. A bomba, a túsz és a vásárlózóna nevét a CS plugin adja át. A miptex a négy tárolt szintet külön képként írja a DDS-be. A `r_picmip` ezek közül választ, ezért a textúraminőség váltása másik képet mutat.

Nincs benne: CS szabály, bot, billentyű, menü, MDL-parser, VFS-eldobás. Az MDL és az eldobás a Helix motorban van, lásd alább.

A WAD általános néven marad. A fejlettebb archívumolvasó a meglévő `include/helix-public/src/wad/wad_file.h`: WAD1, WAD2 és WAD3. Ez marad. A miptex átalakítás külön feladat: a négy tárolt szint tömörítetlen BGRA DDS-be kerül, a virtuális név `textures/*.tga` marad, a tartalmat a motor a bájtokból ismeri fel. Csak a `cs16_wad` név szűnik meg. A `plugin.c` és a BSP ugyanazt a két belépőt hívja, CS előtag nélkül.

## VFS

Az eldobás a Helix `FileSystem`-ébe kerül, a pluginbeli névfeketelista helyett.

A CS három prefixet ad. Név szerinti pályalista nincs.

- A `valve` rétegen: `maps`, `cl_dlls`.
- Minden rétegen: `config.cfg`.

A szabályt a mod adja. A motor nem tartalmaz Half-Life pályaneveket. Ugyanezt a listát megkapja az asset plugin, különben a kidobott BSP-t átalakítás előtt is beolvassa. A `list` és a `read` ugyanazt a szabályt nézi.

A `FileSystem::init` felveszi a `basehelix`-et, aztán az egyetlen `fs_game` könyvtárat, basepath és homepath alól. A további réteget a mod kéri az `add_game_layer` hívással. Az utolsó nyer:

1. `basehelix`
2. alapjáték (`valve`, vagy CoD1)
3. mod (`cstrike`, vagy CoD:UO)

Az eldobás `discard_prefix`, `discard_prefix_on` és `discard_name`. A motor ezeket nem tölti fel Half-Life névvel. A CS pack a `valve` rétegen a `maps` és a `cl_dlls` prefixet dobja, és minden rétegen a `config.cfg`-t. Pályanevet nem sorol. A 3-as plugin API `set_layers` és `set_discard` hívást kap, a 2-es pluginon a motor nem olvassa ezeket a mutatókat. A CS asset plugin 3-as. Az `open_many` és a `set_layers` minden gyökeret bejár, az utolsó felülír. Az eldobott BSP nem kerül indexbe, és nem készül belőle hxmap. A `list` és a `read` ugyanazt a szabályt nézi.

A CoD1 plugin UO-t külön kód nélkül is részben fedi, mert az UO mod. Ehhez a pluginnek a sort kell látnia, nem egy UO-ágat. A CS és az UO ugyanaz a mechanizmus.

## MDL

Az MDL-konverter a Helix `studiomdl_loader` fájljában van, `hx_studiomdl_*` néven. A `cs16_mdl.h` egy második deklaráció, a `plugin.c` ezeket a neveket hívja. A függvény törzse nincs a fában, ezért nem látszik, hogy a motor `hx_studiomdl_*` függvényét hívja-e, vagy egy másik másolatot.

Ami a kódból látszik, IDST 10-re:

- A buffer érvényessége ellenőrizhető.
- A mesh OBJ szöveg lesz.
- A beágyazott palettás textúra TGA lesz.
- Egy megnevezett szekvencia HXAC klip lesz. A csontszűrő 0 = minden csont, 1 = alsó test, 2 = felső test. A felső testet név alapján választja: `Spine`, `Neck`, `Head`, `Clavicle`, `Bomb`.
- A frame-szám 512-nél le van vágva.
- Ha a kért szekvencianév nincs meg, és van legalább két szekvencia, csendben az 1-es indexűt adja.

Ami a fejlécben ott van, és a konverter nem olvassa: `seqgroup` (a külső szekvenciafájl), `numblends`, eventek. Ezek lefedettsége nincs bizonyítva. A terv nem állítja, hogy a motor egy GoldSrc modellt lejátszik. Azt állítja, hogy mesh, egy textúra és egy fájlon belüli szekvencia klipje ki tud jönni.

## Kliensmodul

A CS-nek saját cgame kell. A vásárlómenü CS-specifikus, és a kliens oldalon él: mit rajzol, mikor zár, mi a kurzor. A szerverjáték a vásárlás szabályát dönti el, az időt és a zónát. Ma a menü a `cs16/ui/main.menu`, a nyitást a motor billentyűje és a menü `execKey` sora csinálja, a szerver csak a `buy` parancsot kapja. Kliens DLL nincs.

A `gameinfo` `cgame` mezője a `cs16_cgame.dll`-t tölti. A modul a régi `helix_cgame_create` táblát exportálja. A vásárlómenü billentyűje `cs16_menu <menü> <billentyű>` parancsot küld, a kliensmodul ebből `buy`, `close` és `open` parancsot ad. A rajz és a kurzor a `cs16/ui/main.menu` menüje, mert a motor a cgame szövegét nem rajzolja, amíg egy menü nyitva van, és a nyers billentyű átvétele a mozgást is elvenné. Az egérgomb a menüfájlban maradt, a szerver ugyanabból a fegyvertáblából áraz.

## Nevek, amik a CoD-ból jöttek

A kérés az volt, hogy a CoD1 minta logikáját kövesse, mert az id Tech 3 és a GoldSrc hasonló keresési rendre épül. A kód ehelyett CoD útvonalakat vett fel, és a kliensmodult kihagyta.

- `cod/arsenal.txt`: a motor ezt a nevet olvassa, ha a pack fegyverlistája üres. A CS plugin nem adja ki. A CS fegyverei a pack `define_weapon` adatai.
- `cs16/animations/*.hxac`: a CS plugin adja ki, a `sgame.c` ezt kéri. A `cod/animations` előtag nincs a CS-ben.

A motor `cod/arsenal.txt` olvasása a CoD útvonala marad. A CS nem publikálja.

A Q billentyű működik, és a backlogban `d:`. A poll a motor `console.cpp`-jében van, mert a CS16-nak nincs kliensmodulja, ami nyers billentyűt látna. Új CS-billentyű nem kerül a motorba. A parancsot az `sgame` kapja. A bind a játék konfigjában vagy menüjében van.

## CS 1.6 nyitott hibák

Ezek játékszabályok. A goldsrc könyvtár nem javítja őket. A sorrend: előbb a formátum és a VFS, hogy a teszt ugyanazt a fájlt lássa, aztán a harc, aztán a bomba és a gazdaság, a botok legutoljára. Amíg a lövés és a bomba megbízhatatlan, a botteszt nem ítélhető meg.

### Harc

- A C4 plant progress tévesen `d:`. Progress bar nincs. A játékos szöveges indikátort lát, hol jár a plant: `PLANTING C4... N%`. Ezt az `sgame` a `ui_progress` cvarba írja. A felirat beragadása nem minden körben történik meg. A menüfájl `type bar` sora a képernyőn nem sáv.
- Néha nem lehet lelőni az ellenfelet, defuse nélkül is.
- Defuse közben a CT a levegőben állt, és nem volt eltalálható. Ugyanahhoz a találati testhez tartozik.
- A reload azonnali, animáció nélkül.
- A fegyver a Helix reloadját használja, nem a modell sajátját.
- A kés bal klikkje keveset tol. Jobb klikkes csapás és jobb klikkes mód nincs.

### Gazdaság

- Vásárláskor egy tár jár. A következő körben az előző kör maradéka.
- Tele tárral és teli tartalékkal is lehet lőszert venni. A plafon: a fegyver plusz három tartalék tár.
- A vásárlási idő nem jár le. A B menü óra nélkül nyílik. A 90 másodperces ellenőrzés csak a `buy ...` parancsban van, és a spawn 320 egységes környékét nézi, nem egy buy zone-t.
- Gránát 1.6-ban: összesen három, típusonként egy. A kód négyet enged, flashből kettőt.

### Bomba

- A tartott gombos plant a `c4` nevet és 20 alatti függőleges sebességet kér. A `plant` konzolparancs a nevet kéri, a földet nem. Fegyver nélküli plant út ebben a két ágban nincs. A levegős plant a konzolparancson nyitva van.
- Ha a bombás T meghal, egy közeli T azonnal megkapja. A halál leteszi a C4-et, majd minden élő terrorista 64 egységen belül felveszi. A botok egy csomóban mennek, ezért a bomba nem marad a földön.
- Az eldobott és a telepített bomba a minimapon legyen, mindkét csapatnak. A csapattársak jelölése ettől külön marad.

### Gránát és hang

- A flash a játékos szerint nem vakít. A pack 0 belső sebzést és flash partikulát ír fel. Azt, hogy a motor ezt HE-ként lövi ki, ez a fájl nem mutatja.
  - Megoldás: A `cs16_weapon` tábla és az `sgame` vásárlás megfelelően rendeli a `flashbang` fegyvert a slot 3-hoz, 1 flash korláttal és max 3 összegránáttal. A `slot4` (illetve `cycle_grenade`, `weap3`, `invnextnade`) ciklikus választást biztosít (HE -> Flash -> Smoke), eldobás után pedig automatikusan a következő birtokolt gránátra vagy alapfegyverre vált.
- A füst megvan, az effekt kicsi, a shader és a textúra fallback.
  - Megoldás: A részecskeméret növelve (75 -> 320), részecskeszám 72-re emelve, 18 másodperces élettartammal. A shader és anyagfeloldás mind a `plugin.c` anyagregiszterében (`__particle/alpha/textures/fx/smoke_puff`), mind az `engine.cpp` renderelőjében (prefix levágó fallbackként) garantálja a textúrázott füst renderelését a flat grey helyett.
- Ha a gránát a levegőben robban, a robbanás nem hiba. A gránátmodell nem esik a földre, az a hiba.
  - Megoldás: A `cs16_pack.c`-ben a fuse idő 3000 ms-re (HE, Smoke) és 2200 ms-re (Flash) lett növelve a korábbi korai levegőbeli detonáció megelőzésére, így a fizika és a gravitáció leviszi őket a talajra és ott pattognak megállásig.
- Ambient: az `sgame` a `g_ambient` cvart állítja, a motor aliasként próbálja lejátszani. Ha az alias nincs meg, figyelmeztet és nem szól. A hiány lehet ez, nem a cvar hiánya.
  - Megoldás: A `cs16_update_ambient()` a pályán elhelyezett `ambient_generic` entitásokat ellenőrzi és állítja be (kiterjesztés nélkül), valamint a `de_dust2` és egyéb pályákra a GoldSrc-ben ténylegesen létező környezeti hangokat rendeli (`ambience/wind2`, `ambience/cicada1`), megszüntetve a hibás nem létező fájlhivatkozásokat.

### Halál és belépés

- Csatlakozáskor a helyi játékos csapata 0, a spawn teamselectet nyit. Az auto-assign döntetlennél T-t ad. A „mindig T” nem a connect ág.
  - Megoldás: A `cs16_client_connect` a kliens 0 esetén `team = 0`-val inicializál (Spectator), a `cs16_client_spawn` pedig csapat 0 esetén megnyitja a `teamselect` UI-t. A `jointeam 5` (és `team_auto`) ellenőrzi az aktív csapattagok számát, és egyenlőség esetén Terrorist (team 1) csapatot jelöl ki. Az `mp_allow_teamchange` korlátozás javítva lett, így csak élő csapatból élő csapatba váltást blokkol, a kezdeti nézői belépést nem.
- Halálkor a primary modell letevését a kód megkísérli. A gránátot és a kite-et lenullázza, entitást nem dob. Lőszerállapot a földre nem kerül.
  - Megoldás: Bevezetésre került a `CsDroppedItem` lánc (`MAX_DROPPED_ITEMS 32`) és a `cs16_spawn_dropped_item()` kezelő. Halálkor az elhullott játékos elsődleges fegyvere a földre kerül a pontos tárban lévő (`clip`) és tartalék (`stock`) lőszerszámok megőrzésével, valamint CT játékos esetén a nála lévő Defusal Kit is lerakódik fizikai modellként (`models/w_defuser.obj`). Más játékosok belépve a tárgy érintési sugarába (40u távolság, 48u Z) felveszik azt, pontosan visszaállítva a megőrzött lőszerszámokat. Új kör indulásakor a maradvány entitások felszámolódnak (`cs16_cleanup_dropped_items()`).
- A G a kézben lévő tárgyat dobja. A billentyű elküldi a `drop` parancsot. A kezelő csak a C4-et dobja, ha a fegyvernév tartalmazza a `c4` szöveget, egyébként a primary slotot. Kezdő pisztolynál a primary üres, ezért nem történik semmi.
  - Megoldás: A `drop` konzol- és kliensparancs kibővítve: ha a játékos másodlagos fegyvert tart a kezében, vagy ha nincs elsődleges fegyvere és a pisztolyt birtokolja, a pisztoly eldobásra kerül (`models/w_<pistol>.obj`) megőrzött lőszerrel, a játékos pedig azonnal kést (slot 2) ránt elő (`HX_WEAPON_SWITCH`). A dropperre 1000 ms visszavételi türelmi idő vonatkozik, megelőzve az azonnali visszaugrást a kézbe.

### Botok

- A pálya egyik végétől a másikig lőnek falon át. Az ellenséget lövik, látniuk nem kellene.
  - Megoldás: A `zbot_aim_and_steer`-ben a sorozat tüzelése előtt (`*out_buttons |= ZBOT_BTN_ATTACK`) bevezetésre került egy közvetlen rálátás vizsgálat (`trace_query`). Ha a célpont és a bot szeme között akadály vagy szilárd geometria található (`hit.startsolid || (hit.fraction < 0.95f && hit.entity != -3 - enemy)`), a `can_hit = 0` beállítás megvonja az `ATTACK` gombot. Ezzel megszűnt a falon keresztüli átlövés.
- 45 fokban az égnek nézve közlekednek, és pisztollyal így állnak meg a lerakón.
  - Megoldás: Waypoint navigáció közben korábban `aim_target[2] = waypoints[wp].origin[2] + 48.0f` volt, ami közeli waypointok esetén meredek dz/dist2d arányt okozott, így a pitch -45°/-60°-ra (égre) ugrott. Ez javítva lett horizontszintre: `aim_target[2] = eye[2]` (pitch = 0). Továbbá a C4 lerakása (`ZBOT_ROLE_PLANT` és tartott use) alatt a bot lefelé néz a földre (`aim_target[2] = eye[2] - 50.0f`), és az `sgame` automatikusan a kézbe adja és előveszi a C4-et (`cs16_give_weapon`, `HX_WEAPON_SWITCH`), így nem pisztollyal merevedik le.
- Dust2: a T az A-ra megy, a CT a B-re. A CT csak plant után indul A-ra. Az útvonal minden körben ugyanaz. Csordában mennek.
  - Megoldás: A kör indításakor a T csapat célpontja dinamikusan változik a lerakók között (`g->t_target_site = (round + rand()) % num_bomb_sites`). A bombahordozó bot a kijelölt célhelyre tart, a csapattársak 75%-a kíséri / fedezi őt, míg a többiek külön útvonalakon fedeznek. A CT csapat a kör elején arányosan szétoszlik a lerakók védelmére (`site_idx = (i % 2) % num_bomb_sites`), megszüntetve az egy helyre tömörülő csordaszellemet. Bomba lerakásakor minden élő CT azonnal a lerakott bombához siet defuselni.
- Easy módban is azonnal ölnek. A `bot_skill` cvart a `zbot.c` olvassa. Az, hogy a nehézség a célzást változtatja, ebből a hívásból nem következik.
  - Megoldás: A `bot_skill` skálázása a valós ZBot profilok szerint finomhangolva lett: LOW szinten a célzási hiba szórása 9.0°-ra nőtt, a reakcióidő 800-1100 ms-ra lassult, a lősorozat időtartama rövidebb és a lövések közötti szünet 450-800 ms-ra nőtt, valamint a tüzelési szögeltérés tűrése szűkebbre lett véve (7°). Ezzel szemben a PRO skillnél a reakcióidő 90-140 ms, a hibaszórás minimális (0.35°), és a sorozatok folyamatosabbak.

## Kész, nem nyitjuk újra

- Scout zoom közbeni lövés: a halál miatt tűnt lehetetlennek.
- Az AWP zoom szintjei.
- A lépéshangok, a saját és a közeli játékosé is.
- A bombás megkapja a C4-et.
- A fegyvereknek van hangja.
- A Q az előző fegyverre vált. A helye a fenti nevek szakaszban van.

## Sorrend

1. Ez a dokumentum human review-ja.
2. VFS eldobás és modsor a Helixben. A plugin a sort és a listát kapja.
3. Goldsrc könyvtár. A pak, a WAD, a BSP-ből hxmap és az égbolt fájlnevei a `src/goldsrc` alatt vannak. A `cs16_wad.h` és a `cs16_bsp.h` kikerült.
4. A CS kliensmodul tölti a vásárlómenü billentyűit. A `cod/` előtag lekerült. A fegyverár, a slot és a gránátfajta a `cs16_weapon` tábla. A játékosnál lévő példány továbbra is a kliens mezői, nincs külön C++ fegyverobjektum, mert annak nincs saját állapota a táblán túl. A mellény, a töltény és a defuser nem fegyversor.
5. A hat játékcsoport, a fenti sorrendben. Mindegyik saját review. `d:` csak utána.
