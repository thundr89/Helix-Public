# Call of Duty (2003) Single-player

## Magyar

1. Bontsd ki a ZIP-et a kompatibilis Helix Runtime könyvtárába úgy, hogy a `hxcod_sp/gameinfo.txt` az indítható fájl melletti `hxcod_sp` mappába kerüljön. A kompatibilis runtime-buildet a kiadás leírása adja meg.
2. Szükséges a saját Call of Duty (2003) telepítésed. Ha a játék helyét az adapter nem találja automatikusan, a `HELIX_COD_ROOT` környezeti változó a telepítés `Main` könyvtárára mutasson.
3. Indítás a runtime könyvtárából: `helix --game hxcod_sp`. Az alapértelmezett pálya `training`.

A Helix Runtime és az eredeti játékfájlok külön szükségesek. A modulok forrása a [Helix-Public](https://github.com/thundr89/Helix-Public) kiadási tagjén, a licenc a csomag `LICENSE` fájljában érhető el.

### A kiadás állapota

A csomag csak a `training` és az `us_intro` pályát futtatja igazoltan. A kampány többi pályája nem támogatott. A Windows x64-es `training` indítási próba lefutott, egy GSC-hibával a naplóban. Linux Mint 22.3-on a modulok lefordultak, de két CoD/GSC teszt elbukott, és a Linuxos játékmenetet még nem ellenőriztük.

A modulok ingyenes előzetes kiadások, támogatási vagy frissítési vállalás nélkül.

## English

1. Extract the ZIP into the compatible Helix Runtime directory so that `hxcod_sp/gameinfo.txt` is in the `hxcod_sp` folder alongside the executable. Check the release notes for the matching runtime build.
2. Use your own Call of Duty (2003) installation. If the adapter cannot locate it automatically, set the `HELIX_COD_ROOT` environment variable to the installation’s `Main` directory.
3. Run `helix --game hxcod_sp` from the runtime directory. The default map is `training`.

The Helix Runtime and the original game files are required separately. Module source is available at the [Helix-Public](https://github.com/thundr89/Helix-Public) release tag. See the included `LICENSE` file.

### Release status

Only `training` and `us_intro` are confirmed to run. The rest of the campaign is unsupported. The Windows x64 `training` startup smoke test completed with one GSC error in the log. On Linux Mint 22.3, the modules built, but two CoD/GSC tests failed and Linux gameplay has not been verified.

These modules are free previews. Support and updates are not guaranteed.
