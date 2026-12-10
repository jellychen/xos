package com.nxr.platform;

import android.content.ActivityNotFoundException;
import android.content.ComponentName;
import android.content.ContentProvider;
import android.content.ContentValues;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.content.pm.PackageManager;
import android.content.pm.ShortcutInfo;
import android.content.pm.ShortcutManager;
import android.bluetooth.BluetoothAdapter;
import android.bluetooth.BluetoothManager;
import android.media.AudioManager;
import android.graphics.drawable.Icon;
import android.net.wifi.SupplicantState;
import android.net.wifi.WifiInfo;
import android.net.wifi.WifiManager;
import android.os.BatteryManager;
import android.os.Build;
import android.os.PowerManager;
import android.provider.MediaStore;
import android.provider.Settings;
import android.database.Cursor;
import android.net.Uri;
import android.os.Bundle;

import java.io.File;
import java.nio.charset.StandardCharsets;

public final class PlatformBackendProvider extends ContentProvider {
    private static native boolean nativeInitialize(Context context);

    static native void nativeStatusChanged(int topic, int reason);

    /** Identifies a Wear OS compatible device without opening any Android service. */
    private static boolean isWearDevice(Context context) {
        return context.getPackageManager().hasSystemFeature(PackageManager.FEATURE_WATCH);
    }

    /** Checks launcher support or reads or requests a shortcut that starts the current app. */
    private static int desktopShortcut(Context context, byte[] name, boolean lookup) {
        if (Build.VERSION.SDK_INT < 26) {
            return 3;
        }
        try {
            ShortcutManager shortcuts = context.getSystemService(ShortcutManager.class);
            if (shortcuts == null) {
                return 3;
            }
            if (lookup) {
                if (name == null) {
                    return 0;
                }
                String label = new String(name, StandardCharsets.UTF_8);
                return isDesktopShortcutPinned(shortcuts, "nxr.platform.desktop." + label) ? 0 : 6;
            }
            if (!shortcuts.isRequestPinShortcutSupported()) {
                return 3;
            }
            Intent launch = context.getPackageManager()
                    .getLaunchIntentForPackage(context.getPackageName());
            if (launch == null) {
                return 3;
            }
            if (name == null) {
                return 0;
            }
            String label = new String(name, StandardCharsets.UTF_8);
            String id = "nxr.platform.desktop." + label;
            if (isDesktopShortcutPinned(shortcuts, id)) {
                return 4;
            }
            ShortcutInfo.Builder builder = new ShortcutInfo.Builder(context, id)
                    .setShortLabel(label)
                    .setIntent(launch);
            int icon = context.getApplicationInfo().icon;
            if (icon != 0) {
                builder.setIcon(Icon.createWithResource(context, icon));
            }
            // The launcher owns the confirmation UI and the final placement.
            return shortcuts.requestPinShortcut(builder.build(), null) ? 0 : 1;
        } catch (SecurityException failure) {
            return 2;
        } catch (IllegalStateException failure) {
            return 1;
        } catch (IllegalArgumentException failure) {
            return 5;
        }
    }

    /** Reads only pinned shortcuts belonging to this app. */
    private static boolean isDesktopShortcutPinned(ShortcutManager shortcuts, String id) {
        for (ShortcutInfo shortcut : shortcuts.getPinnedShortcuts()) {
            if (id.equals(shortcut.getId())) {
                return true;
            }
        }
        return false;
    }

    /** Reports static status capabilities to the native adapter before it starts a worker. */
    private static boolean supportsStatus(Context context, int topic) {
        return AndroidStatusEvents.supportsStatus(context, topic);
    }

    private static boolean startStatusObserver(Context context, int topic) {
        return AndroidStatusEvents.start(context, topic);
    }

    private static void stopStatusObserver(int topic) {
        AndroidStatusEvents.stop(topic);
    }

    /** Marshals clipboard text into an owned UTF-8 packet for a native read. */
    private static byte[] readClipboard(Context context) {
        return AndroidPeripherals.readClipboard(context);
    }

    /** Publishes the native caller's validated UTF-8 clipboard contents. */
    private static int writeClipboard(Context context, byte[] text) {
        return AndroidPeripherals.writeClipboard(context, text);
    }

