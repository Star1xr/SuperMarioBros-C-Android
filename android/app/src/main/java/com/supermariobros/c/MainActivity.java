package com.supermariobros.c;

import android.content.Context;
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
