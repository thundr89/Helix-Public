# Call of Duty (2003) Multiplayer

## Magyar

1. Bontsd ki a ZIP-et a kompatibilis Helix Runtime könyvtárába úgy, hogy a `hxcod/gameinfo.txt` az indítható fájl melletti `hxcod` mappába kerüljön. A kompatibilis runtime-buildet a kiadás leírása adja meg.
2. Szükséges a saját Call of Duty (2003) telepítésed. Ha a játék helyét az adapter nem találja automatikusan, a `HELIX_COD_ROOT` környezeti változó a telepítés `Main` könyvtárára mutasson.
3. Indítás a runtime könyvtárából: `helix --game hxcod`. Az alapértelmezett pálya `mp_harbor`.

A Helix Runtime és az eredeti játékfájlok külön szükségesek. A modulok forrása a [Helix-Public](https://github.com/thundr89/Helix-Public) kiadási tagjén, a licenc a csomag `LICENSE` fájljában érhető el.

### A kiadás állapota

Jelenleg csak offline, botokkal játszható. Az online többjátékos mód nem támogatott.

Windows x64-en az `mp_harbor` indítási próba lefutott. Linux Mint 22.3-on a modulok lefordultak, de két CoD/GSC teszt elbukott. Linuxos játékmenet-próba még nem készült.

A modulok ingyenes előzetes kiadások, támogatási vagy frissítési vállalás nélkül.

## English

1. Extract the ZIP into the compatible Helix Runtime directory so that `hxcod/gameinfo.txt` is in the `hxcod` folder alongside the executable. Check the release notes for the matching runtime build.
2. Use your own Call of Duty (2003) installation. If the adapter cannot locate it automatically, set the `HELIX_COD_ROOT` environment variable to the installation’s `Main` directory.
3. Run `helix --game hxcod` from the runtime directory. The default map is `mp_harbor`.

The Helix Runtime and the original game files are required separately. Module source is available at the [Helix-Public](https://github.com/thundr89/Helix-Public) release tag. See the included `LICENSE` file.

### Release status

Currently playable only offline with bots. Online multiplayer is unsupported.

On Windows x64, the `mp_harbor` startup smoke test completed. On Linux Mint 22.3, the modules built, but two CoD/GSC tests failed. Linux gameplay has not been playtested.

These modules are free previews. Support and updates are not guaranteed.
