package com.nxr.platform;

import android.bluetooth.BluetoothAdapter;
import android.content.BroadcastReceiver;
import android.content.ClipboardManager;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.content.pm.PackageManager;
import android.database.ContentObserver;
import android.hardware.camera2.CameraManager;
import android.hardware.input.InputManager;
import android.hardware.usb.UsbManager;
import android.media.AudioDeviceCallback;
import android.media.AudioDeviceInfo;
import android.media.AudioManager;
import android.net.ConnectivityManager;
import android.net.LinkProperties;
import android.net.Network;
import android.net.NetworkCapabilities;
import android.net.NetworkRequest;
import android.net.Uri;
import android.net.wifi.WifiManager;
import android.os.Build;
import android.os.Handler;
import android.os.Looper;
import android.os.PowerManager;
import android.provider.CalendarContract;
import android.provider.MediaStore;
import android.provider.Settings;

final class AndroidStatusEvents {
    private static final int TRASH = 0, POWER = 1, CLOCK = 2, BLUETOOTH = 3;
    private static final int AUDIO = 4, WIFI = 5, DISPLAY = 6, CALENDAR = 7;
    private static final int CLIPBOARD = 9, USB = 10, AUDIO_DEVICES = 11;

    private static final int CAMERAS = 12, INPUT_DEVICES = 13, NETWORK_INTERFACES = 14;
    private static final int INPUT_METHOD = 15;

    private static final int REFRESH = 0, CLOCK_ADJUSTED = 1, INVALIDATED = 2;
    private static final Watch[] watches = new Watch[INPUT_METHOD + 1];

    private AndroidStatusEvents() {}

    /** Checks OS and hardware support without reading status or requesting permissions. */
    static boolean supportsStatus(Context context, int topic) {
        switch (topic) {
            case TRASH: return Build.VERSION.SDK_INT >= 30;
            case AUDIO_DEVICES: return Build.VERSION.SDK_INT >= 23;
            case USB: return context.getPackageManager().hasSystemFeature(PackageManager.FEATURE_USB_HOST);
            case BLUETOOTH: return hasBluetooth(context);
            case WIFI: return hasWifi(context);
            default: return true;
        }
    }

    /** Reports either Bluetooth feature independently of power and permission. */
    static boolean hasBluetooth(Context context) {
        PackageManager features = context.getPackageManager();
        return features.hasSystemFeature(PackageManager.FEATURE_BLUETOOTH) ||
                features.hasSystemFeature(PackageManager.FEATURE_BLUETOOTH_LE);
    }

    /** Reports Wi-Fi support independently of its enabled state. */
    static boolean hasWifi(Context context) {
        return context.getPackageManager().hasSystemFeature(PackageManager.FEATURE_WIFI);
    }

    /** Acquires a lease on the observer for this topic. */
    static synchronized boolean start(Context context, int topic) {
        if (topic < 0 || topic >= watches.length || !supportsStatus(context, topic)) {
            return false;
        }
        if (watches[topic] != null) {
            ++watches[topic].users;
            return true;
        }
        Watch watch = new Watch(context, topic);
        watches[topic] = watch;
        try {
            watch.register();
            if (watch.registered()) {
                return true;
            }
        } catch (RuntimeException denied) {
            // Fall back to sampling if Android refuses to register an observer.
        }
        watches[topic] = null;
        watch.close();
        return false;
    }

    /** Invalidates the observer before deleting its final Android registration. */
    static synchronized void stop(int topic) {
        if (topic < 0 || topic >= watches.length) {
            return;
        }
        Watch watch = watches[topic];
        if (watch != null && --watch.users == 0) {
            watches[topic] = null;
            watch.close();
        }
    }

    private static final class Watch {
        final Context context;
        final int topic;
        final Handler main = new Handler(Looper.getMainLooper());

        int users = 1;
        BroadcastReceiver receiver;
        ContentObserver observer;
        AudioManager audio;
        AudioDeviceCallback devices;
        CameraManager cameras;
        CameraManager.AvailabilityCallback cameraListener;
        ConnectivityManager connectivity;
        ConnectivityManager.NetworkCallback networkListener;
        InputManager input;
        InputManager.InputDeviceListener inputListener;
        ClipboardManager clipboard;
        ClipboardManager.OnPrimaryClipChangedListener clipListener;

