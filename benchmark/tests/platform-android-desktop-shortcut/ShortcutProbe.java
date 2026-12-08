package org.nxr.platform.shortcutprobe;

import android.app.Activity;
import android.os.Build;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.util.Log;

/** Runs the native shortcut request after the foreground activity has resumed. */
public final class ShortcutProbe extends Activity {
    private static final String TAG = "NxrDesktopShortcut";
    private static native int verify(boolean pinningExpected);
    private static native boolean isPinned();
    private boolean started;

    @Override public void onCreate(Bundle state) {
        super.onCreate(state);
        System.loadLibrary("nxr_shortcut_probe");
    }

    @Override public void onResume() {
        super.onResume();
        if (started) {
            return;
        }
        started = true;
        new Handler(Looper.getMainLooper()).postDelayed(() -> {
            boolean pinningExpected = Build.VERSION.SDK_INT >= 26;
            int result = verify(pinningExpected);
            if (result != 0) {
                Log.e(TAG, "FAIL stage " + result);
            } else if (pinningExpected) {
                Log.i(TAG, "REQUESTED");
                new Thread(this::waitForPin, "shortcut-probe").start();
            } else {
                Log.i(TAG, "PASS");
            }
        }, 500);
    }

    /** Confirms the shortcut after the launcher has taken focus and installed it. */
    private void waitForPin() {
        try {
            for (int attempt = 0; attempt < 120; ++attempt) {
                if (isPinned()) {
                    Log.i(TAG, "PASS");
                    return;
                }
                Thread.sleep(250);
            }
        } catch (InterruptedException interrupted) {
            Thread.currentThread().interrupt();
        }
        Log.e(TAG, "FAIL launcher pin was not observed");
    }
}