    private static byte[] timeZone() {
        return java.util.TimeZone.getDefault().getID().getBytes(StandardCharsets.UTF_8);
    }

    private static byte[] directory(Context context, boolean cache) {
        File directory = cache ? context.getCacheDir() : context.getFilesDir();
        return directory == null ? null : directory.getAbsolutePath().getBytes(StandardCharsets.UTF_8);
    }

    /** Resolves the app data root on all API levels supported by the host library. */
    private static byte[] homeDirectory(Context context) {
        String directory = context.getApplicationInfo().dataDir;
        return directory == null ? null : directory.getBytes(StandardCharsets.UTF_8);
    }

    /** Dispatches the JNI document open request through the private content provider. */
    private static int openFile(Context context, byte[] path, String packageName, boolean chooser) {
        return PlatformFileOpenProvider.open(context, path, packageName, chooser);
    }

    private static int intent(Context context, String action, String url, boolean thisApp, boolean probe) {
        Intent intent = new Intent(action).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        if (thisApp) {
            intent.setData(Uri.fromParts("package", context.getPackageName(), null));
        } else if (!url.isEmpty()) {
            intent.setData(Uri.parse(url));
            intent.addCategory(Intent.CATEGORY_BROWSABLE);
        }
        try {
            if (probe) {
                return intent.resolveActivity(context.getPackageManager()) == null ? 1 : 0;
            }
            context.startActivity(intent);
            return 0;
        } catch (ActivityNotFoundException e) {
            return 1;
        } catch (SecurityException e) {
            return 2;
        }
    }

    private static final long UNKNOWN = Long.MIN_VALUE;
    private static final int OK = 0;
    private static final int UNAVAILABLE = 1;
    private static final int DENIED = 2;
    private static final int UNSUPPORTED = 3;

    /** Dispatches a hardware inventory request from the native backend. */
    private static byte[][] hardwareInventory(Context context, boolean cameras) {
        return AndroidHardware.inventory(context, cameras);
    }

    /** Supplies the current local interface inventory to the native backend. */
    private static byte[][] networkInterfaceInventory() {
        return AndroidNetworkInterfaces.inventory();
    }

    /** Reads the selected input method component for the app's Android user. */
    private static byte[][] inputMethod(Context context) {
        try {
            String id = Settings.Secure.getString(
                    context.getContentResolver(), Settings.Secure.DEFAULT_INPUT_METHOD);
            ComponentName component = id == null ? null : ComponentName.unflattenFromString(id);
            if (component == null || component.getPackageName().isEmpty() ||
                    component.getClassName().isEmpty()) {
                return new byte[][] {new byte[] {'1'}};
            }
            return new byte[][] {new byte[] {'0'}, id.getBytes(StandardCharsets.UTF_8)};
        } catch (SecurityException denied) {
            return new byte[][] {new byte[] {'2'}};
        }
    }

    private static long[] snapshot(Context context, int topic) {
        try {
            switch (topic) {
                case 0: return trash(context);
                case 1: return power(context);
                case 2: return bluetooth(context);
                case 3: return audio(context);
                case 4: return wifi(context);
                case 5: return display(context);
                case 6: return new long[] {OK, Build.VERSION.SDK_INT};
                case 7: return AndroidPeripherals.clipboardRevision(context);
                case 8: return AndroidPeripherals.usb(context);
                case 9: return AndroidPeripherals.audioDevices(context);
                case 10: return new long[] {OK, AndroidStatusEvents.hasBluetooth(context) ? 1 : 0};
                default: return new long[] {UNSUPPORTED};
            }
        } catch (SecurityException e) {
            return new long[] {DENIED};
        }
    }

    private static long[] trash(Context context) {
        if (Build.VERSION.SDK_INT < 30) {
            return new long[] {UNSUPPORTED};
        }
        Bundle args = new Bundle();
        args.putInt(MediaStore.QUERY_ARG_MATCH_TRASHED, MediaStore.MATCH_ONLY);
        Uri media = MediaStore.Files.getContentUri(MediaStore.VOLUME_EXTERNAL);
        try (Cursor cursor = context.getContentResolver().query(media,
                new String[] {"_id"}, args, null)) {
            return cursor == null ? new long[] {UNAVAILABLE} : new long[] {OK, cursor.getCount()};
        }
    }

