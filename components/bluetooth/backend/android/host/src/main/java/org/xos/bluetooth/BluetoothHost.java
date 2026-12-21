package org.xos.bluetooth;

import android.Manifest;
import android.bluetooth.BluetoothAdapter;
import android.bluetooth.BluetoothDevice;
import android.bluetooth.BluetoothGatt;
import android.bluetooth.BluetoothGattCallback;
import android.bluetooth.BluetoothGattCharacteristic;
import android.bluetooth.BluetoothGattDescriptor;
import android.bluetooth.BluetoothGattService;
import android.bluetooth.BluetoothManager;
import android.bluetooth.BluetoothProfile;
import android.bluetooth.BluetoothStatusCodes;
import android.bluetooth.le.BluetoothLeScanner;
import android.bluetooth.le.ScanCallback;
import android.bluetooth.le.ScanResult;
import android.content.Context;
import android.content.pm.PackageManager;
import android.os.Build;
import android.os.Looper;
import android.os.ParcelUuid;
import android.os.SystemClock;

import java.io.ByteArrayOutputStream;
import java.io.DataOutputStream;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import java.util.UUID;

/** Uses the application's Bluetooth service and forwards results to the native client. */
final class BluetoothHost {
    private static final int STATUS = 0;
    private static final int SCAN = 1;
    private static final int CONNECT = 2;
    private static final int DISCONNECT = 3;
    private static final int SERVICES = 4;
    private static final int READ = 5;
    private static final int WRITE = 6;
    private static final int NOTIFY = 7;
    private static final int IDLE = -1;

    // The reply IDs are shared with Android's native transport.
    private static final int OK = 0;
    private static final int UNSUPPORTED = 1;
    private static final int INVALID_ARGUMENT = 2;
    private static final int NO_ADAPTER = 3;
    private static final int POWERED_OFF = 4;
    private static final int PERMISSION_DENIED = 5;
    private static final int NOT_FOUND = 6;
    private static final int BUSY = 7;
    private static final int DISCONNECTED = 8;
    private static final int TIMEOUT = 9;
    private static final int DEVICE_REJECTED = 10;
    private static final int SYSTEM_ERROR = 11;
    private static final int WRONG_THREAD = 13;

    private static final UUID CLIENT_CONFIGURATION =
        UUID.fromString("00002902-0000-1000-8000-00805f9b34fb");
    private static final long REQUEST_TIMEOUT_MS = 12_000;
    private static final long CONNECT_TIMEOUT_MS = 20_000;

    private final Context context_;
    private final long native_token_;
    private final Map<String, ScanResult> devices_ = new LinkedHashMap<>();
    private ScanCallback scan_;
    private int scan_error_;
    private BluetoothGatt peer_;
    private boolean connected_;
    private int pending_ = IDLE;
    private int completion_;
    private BluetoothGattCharacteristic attribute_;
    private byte[] value_;

