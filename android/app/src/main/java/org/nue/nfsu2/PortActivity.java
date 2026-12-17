package org.nue.nfsu2;

import android.content.Intent;
import android.content.pm.PackageInfo;
import android.content.res.AssetManager;
import android.graphics.Rect;
import android.os.Build;
import android.os.Bundle;
import android.util.Log;
import android.view.View;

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
 * The game's own data is not in the APK: it is one expansion file made on a PC ({@code tools/prepare_android_data.py}), the whole game (textures already in
 * ASTC, every other file as it is), copied to {@code Android/obb/org.nue.nfsu2/}. The launcher reads only that: no Documents folder, no permission, nothing
 * converted on the phone; it is told where the folder is ({@code --obb-dir}, {@link #getObbDir()}). See android/README.md.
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
        // The window's size changes with the rotation and the cutout: the edges excluded from the system's gestures follow it.
        getWindow().getDecorView().addOnLayoutChangeListener((v, l, t, r, b, ol, ot, or, ob) -> excludeEdgeGestures());
    }

    @Override
    public void onWindowFocusChanged(boolean hasFocus) {
        super.onWindowFocusChanged(hasFocus);
        if (hasFocus) excludeEdgeGestures();
    }

    /**
     * A thumb on the steering pad or the pedals near a side edge must not become Android's back gesture (on a phone the game went to the background
     * in a race: "input channel stole pointer stream", then the task was gone). The lower part of the left and right edges is excluded from the
     * system's gestures; Android honours at most 200 dp per edge, and the home gesture of the bottom edge cannot be excluded (immersive mode asks a
     * second swipe for it).
     */
    private void excludeEdgeGestures() {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.Q) return;
        final View view = getWindow().getDecorView();
        final int w = view.getWidth(), h = view.getHeight();
        if (w <= 0 || h <= 0) return;
        final float density = getResources().getDisplayMetrics().density;
        final int edge = Math.round(48 * density), tall = Math.min(h, Math.round(200 * density));
        List<Rect> rects = new ArrayList<>();
        rects.add(new Rect(0, h - tall, edge, h));
        rects.add(new Rect(w - edge, h - tall, w, h));
        view.setSystemGestureExclusionRects(rects);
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
        if (!args.contains("--obb-dir")) {
            // Android/obb/<package>: given by the system, not derived from NUE's user root (which may be the app's private folder)
            File obb = getObbDir();
            if (obb != null) {
                args.add("--obb-dir");
                args.add(obb.getAbsolutePath());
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
