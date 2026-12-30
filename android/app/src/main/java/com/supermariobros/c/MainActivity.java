package com.supermariobros.c;

import android.content.Context;
import android.content.Intent;
import android.content.SharedPreferences;
import android.app.Activity;
import android.net.Uri;
import android.widget.Toast;
import java.io.File;
import java.io.IOException;
import java.io.InputStream;
import android.os.Build;
import android.os.VibrationEffect;
import android.os.Vibrator;

import org.libsdl.app.SDLActivity;

/**
 * Entry point of the app. SDL's own activity does all the heavy lifting (it loads libSDL2.so and libmain.so and
 * runs SDL_main); this subclass only adds the haptic feedback used by the on-screen touch controls.
 *
 * vibrate() is called from native code, see androidVibrate() in source/Main.cpp.
 */
public class MainActivity extends SDLActivity {
    private static final int PICK_ROM = 4812;
    private static final String PREFS = "smb_settings";
    private static final String SELECTED_ROM = "selected_rom";
    private static final String CRT_ENABLED = "crt_enabled";
    // 0 idle, 1 pending, 2 selected, 3 cancelled, 4 failed.
    private volatile int romPickerState = 0;

    private SharedPreferences settings() {
        return getSharedPreferences(PREFS, Context.MODE_PRIVATE);
    }

    @SuppressWarnings("unused")
    public boolean getCrtEnabled() {
        return settings().getBoolean(CRT_ENABLED, true);
    }

    @SuppressWarnings("unused")
    public void setCrtEnabled(boolean enabled) {
        settings().edit().putBoolean(CRT_ENABLED, enabled).apply();
    }

    @SuppressWarnings("unused")
    public String getSelectedRomPath() {
        String name = settings().getString(SELECTED_ROM, "");
        if (!RomImport.safeImportedName(name)) return "";
        File[] roots = {getExternalFilesDir(null), getFilesDir()};
        for (File root : roots) {
            if (root == null) continue;
            try {
                File canonicalRoot = root.getCanonicalFile();
                File candidate = new File(canonicalRoot, name).getCanonicalFile();
                if (canonicalRoot.equals(candidate.getParentFile()) && candidate.isFile()) {
                    return candidate.getAbsolutePath();
                }
            } catch (IOException ignored) {
                // Continue to the internal fallback.
            }
        }
        return "";
    }

    @SuppressWarnings("unused")
    public synchronized boolean requestRomPicker() {
        if (romPickerState == 1 || isFinishing()) return false;
        romPickerState = 1;
        runOnUiThread(() -> {
            try {
                Intent picker = new Intent(Intent.ACTION_OPEN_DOCUMENT);
                // Providers often report .nes as arbitrary binary, not a standard NES MIME type.
                picker.setType("*/*");
                picker.addCategory(Intent.CATEGORY_OPENABLE);
                picker.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION);
                startActivityForResult(picker, PICK_ROM);
            } catch (RuntimeException failure) {
                pickerFailed("No document picker is available.");
            }
        });
        return true;
    }

    @SuppressWarnings("unused")
    public int pollRomPicker() {
        return romPickerState;
    }

    private void pickerFailed(String message) {
        runOnUiThread(() -> {
            Toast.makeText(this, message, Toast.LENGTH_LONG).show();
            romPickerState = 4;
        });
    }

    @Override
    protected void onActivityResult(int requestCode, int resultCode, Intent data) {
        super.onActivityResult(requestCode, resultCode, data);
        if (requestCode != PICK_ROM) return;
        Uri uri = data != null ? data.getData() : null;
        if (resultCode != Activity.RESULT_OK || uri == null) {
            romPickerState = 3;
            return;
        }
        // Copy the user-selected document into app-owned storage; no broad storage permission needed.
        new Thread(() -> {
            File imported = null;
            try {
                File directory = getExternalFilesDir(null);
                if (directory == null) directory = getFilesDir();
                try (InputStream input = getContentResolver().openInputStream(uri)) {
                    if (input == null) throw new IOException("Cannot open the selected file.");
                    imported = RomImport.copy(input, directory);
                }
                String previous = settings().getString(SELECTED_ROM, "");
                if (!settings().edit().putString(SELECTED_ROM, imported.getName()).commit()) {
                    settings().edit().putString(SELECTED_ROM, previous).apply();
                    imported.delete();
                    throw new IOException("Could not save ROM selection.");
                }
                romPickerState = 2;
            } catch (IOException | RuntimeException failure) {
                if (imported != null) imported.delete();
                String message = failure.getMessage();
                pickerFailed(message != null && (message.startsWith("ROM ") || message.startsWith("This ROM ") || message.startsWith("Choose "))
                        ? message : "Could not import this ROM.");
            }
        }, "smb-rom-import").start();
    }


    @SuppressWarnings({"deprecation", "unused"})
    public void vibrate(int durationMs) {
        Vibrator vibrator = (Vibrator) getSystemService(Context.VIBRATOR_SERVICE);
        if (vibrator == null || !vibrator.hasVibrator()) {
            return;
        }

        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O) {
            vibrator.vibrate(VibrationEffect.createOneShot(durationMs, VibrationEffect.DEFAULT_AMPLITUDE));
        } else {
            vibrator.vibrate(durationMs);
        }
    }
}
