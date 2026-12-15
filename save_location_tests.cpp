// The folder of the game's saves on every host (save_location.hpp): the choice with simulated roots, the dated backups and the migration of
// the saves an earlier port build left in the game folder. No game, no window; everything happens in a temporary folder.
//     save_location_tests
#include "save_location.hpp"
#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>

using namespace nfsu2raw::saves;

namespace {
int failures = 0;
void check(bool ok, const std::string& what) { if (!ok) { ++failures; std::fprintf(stderr, "FAIL: %s\n", what.c_str()); } }
void write(const fs::path& p, const std::string& bytes) {
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary) << bytes;
}
std::string read(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}
int count_entries(const fs::path& dir) {
    std::error_code ec;
    int n = 0;
    for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) ++n;
    return n;
}
}  // namespace

int main() {
    const fs::path tmp = fs::temp_directory_path() / ("nfsu2_save_location_tests_" + timestamp_now().substr(11));
    fs::remove_all(tmp);
    fs::create_directories(tmp);

    // ---- the choice, per host, with simulated roots
    {
        Candidates windows;
        windows.windows_local_app_data = tmp / "Users" / "Player" / "AppData" / "Local";
        windows.nue_user_root = tmp / "Users" / "Player" / "AppData" / "Local" / "NUE" / "nfsu2-port";
        Location l = choose(windows);
        check(l.origin == Origin::windows_local_app_data && l.app_data == windows.windows_local_app_data, "Windows: the user's Local AppData, as the original game");
        check(l.profiles() == windows.windows_local_app_data / "NFS Underground 2", "the game's folder is below it");

        Candidates android;   // the files dir of the app (NUE's user root on Android)
        android.nue_user_root = "/data/user/0/com.nue.nfsu2/files";
        l = choose(android);
        check(l.origin == Origin::nue_user_root && l.profiles() == fs::path("/data/user/0/com.nue.nfsu2/files") / "NFS Underground 2", "Android: the app's files dir");

        Candidates ios;       // Application Support (backed up to iCloud)
        ios.nue_user_root = "/var/mobile/Containers/Data/Application/X/Library/Application Support/NUE/nfsu2-port";
        check(choose(ios).app_data == ios.nue_user_root, "iOS: Application Support");

        Candidates mac;
        mac.nue_user_root = "/Users/player/Library/Application Support/NUE/nfsu2-port";
        check(choose(mac).app_data == mac.nue_user_root, "macOS: ~/Library/Application Support");

        Candidates linux_;
        linux_.nue_user_root = "/home/player/.local/share/NUE/nfsu2-port";
        check(choose(linux_).app_data == linux_.nue_user_root, "Linux: XDG data home");

        check(choose(Candidates{}).origin == Origin::none && choose(Candidates{}).app_data.empty(), "nothing known: no folder");

        Candidates all = windows;
        all.mod_setting = tmp / "game" / "UserFiles";
        check(choose(all).origin == Origin::mod_setting && choose(all).app_data == all.mod_setting, "the mod's CustomUserFilesDirectoryInGameDir wins over the system's folder");
        all.launcher_ini = tmp / "ini_saves";
        check(choose(all).origin == Origin::launcher_ini && choose(all).app_data == all.launcher_ini, "save_dir= wins over the mod's setting");
        all.command_line = tmp / "cli_saves" / "NFS Underground 2";
        check(choose(all).origin == Origin::command_line && choose(all).app_data == tmp / "cli_saves", "--save-dir wins, and naming the profiles folder itself means its parent");
        check(app_data_from_save_dir(tmp / "x" / "nfs underground 2" / "") == tmp / "x", "any case, a trailing separator");
        check(app_data_from_save_dir(tmp / "MySaves") == tmp / "MySaves", "another folder is the app-data folder itself");
        check(choose(all).profiles() == tmp / "cli_saves" / "NFS Underground 2", "so the profiles are not nested twice");
    }

    // ---- backups
    {
        const fs::path app = tmp / "Local", profiles = app / "NFS Underground 2", backups = tmp / "NUE" / "save-backups";
        check(back_up(profiles, backups, "2026-12-15 100000").kind == BackupResult::nothing_to_back_up, "no folder: nothing to back up");
        fs::create_directories(profiles);
        check(back_up(profiles, backups, "2026-12-15 100000").kind == BackupResult::nothing_to_back_up, "an empty folder: nothing to back up");
        check(!fs::exists(backups), "and no backup folder is made for it");

        write(profiles / "NAME" / "NAME", std::string(54966, '\x5a'));
        BackupResult b = back_up(profiles, backups, "2026-12-15 100000");
        check(b.kind == BackupResult::created && b.folder == backups / "NFS Underground 2 2026-12-15 100000", "the first copy is dated");
        check(read(b.folder / "NAME" / "NAME") == read(profiles / "NAME" / "NAME"), "with the profile's bytes");
        check(!fs::exists(fs::path(b.folder) += ".partial"), "and no partial copy is left");

        b = back_up(profiles, backups, "2026-12-15 110000");
        check(b.kind == BackupResult::unchanged && b.folder == backups / "NFS Underground 2 2026-12-15 100000", "an unchanged folder is not copied again");

        write(profiles / "NAME" / "NAME", std::string(54966, '\x5b'));
        b = back_up(profiles, backups, "2026-12-15 100000");   // the same stamp: the earlier copy is never overwritten
        check(b.kind == BackupResult::created && b.folder == backups / "NFS Underground 2 2026-12-15 100000 (2)", "a stamp in use gets (2)");
        check(read(backups / "NFS Underground 2 2026-12-15 100000" / "NAME" / "NAME") == std::string(54966, '\x5a'), "the earlier copy keeps its bytes");
        check(back_up(profiles, backups, "2026-12-15 120000").kind == BackupResult::unchanged, "the latest copy is the one compared");

        write(profiles / "NAME" / "NAME", std::string(54966, '\x5c'));
        fs::create_directories(backups / "NFS Underground 2 2026-12-15 130000.partial");   // a copy that was interrupted
        b = back_up(profiles, backups, "2026-12-15 130000");
        check(b.kind == BackupResult::created && b.folder == backups / "NFS Underground 2 2026-12-15 130000 (2)", "an interrupted copy is neither used nor overwritten");
        check(count_entries(backups) == 4, "three copies and the interrupted one");
    }

    // ---- migration of what an earlier port build left in the game folder
    {
        const fs::path game = tmp / "game", profiles = tmp / "Local2" / "NFS Underground 2", record = tmp / "NUE" / "save-migration.txt";
        const fs::path source = game / "UserFiles" / "NFS Underground 2";
        MigrationResult m = migrate(source, profiles, record);
        check(!m.already_done && m.copied.empty() && m.error.empty() && !fs::exists(record), "no source: nothing to do and nothing recorded");

        write(source / "PORT" / "PORT", "port save");
        write(source / "SAME" / "SAME", "same");
        write(source / "BOTH" / "BOTH", "the port's");
        write(profiles / "SAME" / "SAME", "same");
        write(profiles / "BOTH" / "BOTH", "the original game's");
        m = migrate(source, profiles, record);
        check(m.error.empty() && m.copied == std::vector<std::string>{"PORT"}, "a profile the folder does not have is copied");
        check(read(profiles / "PORT" / "PORT") == "port save" && read(source / "PORT" / "PORT") == "port save", "copied, not moved");
        check(m.identical == std::vector<std::string>{"SAME"}, "an identical profile is left alone");
        check(m.conflicts == std::vector<std::string>{"BOTH"}, "a profile both have with different bytes is a conflict");
        check(read(profiles / "BOTH" / "BOTH") == "the original game's" && read(source / "BOTH" / "BOTH") == "the port's", "and neither side of it is touched");

        fs::remove_all(profiles / "PORT");   // the player deletes it afterwards
        m = migrate(source, profiles, record);
        check(m.already_done && !fs::exists(profiles / "PORT"), "a migrated source is not looked at again");
    }

    fs::remove_all(tmp);
    if (failures) { std::fprintf(stderr, "%d check(s) failed\n", failures); return 1; }
    std::printf("PASS save location, backups and migration\n");
    return 0;
}