    private final BluetoothGattCallback events_ = new BluetoothGattCallback() {
        @Override
        public void onConnectionStateChange(BluetoothGatt gatt, int status, int state) {
            synchronized (BluetoothHost.this) {
                if (gatt != peer_) {
                    return;
                }
                if (status != BluetoothGatt.GATT_SUCCESS || state == BluetoothProfile.STATE_DISCONNECTED) {
                    Complete(pending_, state == BluetoothProfile.STATE_DISCONNECTED && connected_
                        ? DISCONNECTED : GattError(status == BluetoothGatt.GATT_SUCCESS ? -1 : status));
                    ClosePeer();
                } else if (state == BluetoothProfile.STATE_CONNECTED && pending_ == CONNECT) {
                    try {
                        if (!gatt.discoverServices()) {
                            Complete(CONNECT, SYSTEM_ERROR);
                        }
                    } catch (SecurityException exception) {
                        Complete(CONNECT, PERMISSION_DENIED);
                    }
                }
            }
        }

        @Override
        public void onServicesDiscovered(BluetoothGatt gatt, int status) {
            synchronized (BluetoothHost.this) {
                if (gatt == peer_ && pending_ == CONNECT) {
                    connected_ = status == BluetoothGatt.GATT_SUCCESS;
                    if (connected_) {
                        LinkChanged(native_token_, true);
                    }
                    Complete(CONNECT, GattError(status));
                }
            }
        }

        @Override
        public void onCharacteristicRead(BluetoothGatt gatt, BluetoothGattCharacteristic item,
                                         byte[] value, int status) {
            ReadCompleted(gatt, item, value, status);
        }

        @Override
        @SuppressWarnings("deprecation")
        public void onCharacteristicRead(BluetoothGatt gatt, BluetoothGattCharacteristic item,
                                         int status) {
            ReadCompleted(gatt, item, item.getValue(), status);
        }

        @Override
        public void onCharacteristicWrite(BluetoothGatt gatt, BluetoothGattCharacteristic item,
                                          int status) {
            synchronized (BluetoothHost.this) {
                if (gatt == peer_ && item == attribute_) {
                    Complete(WRITE, GattError(status));
                }
            }
        }

        @Override
        public void onDescriptorWrite(BluetoothGatt gatt, BluetoothGattDescriptor descriptor,
                                      int status) {
            synchronized (BluetoothHost.this) {
                if (gatt == peer_ && descriptor.getCharacteristic() == attribute_ &&
                    descriptor.getUuid().equals(CLIENT_CONFIGURATION)) {
                    Complete(NOTIFY, GattError(status));
                }
            }
        }

        @Override
        public void onCharacteristicChanged(BluetoothGatt gatt, BluetoothGattCharacteristic item,
                                            byte[] value) {
            Receive(gatt, item, value);
        }

        @Override
        @SuppressWarnings("deprecation")
        public void onCharacteristicChanged(BluetoothGatt gatt, BluetoothGattCharacteristic item) {
            Receive(gatt, item, item.getValue());
        }
    };

    BluetoothHost(Context context, long nativeToken) {
        context_ = context;
        native_token_ = nativeToken;
    }

    /** Executes one serialized native request. Do not block Android's main looper. */
    synchronized byte[] Run(int operation, String first, String second, byte[] input, int option) {
        try {
            if (operation == STATUS) {
                return Status();
            }
            if (operation == DISCONNECT) {
                ClosePeer();
                return Reply(OK);
            }
            if (Looper.myLooper() == Looper.getMainLooper()) {
                return Reply(WRONG_THREAD);
            }
            if (operation == SCAN || operation == CONNECT) {
                BluetoothAdapter adapter = Adapter();
                if (adapter == null) {
                    return Reply(NO_ADAPTER);
                }
                if (!HasConnectPermission() || (operation == SCAN && !HasScanPermission())) {
                    return Reply(PERMISSION_DENIED);
                }
                if (!adapter.isEnabled()) {
                    return Reply(POWERED_OFF);
                }
                return operation == SCAN ? Scan(adapter, option) : Connect(first);
            }
            if (!connected_ || peer_ == null) {
                return Reply(DISCONNECTED);
            }
            if (operation == SERVICES) {
                return DescribeServices();
            }
            BluetoothGattService service = peer_.getService(UUID.fromString(first));
            BluetoothGattCharacteristic item = service == null ? null
                : service.getCharacteristic(UUID.fromString(second));
            if (item == null) {
                return Reply(NOT_FOUND);
            }
            return AttributeOperation(operation, item, input, option);
        } catch (SecurityException exception) {
            return Reply(PERMISSION_DENIED);
        } catch (IllegalArgumentException exception) {
            return Reply(INVALID_ARGUMENT);
        } catch (InterruptedException exception) {
            ClosePeer();
            Thread.currentThread().interrupt();
            return Reply(SYSTEM_ERROR);
        } catch (IOException | RuntimeException exception) {
            if (pending_ != IDLE) {
                ClosePeer();
            }
            return Reply(SYSTEM_ERROR);
        }
    }

