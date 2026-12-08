package org.nxr.platform.imeprobe;

import android.app.Activity;
import android.content.Intent;
import android.os.Build;
import android.os.Bundle;
import android.util.Log;
import android.view.WindowManager;

/** Starts the probe service without taking focus and immediately releases its window. */
public final class InputMethodProbe extends Activity {
    @Override public void onCreate(Bundle state) {
        super.onCreate(state);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE);
        Intent service = new Intent(this, InputMethodProbeService.class);
        try {
            if (Build.VERSION.SDK_INT >= 26) {
                startForegroundService(service);
            } else {
                startService(service);
            }
        } catch (RuntimeException denied) {
            Log.e("NxrInputMethod", "FAIL", denied);
        } finally {
            finish();
        }
    }
}
