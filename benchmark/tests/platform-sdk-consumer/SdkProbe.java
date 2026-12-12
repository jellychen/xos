package org.nxr.platform.sdkprobe;

import android.app.Activity;
import android.content.pm.PackageManager;
import android.os.Bundle;
import android.util.Log;

/** Runs the installed SDK in an application after the platform provider has initialized. */
public final class SdkProbe extends Activity {
    static {
        System.loadLibrary("sdk_probe");
    }

    private static native int verify(boolean watch);

    /** Keep the main looper available for delivery while the native consumer drains callbacks. */
    @Override
    public void onCreate(Bundle state) {
        super.onCreate(state);
        boolean watch = getPackageManager().hasSystemFeature(PackageManager.FEATURE_WATCH);
        String run = getIntent().getStringExtra("run");
        new Thread(() -> {
            int result = verify(watch);
            Log.i("NxrSdkProbe", run + " watch=" + watch + " result=" + result);
            runOnUiThread(this::finish);
        }, "sdk-consumer").start();
    }
}