    private static long[] power(Context context) {
        Intent battery = context.registerReceiver(null, new IntentFilter(Intent.ACTION_BATTERY_CHANGED));
        if (battery == null) {
            return new long[] {UNAVAILABLE};
        }
        int level = battery.getIntExtra(BatteryManager.EXTRA_LEVEL, -1);
        int scale = battery.getIntExtra(BatteryManager.EXTRA_SCALE, -1);
        int plugged = battery.getIntExtra(BatteryManager.EXTRA_PLUGGED, -1);
        int charging = battery.getIntExtra(BatteryManager.EXTRA_STATUS, -1);
        PowerManager manager = (PowerManager) context.getSystemService(Context.POWER_SERVICE);
        long present = battery.hasExtra(BatteryManager.EXTRA_PRESENT)
                ? (battery.getBooleanExtra(BatteryManager.EXTRA_PRESENT, false) ? 1 : 0) : UNKNOWN;
        return new long[] {OK, present,
            scale > 0 && level >= 0 && level <= scale ? Math.round(level * 100.0 / scale) : UNKNOWN,
            plugged, charging, manager == null ? UNKNOWN : manager.isPowerSaveMode() ? 1 : 0};
    }

    private static long[] bluetooth(Context context) {
        if (!AndroidStatusEvents.hasBluetooth(context)) {
            return new long[] {OK, -2};
        }
        BluetoothAdapter adapter = localBluetoothAdapter(context);
        return new long[] {OK, adapter == null ? -1 : adapter.getState()};
    }

    /** Reads the application user's adapter without requesting a power change. */
    private static BluetoothAdapter localBluetoothAdapter(Context context) {
        BluetoothManager manager = (BluetoothManager) context.getSystemService(Context.BLUETOOTH_SERVICE);
        return manager == null ? null : manager.getAdapter();
    }

    private static int mediaMin(AudioManager manager) {
        return Build.VERSION.SDK_INT >= 28 ? manager.getStreamMinVolume(AudioManager.STREAM_MUSIC) : 0;
    }

    private static long[] audio(Context context) {
        AudioManager manager = (AudioManager) context.getSystemService(Context.AUDIO_SERVICE);
        if (manager == null) {
            return new long[] {UNAVAILABLE};
        }
        int max = manager.getStreamMaxVolume(AudioManager.STREAM_MUSIC);
        int min = mediaMin(manager);
        int volume = manager.getStreamVolume(AudioManager.STREAM_MUSIC);
        return new long[] {OK, max > min ? Math.round((volume - min) * 100.0 / (max - min)) : UNKNOWN,
            Build.VERSION.SDK_INT >= 23 ? (manager.isStreamMute(AudioManager.STREAM_MUSIC) ? 1 : 0) : UNKNOWN,
            manager.isVolumeFixed() ? 0 : 1};
    }

    @SuppressWarnings("deprecation")
    private static long[] wifi(Context context) {
        if (!AndroidStatusEvents.hasWifi(context)) {
            return new long[] {UNSUPPORTED};
        }
        WifiManager manager = (WifiManager) context.getSystemService(Context.WIFI_SERVICE);
        if (manager == null) {
            return new long[] {UNAVAILABLE};
        }
        boolean enabled = manager.isWifiEnabled();
        WifiInfo link = manager.getConnectionInfo();
        boolean connected = enabled && link != null && link.getSupplicantState() == SupplicantState.COMPLETED;
        return new long[] {OK, enabled ? 1 : 0, connected ? 1 : 0,
            connected && link.getRssi() > -127 ? link.getRssi() : UNKNOWN,
            connected && link.getFrequency() > 0 ? link.getFrequency() : UNKNOWN,
            connected && link.getLinkSpeed() >= 0 ? link.getLinkSpeed() : UNKNOWN};
    }

    private static boolean canWriteBrightness(Context context) {
        return Build.VERSION.SDK_INT < 23 || Settings.System.canWrite(context);
    }

