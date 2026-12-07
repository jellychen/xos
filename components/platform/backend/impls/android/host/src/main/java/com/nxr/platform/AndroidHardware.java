package com.nxr.platform;

import android.content.Context;
import android.hardware.camera2.CameraAccessException;
import android.hardware.camera2.CameraManager;
import android.hardware.input.InputManager;
import android.view.InputDevice;

import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.List;

/** Enumerates app-visible hardware without opening cameras or listening for input events. */
final class AndroidHardware {
    private AndroidHardware() {}

    /** Returns a status field followed by camera IDs or input ID, name and role triples. */
    static byte[][] inventory(Context context, boolean cameras) {
        List<String> fields = new ArrayList<>();
        fields.add("0");
        try {
            if (cameras) {
                CameraManager manager = (CameraManager) context.getSystemService(Context.CAMERA_SERVICE);
                if (manager == null) {
                    return error("1");
                }
                for (String id : manager.getCameraIdList()) {
                    fields.add(id);
                }
            } else {
                InputManager manager = (InputManager) context.getSystemService(Context.INPUT_SERVICE);
                if (manager == null) {
                    return error("1");
                }
                for (int id : manager.getInputDeviceIds()) {
                    InputDevice device = manager.getInputDevice(id);
                    if (device == null || device.isVirtual()) {
                        continue;
                    }
                    if (device.getKeyboardType() == InputDevice.KEYBOARD_TYPE_ALPHABETIC) {
                        append(fields, device, 0);
                    }
                    if (device.supportsSource(InputDevice.SOURCE_TOUCHPAD)) {
                        append(fields, device, 2);
                    } else if (device.supportsSource(InputDevice.SOURCE_MOUSE)) {
                        append(fields, device, 1);
                    }
                    if (device.supportsSource(InputDevice.SOURCE_GAMEPAD) ||
                            device.supportsSource(InputDevice.SOURCE_JOYSTICK)) {
                        append(fields, device, 3);
                    }
                }
            }
        } catch (SecurityException denied) {
            return error("2");
        } catch (CameraAccessException | RuntimeException unavailable) {
            return error("1");
        }
        byte[][] result = new byte[fields.size()][];
        for (int index = 0; index < fields.size(); ++index) {
            result[index] = fields.get(index).getBytes(StandardCharsets.UTF_8);
        }
        return result;
    }

    /** Appends one input role for a physical Android device. */
    private static void append(List<String> fields, InputDevice device, int kind) {
        fields.add(Integer.toString(device.getId()));
        fields.add(device.getName());
        fields.add(Integer.toString(kind));
    }

    /** Encodes a provider error in the status field. */
    private static byte[][] error(String code) {
        return new byte[][] {code.getBytes(StandardCharsets.UTF_8)};
    }
}
