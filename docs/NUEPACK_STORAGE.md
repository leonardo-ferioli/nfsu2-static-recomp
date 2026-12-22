# The game's files through NUE's file system and from `.nuepack` packages

First step towards an application that rebuilds itself from packaged, compressed files (Android first): the 64-bit port reads the game's resource files
through NUE's virtual file system, and a `.nuepack` made from a game file can stand in for that file.

Code: `platform/nue/nue_storage.{hpp,cpp}` (the file system), `platform/nue/nue_pack_storage.{hpp,cpp}` (the packages), tests `platform/nue/nue_storage_tests.cpp`
(ctest `nue_storage`, synthetic files, no game data) and `platform/nue/nue_pack_real_tests.cpp` (ctest `nue_pack_real` when `-DNFSU2_NUEPACK_DIR=<packages>` is given).
Packages are made with `tools/make_nuepack.py` (branch `nuepack-mali`); they are game data and live outside the repository.

## 1. How the game reads its files (verified)

The translated game opens and reads its `.BUN/.LZC/.BIN` with `CreateFileA / ReadFile / SetFilePointer / GetFileSize`; the Win32 facade serves them with
`legacy_win32`'s `FileSystem`, which works on a `platform::Storage` (`platform/storage.hpp`: roots, case-insensitive names, handles with position, `read_at`,
`stat`, `list`...). `Win32Facade::Impl::make_game_storage` mounted the game folder as root `data` on `platform::stdlib::make_storage()` (std::filesystem), and the
guest's drive `C:` and current directory are that root. The port never sees the container: the game parses the `.BUN` itself, decompresses JDLZ itself and
creates its Direct3D textures with `CreateTexture` + `Lock/Unlock` of DXT blocks.

So the seam is the `Storage`: replacing it changes where the bytes come from and nothing else. `Win32LayerOptions::storage_factory` (new) lets a host give the
facade its own `Storage`; the facade still mounts the game folder as `data` on it. Empty = std::filesystem as before (the 32-bit Windows host does not use it).

## 2. `NueStorage`: the game's files through `nue_vfs_*` / `nue_file_*`

`nue_backend::make_nue_storage()`. Same paths as the port's (`data:GLOBAL/GLOBALA.BUN`, `\` accepted, case-insensitive per segment), same statuses (checked
against the std storage by a scripted differential test: reads, seeks, `read_at`, listings, stat, create/exclusive/append/truncate, rename/remove of files and
folders, missing paths, roots, threads reading one handle with `read_at`).

* NUE's VFS is process wide and has a `data` root of its own (the program's folder, or the imported game data on a phone). The game's folder is therefore **not**
  mounted on that root: every root of this storage is mounted under a private name (`nfsu2-<instance>-<root>`) and paths are rewritten on the way in. Two storages
  never see each other's mounts and the launcher's own lookups are untouched.
* A host whose game data already is a NUE root (Android: the imported copy or an OBB) says so with `use_nue_root("data", "data")` and nothing is mounted.
* Differences from std that were closed on purpose: a file opened with `create` does not create missing folders (CreateFile does not); a mount of a missing folder
  fails; reading at the end of a file is `ok` with 0 bytes.
* Native paths (`C:\...`) pass through untouched.

Wired in `nfsu2_launcher64` (default; `--file-backend std` or `file_backend=std` in `[launcher]` goes back to std::filesystem) and in the headless boot of
`speed_raw/speed_fast64 --boot64` (`NFSU2_BOOT64_FILES=nue`).

## 3. `PackStorage`: a package stands in for a game file

`nue_backend::make_pack_storage(inner, options)` wraps any `Storage` (normally `NueStorage`). `options.package_root` is a folder with the game's layout where each
resource file `X` may have `X.nuepack` (`TRACKS/STREAML4RA.BUN.nuepack`). The package folder is mounted read-only under a private NUE root and listed once, so
a package can be inside a NUE mount (OBB, assets) as well as a plain folder.

| what the game does | what happens |
|---|---|
| opens a file for reading that has a package | policy decides: `loose_first` (default): the inner storage's file if it exists, the package otherwise; `pack_first`: the package |
| opens it for write / create / truncate / append | always the inner storage (packages are read-only) |
| opens a file with no package (the 63 `VINYLS.BIN`, `ps_active.bin`, saves...) | the inner storage, untouched |
| `stat`, `list` of a folder that only the packages have | synthesised from the package names (a phone whose game folder holds nothing but packages) |
| `stat` of a packaged file | size from the container (`nue_asset_container_info.content_size`) without rebuilding, except `.LZC` (see below) |

