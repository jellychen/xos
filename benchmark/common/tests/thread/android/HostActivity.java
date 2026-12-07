package io.xos.eventlooper;

import android.app.Activity;
import android.os.Bundle;
import android.widget.TextView;

/** Runs the native regression through the Java UI looper. */
public final class HostActivity extends Activity {
    static {
        System.loadLibrary("event_looper_android_host_tests");
    }

    private static native void startProbe();
    private static native void stopProbe();

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        TextView content = new TextView(this);
        content.setText("Common EventLooper host test");
        setContentView(content);
        startProbe();
    }

    @Override
    protected void onDestroy() {
        stopProbe();
        super.onDestroy();
    }
}
