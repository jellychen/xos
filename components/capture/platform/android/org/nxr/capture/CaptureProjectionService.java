package org.nxr.capture;

import android.app.Activity;
import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.Service;
import android.content.Context;
import android.content.Intent;
import android.content.pm.ServiceInfo;
import android.media.projection.MediaProjection;
import android.media.projection.MediaProjectionManager;
import android.os.Build;
import android.os.Handler;
import android.os.IBinder;
import android.os.Looper;
import android.os.ResultReceiver;

/** Runs the foreground MediaProjection grant for a screenshot or recording. */
public final class CaptureProjectionService extends Service {
    private static final String CHANNEL = "nxr-screen-capture";
    private static final int NOTIFICATION = 836681;
    private static final String GRANT = "org.nxr.capture.GRANT";
    private static final String WINDOW = "org.nxr.capture.WINDOW";
    private static final String READY = "org.nxr.capture.READY";
    private final Handler main = new Handler(Looper.getMainLooper());
    private MediaProjection projection;
    private CaptureBridge bridge;
    private final Runnable expireGrant = () -> {
        if (projection != null && bridge != null && bridge.removeOfferedProjection(projection)) stopSelf();
    };

    /** Call from the visible activity after the user approves its system screen sharing picker. */
    public static void start(Context context, int resultCode, Intent grant,
            boolean selectedSingleApp, ResultReceiver ready) {
        if (resultCode != Activity.RESULT_OK || grant == null) {
            if (ready != null) ready.send(Activity.RESULT_CANCELED, null);
            return;
        }
        Intent service = new Intent(context, CaptureProjectionService.class)
                .putExtra(GRANT, grant).putExtra(WINDOW, selectedSingleApp).putExtra(READY, ready);
        try {
            if (Build.VERSION.SDK_INT >= 26) context.startForegroundService(service);
            else context.startService(service);
        } catch (IllegalStateException | SecurityException exception) {
            if (ready != null) ready.send(Activity.RESULT_CANCELED, null);
        }
    }

    @Override public IBinder onBind(Intent intent) { return null; }

    @Override public int onStartCommand(Intent intent, int flags, int startId) {
        Intent grant = intent == null ? null : intent.getParcelableExtra(GRANT);
        ResultReceiver receiver = intent == null ? null : intent.getParcelableExtra(READY);
        if (grant == null || projection != null) {
            if (receiver != null) receiver.send(Activity.RESULT_CANCELED, null);
            if (projection == null) stopSelf(startId);
            return START_NOT_STICKY;
        }
        try {
            Notification.Builder status;
            if (Build.VERSION.SDK_INT >= 26) {
                NotificationManager manager = getSystemService(NotificationManager.class);
                manager.createNotificationChannel(new NotificationChannel(CHANNEL, "Screen capture",
                        NotificationManager.IMPORTANCE_LOW));
                status = new Notification.Builder(this, CHANNEL);
            } else {
                status = new Notification.Builder(this);
            }
            Notification notification = status.setSmallIcon(android.R.drawable.ic_menu_camera)
                    .setContentTitle("Screen capture").setOngoing(true).build();
            if (Build.VERSION.SDK_INT >= 29) {
                startForeground(NOTIFICATION, notification, ServiceInfo.FOREGROUND_SERVICE_TYPE_MEDIA_PROJECTION);
            } else {
                startForeground(NOTIFICATION, notification);
            }
            MediaProjectionManager manager = (MediaProjectionManager) getSystemService(MEDIA_PROJECTION_SERVICE);
            projection = manager.getMediaProjection(Activity.RESULT_OK, grant);
            if (projection == null) throw new IllegalStateException("MediaProjection grant was declined");
            if (Build.VERSION.SDK_INT > 21) {
                projection.registerCallback(new MediaProjection.Callback() {
                    @Override public void onStop() { stopSelf(); }
                }, main);
            }
            bridge = CaptureBridge.install(this);
            bridge.offerProjection(projection, intent.getBooleanExtra(WINDOW, false), this::stopSelf);
            main.postDelayed(expireGrant, 90_000);
            if (receiver != null) receiver.send(Activity.RESULT_OK, null);
        } catch (RuntimeException exception) {
            if (receiver != null) receiver.send(Activity.RESULT_CANCELED, null);
            stopSelf(startId);
        }
        return START_NOT_STICKY;
    }

    @Override public void onDestroy() {
        main.removeCallbacks(expireGrant);
        if (projection != null) {
            if (bridge != null) bridge.removeOfferedProjection(projection);
            projection.stop();
            projection = null;
        }
        super.onDestroy();
    }
}
