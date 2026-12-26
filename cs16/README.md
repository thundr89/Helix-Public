# Counter-Strike 1.6

## Magyar

1. Bontsd ki a ZIP-et a kompatibilis Helix Runtime könyvtárába úgy, hogy a `cs16/gameinfo.txt` az indítható fájl melletti `cs16` mappába kerüljön. A kompatibilis runtime-buildet a kiadás leírása adja meg.
2. Helyezd a saját Counter-Strike 1.6 telepítésed `cstrike` mappáját a csomag `cs16` könyvtárába. Ha elérhető, a `valve` mappát mellé helyezheted, a `cs16/valve` útvonalra.
3. Indítás a runtime könyvtárából: `helix --game cs16`. Az alapértelmezett pálya `de_dust2`.

A Helix Runtime és az eredeti játékfájlok külön szükségesek. A modulok forrása a [Helix-Public](https://github.com/thundr89/Helix-Public) kiadási tagjén, a licenc a csomag `LICENSE` fájljában érhető el.

### A kiadás állapota

Jelenleg csak offline, botokkal játszható. Az online többjátékos mód nem támogatott.

Windows x64-en a `de_dust2` indítási próba lefutott. Linux Mint 22.3-on a modulok lefordultak és két célzott CS 1.6 teszt átment. Linuxos játékmenet-próba még nem készült.

A modulok ingyenes előzetes kiadások, támogatási vagy frissítési vállalás nélkül.

## English

1. Extract the ZIP into the compatible Helix Runtime directory so that `cs16/gameinfo.txt` is in the `cs16` folder alongside the executable. Check the release notes for the matching runtime build.
2. Place the `cstrike` directory from your own Counter-Strike 1.6 installation inside the `cs16` pack directory. If available, place the `valve` directory alongside it at `cs16/valve`.
3. Run `helix --game cs16` from the runtime directory. The default map is `de_dust2`.

The Helix Runtime and the original game files are required separately. Module source is available at the [Helix-Public](https://github.com/thundr89/Helix-Public) release tag. See the included `LICENSE` file.

### Release status

Currently playable only offline with bots. Online multiplayer is unsupported.

On Windows x64, the `de_dust2` startup smoke test completed. On Linux Mint 22.3, the modules built and two focused CS 1.6 tests passed. Linux gameplay has not been playtested.

These modules are free previews. Support and updates are not guaranteed.
