package org.nue.nfsu2;

import android.Manifest;
import android.content.Intent;
import android.content.pm.PackageInfo;
import android.content.pm.PackageManager;
import android.content.res.AssetManager;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Environment;
import android.provider.Settings;
import android.util.Log;
import android.widget.Toast;

import org.libsdl.app.SDLActivity;
import org.nue.engine.NueActivity;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.List;

/**
 * The port's activity: NUE's activity (SDL3 underneath) for a game whose native code, NUE and SDL3 are all in one library, libmain.so.
 *
 * <p>Besides that it prepares what the launcher reads from the phone's files (the app's external files folder, where adb can push and pull):
 * <ul>
 *   <li>{@code launcher.ini}, made once from the APK's template (never overwritten afterwards: it is the user's file);</li>
 *   <li>{@code touch/}, the touch assets that were put inside this APK ({@code assets/touch/...}, android/README.md says how): copied out so the
 *       native code can read them as ordinary files and the HUD lab can write its layouts there. A new APK replaces them (the folder it replaces is
 *       kept as {@code touch.bak}).</li>
 * </ul>
 * The game's own data is not in the APK: the launcher finds the user's PC copy in {@code Documents/NUE Recomp/nfsu2} (all files access, asked on the first
 * start) and converts it on the first start, or reads an OBB; see android/README.md.
 *
 * <p>The launcher's command line comes from {@code <files>/launcher_args.txt} (words separated by spaces) or, for one start, from an intent extra:
 * {@code adb shell am start -n org.nue.nfsu2/.PortActivity --es args "--hud classic"}. Without {@code --config} the file {@code <files>/launcher.ini}
 * is the configuration.
 */
public class PortActivity extends NueActivity {
    private static final String TAG = "NFSU2";

    @Override
    protected String[] getLibraries() {
        // Everything (the port, NUE's Android layer, SDL3) is linked into libmain.so: there is no libnue.so to load first.
        return new String[] {"main"};
    }