What a package yields (`nue_pack_open_file` + `nue_pack_export_container` + `nue_asset_container_write` with the pack's codec):

* **`.BUN` and `.BIN`: the original bytes**, rebuilt from the `source` variant (NUE verifies this on all 70 files of its own test; `nue_pack_real_tests` on ours).
* **`.LZC`: not the original stream.** The game's `.LZC` is the `.BUN` compressed with JDLZ; the package keeps the decoded content and the storage compresses it
  again with NUE's encoder. The stream differs from the original (a different, valid JDLZ stream: `GlobalB.lzc` is 5 145 778 B originally, 5 113 759 B rebuilt) and
  decodes to exactly the same content, which the game decompresses itself. There are three `.LZC` files in the game. If byte identity ever matters, the package
  would have to keep the original compressed bytes (see section 6).
* Six `.bin` files that are not resource containers have no package (`ps_active.bin`, `vs_active.bin`, `Support/ereg.bin`, `CarHeadersMemoryFile.bin`,
  `GlobalMemoryFile.bin`, `InGameMemoryFile.bin`): they fall through to the inner storage like any file without one.

Cost (section 4 has the measured numbers): a file is rebuilt whole, in memory, when it is first read, and kept in an LRU cache with a byte budget
(`cache_bytes`, default 256 MB; `--pack-cache-mb`). A file that is open is never evicted from under its reader (handles hold the bytes); a file bigger than the
budget is rebuilt on every open. Concurrent opens of one file rebuild it once.

Options of `nfsu2_launcher64` (also in `[launcher]` of launcher.ini): `--pack-dir DIR` (`pack_dir`), `--pack-policy loose|pack` (`pack_policy`),
`--pack-cache-mb N` (`pack_cache_mb`), `--file-backend nue|std` (`file_backend`). `--verify-only --pack-dir DIR` checks that the folder is readable.
Boot test: `NFSU2_BOOT64_PACKS=<dir>`, `NFSU2_BOOT64_PACK_POLICY=pack|loose`, `NFSU2_BOOT64_PACK_CACHE_MB`.

## 4. Measured (Windows x64, Release, the user's game folder and the packages of `tools/make_nuepack.py --platform mali`)

`nue_pack_real_tests <game> <packages> --all` compares every packaged game file with its loose original: **768 packages; 721 rebuild and match** (`.BUN`/`.BIN`:
SHA-256 of the bytes equal; the 3 `.LZC`: SHA-256 of the decoded content equal), 749.9 MB of game files rebuilt in 32.8 s in total (about 23 MB/s with a cold disk,
the first run; about 100 MB/s warm). Nothing differs. **47 packages cannot be rebuilt by NUE today** and are served from the loose file (they are not a mismatch,
the exporter refuses them: `NUE_ERR_CORRUPT: nuepack: texture '...' has no place in the rebuilt container`): the 31 `CARS/*/TEXTURES.BIN`, `GLOBAL/DYNTEX.BIN`,
`FRONTEND/LOC4DYNTEX.BIN`, `LanguageTextures.bin`, `HUD_CustomTextures_00..10.bin`, `MAGAZINES_STREAMING_HIGH/LOW.bin`. `nue_pack.exe export` fails the same way, so it is
NUE's rebuild of texture packs with a layout the tests did not cover, not this adapter (reported to the nue-assets owner).

Cost of one rebuild, each in a fresh process (`--measure REL`; time = open + rebuild + copy to the caller; the process' peak includes the 120 MB copy the test holds):

| file | size | time | peak memory of the process |
|---|---|---|---|
| `TRACKS/STREAML4RD.BUN` (the biggest) | 120.6 MB | 1.18 s | 464 MB (baseline 22 MB) |
| `GLOBAL/GLOBALB.BUN` | 8.0 MB | 0.04 s | 48 MB |
| `GLOBAL/GlobalB.lzc` (compressed again) | 5.1 MB | 0.27 s | 48 MB |
| `CARS/240SX/GEOMETRY.BIN` | 7.7 MB | 0.08 s | 44 MB |

A rebuild holds about 2.7 times the file at its peak (the pack read, the container's payloads, the output) and keeps 1 time afterwards (the cache). Compressing again
costs about 5 times a plain rebuild (JDLZ encoder). The first read of a track's streaming file therefore costs about a second and 120 MB for as long as it stays cached
(`--pack-cache-mb`); a phone should set the budget to what it can spare, and the biggest files (streaming BUNs) are the first thing to replace by reading ranges instead of
rebuilding whole files (section 6).


### What was and was not exercised

* ctest (Windows x64, `-DNFSU2_NUEPACK_DIR=<packages>`): `nue_storage` (synthetic, no game data), `nue_pack_real` (the sample of 11 files; `--all` for the 768) and the other
  54 tests pass (`platform64_4g` failed once under `ctest -j4`, memory contention, and passes alone).
* Headless boot `speed_raw --boot64` with the game folder: with `NFSU2_BOOT64_FILES=nue`, and with `NFSU2_BOOT64_PACKS=<packages> NFSU2_BOOT64_PACK_POLICY=pack`, it
  makes the same calls in the same order and stops at the same import (`Direct3DCreate9`, no GPU in that program) after the same 684 110 translated instructions as with
  std::filesystem. That boot only opens one file, so **the game has not yet read a packaged file**: that needs a real run of `nfsu2_launcher64 --pack-dir <packages>
  --pack-policy pack` (a window; the 64-bit program needs `generated_fast64`, which this session did not build). `launcher64_cli` (new cases for the options) was not run for the
  same reason; `launcher64.cpp` compiles.

## 5. How the `astc` variant would reach the GPU (design; nothing of this is built yet)

Today (checked in `third_party/nue-engine/src/legacy/d3d9/src/layer/layer_resources.cpp` and `formats.cpp`): `create_texture` picks the GPU format once with
`gpu_format_for(info, caps)` and creates every mip level up front; the game then fills levels with `LockRect/UnlockRect` of DXT blocks. A GPU without BC
(every Mali) gets `RGBA8`, DXT decoded on the CPU at each Unlock: 8 times the memory of DXT1 and 4 times that of DXT3/5. `nue_texture` is not used by the layer;
NUE has the seam for it (`nue_tex_d3d9_texture_create / _convert_level / _level_gpu_size`, `docs/TEXTURE.md` section 9; `docs/GFX_D3D9_SEAM.md`), unconnected.

Two levels, in this order. Both are changes in NUE's Direct3D 9 layer (owners: nue-d3d9, with nue-texture), not in this repository.

**Level A, no packages: DXT to ASTC at Unlock.** `CreateTexture` asks `nue_tex_d3d9_texture_create` for the plan with the device's caps (`nue_gfx_get_tex_caps`):
on Mali the GPU format is ASTC 4x4 (8 bits per pixel: the same as DXT3/5, twice DXT1, a quarter of RGBA8), and `UnlockRect` of a level calls
`nue_tex_d3d9_convert_level` (DXT blocks in, ASTC blocks out) instead of `decode_dxt`. This alone removes the 4 to 8 times and needs nothing from the port. Its cost
is the transcoding time at every Unlock (the game unlocks thousands of levels while a track streams in): to be measured on a phone, and the reason for level B.

**Level B, with packages: precomputed ASTC by content.** The pack's entries carry `sha256` and `crc32` of the raw bytes of each texture (all its mip levels
back to back, largest first) and one entry per variant. The layer cannot know the game's texture names (it only sees `CreateTexture(w, h, levels, format)` and
`Lock/Unlock`), but it does see the bytes: once every level of a DXT texture has been unlocked (the game fills a texture's levels one after the other, with no
draw in between), the chain's hash is looked up in the mounted packs; a hit hands the `astc` entry's levels to the GPU (`upload` of ready blocks, no transcoding,
and the best quality the offline encoder gave), a miss falls back to level A. The hash of ~10 MB of textures per second of streaming is cheap next to the
decode it replaces (use CRC-32 first, SHA-256 to confirm).

What NUE needs, in order of importance (to be requested from the owners; nothing is edited here):

1. **nue-d3d9**: connect `nue_tex_d3d9_*` at CreateTexture / UnlockRect / UpdateTexture / destroy (the patch is described in `docs/TEXTURE.md` section 9), with
   the texture's GPU format chosen from `nue_gfx_get_tex_caps`; and a hook to ask "give me ready GPU data for this level chain" (below).
2. **nue-assets**: an index by content in a pack reader, `nue_pack_entry_find_by_hash(pack, sha256_or_crc32, variant)` (the reader has a sorted index by name hash
   only), and `nue_pack_set_*`/a registry that holds all packs of a mount so one lookup searches 768 packages (a combined hash index written into
   `nuepack_manifest.json` or a `.nuepackindex` file next to the packages would avoid opening them all at start-up).
3. **nue-texture**: `nue_tex_d3d9_convert_level` DXT1/DXT3/DXT5 to ASTC 4x4 (and BC4/BC5 and the uncompressed formats the game uses) fast enough for streaming, with
   a note of the measured MB/s on aarch64.
4. **this repository** (once 1 to 3 exist): hand the packs to the layer. `PackStorage` already owns the mounted package folder; it would expose its pack list
   (or the hash index) to the Direct3D 9 host hook (`Win32LayerOptions::d3d9_device`), and the launcher passes `--pack-dir` to both.

**Measured on the real packages** (`tools/astc_probe.cpp`: `census`, `compare`, `index`; packages of `make_nuepack.py --platform mali`, quality fast; the game's files are not in the repository):

* (`census` and `index` of astc_probe collapse same-named textures of a pack: the real count, from make_astc_store, is 10199 texture entries, 41660 levels, 18371 distinct, 272 Mtexels.) 8882 texture entries in 239 of the 768 packages (the rest hold geometry, sound tables...), each with a `source` entry and one `astc`-variant entry, same number of mip levels (1 to 8:
  the game's chains stop early, none is a full chain). Source formats: DXT1 5153, DXT3 3048 (no DXT5), BGRA8 504, P8 177 (stored as R8 indices + a 1024 byte palette: roads, `RDP_*`).
* **The `astc` variant is not all ASTC.** The planner picks per texture: opaque DXT1 and DXT3 without alpha -> ETC2 RGB8 (4579 + 249), DXT1 with 1 bit alpha -> ASTC 6x5 (550), DXT3 with alpha
  and P8 -> ASTC 4x4, BGRA8 -> ASTC 4x4 or ETC2 RGB8, 42 tiny ones RGBA8. All are UNORM (no sRGB), none is compressed inside the package (`codec` 0: an entry is a pointer into the mapped
  package). Against the decoded DXT (level 0): ETC2 25 to 31 dB, ASTC 6x5 32 to 35 dB, ASTC 4x4 36 to 59 dB; a fresh ASTC 4x4 of an opaque DXT1 is 58 to 64 dB (a DXT1 block has at most 4 colours, an
  ASTC 4x4 block holds them); 6x6 39 to 43 dB, 8x8 34 to 36 dB. Quality `high` gains 0.1 to 4 dB over `fast` at 4x4.
* Entry `crc32` / `sha256` are those of the entry's raw bytes (all 8882 checked) and the raw bytes are the levels back to back, largest first, rows tight, no header: equal to the chain size for all
  but the 177 P8 textures (indices + palette). The layer's `lock_texture` gives one level at a time with the same tight pitch, so a hash of a level's bytes at `UnlockRect` can be looked up per level
  (36253 levels, 17683 distinct by format, size and bytes; the same level bytes never map to two different GPU formats). What the game itself passes was not traced (needs a run).
* The distinct GPU levels are 187.7 MiB in the variant that is there (302 MiB as stored per package), 252.6 MiB if all were ASTC 4x4; RGBA8 of the same levels is 1010 MiB. A combined index of the
  distinct levels is 17683 records of 44 bytes (789 KiB); `astc_probe index` writes it (about 40 s over the 768 packages).

Decision to take before level B: ASTC 4x4 variant data is stored per texture chain, so a hit needs the exact same chain (the same mip count and level sizes as the
file's). Textures that the game creates with fewer levels than the file's chain (or that it regenerates) simply miss and go through level A.


## 5b. The GPU texture store (what level B became)

The packages' `astc` variant is a mixed bag (ETC2, ASTC 6x5, ASTC 4x4: see the measurements above), so level B does not use it. Instead `tools/make_astc_store.cpp` re-encodes every distinct mip level
of every DXT1, DXT3, BGRA8 and P8 texture of the game as **ASTC 4x4 UNORM** (NUE's `nue_tex_encode_level`, preset `best`, no perceptual or alpha weights: 363 s for the whole game on 6 threads) from the
`source` entries of the packages (the game's own bytes, level by level) into ONE file, `textures.astc4x4` (`platform/nue/gpu_store_format.hpp`: header, index of 18371 records of 48 bytes sorted by CRC-32,
then the blocks, 16 byte aligned; 260 MiB). The key of a level is what the Direct3D 9 layer sees at `UnlockRect`: the game's D3D format, the level's width, height and size in bytes, its CRC-32 and a second 32 bit
hash of its bytes (`level_check`); a P8 level also carries the CRC-32 of its palette and is flagged. `tools/prepare_android_data.py --gpu-store FILE` stores it in the OBB (entry `textures.astc4x4`, data on a
64 byte boundary) next to the game's own files, without packages: 1961 MB instead of 2609 MB.

`PackStorage::find_gpu_level(d3d_format, w, h, size, crc32, bytes, palette_crc, out)` finds a level (binary search on the CRC, no allocation, any thread); the store is mapped at the first lookup and the mapping is
kept until the storage is destroyed, outside `kept_mappings`, so the returned pointers stay valid. `platform/nue/gpu_texture_hook.hpp` (`find_ready_levels`) answers for a whole texture: every level or a miss.
The layer's side (hash the unlocked levels, create the texture as ASTC 4x4, upload the blocks) is NUE's legacy d3d9 layer's `ReadyTextureHook`.

Against the decoded source, per distinct level (PSNR over four channels, minimum / 1st percentile / median; worst error of any channel): DXT1 opaque 51.0 / 54.5 / 59.4, max 5; DXT1 with 1 bit alpha 42.0 / 44.2 / 56.9, max 64,
140 of 14.2 M alpha texels differ, none crosses 128; DXT3 opaque 52.3 / 54.3 / 58.7, max 4; DXT3 with alpha 31.0 / 34.5 / 58.6, max 52, 4.4 % of the alpha texels differ (0.019 % cross 128: a 4x4 ASTC block cannot hold DXT3's
arbitrary 4 bit alpha patterns exactly); BGRA8 opaque 34.0 / 45.3 / 64.0, max 31; BGRA8 with alpha 26.2 / 37.6 / 51.9, max 52, 1.7 % of alpha texels differ; P8 (roads, flagged, not for the layer by default) 22.0 / 33.8 / 46.5.
NUE's alpha-weight flag made DXT3 alpha much worse (minimum 5 dB) and is not used. Not covered (they miss and take the RGBA8 path): textures the game makes at run time, X8R8G8B8, DXT5 (the game has none), the vinyl masks.

## 6. Open points

* Whole-file rebuilding is the simple way to serve the original bytes. A streaming BUN is read in sections by the game: a ranged rebuild (the pack knows every node's
  offset and size in the container) or a plain `read_at` over the pack's stored payloads would not need the 2.7 times peak. It needs an API in NUE
  (`nue_pack_export_range(pack, offset, size, out)`); until then the cache budget bounds it.
* 47 packages (above) cannot be rebuilt; the storage serves the loose file for them (counted in `PackStats::failures`).
* `.LZC` byte identity (three files) needs either the original compressed bytes in the package or a JDLZ encoder that reproduces EA's output; neither exists. Not
  needed while the game decompresses the stream itself.
* `list` reports size 0 for a packaged file that is not in the inner storage and not rebuilt yet (rebuilding every file of a folder to answer a listing would cost
  seconds); `stat` and handles report the real size.
* Where the code lives: `NueStorage` and `PackStorage` are plain port code (`platform/nue/`), compiled and statically linked into the program that carries the translated
  game image (`nfsu2_launcher64`; `speed_raw`/`speed_fast64` for the headless boot). There is no separate tool or step: the program opens the packages itself. The game's
  file accesses all go through the Win32 facade's file group (CreateFileA/W, ReadFile, mappings, FindFirstFile...), so no hook into the game's own functions (mods) was needed.
* Starting from the packages alone: with `--pack-dir`, the launcher accepts a game folder that has none of the data folders when the package folder has `GLOBAL`, and a data
  folder (`GLOBAL`, `FRONTEND`, `CARS`, `TRACKS`, `LANGUAGES`) may be the package folder's. The game folder is then only where `UserFiles` and the loose files go. Not
  covered by the packages (they hold the `.BUN/.LZC/.BIN` resource containers only): `SOUND`, `MOVIES`, `SDATA`, `UserFiles`, the 63 `VINYLS.BIN`, the six non-container `.bin`
  files and the 47 packages NUE cannot rebuild: those still have to be loose files. `SOUND` is still required to exist by the launcher's check.
* Android: with `use_nue_root` and the synthesised folders of `PackStorage` the loose game folders could go too, once the Android entry point exists (the integration
  session's work).
