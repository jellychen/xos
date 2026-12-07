package org.nxr.capture.benchmark;

import android.Manifest;
import android.app.Activity;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.graphics.Color;
import android.media.projection.MediaProjectionManager;
import android.os.Build;
import android.os.Bundle;
import android.os.Handler;
import android.os.ResultReceiver;
import android.util.Log;
import android.view.View;

import org.nxr.capture.CaptureBridge;
import org.nxr.capture.CaptureProjectionService;

import java.io.File;

/** Runs one source through the same C++ probe used on desktop. */
public final class CaptureActivity extends Activity {
    private static final String TAG = "CaptureProbe";
    private static final int PROJECTION = 1;
    private static final int PERMISSION = 2;
    private String operation;

    @Override public void onCreate(Bundle state) {
        super.onCreate(state);
        View fixture = new View(this);
        fixture.setBackgroundColor(Color.rgb(48, 170, 94));
        setContentView(fixture);
        CaptureBridge.install(this);
        System.loadLibrary("capture_android_probe");
        operation = getIntent().getStringExtra("source");
        if (operation == null) operation = "screen";
        if (operation.equals("screen") || (operation.equals("record") && Build.VERSION.SDK_INT >= 34)) {
            MediaProjectionManager manager = (MediaProjectionManager) getSystemService(MEDIA_PROJECTION_SERVICE);
            startActivityForResult(manager.createScreenCaptureIntent(), PROJECTION);
            return;
        }
        String permission = operation.equals("camera") ? Manifest.permission.CAMERA :
                operation.equals("microphone") ? Manifest.permission.RECORD_AUDIO : null;
        if (permission != null && Build.VERSION.SDK_INT >= 23 &&
                checkSelfPermission(permission) != PackageManager.PERMISSION_GRANTED) {
            requestPermissions(new String[]{permission}, PERMISSION);
            return;
        }
        runProbe();
    }

    @Override protected void onActivityResult(int request, int result, Intent data) {
        super.onActivityResult(request, result, data);
        if (request != PROJECTION) return;
        if (result != RESULT_OK) {
            // Run without an offered grant to verify the C++ permission result.
            runProbe();
            return;
        }
        CaptureProjectionService.start(this, result, data, operation.equals("record"),
                new ResultReceiver(new Handler(getMainLooper())) {
                    @Override protected void onReceiveResult(int status, Bundle extra) {
                        // Capture the fixture after the picker dismisses its dimmed overlay.
                        if (status == RESULT_OK) getWindow().getDecorView().postDelayed(CaptureActivity.this::runProbe, 750);
                        else Log.e(TAG, "Projection service could not acquire the grant");
                    }
                });
    }

    @Override public void onRequestPermissionsResult(int request, String[] permissions, int[] results) {
        super.onRequestPermissionsResult(request, permissions, results);
        if (request == PERMISSION) runProbe();
    }

    private void runProbe() {
        File output = new File(getFilesDir(), operation.equals("record") ? "capture.mp4" : "capture.png");
        new Thread(() -> {
            int result = runCapture(operation, output.getAbsolutePath());
            Log.i(TAG, "CAPTURE_RESULT " + operation + " " + result);
        }, "Capture probe").start();
    }

    private static native int runCapture(String operation, String path);
}
