import { access, ble, constant } from '@kit.ConnectivityKit';
import { BusinessError } from '@kit.BasicServicesKit';
import { AdvertisedServices, BluetoothPacket } from './BluetoothPacket';

/** Matches the native command IDs in harmony-request.h. */
enum Command {
  STATUS, SCAN, CONNECT, DISCONNECT, SERVICES, READ, WRITE, NOTIFY, RELEASE
}

/** Matches the public native Bluetooth error values. */
enum ErrorCode {
  NONE, UNSUPPORTED, INVALID_ARGUMENT, NO_ADAPTER, POWERED_OFF, PERMISSION_DENIED,
  NOT_FOUND, BUSY, DISCONNECTED, TIMEOUT, DEVICE_REJECTED, SYSTEM_ERROR
}

/** Carries a deliberate transport failure instead of a ConnectivityKit exception. */
class HostError extends Error {
  readonly code_: ErrorCode;

  constructor(code: ErrorCode) {
    super('Bluetooth host error');
    this.code_ = code;
  }
}

/** Methods attached to the application's native addon by ExportHarmonyBluetooth. */
export interface BluetoothNative {
  installBluetoothHost(callback: (id: number, session: number, command: number, first: string,
    second: string, value: ArrayBuffer, option: number) => void): number;
  finishBluetoothRequest(id: number, error: number, payload: ArrayBuffer): void;
  reportBluetoothLink(session: number, connected: boolean): void;
  reportBluetoothValue(session: number, service: string, characteristic: string, value: ArrayBuffer): void;
}

/** Converts system Bluetooth failures to actionable public errors. */
function PlatformError(code: number, command: Command): ErrorCode {
  switch (code) {
    case 201: return ErrorCode.PERMISSION_DENIED;
    case 401: return ErrorCode.INVALID_ARGUMENT;
    case 801: return ErrorCode.UNSUPPORTED;
    case 2900003: return ErrorCode.POWERED_OFF;
    case 2900011: return ErrorCode.BUSY;
    case 2901003: return ErrorCode.DISCONNECTED;
    // This code also covers service problems outside GATT operations.
    case 2900099:
      return command === Command.READ || command === Command.WRITE || command === Command.NOTIFY
        ? ErrorCode.DEVICE_REJECTED : ErrorCode.SYSTEM_ERROR;
    default: return ErrorCode.SYSTEM_ERROR;
  }
}

/** Translates an adapter state into the three fields of the native adapter snapshot. */
function AdapterState(): ArrayBuffer {
  let power = 0;
  switch (access.getState()) {
    case access.BluetoothState.STATE_OFF: power = 1; break;
    case access.BluetoothState.STATE_TURNING_ON:
    case access.BluetoothState.STATE_BLE_TURNING_ON: power = 2; break;
    case access.BluetoothState.STATE_ON:
    case access.BluetoothState.STATE_BLE_ON: power = 3; break;
    case access.BluetoothState.STATE_TURNING_OFF:
    case access.BluetoothState.STATE_BLE_TURNING_OFF: power = 4; break;
    default: break;
  }
  return new Uint8Array([power === 3 ? 1 : 0, power, 0]).buffer;
}

/** Limits the time ArkTS holds a pending request while the native caller is still waiting. */
async function WithTimeout<T>(operation: Promise<T>, timeout: number): Promise<T> {
  let timer = -1;
  const deadline = new Promise<T>((resolve, reject) => {
    timer = setTimeout(() => reject(new HostError(ErrorCode.TIMEOUT)), timeout);
  });
  try {
    return await Promise.race([operation, deadline]);
  } finally {
    clearTimeout(timer);
  }
}

/** Holds the latest signal and accumulated advertising data for one nearby device. */
class ScanDevice {
  name_: string = '';
  rssi_: number;
  readonly services_: Set<string> = new Set<string>();

  constructor(rssi: number) {
    this.rssi_ = rssi;
  }

  Update(report: ble.ScanResult): void {
    this.rssi_ = report.rssi;
    if (report.deviceName) {
      this.name_ = report.deviceName;
    }
    AdvertisedServices(report.data).forEach((uuid: string) => this.services_.add(uuid));
  }
}

