# CoD1 SP · GSC fordítás és statikus linkelés

A vizsgálat 748 helyi GSC-t, 33 gyári IBSP v59 pályát és 33 visszaállított MAP-fájlt használt. A játékot és a kampányscripteket nem indította el. A visszaállított MAP ugyanazon pályaadat másik ábrázolása lehet. A mérés nem igazol eredeti játékmenetet.

## Eredmények

| Ellenőrzés | Eredmény |
|---|---|
| SP fordítás, fejlesztői blokkok nélkül | 748 / 748 |
| BSP és MAP párosítása | 33 / 33 |
| Kiválasztott entitásmezők egyezése | 32 / 33 |
| Szigorúan linkelhető main, függőségekkel | 33 / 33 |
| Szintetikus és modulpróbák | 6 / 6, köztük 258 VM-ellenőrzés és 17 számozott SP végpontpróba |
| Teljes statikus kapu | Sikeres, 0 feloldatlan név |

A [részletes kimenet](gsc-sp-corpus.txt) a hívásformákhoz darabszámot, a hiányzó nevekhez pályalistát ad. A szigorú linker az el nem ért függvényeket is ellenőrzi. Az eredményből nem következik, hogy mindegyik hiány ténylegesen megállítja a játékot. A regisztráció sem bizonyítja a natív művelet helyességét.

A BSP 29-es blokkjából és a MAP legfelső szintű entitásaiból a node_, info_vehicle_node, actor_ és trigger_ osztályok classname, targetname, target, spawnflags és animscript mezőinek együttes előfordulását mérjük. A credits kivételénél 826 és 479 példányt találtunk. Geometriai egyezést nem vizsgáltunk.

## A változtatások forrásai és korlátai

- **Csapatok.** A maps/_scripted.gsc 162. sora az értesítésre váró katonákat számolja. A maps/ship.gsc 726. és 735. sora két csapatot kapcsol át. A getAIArray 28 helyen üres, 166 helyen egy, 3 helyen két argumentumot kap. A szűrés az aktuális csapathoz tartozást nézi, az ismétlődő nevek nem sokszorozzák a találatot. A maps/redsquare.gsc 261. és 1038. sora mutatja a neutral átsorolást és lekérdezést.
- **Azonos paraméternév.** A maps/redsquare.gsc 1940. és 1965. sorában a hívó azonos kifejezést ad meg az azonos nevű helyekre. Az SP fordító megtartja mindkét pozíciót és az első névhez köt. Eltérő értékek esetére nincs eredeti viselkedési bizonyíték.
- **Útvonalak.** A maps/_tankdrive.gsc 945. sorában a getAllVehicleNodes üres argumentumlistával enumerál. A VM csak a kiválasztott csomópontokhoz hoz létre objektumokat. A szintetikus próba 8192 bemeneti entitást ad.
- **Események.** A maps/burnville.gsc 532–533. sorában a script kis célsugarat ad meg, majd a goal eseményre vár. A mozgási ágban az elakadás önmagában nem fejezi be a célt. Az animscripts/SetPoseMovement.gsc 1111–1150. sorához tartozó kritikus szakasz állapota entitásonként kérdezhető le. A teljes animációmegszakítási szabály nyitott.
- **Hívásformák.** Az animscripts/scripted/truckride_backoftruck.gsc 121. és 124. sora, valamint az animscripts/combat.gsc 727. sora alapján a shoot 0, 1 vagy 2 argumentuma eljut a tesztben a fogadóhoz. A tényleges lövés, találat és pontosság játékszimulációs viselkedése továbbra is nyitott. Az animscripts/init.gsc 207. sora alapján a getEntByNum negatív azonosítóra undefined értéket ad.
- **Bizonyítás.** A teszt a valódi SP modul belépési pontját szintetikus importokkal ellenőrzi. A hívások listája nem adja meg a hiányzó AI-, animációs, fizikai és járműműveletek összes állapotát, időzítését és mellékhatását. A linker szigorú maradt.

## Mit igazol a 33 pálya linkelése?

Mind a 60 korábban hiányzó név feloldható. A 717483a és az 5b94e26 összevetésében a VM és az útvonalzárak kódja azonos, az utóbbi változat további 34 nevet regisztrál. A statikus próba a regisztrációt ellenőrzi. Az alábbi korlátok a közös adapterre vonatkoznak.

- A setAimAnims, setLookAtAnimNodes, setLookAtYawLimits és setProneAnimNodes a paramétereket ellenőrzi. A megadott animációkat és korlátokat még nem alkalmazza.
- A setAutoPickup, aimAtPos és setLookAt mezőket ír. Az SP kódban nem találtam olyan olvasót, amely ezek alapján vezérelné a felvételt, célzást vagy fejmozgást.
- A dropWeapon feldolgozza a sebességvektort, de nem adja át a létrehozott tárgynak. A repülő gránátok állapotát az SP mentés nem őrzi meg. A lövés pontossága, a sebzés, a gránátfizika és az úthossz becslés.
- A 13. próba a helyi, kibővített SDK-val szintetikus szolgáltatót használ. A rögzített host változatból hiányzik a HELIX_SCENE_CONTROL_SERVICE. Ezzel a fejléccel a próba a cinematic elutasítását ellenőrzi. A setCullDist külön cvar útvonalon működik. A négy szolgáltatáshívás futásához a megfelelő fejléc és szolgáltató egyaránt kell.

