/**
 * @file bluetooth.ets
 * @brief Supplies native Bluetooth notifications and system confirmation dialogs to Platform.
 */

import { access } from '@kit.ConnectivityKit';
import { BusinessError } from '@kit.BasicServicesKit';

export type BluetoothPowerHandler = (enabled: boolean) => void;
export type BindBluetooth = (handler?: BluetoothPowerHandler | null, state?: number) => boolean;
export type ReportBluetoothState = (state: number) => boolean;

/**
 * @brief Keeps one Bluetooth observer alive for the owning Stage ability's lifetime.
 * @details Call SetForeground from the ability lifecycle and Close when the ability is destroyed.
 */
export class PlatformBluetoothHost {
  private bind_: BindBluetooth;
  private report_: ReportBluetoothState;
  private listening_: boolean = false;
  private foreground_: boolean = false;
  private closed_: boolean = false;
  private onState_: (state: access.BluetoothState) => void = (state: access.BluetoothState): void => {
    if (!this.closed_) {
      this.report_(state);
    }
  };

  /**
   * @brief Attaches to a Node-API module exposing the two native Bluetooth callbacks.
   * @param bind Native callback for configuring the current ability endpoint.
   * @param report Native callback for delivering system state changes.
   */
  constructor(bind: BindBluetooth, report: ReportBluetoothState) {
    this.bind_ = bind;
    this.report_ = report;
    this.SetForeground(false);
  }

  /**
   * @brief Enables system confirmation requests only while the ability is in the foreground.
   * @param foreground Whether the app is visible and can display the system confirmation.
   */
  SetForeground(foreground: boolean): void {
    if (this.closed_) {
      return;
    }
    this.foreground_ = foreground;
    if (!canIUse('SystemCapability.Communication.Bluetooth.Core')) {
      this.bind_(null, -801);
      return;
    }
    try {
      if (!this.listening_) {
        access.on('stateChange', this.onState_);
        this.listening_ = true;
      }
      const handler: BluetoothPowerHandler | null = foreground ?
        (enabled: boolean): void => this.RequestPower(enabled) : null;
      this.bind_(handler, access.getState());
    } catch (error) {
      this.bind_(null, this.ErrorState((error as BusinessError).code));
    }
  }

  /**
   * @brief Stops publishing events and removes the native binding.
   */
  Close(): void {
    if (this.closed_) {
      return;
    }
    this.closed_ = true;
    try {
      if (this.listening_) {
        access.off('stateChange', this.onState_);
      }
    } finally {
      this.bind_(undefined);
    }
  }

  /**
   * @brief Requests the switch change after validating the previously queued ability is active.
   * @param enabled The requested Bluetooth switch value.
   */
  private RequestPower(enabled: boolean): void {
    if (this.closed_ || !this.foreground_) {
      return;
    }
    try {
      const state = access.getState();
      if (enabled && (state === access.BluetoothState.STATE_OFF ||
                      state === access.BluetoothState.STATE_BLE_ON)) {
        access.enableBluetooth();
      } else if (!enabled && state === access.BluetoothState.STATE_ON) {
        access.disableBluetooth();
      }
    } catch (error) {
      this.report_(this.ErrorState((error as BusinessError).code));
    }
  }

  /**
   * @brief Maps a ConnectivityKit failure to the native bridge status protocol.
   * @param code Error code returned by ConnectivityKit.
   * @return A negative code representing permission, capability or a temporary error.
   */
  private ErrorState(code: number): number {
    return code === 201 || code === 801 ? -code : -1;
  }
}
