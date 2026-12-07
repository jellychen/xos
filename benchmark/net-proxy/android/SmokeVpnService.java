package org.xos.netproxy.smoke;

import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.content.Intent;
import android.net.ConnectivityManager;
import android.net.LinkProperties;
import android.net.Network;
import android.net.NetworkCapabilities;
import android.net.ProxyInfo;
import android.net.VpnService;
import android.os.Build;
import android.os.ParcelFileDescriptor;
import android.os.SystemClock;
import android.util.Log;
import java.io.IOException;
import java.net.DatagramPacket;
import java.net.DatagramSocket;
import java.net.InetAddress;
import java.nio.charset.StandardCharsets;
import java.util.Arrays;
import java.util.Objects;
import java.util.concurrent.ExecutionException;
import java.util.concurrent.FutureTask;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.TimeoutException;

/** Configures one private route, transfers its TUN descriptor, and stops after the probe. */
public final class SmokeVpnService extends VpnService {
    private static final String TAG = "XosVpnSmoke";
    private static final String CHANNEL = "xos-vpn-test";
    private Thread worker_;

    private static native String VerifyDescriptor(int descriptor);

    @Override
    public int onStartCommand(Intent intent, int flags, int startId) {
        if (worker_ != null) {
            return START_NOT_STICKY;
        }
        NotificationManager notifications = getSystemService(NotificationManager.class);
        notifications.createNotificationChannel(
                new NotificationChannel(CHANNEL, "VPN packet test", NotificationManager.IMPORTANCE_LOW));
        startForeground(1, new Notification.Builder(this, CHANNEL)
                .setSmallIcon(android.R.drawable.stat_sys_warning)
                .setContentTitle("XOS VPN packet test").build());
        worker_ = new Thread(this::RunProbe, "xos-vpn-smoke");
        worker_.start();
        return START_NOT_STICKY;
    }

    @Override
    public void onRevoke() {
        Log.i(TAG, "REVOKED");
        stopSelf();
    }

    private void RunProbe() {
        try {
            // Resolve the JNI entry before detaching an owned descriptor.
            System.loadLibrary("xos_net_proxy_smoke");
            ConnectivityManager manager = getSystemService(ConnectivityManager.class);
            ProxyInfo previousProxy = manager.getDefaultProxy();
            Builder builder = new Builder()
                    .setSession("XOS VPN packet test")
                    .setMtu(1500)
                    .addAddress("198.51.100.29", 30)
                    .addRoute("198.51.100.30", 32)
                    .addAllowedApplication(getPackageName());
            ProxyInfo expected = null;
            if (Build.VERSION.SDK_INT >= 29) {
                expected = ProxyInfo.buildDirectProxy("127.0.0.1", 18080);
                builder.setHttpProxy(expected);
            }
            Network network;
            try (ParcelFileDescriptor tunnel = builder.establish()) {
                if (tunnel == null) {
                    Log.e(TAG, "ESTABLISH_DENIED");
                    return;
                }
                network = WaitForNetwork();
                LinkProperties link = manager.getLinkProperties(network);
                if (expected != null && (link == null || !expected.equals(link.getHttpProxy()))) {
                    throw new IOException("VPN-scoped proxy was not applied");
                }
                VerifyTraffic(tunnel, network);
            }
            stopSelf();
            if (expected != null) {
                WaitForProxyRestore(manager, network, previousProxy);
                Log.i(TAG, "PASS VPN-scoped proxy restored");
            }
            Log.i(TAG, "PASS tunnel IPv4 round-trip and traffic statistics");
        } catch (RuntimeException | IOException | LinkageError |
                android.content.pm.PackageManager.NameNotFoundException |
                InterruptedException | ExecutionException | TimeoutException error) {
            Log.e(TAG, "TUNNEL_ERROR", error);
        } finally {
            stopSelf();
        }
    }

    /** Wait for the test VPN and its scoped proxy to be removed by Android. */
    private void WaitForProxyRestore(ConnectivityManager manager, Network network,
            ProxyInfo previousProxy) throws IOException, InterruptedException {
        long deadline = SystemClock.elapsedRealtime() + 5000;
        while (SystemClock.elapsedRealtime() < deadline) {
            if (manager.getLinkProperties(network) == null &&
                    Objects.equals(previousProxy, manager.getDefaultProxy())) {
                return;
            }
            Thread.sleep(50);
        }
        throw new IOException("VPN route or proxy was not restored after stopping");
    }

    /** Wait for Android to publish the specific, newly configured VPN network. */
    private Network WaitForNetwork() throws IOException, InterruptedException {
        ConnectivityManager manager = getSystemService(ConnectivityManager.class);
        InetAddress expected = InetAddress.getByName("198.51.100.29");
        long deadline = SystemClock.elapsedRealtime() + 5000;
        while (SystemClock.elapsedRealtime() < deadline) {
            for (Network network : manager.getAllNetworks()) {
                NetworkCapabilities caps = manager.getNetworkCapabilities(network);
                LinkProperties link = manager.getLinkProperties(network);
                if (caps != null && caps.hasTransport(NetworkCapabilities.TRANSPORT_VPN) &&
                        link != null && link.getLinkAddresses().stream()
                                .anyMatch(address -> address.getAddress().equals(expected))) {
                    return network;
                }
            }
            Thread.sleep(50);
        }
        throw new IOException("Android did not publish the test VPN route");
    }

    /** Transfer ownership to the JNI worker and close the descriptor if the worker cannot start. */
    private FutureTask<String> StartReader(ParcelFileDescriptor tunnel) throws IOException {
        int descriptor = tunnel.detachFd();
        boolean started = false;
        try {
            FutureTask<String> result = new FutureTask<>(() -> {
                try {
                    return VerifyDescriptor(descriptor);
                } catch (LinkageError error) {
                    ParcelFileDescriptor.adoptFd(descriptor).close();
                    throw error;
                }
            });
            new Thread(result, "xos-vpn-reflect").start();
            started = true;
            return result;
        } finally {
            if (!started) {
                ParcelFileDescriptor.adoptFd(descriptor).close();
            }
        }
    }

    /** Bind the fixture to the VPN and keep the native reader on a separate worker. */
    private void VerifyTraffic(ParcelFileDescriptor tunnel, Network network)
            throws IOException, InterruptedException, ExecutionException, TimeoutException {
        try (DatagramSocket socket = new DatagramSocket(null)) {
            network.bindSocket(socket);
            socket.connect(InetAddress.getByName("198.51.100.30"), 5051);
            socket.setSoTimeout(4200);
            FutureTask<String> result = StartReader(tunnel);
            byte[] payload = "xos-ping".getBytes(StandardCharsets.US_ASCII);
            socket.send(new DatagramPacket(payload, payload.length));
            byte[] reply = new byte[payload.length + 1];
            DatagramPacket packet = new DatagramPacket(reply, reply.length);
            try {
                socket.receive(packet);
            } catch (IOException error) {
                String nativeError = result.get(6, TimeUnit.SECONDS);
                throw new IOException("Test UDP receive failed, native result: " + nativeError, error);
            }
            String nativeError = result.get(6, TimeUnit.SECONDS);
            if (nativeError != null) {
                throw new IOException("Native packet or traffic check failed: " + nativeError);
            }
            if (!Arrays.equals(payload, Arrays.copyOf(reply, packet.getLength()))) {
                throw new IOException("Unexpected UDP reply");
            }
        }
    }
}
