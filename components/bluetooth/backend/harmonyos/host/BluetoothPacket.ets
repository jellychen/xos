import { util } from '@kit.ArkTS';

/** Writes the length-prefixed reply format shared with the native Bluetooth client. */
export class BluetoothPacket {
  private bytes_: number[] = [];
  private encoder_: util.TextEncoder = new util.TextEncoder();

  Int(value: number): void {
    this.bytes_.push((value >>> 24) & 255, (value >>> 16) & 255, (value >>> 8) & 255, value & 255);
  }

  Text(value: string): void {
    if (value.length === 0) {
      this.Int(0);
      return;
    }
    this.Bytes(this.encoder_.encodeInto(value));
  }

  Bytes(value: Uint8Array): void {
    this.Int(value.length);
    for (let index = 0; index < value.length; ++index) {
      this.bytes_.push(value[index]);
    }
  }

  Finish(): ArrayBuffer {
    return new Uint8Array(this.bytes_).buffer;
  }
}

/** Expands a little-endian service identifier from an advertising data structure. */
function AdvertisementUuid(bytes: Uint8Array, start: number, width: number): string {
  let value = '';
  for (let index = start + width - 1; index >= start; --index) {
    value += bytes[index].toString(16).padStart(2, '0');
  }
  if (width === 16) {
    return value.slice(0, 8) + '-' + value.slice(8, 12) + '-' + value.slice(12, 16) + '-' +
      value.slice(16, 20) + '-' + value.slice(20);
  }
  return (width === 2 ? '0000' : '') + value + '-0000-1000-8000-00805f9b34fb';
}

/** Reads UUID lists and service-data UUIDs from a possibly truncated BLE advertisement. */
export function AdvertisedServices(data: ArrayBuffer): Set<string> {
  const found = new Set<string>();
  const bytes = new Uint8Array(data);
  let offset = 0;
  while (offset < bytes.length) {
    const length = bytes[offset];
    const end = offset + length + 1;
    if (length === 0 || end > bytes.length) {
      break;
    }
    const type = bytes[offset + 1];
    let width = 0;
    let onlyFirst = false;
    switch (type) {
      case 0x16: onlyFirst = true;
      case 0x02:
      case 0x03: width = 2; break;
      case 0x20: onlyFirst = true;
      case 0x04:
      case 0x05: width = 4; break;
      case 0x21: onlyFirst = true;
      case 0x06:
      case 0x07: width = 16; break;
      default: break;
    }
    if (width > 0) {
      for (let cursor = offset + 2; cursor + width <= end; cursor += width) {
        found.add(AdvertisementUuid(bytes, cursor, width));
        if (onlyFirst) {
          break;
        }
      }
    }
    offset = end;
  }
  return found;
}