/** Owns one native client's GATT device and latest discovery results. */
class BluetoothSession {
  private readonly native_: BluetoothNative;
  private readonly id_: number;
  private devices_: Map<string, ScanDevice> = new Map<string, ScanDevice>();
  private peer_: ble.GattClientDevice | undefined;
  private device_id_: string = '';
  private services_: ble.GattService[] = [];
  private ready_: boolean = false;
  private cancel_scan_: (() => void) | undefined;
  private finish_connect_: ((connected: boolean) => void) | undefined;
  private state_listener_: ((change: ble.BLEConnectionChangeState) => void) | undefined;
  private value_listener_: ((change: ble.BLECharacteristic) => void) | undefined;
  private subscriptions_: Map<string, boolean> = new Map<string, boolean>();

  constructor(native: BluetoothNative, id: number) {
    this.native_ = native;
    this.id_ = id;
  }

  /** Executes a single request sent in order by a native Client. */
  async Run(command: Command, first: string, second: string,
    value: ArrayBuffer, option: number): Promise<ArrayBuffer> {
    switch (command) {
      case Command.STATUS: return AdapterState();
      case Command.SCAN: return await this.Scan(option);
      case Command.CONNECT: await this.Connect(first); break;
      case Command.DISCONNECT: this.ClosePeer(); break;
      case Command.SERVICES: return this.Services();
      case Command.READ: return await this.Read(first, second);
      case Command.WRITE: await this.Write(first, second, value, option !== 0); break;
      case Command.NOTIFY: await this.SetNotifications(first, second, option !== 0); break;
      default: throw new HostError(ErrorCode.INVALID_ARGUMENT);
    }
    return new ArrayBuffer(0);
  }

  /** Releases this session after client destruction or a native timeout. */
  Release(): void {
    if (this.cancel_scan_) {
      this.cancel_scan_();
    }
    this.ClosePeer();
    this.devices_.clear();
  }

  private async Scan(duration: number): Promise<ArrayBuffer> {
    const found = new Map<string, ScanDevice>();
    const observe = (reports: ble.ScanResult[]): void => {
      for (const report of reports) {
        if (!report.deviceId) {
          continue;
        }
        let device = found.get(report.deviceId);
        if (!device) {
          device = new ScanDevice(report.rssi);
          found.set(report.deviceId, device);
        }
        device.Update(report);
      }
    };
    let scanning = false;
    let timer = -1;
    ble.on('BLEDeviceFind', observe);
    try {
      ble.startBLEScan([]);
      scanning = true;
      await new Promise<void>((resolve) => {
        this.cancel_scan_ = resolve;
        timer = setTimeout(resolve, duration);
      });
    } finally {
      this.cancel_scan_ = undefined;
      clearTimeout(timer);
      try {
        if (scanning) {
          ble.stopBLEScan();
        }
      } finally {
        ble.off('BLEDeviceFind', observe);
      }
    }
    this.devices_ = found;
    const packet = new BluetoothPacket();
    packet.Int(found.size);
    found.forEach((device: ScanDevice, id: string) => {
      packet.Text(id);
      packet.Text(device.name_);
      packet.Int(device.rssi_);
      packet.Int(device.services_.size);
      device.services_.forEach((uuid: string) => packet.Text(uuid));
    });
    return packet.Finish();
  }

