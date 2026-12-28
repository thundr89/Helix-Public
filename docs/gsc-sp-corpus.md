# CoD1 SP · GSC fordítás és statikus linkelés

A vizsgálat 748 helyi GSC-t, 33 gyári IBSP v59 pályát és 33 visszaállított MAP-fájlt használt. A játékot és a kampányscripteket nem indította el. A visszaállított MAP ugyanazon pályaadat másik ábrázolása lehet. A mérés nem igazol eredeti játékmenetet.

## Eredmények

| Ellenőrzés | Eredmény |
|---|---|
| SP fordítás, fejlesztői blokkok nélkül | 748 / 748 |
| BSP és MAP párosítása | 33 / 33 |
| Kiválasztott entitásmezők egyezése | 32 / 33 |
| Szigorúan linkelhető main, függőségekkel | 33 / 33 |
| Szintetikus és modulpróbák | 6 / 6, köztük 258 VM-ellenőrzés és 13 SP végpontteszt |
| Teljes statikus kapu | Sikeres, 0 feloldatlan név |

A [részletes kimenet](gsc-sp-corpus.txt) a hívásformákhoz darabszámot, a hiányzó nevekhez pályalistát ad. A szigorú linker az el nem ért függvényeket is ellenőrzi. Az eredményből nem következik, hogy mindegyik hiány ténylegesen megállítja a játékot. A regisztráció sem bizonyítja a natív művelet helyességét.

A BSP 29-es blokkjából és a MAP legfelső szintű entitásaiból a node_, info_vehicle_node, actor_ és trigger_ osztályok classname, targetname, target, spawnflags és animscript mezőinek együttes előfordulását mérjük. A credits kivételénél 826 és 479 példányt találtunk. Geometriai egyezést nem vizsgáltunk.

## A változtatások forrásai és korlátai

- **Csapatok.** A maps/_scripted.gsc 162. sora az értesítésre váró katonákat számolja. A maps/ship.gsc 726. és 735. sora két csapatot kapcsol át. A getAIArray 28 helyen üres, 166 helyen egy, 3 helyen két argumentumot kap. A szűrés az aktuális csapathoz tartozást nézi, az ismétlődő nevek nem sokszorozzák a találatot. A maps/redsquare.gsc 261. és 1038. sora mutatja a neutral átsorolást és lekérdezést.
- **Azonos paraméternév.** A maps/redsquare.gsc 1940. és 1965. sorában a hívó azonos kifejezést ad meg az azonos nevű helyekre. Az SP fordító megtartja mindkét pozíciót és az első névhez köt. Eltérő értékek esetére nincs eredeti viselkedési bizonyíték.
- **Útvonalak.** A maps/_tankdrive.gsc 945. sorában a getAllVehicleNodes üres argumentumlistával enumerál. A VM csak a kiválasztott csomópontokhoz hoz létre objektumokat. A szintetikus próba 8192 bemeneti entitást ad.
- **Események.** A maps/burnville.gsc 532–533. sorában a script kis célsugarat ad meg, majd a goal eseményre vár. A mozgási ágban az elakadás önmagában nem fejezi be a célt. Az animscripts/SetPoseMovement.gsc 1111–1150. sorához tartozó kritikus szakasz állapota entitásonként kérdezhető le. A teljes animációmegszakítási szabály nyitott.
- **Hívásformák.** Az animscripts/scripted/truckride_backoftruck.gsc 121. és 124. sora, valamint az animscripts/combat.gsc 727. sora alapján a shoot 0, 1 vagy 2 argumentuma eljut a tesztben a fogadóhoz. A tényleges lövés, találat és pontosság játékszimulációs viselkedése továbbra is nyitott. Az animscripts/init.gsc 207. sora alapján a getEntByNum negatív azonosítóra undefined értéket ad.
- **Bizonyítás.** A teszt a valódi SP modul belépési pontját szintetikus importokkal ellenőrzi. A hívások listája nem adja meg a hiányzó AI-, animációs, fizikai és járműműveletek összes állapotát, időzítését és mellékhatását. A linker szigorú maradt. A jelentés nem használ üres sikerágakat a hiányzó műveletek helyett.

## Publikus SDK bekötések (`HELIX_SCENE_CONTROL_SERVICE` és `r_cullDist`)

A teljes 60 feloldatlan név mindegyike valós adapter- vagy publikus SDK-szolgáltatáson keresztül került bekötésre (üres no-op ágak nélkül):
- 55 név az adapterben és a meglévő `hxSGImports` ABI-n (`tests/cod_sp_endpoints_test.c` 6–12. esetek).
- A maradék 5 név a publikus `HELIX_SCENE_CONTROL_SERVICE` (`include/helix/game/isgame_services.h`, `hxSGSceneControl`) és a `r_cullDist` render-cvar bekötésével (`tests/cod_sp_endpoints_test.c` 13. eset, `legacy` és `linked` profilban egyaránt):
  - `cinematic` (`berlin`) → `hxSGSceneControl::play_cinematic` (`Engine::start_cinematic_video`, `video_dreamroq`)
  - `setCullDist` (`pegasusnight`) → `r_cullDist` cvar (`view.z_far` / `camera_range`)
  - `setReverb` (`sewer`) → `hxSGSceneControl::set_reverb` (`SoundWorld::set_spatial_environment`)
  - `setVelocity` (`stalingrad`) → `hxSGSceneControl::set_player_velocity` (`PlayerState::velocity`)
  - `lockLightVis` (`stalingrad`) → `hxSGSceneControl::lock_light_vis`

Ennek eredményeként **33 / 33** SP pálya szigorúan linkelhető, **0** feloldatlan névvel (`gsc_sp_corpus.py` kilépési kód: `0`).

## Ismétlés

A Helix-Public gyökeréből, konfigurált CMake builddel. Az utolsó argumentum a helyi adatgyökér, alatta a maps és a decompiled maps/sp könyvtárakkal. Másik MAP könyvtárat a --maps kapcsoló fogad.

```sh
cmake --build build --target gsc_sp_probe
python tests/gsc_sp_corpus.py build/gsc_sp_probe.exe "<adatgyökér>"
```

A [gyűjtő](../tests/gsc_sp_corpus.py) a [fordítópróbát](../tests/gsc_sp_probe.c) indítja. A riportban az argc:sites párok első száma a paraméterek száma, a második a hívási helyek száma. A kimutatás a névvel hívott külső jelölteket és a kiválasztott beépített tömbműveleteket méri. Az aliasok egy műveletként szerepelnek. A dinamikus függvénymutatók futás közbeni célját ez nem állapítja meg. Hiányzó MAP, fordítási vagy linkelési hiba esetén a kilépési kód nem nulla.
