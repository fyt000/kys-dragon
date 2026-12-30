package com.kysgame.dragon;

import android.os.Bundle;
import android.util.Log;
import android.view.Gravity;
import android.view.KeyEvent;
import android.widget.FrameLayout;
import android.widget.TextView;
import android.widget.Toast;
import org.libsdl.app.SDLActivity;
import java.io.BufferedInputStream;
import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.util.zip.ZipEntry;
import java.util.zip.ZipFile;
import java.util.zip.ZipInputStream;

public final class DragonActivity extends SDLActivity {
    private TouchControls controls;
    private TextView loading;

    public static native void setFloatingStick(boolean enabled);

    public void setTouchMode(String mode) {
        runOnUiThread(() -> {
            if (controls != null) controls.setMode(mode);
        });
    }

    @Override protected String[] getLibraries() {
        return new String[]{"main"};
    }

    @Override protected String[] getArguments() {
        return new String[]{"--mod", new File(getFilesDir(), "game").getPath()};
    }

    @Override protected void onCreate(Bundle state) {
        super.onCreate(state);
        if (mBrokenLibraries) return;
        FrameLayout content = findViewById(android.R.id.content);
        loading = new TextView(this);
        loading.setGravity(Gravity.CENTER);
        loading.setText("正在准备游戏资源…");
        loading.setTextColor(0xffeeddb8);
        content.addView(loading);
    }

    // SDL calls this on SDLThread. Large packs must stay off the UI thread.
    @Override protected void main() {
        try {
            installGame();
        } catch (IOException e) {
            Log.e("Dragon", "Cannot install game files", e);
            runOnUiThread(() -> Toast.makeText(this, "无法解压游戏资源，请检查可用空间", Toast.LENGTH_LONG).show());
            return;
        }
        runOnUiThread(() -> {
            FrameLayout content = findViewById(android.R.id.content);
            content.removeView(loading);
            controls = new TouchControls(this);
            content.addView(controls);
        });
        super.main();
    }

    private void installGame() throws IOException {
        File game = new File(getFilesDir(), "game");
        long version;
        try (ZipFile apk = new ZipFile(getApplicationInfo().sourceDir)) {
            ZipEntry assets = apk.getEntry("assets/game.zip");
            if (assets == null) throw new IOException("Missing game.zip");
            version = assets.getCrc();
        }
        var prefs = getSharedPreferences("assets", MODE_PRIVATE);
        if (version >= 0 && prefs.getLong("installed", -1) == version && game.isDirectory()) return;
        prefs.edit().remove("installed").commit();
        // Remove obsolete runtime banks, including previously bundled classic art.
        // Saves and the user-edited settings file live alongside these banks.
        for (String bank : new String[]{"biomes", "hd", "portraits", "fighters", "vfx",
                "cc", "list", "resource", "music", "sound", "fight", "head", "item"}) {
            File dir = new File(game, bank);
            if (dir.isDirectory()) removeBank(dir);
        }
        byte[] buffer = new byte[65536];
        String root = game.getCanonicalPath() + "/";
        try (ZipInputStream zip = new ZipInputStream(new BufferedInputStream(getAssets().open("game.zip")))) {
            ZipEntry entry;
            while ((entry = zip.getNextEntry()) != null) {
                if (entry.isDirectory()) continue;
                File target = new File(game, entry.getName());
                if (!target.getCanonicalPath().startsWith(root)) throw new IOException("Invalid asset path");
                File parent = target.getParentFile();
                if (!parent.isDirectory() && !parent.mkdirs()) throw new IOException("Cannot create " + parent);
                boolean settings = entry.getName().equals("kysmod.ini");
                if (settings && target.exists()) continue;
                File output = settings ? new File(game, "kysmod.tmp") : target;
                try (FileOutputStream stream = new FileOutputStream(output)) {
                    int count;
                    while ((count = zip.read(buffer)) != -1) stream.write(buffer, 0, count);
                }
                if (settings && !output.renameTo(target)) throw new IOException("Cannot install settings");
            }
        }
        prefs.edit().putLong("installed", version).apply();
    }

    private static void removeBank(File file) throws IOException {
        File[] children = file.isDirectory() ? file.listFiles() : null;
        if (children != null) for (File child : children) removeBank(child);
        if (!file.delete()) throw new IOException("Cannot replace " + file);
    }

    @Override public void onBackPressed() {
        if (controls == null) {
            super.onBackPressed();
            return;
        }
        onNativeKeyDown(KeyEvent.KEYCODE_ESCAPE);
        onNativeKeyUp(KeyEvent.KEYCODE_ESCAPE);
    }

    @Override public boolean dispatchKeyEvent(KeyEvent event) {
        if (controls != null && event.getKeyCode() == KeyEvent.KEYCODE_BACK) {
            if (event.getAction() == KeyEvent.ACTION_UP && !event.isCanceled()) onBackPressed();
            return true;
        }
        return super.dispatchKeyEvent(event);
    }

    @Override public void onWindowFocusChanged(boolean focused) {
        if (!focused && controls != null) controls.releaseKeys();
        super.onWindowFocusChanged(focused);
    }

    @Override protected void onPause() {
        if (controls != null) controls.releaseKeys();
        super.onPause();
    }
}