  private async Connect(device: string): Promise<void> {
    if (this.peer_) {
      if (this.ready_ && this.device_id_ === device) {
        return;
      }
      throw new HostError(ErrorCode.BUSY);
    }
    if (!this.devices_.has(device)) {
      throw new HostError(ErrorCode.NOT_FOUND);
    }
    const peer = ble.createGattClientDevice(device);
    this.peer_ = peer;
    this.device_id_ = device;
    this.state_listener_ = (change: ble.BLEConnectionChangeState): void => {
      if (this.peer_ !== peer) {
        return;
      }
      if (change.state === constant.ProfileConnectionState.STATE_CONNECTED) {
        if (this.finish_connect_) {
          this.finish_connect_(true);
        }
      } else if (change.state === constant.ProfileConnectionState.STATE_DISCONNECTED) {
        this.ClosePeer();
      }
    };
    this.value_listener_ = (change: ble.BLECharacteristic): void => {
      const service = change.serviceUuid.toLowerCase();
      const characteristic = change.characteristicUuid.toLowerCase();
      if (this.ready_ && this.peer_ === peer && this.subscriptions_.has(service + ':' + characteristic)) {
        this.native_.reportBluetoothValue(this.id_, service, characteristic, change.characteristicValue);
      }
    };
    try {
      peer.on('BLEConnectionStateChange', this.state_listener_);
      peer.on('BLECharacteristicChange', this.value_listener_);
      let connected = false;
      try {
        connected = await WithTimeout(new Promise<boolean>((resolve) => {
          this.finish_connect_ = resolve;
          peer.connect();
        }), 12000);
      } finally {
        this.finish_connect_ = undefined;
      }
      if (!connected || this.peer_ !== peer) {
        throw new HostError(ErrorCode.DISCONNECTED);
      }
      const services = await WithTimeout(peer.getServices(), 9000);
      if (this.peer_ !== peer) {
        throw new HostError(ErrorCode.DISCONNECTED);
      }
      this.services_ = services;
      this.ready_ = true;
      this.native_.reportBluetoothLink(this.id_, true);
    } catch (error) {
      if (this.peer_ === peer) {
        this.ClosePeer();
      }
      throw error;
    }
  }

  private ClosePeer(): void {
    const peer = this.peer_;
    const stateListener = this.state_listener_;
    const valueListener = this.value_listener_;
    this.peer_ = undefined;
    this.state_listener_ = undefined;
    this.value_listener_ = undefined;
    this.ready_ = false;
    this.services_ = [];
    this.subscriptions_.clear();
    if (this.finish_connect_) {
      this.finish_connect_(false);
      this.finish_connect_ = undefined;
    }
    if (peer) {
      this.native_.reportBluetoothLink(this.id_, false);
      // Teardown remains idempotent if the controller has already disconnected or permission changed.
      try { if (stateListener) { peer.off('BLEConnectionStateChange', stateListener); } } catch (error) {}
      try { if (valueListener) { peer.off('BLECharacteristicChange', valueListener); } } catch (error) {}
      try { peer.disconnect(); } catch (error) {}
      try { peer.close(); } catch (error) {}
    }
  }

  private ReadyPeer(): ble.GattClientDevice {
    const peer = this.peer_;
    if (!peer || !this.ready_) {
      throw new HostError(ErrorCode.DISCONNECTED);
    }
    return peer;
  }

  private Characteristic(service: string, characteristic: string): ble.BLECharacteristic {
    for (const entry of this.services_) {
      if (entry.serviceUuid.toLowerCase() === service) {
        for (const item of entry.characteristics) {
          if (item.characteristicUuid.toLowerCase() === characteristic) {
            return item;
          }
        }
      }
    }
    throw new HostError(ErrorCode.NOT_FOUND);
  }

  private Services(): ArrayBuffer {
    this.ReadyPeer();
    const packet = new BluetoothPacket();
    packet.Int(this.services_.length);
    for (const service of this.services_) {
      packet.Text(service.serviceUuid.toLowerCase());
      packet.Int(service.characteristics.length);
      for (const characteristic of service.characteristics) {
        packet.Text(characteristic.characteristicUuid.toLowerCase());
        const props = characteristic.properties;
        let flags = 0;
        if (props) {
          if (props.read) { flags |= 0x02; }
          if (props.writeNoResponse) { flags |= 0x04; }
          if (props.write) { flags |= 0x08; }
          if (props.notify) { flags |= 0x10; }
          if (props.indicate) { flags |= 0x20; }
        }
        packet.Int(flags);
      }
    }
    return packet.Finish();
  }

  private async Read(service: string, characteristic: string): Promise<ArrayBuffer> {
    const peer = this.ReadyPeer();
    const item = this.Characteristic(service, characteristic);
    const result = await WithTimeout(peer.readCharacteristicValue(item), 9000);
    if (this.peer_ !== peer) {
      throw new HostError(ErrorCode.DISCONNECTED);
    }
    const packet = new BluetoothPacket();
    packet.Bytes(new Uint8Array(result.characteristicValue));
    return packet.Finish();
  }