## Publikus SDK és renderbeállítások

  - `cinematic` (`berlin`) → `hxSGSceneControl::play_cinematic` (`Engine::start_cinematic_video`, `video_dreamroq`)
  - `setCullDist` (`pegasusnight`) → `r_cullDist` cvar (`view.z_far` / `camera_range`)
  - `setReverb` (`sewer`) → `hxSGSceneControl::set_reverb` (`SoundWorld::set_spatial_environment`)
  - `setVelocity` (`stalingrad`) → `hxSGSceneControl::set_player_velocity` (`PlayerState::velocity`)
  - `lockLightVis` (`stalingrad`) → `hxSGSceneControl::lock_light_vis`

## Training és Burnville ellenőrzése playtest nélkül

A tests/cod_sp_endpoints_test.c 14–16. esete mindkét VM-profilban elbukott az adott javítás előtt, majd átment.

- **14. Lőszer.** A training.gsc give_ammo ciklusa 0,2 másodpercenként kérdez. A két eredeti weapon_m1carbine MAP-entitás count értéke 90. A korábbi 5 és 7 művelet a tárat és a készletet nullázta. A teszt négyszer olvas és nulla írást vár két lekérdezés során. A 30-as és 4-es osztó továbbra is közelítés. A fegyver magasságát nem vizsgálja a próba.
- **15. Testhelyzet.** A training.gsc run függvénye guggolást ír elő. Az auto504 → auto419 → auto420 → auto421 út végén wall_dive kezdőpont van. A setGoalNode a megközelítéskor már nem állítja fel a katonát. A próba az előírt testhelyzetet igazolja. A teljes átkelés nyitott.
- **16. MG42.** A tag_player lekérdezés csak pozíciót kér. A korábbi háromelemű tömb kicsi volt a kilencelemű bázishoz. A talpmagasságot a tag közelében talált járható felület adja. Találat hiányában a tag magassága marad. A fegyverfogás és a különböző pózok vizuális illeszkedése nyitott.
- **Burnville útvonalai.** A MAP 19 fence_climb, 12 jump_down_56, 2 window és 2 wall_dive kezdőpontot tartalmaz. Az első három típushoz nincs külön átkelés az adapterben. Az elakadt katonák konkrét útvonala ismeretlen.
- **Flakpanzer.** A maps/_panzer.gsc a maps/_scripted_turrets.gsc animációit indítja. Utóbbi 401., 446. és 474. sora jobb kézbe kéri vissza a fegyvert. Az animscripts/shared.gsc PutGunInHand az üres modellnév és a hasWeapon mező alapján ezt felülírhatja. Az attach ág a has_weapon jelzőt sem állítja vissza. A konkrét hiba oka nyitott, ezért nincs általános automatikus fegyveradás az unlink ágon.

## Hívásleltár

A 748 fájl fejlesztői blokkok nélkül fordított kódjában 295 különböző globális, metódus- és beépített név egyezik a közös és az SP táblázat 74 + 221 nevével. A println a közös listában van. A 762 előfordulás 1–14 argumentumot használ. A 17. végpontpróba ellenőrzi a közvetlen vektorkiírást és a szöveggel való összefűzés mindkét sorrendjét.

A waittill, waittillmatch, endon és notify külön VM-eseményművelet. A waittill kimeneti változói beleszámítanak a forrás szerinti argumentumszámba. A 39 177 TSV-sorban helyi, más fájlba mutató és közvetett hívások, várakozások és típuskonverziók is vannak. A sor és az oszlop a fordító utasításkibocsátási helyét jelöli. A 736 közvetett hívás célját ez nem állapítja meg. A névegyezésből nem következik az egyes paraméterformák és mellékhatások helyessége.

## Ismétlés

A Helix-Public gyökeréből, konfigurált CMake builddel. A második pozicionális argumentum a helyi adatgyökér, alatta a maps és a decompiled maps/sp könyvtárakkal. Másik MAP könyvtárat a --maps kapcsoló fogad.

```sh
cmake --build build --target gsc_sp_probe
python tests/gsc_sp_corpus.py build/gsc_sp_probe.exe "<adatgyökér>" --sites build/gsc-sites.tsv --docs "<Helix>/docs/gsc"
```

A [gyűjtő](../tests/gsc_sp_corpus.py) a [fordítópróbát](../tests/gsc_sp_probe.c) indítja. A riportban az argc:sites párok első száma a paraméterek száma, a második a hívási helyek száma. Az összesítő az egyféle paraméterszámmal előforduló neveket is tartalmazza. Az aliasok külön szerepelnek. A --sites kapcsolóval kérhető a részletes lista, a --docs kapcsoló a két dokumentációs táblát ellenőrzi. Névhalmaz-eltérés, hiányzó MAP, fordítási vagy linkelési hiba esetén a kilépési kód nem nulla.
