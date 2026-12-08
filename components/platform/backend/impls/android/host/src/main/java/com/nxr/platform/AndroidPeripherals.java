package com.nxr.platform;

import android.content.ClipData;
import android.content.ClipDescription;
import android.content.ClipboardManager;
import android.content.Context;
import android.content.pm.PackageManager;
import android.hardware.usb.UsbDevice;
import android.hardware.usb.UsbManager;
import android.media.AudioDeviceInfo;
import android.media.AudioManager;
import android.os.Build;

import java.nio.charset.StandardCharsets;
import java.util.Arrays;
import java.util.Collection;

/** Exposes host USB, audio device, and plain-text clipboard metadata to the JNI bridge. */
final class AndroidPeripherals {
    private static final int OK = 0, UNAVAILABLE = 1, DENIED = 2, UNSUPPORTED = 3, EMPTY = 4;
    private static final int CLIPBOARD_LIMIT = 64 * 1024;
    private static long revision;
    private static long lastTimestamp;

    private AndroidPeripherals() {}

    /** Returns the local clipboard service without reading any of its contents. */
    static ClipboardManager clipboard(Context context) {
        return (ClipboardManager) context.getSystemService(Context.CLIPBOARD_SERVICE);
    }

    /** Records a native revision and reports whether its current metadata can be read. */
    static synchronized boolean clipboardChanged(ClipboardManager manager) {
        ++revision;
        if (Build.VERSION.SDK_INT >= 26) {
            try {
                ClipDescription description = manager.getPrimaryClipDescription();
                if (description != null) {
                    lastTimestamp = description.getTimestamp();
                } else if (Build.VERSION.SDK_INT >= 29) {
                    return false;
                }
            } catch (SecurityException denied) {
                return false;
            }
        }
        return true;
    }

    /** Reports a new native revision or the current clip metadata when Android exposes it. */
    static synchronized long[] clipboardRevision(Context context) {
        ClipboardManager manager = clipboard(context);
        if (manager == null) {
            return new long[] {UNAVAILABLE};
        }
        if (Build.VERSION.SDK_INT >= 26) {
            ClipDescription description = manager.getPrimaryClipDescription();
            if (description == null && Build.VERSION.SDK_INT >= 29) {
                // A null description can also mean Android is withholding the clipboard.
                return new long[] {UNAVAILABLE};
            }
            if (description != null && description.getTimestamp() != lastTimestamp) {
                lastTimestamp = description.getTimestamp();
                ++revision;
            }
        }
        return new long[] {OK, revision};
    }

    /** Reads plain text on explicit request, without dereferencing clipboard URIs or intents. */
    static byte[] readClipboard(Context context) {
        ClipboardManager manager = clipboard(context);
        if (manager == null) {
            return new byte[] {UNAVAILABLE};
        }
        try {
            ClipDescription description = manager.getPrimaryClipDescription();
            if (description == null || !description.hasMimeType(ClipDescription.MIMETYPE_TEXT_PLAIN)) {
                return new byte[] {EMPTY};
            }
            ClipData clip = manager.getPrimaryClip();
            if (clip == null || clip.getItemCount() == 0 ||
                    !clip.getDescription().hasMimeType(ClipDescription.MIMETYPE_TEXT_PLAIN)) {
                return new byte[] {EMPTY};
            }
            CharSequence text = clip.getItemAt(0).getText();
            if (text == null) {
                return new byte[] {EMPTY};
            }
            if (text.length() > CLIPBOARD_LIMIT) {
                return new byte[] {UNAVAILABLE};
            }
            byte[] bytes = text.toString().getBytes(StandardCharsets.UTF_8);
            if (bytes.length > CLIPBOARD_LIMIT) {
                return new byte[] {UNAVAILABLE};
            }
            byte[] result = new byte[bytes.length + 1];
            System.arraycopy(bytes, 0, result, 1, bytes.length);
            return result;
        } catch (SecurityException denied) {
            return new byte[] {DENIED};
        }
    }

    /** Publishes validated UTF-8 text through the standard Android clipboard service. */
    static int writeClipboard(Context context, byte[] bytes) {
        ClipboardManager manager = clipboard(context);
        if (manager == null || bytes.length > CLIPBOARD_LIMIT) {
            return UNAVAILABLE;
        }
        try {
            manager.setPrimaryClip(ClipData.newPlainText("", new String(bytes, StandardCharsets.UTF_8)));
            return OK;
        } catch (SecurityException denied) {
            return DENIED;
        }
    }

    /** Returns address and descriptor triples for host-mode USB devices without opening them. */
    static long[] usb(Context context) {
        if (!context.getPackageManager().hasSystemFeature(PackageManager.FEATURE_USB_HOST)) {
            return new long[] {UNSUPPORTED};
        }
        UsbManager manager = (UsbManager) context.getSystemService(Context.USB_SERVICE);
        if (manager == null) {
            return new long[] {UNAVAILABLE};
        }
        Collection<UsbDevice> visible = manager.getDeviceList().values();
        long[] result = new long[1 + 3 * visible.size()];
        int offset = 1;
        for (UsbDevice device : visible) {
            result[offset++] = device.getDeviceId();
            result[offset++] = device.getVendorId();
            result[offset++] = device.getProductId();
        }
        return result;
    }

    /** Returns classified audio endpoint triples without selecting a route or recording audio. */
    static long[] audioDevices(Context context) {
        if (Build.VERSION.SDK_INT < 23) {
            return new long[] {UNSUPPORTED};
        }
        AudioManager manager = (AudioManager) context.getSystemService(Context.AUDIO_SERVICE);
        if (manager == null) {
            return new long[] {UNAVAILABLE};
        }
        AudioDeviceInfo[] visible = manager.getDevices(AudioManager.GET_DEVICES_ALL);
        long[] result = new long[1 + 3 * visible.length];
        int offset = 1;
        for (AudioDeviceInfo device : visible) {
            int type = device.getType();
            boolean headset = type == AudioDeviceInfo.TYPE_WIRED_HEADSET ||
                    type == AudioDeviceInfo.TYPE_USB_HEADSET ||
                    type == AudioDeviceInfo.TYPE_BLUETOOTH_SCO ||
                    type == AudioDeviceInfo.TYPE_BLE_HEADSET;
            boolean headphones = device.isSink() &&
                    (headset || type == AudioDeviceInfo.TYPE_WIRED_HEADPHONES);
            boolean microphone = device.isSource() &&
                    (headset || type == AudioDeviceInfo.TYPE_BUILTIN_MIC ||
                     type == AudioDeviceInfo.TYPE_USB_DEVICE);
            boolean builtInSpeaker = type == AudioDeviceInfo.TYPE_BUILTIN_SPEAKER ||
                    type == AudioDeviceInfo.TYPE_BUILTIN_SPEAKER_SAFE;
            boolean speaker = device.isSink() &&
                    (builtInSpeaker || type == AudioDeviceInfo.TYPE_BLE_SPEAKER);
            if (headphones || microphone || speaker) {
                result[offset++] = device.getId();
                result[offset++] = microphone ? 1 : speaker ? 2 : 0;
                result[offset++] = (type == AudioDeviceInfo.TYPE_BUILTIN_MIC || builtInSpeaker) ? 1 : 0;
            }
        }
        return Arrays.copyOf(result, offset);
    }
}