        Watch(Context context, int topic) {
            this.context = context;
            this.topic = topic;
        }

        /** Rejects events still queued on the main looper after this watcher was removed. */
        void signal(int reason) {
            synchronized (AndroidStatusEvents.class) {
                if (watches[topic] != this) {
                    return;
                }
                if (topic == CLIPBOARD && !AndroidPeripherals.clipboardChanged(clipboard)) {
                    // The notification proves a change even if the process lost access before reading it.
                    reason = INVALIDATED;
                }
                PlatformBackendProvider.nativeStatusChanged(topic, reason);
            }
        }

        @SuppressWarnings("deprecation")
        void register() {
            switch (topic) {
                case TRASH:
                    content(Uri.parse("content://" + MediaStore.AUTHORITY), true, REFRESH);
                    break;
                case POWER:
                    broadcast(Intent.ACTION_BATTERY_CHANGED, Intent.ACTION_POWER_CONNECTED,
                            Intent.ACTION_POWER_DISCONNECTED, PowerManager.ACTION_POWER_SAVE_MODE_CHANGED);
                    break;
                case CLOCK:
                    broadcast(Intent.ACTION_TIME_CHANGED, Intent.ACTION_TIMEZONE_CHANGED, Intent.ACTION_DATE_CHANGED);
                    break;
                case BLUETOOTH:
                    broadcast(BluetoothAdapter.ACTION_STATE_CHANGED);
                    break;
                case AUDIO:
                    // A public route callback and a Settings provider observer complement volume sampling.
                    audioDevices();
                    try {
                        content(Settings.System.CONTENT_URI, true, REFRESH);
                    } catch (RuntimeException denied) {
                        if (devices == null) {
                            throw denied;
                        }
                    }
                    break;
                case WIFI:
                    broadcast(WifiManager.WIFI_STATE_CHANGED_ACTION, WifiManager.NETWORK_STATE_CHANGED_ACTION,
                              WifiManager.RSSI_CHANGED_ACTION);
                    break;
                case DISPLAY:
                    content(Settings.System.getUriFor(Settings.System.SCREEN_BRIGHTNESS), false, REFRESH);
                    break;
                case CALENDAR:
                    content(CalendarContract.CONTENT_URI, true, INVALIDATED);
                    break;
                case CLIPBOARD:
                    clipboard = AndroidPeripherals.clipboard(context);
                    if (clipboard != null) {
                        ClipboardManager.OnPrimaryClipChangedListener token = () -> signal(REFRESH);
                        clipboard.addPrimaryClipChangedListener(token);
                        clipListener = token;
                    }
                    break;
                case USB:
                    // Attach is an activity intent. Periodic host enumeration covers attachment.
                    broadcast(UsbManager.ACTION_USB_DEVICE_DETACHED);
                    break;
                case CAMERAS:
                    cameraDevices();
                    break;
                case INPUT_DEVICES:
                    inputDevices();
                    break;
                case NETWORK_INTERFACES:
                    networkInterfaces();
                    break;
                case INPUT_METHOD:
                    content(Settings.Secure.getUriFor(Settings.Secure.DEFAULT_INPUT_METHOD),
                            false, REFRESH);
                    break;
                case AUDIO_DEVICES:
                    audioDevices();
                    break;
                default:
                    break;
            }
        }

        private void content(Uri uri, boolean descendants, int reason) {
            ContentObserver token = new ContentObserver(main) {
                @Override public void onChange(boolean selfChange) {
                    signal(reason);
                }
            };
            context.getContentResolver().registerContentObserver(uri, descendants, token);
            observer = token;
        }

        /** Listens for changes to the set of cameras visible to the app. */
        private void cameraDevices() {
            cameras = (CameraManager) context.getSystemService(Context.CAMERA_SERVICE);
            if (cameras == null) {
                return;
            }
            CameraManager.AvailabilityCallback token = new CameraManager.AvailabilityCallback() {
                @Override public void onCameraAvailable(String id) { signal(REFRESH); }
                @Override public void onCameraUnavailable(String id) { signal(REFRESH); }
            };
            cameras.registerAvailabilityCallback(token, main);
            cameraListener = token;
        }