    private byte[] Status() {
        BluetoothAdapter adapter = Adapter();
        if (adapter == null) {
            return new byte[]{OK, 2, 0, 0};
        }
        if (!HasConnectPermission()) {
            return new byte[]{OK, 1, 0, 2};
        }
        int power = 0;
        switch (adapter.getState()) {
            case BluetoothAdapter.STATE_OFF: power = 1; break;
            case BluetoothAdapter.STATE_TURNING_ON: power = 2; break;
            case BluetoothAdapter.STATE_ON: power = 3; break;
            case BluetoothAdapter.STATE_TURNING_OFF: power = 4; break;
            default: break;
        }
        return new byte[]{OK, 1, (byte) power, 1};
    }

    private BluetoothAdapter Adapter() {
        if (!context_.getPackageManager().hasSystemFeature(PackageManager.FEATURE_BLUETOOTH_LE)) {
            return null;
        }
        BluetoothManager manager = context_.getSystemService(BluetoothManager.class);
        return manager == null ? null : manager.getAdapter();
    }

    private boolean HasConnectPermission() {
        return Build.VERSION.SDK_INT < 31 || Granted(Manifest.permission.BLUETOOTH_CONNECT);
    }

    private boolean HasScanPermission() {
        return Granted(Build.VERSION.SDK_INT >= 31 ? Manifest.permission.BLUETOOTH_SCAN
            : Manifest.permission.ACCESS_FINE_LOCATION);
    }

    private boolean Granted(String permission) {
        return context_.checkSelfPermission(permission) == PackageManager.PERMISSION_GRANTED;
    }

    private byte[] Scan(BluetoothAdapter adapter, int duration) throws InterruptedException, IOException {
        BluetoothLeScanner scanner = adapter.getBluetoothLeScanner();
        if (scanner == null) {
            return Reply(POWERED_OFF);
        }
        devices_.clear();
        scan_error_ = OK;
        ScanCallback callback = new ScanCallback() {
            @Override
            public void onScanResult(int type, ScanResult result) {
                synchronized (BluetoothHost.this) {
                    if (scan_ == this) {
                        devices_.put(result.getDevice().getAddress(), result);
                    }
                }
            }

            @Override
            public void onScanFailed(int error) {
                synchronized (BluetoothHost.this) {
                    if (scan_ == this) {
                        scan_error_ = error == SCAN_FAILED_ALREADY_STARTED ? BUSY : SYSTEM_ERROR;
                        BluetoothHost.this.notifyAll();
                    }
                }
            }
        };
        scan_ = callback;
        try {
            scanner.startScan(callback);
            long deadline = SystemClock.elapsedRealtime() + duration;
            while (scan_error_ == OK && adapter.isEnabled()) {
                long remaining = deadline - SystemClock.elapsedRealtime();
                if (remaining <= 0) {
                    break;
                }
                wait(Math.min(remaining, 200));
            }
        } finally {
            scan_ = null;
            scanner.stopScan(callback);
        }
        if (scan_error_ != OK || !adapter.isEnabled()) {
            devices_.clear();
            return Reply(scan_error_ == OK ? POWERED_OFF : scan_error_);
        }
        ByteArrayOutputStream buffer = new ByteArrayOutputStream();
        DataOutputStream output = new DataOutputStream(buffer);
        output.writeByte(OK);
        output.writeInt(devices_.size());
        for (Map.Entry<String, ScanResult> entry : devices_.entrySet()) {
            ScanResult result = entry.getValue();
            Text(output, entry.getKey());
            android.bluetooth.le.ScanRecord record = result.getScanRecord();
            Text(output, record == null ? null : record.getDeviceName());
            output.writeInt(result.getRssi());
            List<ParcelUuid> uuids = record == null ? null : record.getServiceUuids();
            output.writeInt(uuids == null ? 0 : uuids.size());
            if (uuids != null) {
                for (ParcelUuid uuid : uuids) {
                    Text(output, uuid.toString());
                }
            }
        }
        return buffer.toByteArray();
    }

