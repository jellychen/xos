package org.xos.location;

import android.Manifest;
import android.content.Context;
import android.content.pm.PackageManager;
import android.location.Location;
import android.location.LocationListener;
import android.location.LocationManager;
import android.os.Build;
import android.os.Bundle;
import android.os.HandlerThread;
import android.os.Looper;
import android.os.Process;
import android.os.SystemClock;

import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;

/** Connects the native location module to the application's Android LocationManager. */
public final class LocationBridge {
    private static volatile Context application;
    private static HandlerThread worker;

    private LocationBridge() {}

    /** Call once after loading the library containing xos_location. */
    public static synchronized void Install(Context context) {
        if (!NativeInstall()) {
            throw new IllegalStateException("Could not install the native location bridge");
        }
        application = context.getApplicationContext();
    }

    private static native boolean NativeInstall();

    /** Loaded by JNI through the app's class loader. */
    private static Class<?> RequestClass() {
        return Request.class;
    }

    /** Location switch status for native callers: unknown, disabled, or enabled. */
    private static int ServiceStatus() {
        LocationManager manager = Manager();
        if (manager == null) {
            return 0;
        }
        try {
            boolean enabled = Build.VERSION.SDK_INT >= 28 ? manager.isLocationEnabled()
                : manager.isProviderEnabled(LocationManager.GPS_PROVIDER)
                  || manager.isProviderEnabled(LocationManager.NETWORK_PROVIDER);
            return enabled ? 2 : 1;
        } catch (RuntimeException error) {
            return 0;
        }
    }

    /** Application grant status for native callers: unknown, denied, or granted. */
    private static int PermissionStatus() {
        Context context = application;
        if (context == null) {
            return 0;
        }
        return HasPermission(context, Manifest.permission.ACCESS_FINE_LOCATION)
            || HasPermission(context, Manifest.permission.ACCESS_COARSE_LOCATION) ? 2 : 1;
    }

    private static boolean HasPermission(Context context, String permission) {
        return context.checkPermission(permission, Process.myPid(), Process.myUid())
            == PackageManager.PERMISSION_GRANTED;
    }

    private static LocationManager Manager() {
        Context context = application;
        return context == null ? null
            : (LocationManager) context.getSystemService(Context.LOCATION_SERVICE);
    }

    private static synchronized Looper CallbackLooper() {
        if (worker == null) {
            worker = new HandlerThread("xos-location");
            worker.start();
        }
        return worker.getLooper();
    }

    /** Start a request whose callbacks are independent of the application's UI loop. */
    private static Request Start(long maximumAgeAtSetup, boolean highAccuracy) {
        Request request = new Request(Manager(), maximumAgeAtSetup);
        request.Start(highAccuracy);
        return request;
    }

    /** Holds one listener until the native caller cancels or consumes its result. */
    private static final class Request implements LocationListener {
        private final LocationManager manager;
        private final long oldestElapsedNanos;
        private final CountDownLatch done = new CountDownLatch(1);
        private Location result;
        private int error;
        private int activeProviders;
        private boolean closed;

        private Request(LocationManager manager, long maximumAge) {
            this.manager = manager;
            this.oldestElapsedNanos = SystemClock.elapsedRealtimeNanos()
                - TimeUnit.MILLISECONDS.toNanos(maximumAge);
        }

        private synchronized void Start(boolean highAccuracy) {
            if (manager == null) {
                Finish(3);
                return;
            }
            if (PermissionStatus() != 2) {
                Finish(1);
                return;
            }
            if (ServiceStatus() == 1) {
                Finish(2);
                return;
            }

            boolean fine = HasPermission(application, Manifest.permission.ACCESS_FINE_LOCATION);
            int denied = 0;
            // Try the preferred provider first. A failure in one provider must not discard
            // an existing subscription or prevent attempting another available provider.
            if (highAccuracy && fine) {
                denied |= Subscribe(LocationManager.GPS_PROVIDER);
            }
            if (!highAccuracy || activeProviders == 0) {
                denied |= Subscribe(LocationManager.NETWORK_PROVIDER);
            }
            if (!highAccuracy && fine) {
                denied |= Subscribe(LocationManager.GPS_PROVIDER);
            }
            if (activeProviders == 0) {
                Finish(denied != 0 ? 1 : 3);
            }
        }

        /** Returns 1 for a rejected permission check or 0 otherwise. */
        private int Subscribe(String provider) {
            try {
                if (result != null || !manager.isProviderEnabled(provider)) {
                    return 0;
                }
                Accept(manager.getLastKnownLocation(provider));
                if (result == null) {
                    manager.requestLocationUpdates(provider, 0, 0, this, CallbackLooper());
                    ++activeProviders;
                }
            } catch (SecurityException error) {
                return 1;
            } catch (RuntimeException ignored) {
                // Provider availability can change while a request is being installed.
            }
            return 0;
        }

        private void Close() {
            synchronized (this) {
                closed = true;
                if (activeProviders == 0) {
                    return;
                }
                activeProviders = 0;
            }
            // The listener can receive a concurrent event while Android removes it.
            try {
                manager.removeUpdates(this);
            } catch (RuntimeException ignored) {
                // The system can revoke permission or stop the service during cleanup.
            }
        }

        private synchronized void Finish(int code) {
            if (!closed && result == null && error == 0) {
                error = code;
                done.countDown();
            }
        }

        private synchronized void Accept(Location location) {
            if (!closed && result == null && error == 0 && location != null
                    && location.getElapsedRealtimeNanos() >= oldestElapsedNanos) {
                result = new Location(location);
                done.countDown();
            }
        }

        private double[] Await(long timeout) {
            try {
                if (!done.await(timeout, TimeUnit.MILLISECONDS)) {
                    return null;
                }
            } catch (InterruptedException error) {
                Thread.currentThread().interrupt();
                Finish(3);
                return null;
            }
            synchronized (this) {
                if (result == null) {
                    return null;
                }
                Location fix = result;
                return new double[] {
                    fix.getLatitude(), fix.getLongitude(), fix.getTime(),
                    fix.hasAltitude() ? fix.getAltitude() : Double.NaN,
                    fix.hasAccuracy() ? fix.getAccuracy() : Double.NaN,
                    Build.VERSION.SDK_INT >= 26 && fix.hasVerticalAccuracy()
                        ? fix.getVerticalAccuracyMeters() : Double.NaN,
                    fix.hasSpeed() ? fix.getSpeed() : Double.NaN,
                    fix.hasBearing() ? fix.getBearing() : Double.NaN,
                    LocationManager.GPS_PROVIDER.equals(fix.getProvider()) ? 1
                        : LocationManager.NETWORK_PROVIDER.equals(fix.getProvider()) ? 2 : 0
                };
            }
        }

        private synchronized int ErrorCode() {
            return error;
        }

        @Override public void onLocationChanged(Location location) {
            Accept(location);
        }

        @Override public void onProviderDisabled(String provider) {
            if (ServiceStatus() == 1) {
                Finish(2);
            }
        }

        @Override public void onProviderEnabled(String provider) {}
        @Override public void onStatusChanged(String provider, int status, Bundle extras) {}
    }
}