        /** Receives attachment and configuration changes from the input service. */
        private void inputDevices() {
            input = (InputManager) context.getSystemService(Context.INPUT_SERVICE);
            if (input == null) {
                return;
            }
            InputManager.InputDeviceListener token = new InputManager.InputDeviceListener() {
                @Override public void onInputDeviceAdded(int id) { signal(REFRESH); }
                @Override public void onInputDeviceChanged(int id) { signal(REFRESH); }
                @Override public void onInputDeviceRemoved(int id) { signal(REFRESH); }
            };
            input.registerInputDeviceListener(token, main);
            inputListener = token;
        }

        /** Listens passively for link-property changes without requesting a connection. */
        private void networkInterfaces() {
            connectivity = (ConnectivityManager) context.getSystemService(Context.CONNECTIVITY_SERVICE);
            if (connectivity == null) {
                return;
            }
            NetworkRequest request = new NetworkRequest.Builder()
                    .removeCapability(NetworkCapabilities.NET_CAPABILITY_NOT_VPN)
                    .build();
            ConnectivityManager.NetworkCallback token = new ConnectivityManager.NetworkCallback() {
                @Override public void onAvailable(Network network) { signal(REFRESH); }
                @Override public void onLost(Network network) { signal(REFRESH); }
                @Override public void onLinkPropertiesChanged(Network network, LinkProperties properties) {
                    signal(REFRESH);
                }
            };
            connectivity.registerNetworkCallback(request, token);
            networkListener = token;
        }

        private void audioDevices() {
            if (Build.VERSION.SDK_INT < 23) {
                return;
            }
            audio = (AudioManager) context.getSystemService(Context.AUDIO_SERVICE);
            if (audio == null) {
                return;
            }
            AudioDeviceCallback callback = new AudioDeviceCallback() {
                @Override public void onAudioDevicesAdded(AudioDeviceInfo[] added) { signal(REFRESH); }
                @Override public void onAudioDevicesRemoved(AudioDeviceInfo[] removed) { signal(REFRESH); }
            };
            audio.registerAudioDeviceCallback(callback, main);
            devices = callback;
        }

        @SuppressWarnings("deprecation")
        private void broadcast(String... actions) {
            IntentFilter filter = new IntentFilter();
            for (String action : actions) {
                filter.addAction(action);
            }
            BroadcastReceiver token = new BroadcastReceiver() {
                @Override public void onReceive(Context ignored, Intent intent) {
                    signal(Intent.ACTION_TIME_CHANGED.equals(intent.getAction()) ? CLOCK_ADJUSTED : REFRESH);
                }
            };
            if (Build.VERSION.SDK_INT >= 33) {
                // Bluetooth can be sent by a separate privileged system process. Only re-read
                // public status on receipt; never trust a broadcast's payload.
                context.registerReceiver(token, filter, Context.RECEIVER_EXPORTED);
            } else {
                context.registerReceiver(token, filter);
            }
            receiver = token;
        }

        boolean registered() {
            return receiver != null || observer != null || devices != null || clipListener != null ||
                    cameraListener != null || inputListener != null || networkListener != null;
        }

        /** Releases every registered token even if Android rejects one unregister call. */
        void close() {
            release(() -> {
                if (receiver != null) {
                    context.unregisterReceiver(receiver);
                }
            });
            release(() -> {
                if (observer != null) {
                    context.getContentResolver().unregisterContentObserver(observer);
                }
            });
            release(() -> {
                if (devices != null) {
                    audio.unregisterAudioDeviceCallback(devices);
                }
            });
            release(() -> {
                if (cameraListener != null) {
                    cameras.unregisterAvailabilityCallback(cameraListener);
                }
            });
            release(() -> {
                if (inputListener != null) {
                    input.unregisterInputDeviceListener(inputListener);
                }
            });
            release(() -> {
                if (networkListener != null) {
                    connectivity.unregisterNetworkCallback(networkListener);
                }
            });
            release(() -> {
                if (clipListener != null) {
                    clipboard.removePrimaryClipChangedListener(clipListener);
                }
            });
        }

        /** Contains Android service failures so the other tokens are still released. */
        private static void release(Runnable cleanup) {
            try {
                cleanup.run();
            } catch (RuntimeException ignored) {
                // The retired watcher will reject any callback still posted by this service.
            }
        }
    }
}