  private async Write(service: string, characteristic: string,
    payload: ArrayBuffer, withoutResponse: boolean): Promise<void> {
    const peer = this.ReadyPeer();
    const item = this.Characteristic(service, characteristic);
    const value: ble.BLECharacteristic = {
      serviceUuid: item.serviceUuid,
      characteristicUuid: item.characteristicUuid,
      characteristicValue: payload,
      descriptors: item.descriptors
    };
    const type = withoutResponse ? ble.GattWriteType.WRITE_NO_RESPONSE : ble.GattWriteType.WRITE;
    await WithTimeout(peer.writeCharacteristicValue(value, type), 9000);
    if (this.peer_ !== peer) {
      throw new HostError(ErrorCode.DISCONNECTED);
    }
  }

  private async SetNotifications(service: string, characteristic: string, enabled: boolean): Promise<void> {
    const peer = this.ReadyPeer();
    const item = this.Characteristic(service, characteristic);
    const key = service + ':' + characteristic;
    if (this.subscriptions_.has(key) === enabled) {
      return;
    }
    const props = item.properties;
    const indication = enabled ? (props?.indicate === true && props?.notify !== true)
      : this.subscriptions_.get(key) === true;
    if (enabled) {
      this.subscriptions_.set(key, indication);
    }
    try {
      const request = indication ? peer.setCharacteristicChangeIndication(item, enabled)
        : peer.setCharacteristicChangeNotification(item, enabled);
      await WithTimeout(request, 9000);
      if (this.peer_ !== peer) {
        throw new HostError(ErrorCode.DISCONNECTED);
      }
      if (!enabled) {
        this.subscriptions_.delete(key);
      }
    } catch (error) {
      if (enabled) {
        this.subscriptions_.delete(key);
      }
      throw error;
    }
  }
}

/** Routes native requests and coordinates the process-wide ConnectivityKit scanner. */
class HarmonyBluetoothHost {
  private readonly native_: BluetoothNative;
  private readonly sessions_: Map<number, BluetoothSession> = new Map<number, BluetoothSession>();
  private scan_owner_: number = 0;

  constructor(native: BluetoothNative) {
    this.native_ = native;
  }

  async Dispatch(id: number, token: number, command: Command, first: string,
    second: string, value: ArrayBuffer, option: number): Promise<void> {
    let session = this.sessions_.get(token);
    if (command === Command.RELEASE) {
      if (session) {
        this.sessions_.delete(token);
        session.Release();
      }
      return;
    }
    if (command === Command.SCAN && this.scan_owner_ !== 0) {
      this.native_.finishBluetoothRequest(id, ErrorCode.BUSY, new ArrayBuffer(0));
      return;
    }
    if (!session) {
      session = new BluetoothSession(this.native_, token);
      this.sessions_.set(token, session);
    }
    if (command === Command.SCAN) {
      this.scan_owner_ = token;
    }
    try {
      const reply = await session.Run(command, first, second, value, option);
      this.native_.finishBluetoothRequest(id, ErrorCode.NONE, reply);
    } catch (error) {
      const platform = error as BusinessError | undefined;
      const code = error instanceof HostError ? error.code_ : PlatformError(platform?.code ?? 0, command);
      if (code === ErrorCode.TIMEOUT) {
        session.Release();
        this.sessions_.delete(token);
      }
      this.native_.finishBluetoothRequest(id, code, new ArrayBuffer(0));
    } finally {
      if (command === Command.SCAN) {
        this.scan_owner_ = 0;
      }
    }
  }
}

/** Installs the application dispatcher once on the ArkTS UI thread. Returns zero on success. */
export function InstallBluetoothHost(native: BluetoothNative): number {
  const host = new HarmonyBluetoothHost(native);
  return native.installBluetoothHost((id, session, command, first, second, value, option) => {
    host.Dispatch(id, session, command, first, second, value, option);
  });
}
