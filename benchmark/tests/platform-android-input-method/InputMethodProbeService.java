package org.nxr.platform.imeprobe;

import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.Service;
import android.content.ComponentName;
import android.content.Intent;
import android.content.pm.ServiceInfo;
import android.os.Build;
import android.os.IBinder;
import android.provider.Settings;
import android.util.Log;

/** Runs the native probe without a window while Android keeps the short test service scheduled. */
public final class InputMethodProbeService extends Service {
    private static final String CHANNEL = "nxr-ime-probe";
    private static native void check(String original, String alternate, boolean clipboardRestricted);

    @Override public IBinder onBind(Intent intent) { return null; }

    @SuppressWarnings("deprecation")
    @Override public int onStartCommand(Intent intent, int flags, int startId) {
        Notification.Builder notification;
        if (Build.VERSION.SDK_INT >= 26) {
            getSystemService(NotificationManager.class).createNotificationChannel(
                    new NotificationChannel(CHANNEL, "Input method test", NotificationManager.IMPORTANCE_LOW));
            notification = new Notification.Builder(this, CHANNEL);
        } else {
            notification = new Notification.Builder(this);
        }
        notification.setContentTitle("Platform background input method test")
                .setSmallIcon(android.R.drawable.stat_notify_sync);
        if (Build.VERSION.SDK_INT >= 34) {
            startForeground(1, notification.build(), ServiceInfo.FOREGROUND_SERVICE_TYPE_SHORT_SERVICE);
        } else {
            startForeground(1, notification.build());
        }
        new Thread(() -> {
            try {
                String original = Settings.Secure.getString(
                        getContentResolver(), Settings.Secure.DEFAULT_INPUT_METHOD);
                String alternate = new ComponentName(this, FixtureIme.class).flattenToShortString();
                System.loadLibrary("nxr_input_method_probe");
                check(original, alternate, Build.VERSION.SDK_INT >= 29);
            } catch (Throwable failure) {
                Log.e("NxrInputMethod", "FAIL", failure);
            } finally {
                stopForeground(true);
                stopSelf(startId);
            }
        }).start();
        return START_NOT_STICKY;
    }
}
