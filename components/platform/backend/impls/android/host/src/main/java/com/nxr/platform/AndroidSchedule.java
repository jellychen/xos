package com.nxr.platform;

import android.Manifest;
import android.app.AlarmManager;
import android.app.NotificationChannel;
import android.app.NotificationChannelGroup;
import android.app.NotificationManager;
import android.app.PendingIntent;
import android.content.ContentProviderOperation;
import android.content.ContentProviderResult;
import android.content.ContentUris;
import android.content.Context;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.database.Cursor;
import android.net.Uri;
import android.os.Build;
import android.provider.CalendarContract;
import android.provider.CalendarContract.Calendars;
import android.provider.CalendarContract.Events;
import android.provider.CalendarContract.Instances;
import android.provider.CalendarContract.Reminders;

import java.nio.charset.StandardCharsets;
import java.util.ArrayList;

final class AndroidSchedule {
    private AndroidSchedule() {}

    static int capability(Context context, int capability) {
        switch (capability) {
            case 0:
                return granted(context, Manifest.permission.READ_CALENDAR) ? 0 : 2;
            case 1:
                return granted(context, Manifest.permission.WRITE_CALENDAR)
                        && granted(context, Manifest.permission.READ_CALENDAR) ? 0 : 2;
            case 2:
                return 3;
            case 3:
                NotificationManager notifications =
                    (NotificationManager) context.getSystemService(Context.NOTIFICATION_SERVICE);
                if (notifications == null || context.getSystemService(Context.ALARM_SERVICE) == null) {
                    return 1;
                }
                return canPostReminder(context, notifications) ? 0 : 2;
            default:
                return 3;
        }
    }

    /** Checks app and channel permissions for delivering an already scheduled reminder. */
    static boolean canPostReminder(Context context, NotificationManager notifications) {
        if (Build.VERSION.SDK_INT >= 33 && !granted(context, Manifest.permission.POST_NOTIFICATIONS)) {
            return false;
        }
        return (Build.VERSION.SDK_INT < 24 || notifications.areNotificationsEnabled())
                && !isReminderChannelBlocked(notifications);
    }

    /** Reports whether the system is suppressing this app's existing reminder channel. */
    private static boolean isReminderChannelBlocked(NotificationManager notifications) {
        if (Build.VERSION.SDK_INT < 26) {
            return false;
        }
        NotificationChannel channel =
                notifications.getNotificationChannel(PlatformReminderReceiver.CHANNEL_ID);
        if (channel == null) {
            // The delivery receiver creates the channel when it is first needed.
            return false;
        }
        if (channel.getImportance() == NotificationManager.IMPORTANCE_NONE) {
            return true;
        }
        String groupId = channel.getGroup();
        if (Build.VERSION.SDK_INT >= 28 && groupId != null) {
            NotificationChannelGroup group = notifications.getNotificationChannelGroup(groupId);
            return group != null && group.isBlocked();
        }
        return false;
    }

    private static boolean granted(Context context, String permission) {
        return context.checkCallingOrSelfPermission(permission) == PackageManager.PERMISSION_GRANTED;
    }

    private static void require(Context context, int capability) {
        if (capability(context, capability) != 0) {
            throw new SecurityException("Calendar access must be granted in Android Settings");
        }
    }

    private static byte[] bytes(String value) {
        return (value == null ? "" : value).getBytes(StandardCharsets.UTF_8);
    }

    private static String text(byte[] value) {
        return new String(value, StandardCharsets.UTF_8);
    }