    private File filesDir() {
        File dir = getExternalFilesDir(null); // /storage/emulated/0/Android/data/org.nue.nfsu2/files
        return dir != null ? dir : getFilesDir();
    }

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        try {
            prepareFiles(filesDir());
        } catch (IOException | RuntimeException e) {
            Log.e(TAG, "preparing the files folder failed", e);
        }
        super.onCreate(savedInstanceState);
        if (askForStorage()) finish(); // the settings screen is open; the game starts on the next launch, with the grant
    }

    // ---- reading the user's copy of the PC game: Documents/NUE Recomp/<game>

    /**
     * The launcher finds the user's PC copy in {@code Documents/NUE Recomp/nfsu2} by itself and converts it on the first start (launcher.ini needs nothing). Since
     * Android 11 an app reads a shared folder by path only with "all files access": asked here once, on the first start that lacks it. Returns true when the
     * settings screen was opened (the activity then closes: the game would not find its files yet). A later start without the grant goes on (the OBB or the
     * app's own packs may be all the game needs); the marker {@code <files>/storage_asked} records that it was asked.
     */
    private boolean askForStorage() {
        if (SDLActivity.mBrokenLibraries) return false;
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.R) {
            if (checkSelfPermission(Manifest.permission.READ_EXTERNAL_STORAGE) != PackageManager.PERMISSION_GRANTED)
                requestPermissions(new String[] {Manifest.permission.READ_EXTERNAL_STORAGE}, 1); // Android 10: the legacy permission
            return false;
        }
        if (Environment.isExternalStorageManager()) return false;
        File marker = new File(filesDir(), "storage_asked");
        if (marker.exists()) {
            Log.w(TAG, "no access to Documents/NUE Recomp (all files access not granted): the game only reads the app's own files");
            return false;
        }
        try {
            writeAll(marker, new byte[0]);
        } catch (IOException e) {
            Log.w(TAG, "storage_asked not written", e);
        }
        Toast.makeText(this, "Permite \"acceso a todos los archivos\" para leer Documents/NUE Recomp y vuelve a abrir el juego", Toast.LENGTH_LONG).show();
        try {
            startActivity(new Intent(Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION, Uri.parse("package:" + getPackageName())));
        } catch (RuntimeException e) {
            startActivity(new Intent(Settings.ACTION_MANAGE_ALL_FILES_ACCESS_PERMISSION));
        }
        Log.i(TAG, "asked for all files access (Documents/NUE Recomp/<game>, the user's copy of the PC game)");
        return true;
    }

    @Override
    protected String[] getArguments() {
        List<String> args = new ArrayList<>();
        File dir = filesDir();
        Intent intent = getIntent();
        String extra = intent != null ? intent.getStringExtra("args") : null;
        if (extra != null && !extra.trim().isEmpty()) {
            addWords(args, extra);
        } else {
            File file = new File(dir, "launcher_args.txt");
            if (file.isFile()) {
                try {
                    addWords(args, new String(readAll(new FileInputStream(file)), StandardCharsets.UTF_8));
                } catch (IOException e) {
                    Log.w(TAG, "launcher_args.txt not read", e);
                }
            }
        }
        if (!args.contains("--config")) {
            File ini = new File(dir, "launcher.ini");
            if (ini.isFile()) {
                args.add("--config");
                args.add(ini.getAbsolutePath());
            }
        }
        Log.i(TAG, "files folder: " + dir.getAbsolutePath());
        Log.i(TAG, "launcher arguments: " + args);
        return args.toArray(new String[0]);
    }

    private static void addWords(List<String> args, String text) {
        for (String word : text.trim().split("\\s+")) {
            if (!word.isEmpty()) args.add(word);
        }
    }

    // ---- first start: launcher.ini and the touch assets

    private void prepareFiles(File dir) throws IOException {
        if (!dir.isDirectory() && !dir.mkdirs()) throw new IOException("cannot make " + dir);
        AssetManager assets = getAssets();

        File ini = new File(dir, "launcher.ini");
        if (!ini.exists()) {
            String text = new String(readAll(assets.open("launcher.ini.in")), StandardCharsets.UTF_8);
            writeAll(ini, text.replace("@FILES@", dir.getAbsolutePath().replace('\\', '/')).replace("@INTERNAL@", getFilesDir().getAbsolutePath()).getBytes(StandardCharsets.UTF_8));
            Log.i(TAG, "made " + ini);
        }

        String[] top = assets.list("touch");
        if (top == null || top.length == 0) {
            Log.i(TAG, "no touch assets inside this APK (assets/touch): the folder " + new File(dir, "touch") + " is used as it is");
            return;
        }
        File touch = new File(dir, "touch");
        File stamp = new File(dir, "touch.installed");
        String current = installStamp();
        String installed = stamp.isFile() ? new String(readAll(new FileInputStream(stamp)), StandardCharsets.UTF_8).trim() : "";
        if (touch.isDirectory() && current.equals(installed)) return; // this APK's assets are already there (and maybe edited by the HUD lab)
        if (touch.exists()) {
            File bak = new File(dir, "touch.bak");
            deleteTree(bak);
            if (!touch.renameTo(bak)) Log.w(TAG, "cannot keep the old touch folder as touch.bak");
        }
        int count = copyAssetTree(assets, "touch", touch);
        writeAll(stamp, current.getBytes(StandardCharsets.UTF_8));
        Log.i(TAG, "touch assets copied out of the APK: " + count + " files to " + touch);
    }

    /** Changes with every installed APK: the touch assets are copied again after an update. */
    private String installStamp() {
        try {
            PackageInfo info = getPackageManager().getPackageInfo(getPackageName(), 0);
            return info.lastUpdateTime + "/" + info.getLongVersionCode();
        } catch (Exception e) {
            return "unknown";
        }
    }

    private static int copyAssetTree(AssetManager assets, String path, File target) throws IOException {
        String[] names = assets.list(path);
        if (names == null || names.length == 0) { // a file
            File parent = target.getParentFile();
            if (parent != null) parent.mkdirs();
            try (InputStream in = assets.open(path); OutputStream out = new FileOutputStream(target)) {
                byte[] buffer = new byte[64 * 1024];
                int n;
                while ((n = in.read(buffer)) > 0) out.write(buffer, 0, n);
            }
            return 1;
        }
        target.mkdirs();
        int count = 0;
        for (String name : names) count += copyAssetTree(assets, path + "/" + name, new File(target, name));
        return count;
    }

    private static void deleteTree(File file) {
        File[] children = file.listFiles();
        if (children != null) for (File child : children) deleteTree(child);
        file.delete();
    }

    private static byte[] readAll(InputStream in) throws IOException {
        try (InputStream stream = in) {
            ByteArrayOutputStream out = new ByteArrayOutputStream();
            byte[] buffer = new byte[16 * 1024];
            int n;
            while ((n = stream.read(buffer)) > 0) out.write(buffer, 0, n);
            return out.toByteArray();
        }
    }

    private static void writeAll(File file, byte[] data) throws IOException {
        try (OutputStream out = new FileOutputStream(file)) {
            out.write(data);
        }
    }
}
