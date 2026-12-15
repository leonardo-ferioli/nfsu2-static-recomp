# The game's saves and settings on every host (64-bit launcher)

Code: `save_location.hpp/.cpp` (the choice, the backups, the migration), `launcher64.cpp` (`save_location`, `prepare_saves`, `settings_file`),
the Win32 layer's `SHGetFolderPathA` (`win32_facade_system.cpp`) and its drive `U:` (`win32_facade_internal.hpp`). Tests: `save_location_tests`,
`platform64_tests` (the layer as the game calls it), `tools/test_launcher64.py` (`--save-dir`, `save_dir=`, the log line).

## What the game does (measured in the translated code)

`SPEED2.EXE` calls `SHGetFolderPathA` once, in the function at `0x4a9c40` (the call is at `0x4a9c57`):

1. `SHGetFolderPathA(NULL, 0x801c, NULL, 0, buffer)`: `CSIDL_LOCAL_APPDATA | CSIDL_FLAG_CREATE`. No other CSIDL is asked for.
2. `CreateDirectoryA(buffer)`, then appends `"\"` (`0x790964`) and `"NFS Underground 2"` (`0x78e8f4`, through the pointer at `0x7f66a0`) and
   calls `CreateDirectoryA` again.
3. Appends `"\*"` (`0x790960`) and counts the entries with `FindFirstFileA` / `FindNextFileA` / `FindClose`: more than `.` and `..` sets a
   flag that there are saves.