    private byte[] Connect(String deviceId) throws InterruptedException {
        if (peer_ != null) {
            return Reply(connected_ && peer_.getDevice().getAddress().equals(deviceId) ? OK : BUSY);
        }
        ScanResult device = devices_.get(deviceId);
        if (device == null) {
            return Reply(NOT_FOUND);
        }
        pending_ = CONNECT;
        try {
            peer_ = device.getDevice().connectGatt(context_, false, events_, BluetoothDevice.TRANSPORT_LE);
            if (peer_ == null) {
                pending_ = IDLE;
                return Reply(SYSTEM_ERROR);
            }
            int result = Await(CONNECT_TIMEOUT_MS);
            if (result != OK) {
                ClosePeer();
            }
            return Reply(result);
        } catch (RuntimeException | InterruptedException exception) {
            ClosePeer();
            throw exception;
        }
    }

    private byte[] DescribeServices() throws IOException {
        ByteArrayOutputStream buffer = new ByteArrayOutputStream();
        DataOutputStream output = new DataOutputStream(buffer);
        output.writeByte(OK);
        List<BluetoothGattService> services = peer_.getServices();
        output.writeInt(services.size());
        for (BluetoothGattService service : services) {
            Text(output, service.getUuid().toString());
            List<BluetoothGattCharacteristic> items = service.getCharacteristics();
            output.writeInt(items.size());
            for (BluetoothGattCharacteristic item : items) {
                Text(output, item.getUuid().toString());
                output.writeInt(item.getProperties());
            }
        }
        return buffer.toByteArray();
    }

    private byte[] AttributeOperation(int operation, BluetoothGattCharacteristic item,
                                      byte[] input, int option) throws IOException, InterruptedException {
        int properties = item.getProperties();
        int writeProperty = option == 0 ? BluetoothGattCharacteristic.PROPERTY_WRITE
            : BluetoothGattCharacteristic.PROPERTY_WRITE_NO_RESPONSE;
        BluetoothGattDescriptor descriptor = item.getDescriptor(CLIENT_CONFIGURATION);
        if ((operation == READ && (properties & BluetoothGattCharacteristic.PROPERTY_READ) == 0) ||
            (operation == WRITE && (properties & writeProperty) == 0) ||
            (operation == NOTIFY && descriptor == null)) {
            return Reply(UNSUPPORTED);
        }
        value_ = null;
        attribute_ = item;
        pending_ = operation;
        try {
            boolean queued;
            if (operation == READ) {
                queued = peer_.readCharacteristic(item);
            } else if (operation == WRITE) {
                int mode = option == 0 ? BluetoothGattCharacteristic.WRITE_TYPE_DEFAULT
                    : BluetoothGattCharacteristic.WRITE_TYPE_NO_RESPONSE;
                queued = Write(item, input, mode);
            } else if (operation == NOTIFY) {
                queued = SetNotifications(item, descriptor, option != 0);
            } else {
                queued = false;
            }
            if (!queued) {
                return Reply(DEVICE_REJECTED);
            }
            int error = Await(REQUEST_TIMEOUT_MS);
            if (error != OK) {
                // Reset after an indeterminate operation so its callback cannot satisfy a retry.
                if (error == TIMEOUT || operation == NOTIFY) {
                    ClosePeer();
                }
                return Reply(error);
            }
            if (operation != READ) {
                return Reply(OK);
            }
            byte[] value = value_ == null ? new byte[0] : value_;
            ByteArrayOutputStream buffer = new ByteArrayOutputStream(value.length + 5);
            DataOutputStream output = new DataOutputStream(buffer);
            output.writeByte(OK);
            output.writeInt(value.length);
            output.write(value);
            return buffer.toByteArray();
        } finally {
            pending_ = IDLE;
            attribute_ = null;
            value_ = null;
        }
    }

    @SuppressWarnings("deprecation")
    private boolean Write(BluetoothGattCharacteristic item, byte[] data, int mode) {
        if (Build.VERSION.SDK_INT >= 33) {
            return peer_.writeCharacteristic(item, data, mode) == BluetoothStatusCodes.SUCCESS;
        }
        item.setWriteType(mode);
        return item.setValue(data) && peer_.writeCharacteristic(item);
    }

