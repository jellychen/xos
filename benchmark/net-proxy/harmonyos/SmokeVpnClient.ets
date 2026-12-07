import { Want } from '@kit.AbilityKit';
import { socket, vpnExtension } from '@kit.NetworkKit';

/** Start the VPN extension using the system-managed permission and lifecycle. */
export function StartVpnSmoke(bundleName: string): Promise<void> {
  const want: Want = {
    bundleName: bundleName,
    abilityName: 'SmokeVpnExtension',
  };
  return vpnExtension.startVpnExtensionAbility(want);
}

/** Send the fixture after the extension logs that its route is ready. */
export async function VerifyVpnSmokeUdp(): Promise<void> {
  const udp = socket.constructUDPSocketInstance();
  let timeout = -1;
  try {
    await udp.bind({ address: '198.51.100.29', family: 1, port: 0 });
    const response = new Promise<void>((resolve, reject) => {
      timeout = setTimeout(() => reject(new Error('VPN UDP reply timed out')), 4000);
      udp.on('message', (info: socket.SocketMessageInfo) => {
        const expected: number[] = [120, 111, 115, 45, 112, 105, 110, 103];
        const actual = new Uint8Array(info.message);
        if (info.remoteInfo.address === '198.51.100.30' && info.remoteInfo.port === 5051 &&
            actual.length === expected.length && expected.every((byte, index) => actual[index] === byte)) {
          resolve();
        }
      });
    });
    await udp.send({
      data: 'xos-ping',
      address: { address: '198.51.100.30', family: 1, port: 5051 },
    });
    await response;
  } finally {
    clearTimeout(timeout);
    udp.off('message');
    await udp.close();
  }
}