The profiles are folders in `<Local AppData>\NFS Underground 2`, each with a file of the same name (on the user's PC: `NAME\NAME`, 54,966 bytes).
The settings are not there: the original keeps them in the registry (`HKLM\Software\EA Games\Need for Speed Underground 2`); the port keeps
them in its registry file `registry64.txt`. Every other file the game opens is relative to the game folder (its current directory), which the
Win32 layer maps to drive `C:`.

Before this change the layer answered `E_FAIL` with an empty path. The game then made `"\NFS Underground 2"`, that is `C:\NFS Underground 2`
= `<game folder>\NFS Underground 2` (an empty folder of that name is in the user's game folder). The 64-bit launcher also set the mod's
`CustomUserFilesDirectoryInGameDir = UserFiles`, whose override answered a native Windows path; through the layer's drive `C:` that path
pointed inside the game folder, so it never reached `UserFiles` either. On the user's PC `UserFiles` holds only `registry64.txt`: no saves
of the port to migrate.

## Verified

- Windows x64, system layout (2026-12-15, the user, with the test build of cdd037b, the same Windows behaviour as integrate-port 333e16c): the
  game loaded the user's own profile `NAME` from `%LOCALAPPDATA%\NFS Underground 2`.
- x64 headless: `save_location_tests` (simulated roots of every host, backups, copy-in), `platform64_tests` (SHGetFolderPathA and drive `U:` as
  the game calls them), `tools/test_launcher64.py` (`--save-dir`, `save_dir=`, `--layout app` and `--layout system`).
- Not verified: Android, iOS, macOS and Linux (only built in CI where a job exists: linux-x64 and android-arm64; no macOS, iOS or Linux aarch64
  job), the backup and copy-in of a real run in the app layout.

## The folder, per host

Two layouts (the user's rule, 2026-12-15):

- **system** (Windows, Linux x86_64): the saves are where the system's usual folder for an application's local data is, as the original game
  asks for it. Windows: the user's Local AppData (`SHGetKnownFolderPath(FOLDERID_LocalAppData)`), so the port reads and writes the original
  game's own `%LOCALAPPDATA%\NFS Underground 2`. Linux x86_64: `$XDG_DATA_HOME` (`~/.local/share` without it; a relative value is ignored, as
  the XDG spec says), so `~/.local/share/NFS Underground 2`.
- **app** (Android, iOS, macOS, Linux aarch64): the app owns `<app data>/<game>/saves|mods|packs` (`platform/app_folders.hpp`, docs/APP_FOLDERS.md,
  nuepack-vfs) and the user's PC copy is in `<documents>/NUE Recomp/<game>`. The game's local application data is `saves/`, so its profiles are
  `saves/NFS Underground 2/<profile>/<profile>`: the game itself adds that folder, and keeping it makes a PC profile a plain copy.

The switch between the two follows the target and is decided with the app folders (one switch for the saves, the mods, the packages and the
first-start conversion): `folders::default_layout()` in `platform/app_folders.hpp`, forced with `--layout system|app` or `[launcher] layout=`
(so the app layout can be tried on x64). launcher64's `app_saves()` reads it from `resolve_layout()`.

The launcher picks the folder the game takes for its local application data (the first that is set):

| order | source | value |
|---|---|---|
| 1 | `--save-dir DIR` | `DIR` (a path ending in `NFS Underground 2` means its parent) |
| 2 | `[launcher] save_dir = DIR` in launcher.ini | the same |
| 3 | `[MISC] CustomUserFilesDirectoryInGameDir` (the widescreen mod's key) | `<game folder>\<value>` |
| 4 | app layout | `<app data>/<game>/saves` |
| 4 | system layout | Windows Local AppData, Linux x86_64 XDG data home |
| 5 | neither known | NUE's `user` root |

The profiles are in `<that folder>/NFS Underground 2`. The log says which: `saves: <folder of the profiles> (<source>)`.

### How the guest sees it

The Win32 layer mounts the folder as the storage root `appdata` and maps it to the guest's drive `U:`; `SHGetFolderPathA` answers `U:\` for
`CSIDL_LOCAL_APPDATA` and `CSIDL_APPDATA` (any flags) and `E_FAIL` for every other folder. So:

- separators: the game writes `U:\NFS Underground 2\NAME\NAME`; the layer turns it into `appdata:NFS Underground 2/NAME/NAME` (`\\` collapsed);
- case: the storage looks names up without case on every host, so a case-sensitive file system (Linux, Android) finds `NAME` however the game spells it;
- encoding: the native path (a user name with `é` or `中`) never reaches the game, which only sees the ASCII `U:\`; the storage takes the mount's path
  as UTF-8 (`MountDesc::native_path`, now also for the game folder). Not handled: a profile name with bytes above 127 in the game's ANSI code page
  is passed to the storage as it is (the file layer does not convert the guest's ANSI names to UTF-8); the game's name entry was not checked for such characters.

## Settings

`registry64.txt` (the port's registry: options, resolution, language):

- Windows: `<game folder>\UserFiles\registry64.txt`, as before (the original keeps settings in the registry, per installation, not with the saves).
- app layout: in the folder of the saves (`saves/registry64.txt`: saves/ holds the profiles and the settings).
- Linux x86_64: NUE's `settings` root (XDG config).

Outside Windows a `UserFiles\registry64.txt` in the game folder is copied to the new place once (the original stays). The log says which: `settings: <file>`.

## Protecting the saves

Before the game starts (not with `--verify-only`), `prepare_saves`:

1. Backup: if the folder of the profiles has entries and differs from the latest backup, it is copied to
   `<NUE user root>/save-backups/NFS Underground 2 <YYYY-MM-DD HHMMSS>` (Windows: `%LOCALAPPDATA%\NUE\nfsu2-port\save-backups\...`) in the
   system layout, to `saves/backups/...` in the app layout. A name in use
   gets ` (2)`, ` (3)`...; a copy is written as `<name>.partial`, compared and then renamed; no backup is ever overwritten or deleted. If the copy
   fails the game gets no folder for its saves (`SHGetFolderPathA` fails as before), so nothing in the user's folder changes without a copy.
2. Copy-in: `<game folder>\UserFiles\NFS Underground 2` and `<game folder>\NFS Underground 2` (where earlier builds of the port could have
   left profiles) and, in the app layout, `<documents>/NUE Recomp/<game>/NFS Underground 2` (the PC profiles the user copied there). A profile the folder does not have is copied (not moved); an identical one is skipped; one that both have with different
   contents is a conflict: neither is touched and the log says so (`saves: CONFLICT: ...`). Nothing is deleted. A source that had entries is
   written to `save-migration.txt` (NUE's user root; saves/ in the app layout) and not looked at again (a profile the player deletes later does not come back).

## Bringing PC saves to a phone, a tablet or a Mac

In the app layout the user copies the PC folder `NFS Underground 2` (from `%LOCALAPPDATA%`) into `<documents>/NUE Recomp/<game>/`; at the next
start its profiles are copied into `saves/` (missing ones only, conflicts logged, the source never changed; see "Protecting the saves").
Where `<documents>` is and how the app gets to read it (Android: shared storage through SAF since Android 11; iOS: the app's Documents in
Files) is docs/APP_FOLDERS.md (nuepack-vfs). Not handled here: a picker-only source that has no file path (an Android SAF tree read through
content URIs); `saves::migrate` reads plain paths.