    static byte[][] data(Context context, int operation, long start, long end,
                         byte[][] fields, long alarm) throws Exception {
        ArrayList<byte[]> result = new ArrayList<>();
        switch (operation) {
            case 0:
                require(context, 0);
                String[] calendarFields = {Calendars._ID, Calendars.CALENDAR_DISPLAY_NAME,
                        Calendars.CALENDAR_ACCESS_LEVEL};
                try (Cursor rows = context.getContentResolver().query(Calendars.CONTENT_URI,
                        calendarFields, Calendars.VISIBLE + " = 1", null, null)) {
                    if (rows == null) {
                        return null;
                    }
                    while (rows.moveToNext()) {
                        result.add(bytes(rows.getString(0)));
                        result.add(bytes(rows.getString(1)));
                        result.add(bytes(rows.getInt(2) >= Calendars.CAL_ACCESS_CONTRIBUTOR ? "1" : "0"));
                    }
                }
                break;
            case 1:
                require(context, 0);
                Uri.Builder range = Instances.CONTENT_URI.buildUpon();
                ContentUris.appendId(range, start);
                ContentUris.appendId(range, end);
                String[] eventFields = {Instances.EVENT_ID, Instances.TITLE, Instances.BEGIN,
                        Instances.END, Instances.DESCRIPTION, Instances.CALENDAR_ID};
                try (Cursor rows = context.getContentResolver().query(range.build(), eventFields,
                        Calendars.VISIBLE + " = 1", null, Instances.BEGIN + " ASC")) {
                    if (rows == null) {
                        return null;
                    }
                    while (rows.moveToNext()) {
                        for (int i = 0; i < eventFields.length; ++i) {
                            result.add(bytes(rows.getString(i)));
                        }
                    }
                }
                break;
            case 2:
                require(context, 1);
                long calendarId = writableCalendar(context, text(fields[2]));
                if (calendarId < 0) {
                    return null;
                }
                ArrayList<ContentProviderOperation> writes = new ArrayList<>();
                writes.add(ContentProviderOperation.newInsert(Events.CONTENT_URI)
                        .withValue(Events.CALENDAR_ID, calendarId)
                        .withValue(Events.TITLE, text(fields[0]))
                        .withValue(Events.DESCRIPTION, text(fields[1]))
                        .withValue(Events.DTSTART, start)
                        .withValue(Events.DTEND, end)
                        .withValue(Events.EVENT_TIMEZONE, java.util.TimeZone.getDefault().getID())
                        .withValue(Events.HAS_ALARM, alarm >= 0 ? 1 : 0)
                        .build());
                if (alarm >= 0) {
                    writes.add(ContentProviderOperation.newInsert(Reminders.CONTENT_URI)
                            .withValueBackReference(Reminders.EVENT_ID, 0)
                            .withValue(Reminders.MINUTES, alarm)
                            .withValue(Reminders.METHOD, Reminders.METHOD_ALERT)
                            .build());
                }
                ContentProviderResult[] inserted =
                    context.getContentResolver().applyBatch(CalendarContract.AUTHORITY, writes);
                if (inserted.length == 0 || inserted[0].uri == null) {
                    return null;
                }
                result.add(bytes(Long.toString(ContentUris.parseId(inserted[0].uri))));
                break;
            default:
                return null;
        }
        return result.toArray(new byte[result.size()][]);
    }

    private static long writableCalendar(Context context, String requested) {
        String[] fields = {Calendars._ID, Calendars.IS_PRIMARY};
        String selection = Calendars.VISIBLE + " = 1 AND " + Calendars.CALENDAR_ACCESS_LEVEL + " >= ?";
        String contributor = Integer.toString(Calendars.CAL_ACCESS_CONTRIBUTOR);
        String[] args = {contributor};
        if (!requested.isEmpty()) {
            selection += " AND " + Calendars._ID + " = ?";
            args = new String[] {contributor, requested};
        }
        try (Cursor rows = context.getContentResolver().query(Calendars.CONTENT_URI,
                fields, selection, args, null)) {
            if (rows == null) {
                return -1;
            }
            long candidate = -1;
            long primary = -1;
            int count = 0;
            int primaryCount = 0;
            while (rows.moveToNext()) {
                candidate = rows.getLong(0);
                ++count;
                if (rows.getInt(1) == 1) {
                    primary = candidate;
                    ++primaryCount;
                }
            }
            return count == 1 ? candidate : primaryCount == 1 ? primary : -1;
        }
    }

    @SuppressWarnings("deprecation")
    static synchronized int reminder(Context context, long time, byte[][] fields) {
        AlarmManager alarm = (AlarmManager) context.getSystemService(Context.ALARM_SERVICE);
        if (alarm == null) {
            return 1;
        }
        String id = text(fields[0]);
        Intent intent = new Intent(context, PlatformReminderReceiver.class)
                .setData(new Uri.Builder().scheme("nxr-reminder").authority(context.getPackageName())
                        .appendPath(id).build());
        if (time == 0) {
            PendingIntent pending = PendingIntent.getBroadcast(context, 0, intent,
                PendingIntent.FLAG_NO_CREATE | PendingIntent.FLAG_IMMUTABLE);
            if (pending != null) {
                alarm.cancel(pending);
                pending.cancel();
            }
            return 0;
        }
        int availability = capability(context, 3);
        if (availability != 0) {
            return availability;
        }
        intent.putExtra("id", id).putExtra("title", text(fields[1])).putExtra("text", text(fields[2]));
        PendingIntent pending = PendingIntent.getBroadcast(context, 0, intent,
                PendingIntent.FLAG_UPDATE_CURRENT | PendingIntent.FLAG_IMMUTABLE);
        if (Build.VERSION.SDK_INT >= 31) {
            if (alarm.canScheduleExactAlarms()) {
                try {
                    alarm.setExactAndAllowWhileIdle(AlarmManager.RTC_WAKEUP, time, pending);
                    return 0;
                } catch (SecurityException denied) {
                    // Exact scheduling can lose authorization between the check and submission.
                }
            }
            alarm.setAndAllowWhileIdle(AlarmManager.RTC_WAKEUP, time, pending);
        } else if (Build.VERSION.SDK_INT >= 23) {
            alarm.setExactAndAllowWhileIdle(AlarmManager.RTC_WAKEUP, time, pending);
        } else {
            alarm.setExact(AlarmManager.RTC_WAKEUP, time, pending);
        }
        return 0;
    }
}
