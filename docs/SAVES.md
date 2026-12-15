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

## The folder, per host

The launcher picks the folder the game takes for its local application data (the first that is set):

| order | source | value |
|---|---|---|
| 1 | `--save-dir DIR` | `DIR` (a path ending in `NFS Underground 2` means its parent) |
| 2 | `[launcher] save_dir = DIR` in launcher.ini | the same |
| 3 | `[MISC] CustomUserFilesDirectoryInGameDir` (the widescreen mod's key) | `<game folder>\<value>` |
| 4 | Windows | the user's Local AppData (`SHGetKnownFolderPath(FOLDERID_LocalAppData)`), the original game's folder |
| 5 | every other host | NUE's `user` root (`nue_vfs_get_root_path("user")`) |

NUE's `user` root (`third_party/nue-engine/src/core/vfs.cpp` and the platform layers; `nue_init` gives org `NUE`, app id `nfsu2-port`):

- Android: the app's files dir (`Context.getFilesDir()`), private to the app.
- iOS: `Application Support/...`; NUE excludes data, cache and temp from backups but not this root, so the saves go to iCloud / device backups.
- macOS: `~/Library/Application Support/NUE/nfsu2-port` (NUE's generic rule for `NUE_PLATFORM_MACOS`; storage.h's comment table does not list macOS).
- Linux: `$XDG_DATA_HOME/NUE/nfsu2-port` (`~/.local/share/...` without it).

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
- Other hosts: NUE's `settings` root (`.../settings/registry64.txt`; Android: the app's config dir; iOS: Application Support, backed up; Linux:
  `$XDG_CONFIG_HOME/...`). A `UserFiles\registry64.txt` in the game folder is copied there once (the original stays).

The log says which: `settings: <file>`.

## Protecting the saves

Before the game starts (not with `--verify-only`), `prepare_saves`:

1. Backup: if the folder of the profiles has entries and differs from the latest backup, it is copied to
   `<NUE user root>/save-backups/NFS Underground 2 <YYYY-MM-DD HHMMSS>` (Windows: `%LOCALAPPDATA%\NUE\nfsu2-port\save-backups\...`). A name in use
   gets ` (2)`, ` (3)`...; a copy is written as `<name>.partial`, compared and then renamed; no backup is ever overwritten or deleted. If the copy
   fails the game gets no folder for its saves (`SHGetFolderPathA` fails as before), so nothing in the user's folder changes without a copy.
2. Migration: `<game folder>\UserFiles\NFS Underground 2` and `<game folder>\NFS Underground 2` (where earlier builds of the port could have
   left profiles). A profile the folder does not have is copied (not moved); an identical one is skipped; one that both have with different
   contents is a conflict: neither is touched and the log says so (`saves: CONFLICT: ...`). Nothing is deleted. A source that had entries is
   written to `<NUE user root>/save-migration.txt` and not looked at again (a profile the player deletes later does not come back).

## Bringing PC saves to a phone, a tablet or a Mac (designed, not implemented)

A profile is a plain folder (`NAME\NAME`) with nothing tied to the machine, so importing it is a copy into `<user root>/NFS Underground 2`:

- API: `nue_import_start` with `dest_root = "user"` would copy into the root itself; the profiles need the `NFS Underground 2` subfolder, so
  either the launcher mounts a root (`nue_vfs_mount({"saves-import", <user root>/NFS Underground 2})`) and imports into it, or NUE's import gets a
  destination sub-path. `NUE_IMPORT_SOURCE_PICKER` asks the user for a folder (Android: SAF tree; iOS: document picker), `NUE_IMPORT_SOURCE_PATH`
  reads a folder (iOS: the app's `Documents`, filled through Files / Finder; macOS, Linux: any folder). Without `NUE_IMPORT_FLATTEN_ROOT` the picked
  `NFS Underground 2` folder would land one level too deep: flatten, or pick the folder of one profile.
- Safety: the same `back_up` before the copy; a profile that exists with different contents is a conflict to show, as in the migration.
- Trigger: a launcher option (`--import-saves DIR|picker`) and, on mobile, a button of the launcher's own UI, which does not exist yet; the
  game's menus cannot start it.
- Not done here: it needs the UI entry point and either the extra mount or a NUE change (nue-core owns that API).