    @SuppressWarnings("deprecation")
    private boolean SetNotifications(BluetoothGattCharacteristic item, BluetoothGattDescriptor descriptor,
                                     boolean enabled) {
        if (!peer_.setCharacteristicNotification(item, enabled)) {
            return false;
        }
        boolean notify = (item.getProperties() & BluetoothGattCharacteristic.PROPERTY_NOTIFY) != 0;
        byte[] configuration = !enabled ? BluetoothGattDescriptor.DISABLE_NOTIFICATION_VALUE
            : (notify ? BluetoothGattDescriptor.ENABLE_NOTIFICATION_VALUE
                      : BluetoothGattDescriptor.ENABLE_INDICATION_VALUE);
        boolean written = Build.VERSION.SDK_INT >= 33
            ? peer_.writeDescriptor(descriptor, configuration) == BluetoothStatusCodes.SUCCESS
            : descriptor.setValue(configuration) && peer_.writeDescriptor(descriptor);
        if (!written) {
            peer_.setCharacteristicNotification(item, !enabled);
        }
        return written;
    }

    private synchronized void ReadCompleted(BluetoothGatt gatt, BluetoothGattCharacteristic item,
                                            byte[] value, int status) {
        if (gatt == peer_ && pending_ == READ && item == attribute_) {
            value_ = value == null ? null : value.clone();
            Complete(READ, GattError(status));
        }
    }

    private synchronized void Receive(BluetoothGatt gatt, BluetoothGattCharacteristic item, byte[] value) {
        if (gatt == peer_ && connected_ && value != null) {
            NotifyValue(native_token_, item.getService().getUuid().toString(),
                item.getUuid().toString(), value);
        }
    }

    private int Await(long timeout) throws InterruptedException {
        long deadline = SystemClock.elapsedRealtime() + timeout;
        while (pending_ != IDLE) {
            long remaining = deadline - SystemClock.elapsedRealtime();
            if (remaining <= 0) {
                pending_ = IDLE;
                return TIMEOUT;
            }
            wait(remaining);
        }
        return completion_;
    }

    private void Complete(int operation, int error) {
        if (pending_ == operation && operation != IDLE) {
            completion_ = error;
            pending_ = IDLE;
            notifyAll();
        }
    }

    private void ClosePeer() {
        BluetoothGatt peer = peer_;
        peer_ = null;
        connected_ = false;
        Complete(pending_, DISCONNECTED);
        LinkChanged(native_token_, false);
        if (peer != null) {
            try {
                peer.disconnect();
            } catch (RuntimeException exception) {
                // Closing still releases Android's registration if permission has been revoked.
            }
            try {
                peer.close();
            } catch (RuntimeException exception) {
                // Dropping the reference still prevents callbacks from reaching a replacement link.
            }
        }
    }

    private static int GattError(int status) {
        if (status == BluetoothGatt.GATT_SUCCESS) {
            return OK;
        }
        if (status == -1) {
            return DISCONNECTED;
        }
        if (status == BluetoothGatt.GATT_INSUFFICIENT_AUTHENTICATION ||
            status == BluetoothGatt.GATT_INSUFFICIENT_ENCRYPTION) {
            return PERMISSION_DENIED;
        }
        if (status == BluetoothGatt.GATT_INVALID_ATTRIBUTE_LENGTH) {
            return INVALID_ARGUMENT;
        }
        if (status == BluetoothGatt.GATT_REQUEST_NOT_SUPPORTED) {
            return UNSUPPORTED;
        }
        return DEVICE_REJECTED;
    }

    private static byte[] Reply(int status) {
        return new byte[]{(byte) status};
    }

    private static void Text(DataOutputStream output, String text) throws IOException {
        byte[] bytes = text == null ? new byte[0] : text.getBytes(StandardCharsets.UTF_8);
        output.writeInt(bytes.length);
        output.write(bytes);
    }

    private static native void LinkChanged(long token, boolean connected);
    private static native void NotifyValue(long token, String service, String characteristic, byte[] value);
}