    private static long[] display(Context context) {
        int raw = Settings.System.getInt(context.getContentResolver(),
            Settings.System.SCREEN_BRIGHTNESS, -1);
        return raw < 0 ? new long[] {UNAVAILABLE}
                       : new long[] {OK, Math.round(Math.min(raw, 255) * 100.0 / 255),
                                     canWriteBrightness(context) ? 1 : 0};
    }

    @SuppressWarnings("deprecation")
    private static int control(Context context, int operation, int value) {
        try {
            switch (operation) {
                case 0: {
                    BluetoothAdapter adapter = localBluetoothAdapter(context);
                    if (adapter == null) {
                        return UNAVAILABLE;
                    }
                    if (adapter.isEnabled()) {
                        return OK;
                    }
                    context.startActivity(new Intent(BluetoothAdapter.ACTION_REQUEST_ENABLE)
                            .addFlags(Intent.FLAG_ACTIVITY_NEW_TASK));
                    return OK;
                }
                case 1: {
                    if (Build.VERSION.SDK_INT >= 33) {
                        return UNSUPPORTED;
                    }
                    BluetoothAdapter adapter = localBluetoothAdapter(context);
                    return adapter != null && (!adapter.isEnabled() || adapter.disable()) ? OK : UNAVAILABLE;
                }
                case 2:
                    return intent(context, Settings.ACTION_APPLICATION_DETAILS_SETTINGS, "", true, false);
                case 3:
                case 4: {
                    AudioManager manager = (AudioManager) context.getSystemService(Context.AUDIO_SERVICE);
                    if (manager == null) {
                        return UNAVAILABLE;
                    }
                    if (manager.isVolumeFixed()) {
                        return UNSUPPORTED;
                    }
                    if (operation == 3) {
                        int min = mediaMin(manager);
                        int max = manager.getStreamMaxVolume(AudioManager.STREAM_MUSIC);
                        manager.setStreamVolume(AudioManager.STREAM_MUSIC,
                                min + (int) Math.round((max - min) * value / 100.0), 0);
                    } else {
                        if (Build.VERSION.SDK_INT < 23) {
                            return UNSUPPORTED;
                        }
                        manager.adjustStreamVolume(AudioManager.STREAM_MUSIC,
                                value != 0 ? AudioManager.ADJUST_MUTE : AudioManager.ADJUST_UNMUTE, 0);
                    }
                    return OK;
                }
                case 5:
                    if (!canWriteBrightness(context)) {
                        return DENIED;
                    }
                    return Settings.System.putInt(context.getContentResolver(),
                            Settings.System.SCREEN_BRIGHTNESS, (int) Math.round(value * 255.0 / 100))
                            ? OK : UNAVAILABLE;
                default: return UNSUPPORTED;
            }
        } catch (SecurityException e) {
            return DENIED;
        } catch (ActivityNotFoundException e) {
            return UNAVAILABLE;
        }
    }

    private static int scheduleAccess(Context context, int capability) {
        return AndroidSchedule.capability(context, capability);
    }

    private static byte[][] scheduleData(Context context, int operation, long start, long end,
                                         byte[][] fields, long alarm) throws Exception {
        return AndroidSchedule.data(context, operation, start, end, fields, alarm);
    }

    private static int localReminder(Context context, long time, byte[][] fields) {
        return AndroidSchedule.reminder(context, time, fields);
    }

    @Override
    public boolean onCreate() {
        System.loadLibrary("platform_backend");
        Context context = getContext();
        return context != null && nativeInitialize(context.getApplicationContext());
    }

    @Override
    public Cursor query(Uri uri, String[] projection, String selection, String[] args, String order) {
        throw new UnsupportedOperationException();
    }

    @Override
    public String getType(Uri uri) {
        throw new UnsupportedOperationException();
    }

    @Override
    public Uri insert(Uri uri, ContentValues values) {
        throw new UnsupportedOperationException();
    }

    @Override
    public int delete(Uri uri, String selection, String[] args) {
        throw new UnsupportedOperationException();
    }

    @Override
    public int update(Uri uri, ContentValues values, String selection, String[] args) {
        throw new UnsupportedOperationException();
    }
}
