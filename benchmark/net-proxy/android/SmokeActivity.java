package org.xos.netproxy.smoke;

import android.app.Activity;
import android.content.Intent;
import android.net.VpnService;
import android.os.Bundle;
import android.util.Log;
import android.widget.TextView;

/** Requests real system VPN authorization before launching the isolated probe service. */
public final class SmokeActivity extends Activity {
    private static final int VPN_REQUEST = 1;
    private static final String TAG = "XosVpnSmoke";

    @Override
    public void onCreate(Bundle state) {
        super.onCreate(state);
        TextView label = new TextView(this);
        label.setText("XOS VPN packet test");
        setContentView(label);
        if (state != null) {
            return;
        }
        try {
            Intent permission = VpnService.prepare(this);
            if (permission == null) {
                StartProbe();
            } else {
                startActivityForResult(permission, VPN_REQUEST);
            }
        } catch (RuntimeException error) {
            Log.e(TAG, "AUTHORIZATION_ERROR", error);
            finish();
        }
    }

    @Override
    protected void onActivityResult(int request, int result, Intent data) {
        super.onActivityResult(request, result, data);
        if (request != VPN_REQUEST) {
            return;
        }
        if (result == RESULT_OK) {
            StartProbe();
        } else {
            Log.i(TAG, "DENIED");
            finish();
        }
    }

    private void StartProbe() {
        Log.i(TAG, "AUTHORIZED");
        try {
            startForegroundService(new Intent(this, SmokeVpnService.class));
        } catch (RuntimeException error) {
            Log.e(TAG, "SERVICE_START_ERROR", error);
        }
    }
}
