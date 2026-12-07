import { Want } from '@kit.AbilityKit';
import { BusinessError } from '@kit.BasicServicesKit';
import { vpnExtension, VpnExtensionAbility } from '@kit.NetworkKit';
import probe from 'libxos_net_proxy_smoke.so';

export default class SmokeVpnExtension extends VpnExtensionAbility {
  private pending_: Promise<void> | undefined;

  onCreate(want: Want): void {
    const bundleName = want.bundleName;
    if (!bundleName) {
      console.error('XOS VPN: missing test bundle name');
      return;
    }
    this.pending_ = this.Run(bundleName);
  }

  async onDestroy(): Promise<void> {
    await this.pending_;
  }

  private async Run(bundleName: string): Promise<void> {
    let connection: vpnExtension.VpnConnection | undefined;
    let created = false;
    try {
      connection = vpnExtension.createVpnConnection(this.context);
      const config: vpnExtension.VpnConfig = {
        addresses: [{ address: { address: '198.51.100.29', family: 1 }, prefixLength: 30 }],
        routes: [{
          interface: '',
          destination: { address: { address: '198.51.100.30', family: 1 }, prefixLength: 32 },
          gateway: { address: '0.0.0.0', family: 1 },
          hasGateway: false,
          isDefaultRoute: false,
        }],
        isIPv4Accepted: true,
        isBlocking: false,
        mtu: 1500,
        trustedApplications: [bundleName],
      };
      const descriptor = await connection.create(config);
      created = true;
      const exchange = probe.reflect(descriptor);
      console.info('XOS VPN READY for the UDP probe');
      await exchange;
      console.info('XOS VPN PASS packet I/O and traffic statistics');
    } catch (error) {
      const failure = error as BusinessError;
      console.error(`XOS VPN ERROR ${failure.code}: ${failure.message}`);
    } finally {
      if (created && connection) {
        try {
          await connection.destroy();
        } catch (error) {
          const failure = error as BusinessError;
          console.error(`XOS VPN CLEANUP ERROR ${failure.code}: ${failure.message}`);
        }
      }
    }
  }
}
