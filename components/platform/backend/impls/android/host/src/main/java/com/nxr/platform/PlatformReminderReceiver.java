package com.nxr.platform;

import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.os.Build;

public final class PlatformReminderReceiver extends BroadcastReceiver {
    // Keep the installed channel identifier so existing user settings apply to future reminders.
    static final String CHANNEL_ID = "nxr_platform_reminders";

    @Override
    @SuppressWarnings("deprecation")
    public void onReceive(Context context, Intent intent) {
        String id = intent.getStringExtra("id");
        if (id == null) {
            return;
        }
        try {
            NotificationManager service =
                    (NotificationManager) context.getSystemService(Context.NOTIFICATION_SERVICE);
            if (service == null || !AndroidSchedule.canPostReminder(context, service)) {
                return;
            }
            Notification.Builder notification;
            if (Build.VERSION.SDK_INT >= 26) {
                if (service.getNotificationChannel(CHANNEL_ID) == null) {
                    service.createNotificationChannel(new NotificationChannel(
                            CHANNEL_ID, "Reminders", NotificationManager.IMPORTANCE_DEFAULT));
                }
                notification = new Notification.Builder(context, CHANNEL_ID);
            } else {
                notification = new Notification.Builder(context);
            }
            notification.setSmallIcon(android.R.drawable.ic_dialog_info)
                    .setContentTitle(intent.getStringExtra("title"))
                    .setContentText(intent.getStringExtra("text"))
                    .setAutoCancel(true);
            service.notify(id, 0, notification.build());
        } catch (SecurityException ignored) {
            // Permission can change while looking up the channel, creating it or posting.
        }
    }
}
