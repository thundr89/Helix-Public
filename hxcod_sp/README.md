# Call of Duty (2003) Single-player

## Magyar

1. Bontsd ki a ZIP-et a kompatibilis Helix Runtime könyvtárába úgy, hogy a `hxcod_sp/gameinfo.txt` az indítható fájl melletti `hxcod_sp` mappába kerüljön. A kompatibilis runtime-buildet a kiadás leírása adja meg.
2. Szükséges a saját Call of Duty (2003) telepítésed. Ha a játék helyét az adapter nem találja automatikusan, a `HELIX_COD_ROOT` környezeti változó a telepítés `Main` könyvtárára mutasson.
3. Indítás a runtime könyvtárából: `helix --game hxcod_sp`. Az alapértelmezett pálya `training`.

A Helix Runtime és az eredeti játékfájlok külön szükségesek. A modulok forrása a [Helix-Public](https://github.com/thundr89/Helix-Public) kiadási tagjén, a licenc a csomag `LICENSE` fájljában érhető el.

## English

1. Extract the ZIP into the compatible Helix Runtime directory so that `hxcod_sp/gameinfo.txt` is in the `hxcod_sp` folder alongside the executable. Check the release notes for the matching runtime build.
2. Use your own Call of Duty (2003) installation. If the adapter cannot locate it automatically, set the `HELIX_COD_ROOT` environment variable to the installation’s `Main` directory.
3. Run `helix --game hxcod_sp` from the runtime directory. The default map is `training`.

The Helix Runtime and the original game files are required separately. Module source is available at the [Helix-Public](https://github.com/thundr89/Helix-Public) release tag. See the included `LICENSE` file.
