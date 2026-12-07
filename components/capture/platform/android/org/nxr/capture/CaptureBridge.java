package org.nxr.capture;

import android.Manifest;
import android.content.Context;
import android.content.pm.PackageManager;
import android.graphics.ImageFormat;
import android.graphics.PixelFormat;
import android.hardware.camera2.CameraCaptureSession;
import android.hardware.camera2.CameraDevice;
import android.hardware.camera2.CameraManager;
import android.hardware.camera2.CameraCharacteristics;
import android.hardware.camera2.CaptureRequest;
import android.hardware.camera2.params.StreamConfigurationMap;
import android.hardware.display.DisplayManager;
import android.hardware.display.VirtualDisplay;
import android.media.AudioFormat;
import android.media.AudioRecord;
import android.media.Image;
import android.media.ImageReader;
import android.media.MediaRecorder;
import android.media.projection.MediaProjection;
import android.os.Build;
import android.os.Handler;
import android.os.HandlerThread;
import android.os.Looper;
import android.util.DisplayMetrics;
import android.util.Size;
import android.view.Display;
import android.view.WindowManager;

import java.nio.ByteBuffer;
import java.util.Collections;
import java.util.concurrent.ConcurrentHashMap;
import java.util.concurrent.atomic.AtomicReference;

/** Host bridge for Android 5+. The host owns permission prompts and its projection service. */
public final class CaptureBridge {
    private static final int OK = 0;
    private static final int UNSUPPORTED = 1;
    private static final int INVALID = 2;
    private static final int DENIED = 3;
    private static final int UNAVAILABLE = 4;
    private static final int FAILED = 5;
    private static final int SCREEN = 0;
    private static final int WINDOW = 1;
    private static final int CAMERA = 2;
    private static final int MIC = 3;

    static { System.loadLibrary("capture"); }

    private static CaptureBridge singleton;
    private final Context context;
    private final ConcurrentHashMap<Long, Input> inputs = new ConcurrentHashMap<>();
    private final AtomicReference<Grant> pendingProjection = new AtomicReference<>();

    private CaptureBridge(Context context) { this.context = context.getApplicationContext(); }

    public static synchronized CaptureBridge install(Context context) {
        if (singleton == null) {
            CaptureBridge candidate = new CaptureBridge(context);
            if (!nativeInstall(candidate)) throw new IllegalStateException("Could not install capture bridge");
            singleton = candidate;
        }
        return singleton;
    }

    /** Transfers one authorized projection to Capture. Android 14+ projections are single use. */
    public void offerProjection(MediaProjection projection, boolean selectedSingleApp) {
        offerProjection(projection, selectedSingleApp, null);
    }

    void offerProjection(MediaProjection projection, boolean selectedSingleApp, Runnable onFinished) {
        if (projection == null) throw new IllegalArgumentException("Missing authorized projection");
        Grant previous = pendingProjection.getAndSet(new Grant(projection, selectedSingleApp, onFinished));
        if (previous != null && previous.projection != projection) previous.finish();
    }

    /** Remove the grant only if it remains unclaimed. An active capture retains ownership. */
    boolean removeOfferedProjection(MediaProjection projection) {
        Grant offered = pendingProjection.get();
        while (offered != null && offered.projection == projection) {
            if (pendingProjection.compareAndSet(offered, null)) return true;
            offered = pendingProjection.get();
        }
        return false;
    }

    // Called on the native capture worker; keep these method names when using R8.
    private int start(int kind, String id, int fps, long token) {
        if (Looper.myLooper() == Looper.getMainLooper()) return INVALID;
        Input input = null;
        try {
            if (kind == CAMERA || kind == MIC) {
                String permission = kind == CAMERA ? Manifest.permission.CAMERA : Manifest.permission.RECORD_AUDIO;
                if (context.getPackageManager().checkPermission(permission, context.getPackageName())
                        != PackageManager.PERMISSION_GRANTED) return DENIED;
            }
            switch (kind) {
                case SCREEN:
                case WINDOW:
                    if (!id.isEmpty()) return INVALID;
                    if (kind == WINDOW && Build.VERSION.SDK_INT < 34) return UNSUPPORTED;
                    Grant grant = pendingProjection.getAndSet(null);
                    if (grant == null) return DENIED;
                    if (grant.singleApp != (kind == WINDOW)) {
                        grant.finish();
                        return INVALID;
                    }
                    input = new ProjectionInput(token, grant);
                    break;
                case CAMERA:
                    CameraManager manager = (CameraManager) context.getSystemService(Context.CAMERA_SERVICE);
                    if (manager == null) return UNSUPPORTED;
                    String[] ids = manager.getCameraIdList();
                    if (ids.length == 0) return UNAVAILABLE;
                    input = new CameraInput(token, manager, id.isEmpty() ? ids[0] : id);
                    break;
                case MIC:
                    if (!id.isEmpty()) return INVALID;
                    input = new AudioInput(token);
                    break;
                default:
                    return INVALID;
            }
            inputs.put(token, input);
            input.start();
            return OK;
        } catch (SecurityException exception) {
            stop(token);
            return DENIED;
        } catch (IllegalArgumentException exception) {
            stop(token);
            return INVALID;
        } catch (UnsupportedOperationException exception) {
            stop(token);
            return UNSUPPORTED;
        } catch (Exception exception) {
            stop(token);
            return FAILED;
        }
    }

    private void stop(long token) {
        Input input = inputs.remove(token);
        if (input != null) input.close();
    }

    private interface Input {
        void start() throws Exception;
        void close();
    }

    private static final class Grant {
        final MediaProjection projection;
        final boolean singleApp;
        final Runnable onFinished;
        Grant(MediaProjection projection, boolean singleApp, Runnable onFinished) {
            this.projection = projection;
            this.singleApp = singleApp;
            this.onFinished = onFinished;
        }

        void finish() {
            projection.stop();
            if (onFinished != null) onFinished.run();
        }
    }

    private final class ProjectionInput implements Input {
        private final long token;
        private final Grant grant;
        private final HandlerThread thread = new HandlerThread("NXR Projection");
        private Handler handler;
        private volatile ImageReader reader;
        private VirtualDisplay display;
        private DisplayManager displayManager;
        private int density;
        private volatile boolean closed;
        private final DisplayManager.DisplayListener legacyDisplayListener = new DisplayManager.DisplayListener() {
            @Override public void onDisplayAdded(int id) {}
            @Override public void onDisplayRemoved(int id) {
                if (id == Display.DEFAULT_DISPLAY && !closed) nativeFailure(token, UNAVAILABLE);
            }
            @Override public void onDisplayChanged(int id) {
                if (id != Display.DEFAULT_DISPLAY || closed) return;
                Display target = displayManager.getDisplay(id);
                if (target == null) return;
                DisplayMetrics metrics = new DisplayMetrics();
                target.getRealMetrics(metrics);
                resize(metrics.widthPixels, metrics.heightPixels, metrics.densityDpi);
            }
        };
        private final MediaProjection.Callback callback = new MediaProjection.Callback() {
            @Override public void onStop() {
                if (!closed) nativeFailure(token, UNAVAILABLE);
            }
            // Invoked by Android 14 and above after single-app selection or rotation.
            @Override public void onCapturedContentResize(int width, int height) {
                resize(width, height, density);
            }
        };

        ProjectionInput(long token, Grant grant) {
            this.token = token;
            this.grant = grant;
        }

        private synchronized void resize(int width, int height, int dpi) {
            if (closed || display == null || width < 1 || height < 1 || dpi < 1) return;
            if (reader.getWidth() == width && reader.getHeight() == height && density == dpi) return;
            ImageReader next = null;
            try {
                next = createReader(width, height);
                display.resize(width, height, dpi);
                display.setSurface(next.getSurface());
            } catch (RuntimeException exception) {
                if (next != null) next.close();
                nativeFailure(token, FAILED);
                return;
            }
            ImageReader previous = reader;
            reader = next;
            density = dpi;
            previous.close();
        }

        private ImageReader createReader(int width, int height) {
            ImageReader result = ImageReader.newInstance(width, height, PixelFormat.RGBA_8888, 2);
            result.setOnImageAvailableListener(source -> {
                // A callback posted before a resize can still refer to the retired reader.
                if (closed || source != reader) return;
                try (Image image = source.acquireLatestImage()) {
                    if (image == null) return;
                    Image.Plane plane = image.getPlanes()[0];
                    if (plane.getPixelStride() == 4) nativeRgba(token, image.getWidth(), image.getHeight(),
                            plane.getBuffer().slice(), plane.getRowStride());
                } catch (RuntimeException exception) {
                    if (!closed && source == reader) nativeFailure(token, FAILED);
                }
            }, handler);
            return result;
        }

        @Override public void start() {
            thread.start();
            handler = new Handler(thread.getLooper());
            DisplayMetrics metrics = new DisplayMetrics();
            WindowManager windowManager = (WindowManager) context.getSystemService(Context.WINDOW_SERVICE);
            windowManager.getDefaultDisplay().getRealMetrics(metrics);
            density = metrics.densityDpi;
            reader = createReader(metrics.widthPixels, metrics.heightPixels);
            // Serialize setup with resize callbacks and ensure they can see the display.
            synchronized (this) {
                VirtualDisplay.Callback displayCallback = null;
                if (Build.VERSION.SDK_INT == 21) {
                    // Android 5.0 indexes MediaProjection callbacks by integer instead of by callback key.
                    displayCallback = new VirtualDisplay.Callback() {
                        @Override public void onStopped() {
                            if (closed) return;
                            nativeFailure(token, UNAVAILABLE);
                            if (grant.onFinished != null) grant.onFinished.run();
                        }
                    };
                } else {
                    grant.projection.registerCallback(callback, handler);
                }
                display = grant.projection.createVirtualDisplay("NXR Capture", metrics.widthPixels, metrics.heightPixels,
                        density, DisplayManager.VIRTUAL_DISPLAY_FLAG_AUTO_MIRROR, reader.getSurface(), displayCallback, handler);
                if (display == null) throw new IllegalStateException("Could not create projection display");
                if (Build.VERSION.SDK_INT < 34) {
                    displayManager = (DisplayManager) context.getSystemService(Context.DISPLAY_SERVICE);
                    if (displayManager != null) displayManager.registerDisplayListener(legacyDisplayListener, handler);
                }
            }
        }

        @Override public void close() {
            closed = true;
            Runnable release = () -> {
                if (displayManager != null) displayManager.unregisterDisplayListener(legacyDisplayListener);
                if (display != null) display.release();
                if (reader != null) reader.close();
                grant.finish();
                thread.quitSafely();
            };
            if (handler == null || !handler.post(release)) release.run();
        }
    }

    private static final class CameraInput implements Input {
        private final long token;
        private final CameraManager manager;
        private final String id;
        private final HandlerThread thread = new HandlerThread("NXR Camera");
        private Handler handler;
        private ImageReader reader;
        private CameraDevice camera;
        private CameraCaptureSession session;
        private volatile boolean closed;

        CameraInput(long token, CameraManager manager, String id) {
            this.token = token;
            this.manager = manager;
            this.id = id;
        }

        @Override public void start() throws Exception {
            StreamConfigurationMap formats = manager.getCameraCharacteristics(id)
                    .get(CameraCharacteristics.SCALER_STREAM_CONFIGURATION_MAP);
            Size[] sizes = formats == null ? null : formats.getOutputSizes(ImageFormat.YUV_420_888);
            if (sizes == null || sizes.length == 0) throw new IllegalStateException("No camera preview format");
            Size size = sizes[0];
            for (Size candidate : sizes) {
                if (Math.abs(candidate.getWidth() - 1280) + Math.abs(candidate.getHeight() - 720)
                        < Math.abs(size.getWidth() - 1280) + Math.abs(size.getHeight() - 720)) size = candidate;
            }
            thread.start();
            handler = new Handler(thread.getLooper());
            reader = ImageReader.newInstance(size.getWidth(), size.getHeight(), ImageFormat.YUV_420_888, 2);
            reader.setOnImageAvailableListener(source -> {
                if (closed) return;
                try (Image image = source.acquireLatestImage()) {
                    if (image == null) return;
                    Image.Plane[] planes = image.getPlanes();
                    nativeYuv(token, image.getWidth(), image.getHeight(), planes[0].getBuffer().slice(),
                            planes[0].getRowStride(), planes[1].getBuffer().slice(), planes[1].getRowStride(),
                            planes[1].getPixelStride(), planes[2].getBuffer().slice(), planes[2].getRowStride(),
                            planes[2].getPixelStride());
                } catch (RuntimeException exception) {
                    if (!closed) nativeFailure(token, FAILED);
                }
            }, handler);
            manager.openCamera(id, new CameraDevice.StateCallback() {
                @Override public void onOpened(CameraDevice opened) {
                    // The main handler outlives the private preview thread so a late open can
                    // always return its CameraDevice even if native capture has been destroyed.
                    if (closed || !handler.post(() -> configure(opened))) opened.close();
                }
                @Override public void onDisconnected(CameraDevice disconnected) {
                    disconnected.close();
                    if (!closed) nativeFailure(token, UNAVAILABLE);
                }
                @Override public void onError(CameraDevice failed, int error) {
                    failed.close();
                    if (!closed) nativeFailure(token, error == ERROR_CAMERA_DISABLED ? DENIED : UNAVAILABLE);
                }
            }, new Handler(Looper.getMainLooper()));
        }

        private void configure(CameraDevice opened) {
            if (closed) { opened.close(); return; }
            camera = opened;
            try {
                opened.createCaptureSession(Collections.singletonList(reader.getSurface()),
                        new CameraCaptureSession.StateCallback() {
                            @Override public void onConfigured(CameraCaptureSession configured) {
                                if (closed) { configured.close(); return; }
                                session = configured;
                                try {
                                    CaptureRequest.Builder request = opened.createCaptureRequest(CameraDevice.TEMPLATE_PREVIEW);
                                    request.addTarget(reader.getSurface());
                                    configured.setRepeatingRequest(request.build(), null, handler);
                                } catch (SecurityException exception) {
                                    nativeFailure(token, DENIED);
                                } catch (Exception exception) {
                                    nativeFailure(token, FAILED);
                                }
                            }
                            @Override public void onConfigureFailed(CameraCaptureSession configured) {
                                configured.close();
                                if (!closed) nativeFailure(token, UNAVAILABLE);
                            }
                        }, handler);
            } catch (SecurityException exception) {
                if (!closed) nativeFailure(token, DENIED);
            } catch (Exception exception) {
                if (!closed) nativeFailure(token, FAILED);
            }
        }

        @Override public void close() {
            closed = true;
            Runnable release = () -> {
                if (session != null) session.close();
                if (camera != null) camera.close();
                if (reader != null) reader.close();
                thread.quitSafely();
            };
            if (handler == null || !handler.post(release)) release.run();
        }
    }

    private static final class AudioInput implements Input {
        private final long token;
        private final Object recorderLock = new Object();
        private AudioRecord recorder;
        private Thread thread;
        private volatile boolean closed;

        AudioInput(long token) { this.token = token; }

        private static AudioRecord openRecorder() {
            boolean haveFormat = false;
            for (int rate : new int[]{48000, 44100, 16000}) {
                int buffer = AudioRecord.getMinBufferSize(rate, AudioFormat.CHANNEL_IN_MONO, AudioFormat.ENCODING_PCM_16BIT);
                if (buffer < 1) continue;
                haveFormat = true;
                AudioRecord candidate;
                try {
                    candidate = new AudioRecord(MediaRecorder.AudioSource.MIC, rate, AudioFormat.CHANNEL_IN_MONO,
                            AudioFormat.ENCODING_PCM_16BIT, Math.max(buffer, rate / 25 * Short.BYTES));
                } catch (IllegalArgumentException exception) {
                    // The active route can reject a rate supported by the device as a whole.
                    continue;
                }
                if (candidate.getState() == AudioRecord.STATE_INITIALIZED) return candidate;
                candidate.release();
            }
            if (haveFormat) throw new IllegalStateException("Microphone could not initialize");
            throw new UnsupportedOperationException("AudioRecord has no supported mono PCM format");
        }

        @Override public void start() {
            recorder = openRecorder();
            recorder.startRecording();
            if (recorder.getRecordingState() != AudioRecord.RECORDSTATE_RECORDING) {
                throw new IllegalStateException("Microphone did not start recording");
            }
            AudioRecord active = recorder;
            int rate = active.getSampleRate();
            thread = new Thread(() -> {
                try {
                    short[] samples = new short[rate / 50];
                    float[] floats = new float[samples.length];
                    while (!closed) {
                        int count = active.read(samples, 0, samples.length);
                        if (count < 0) {
                            if (!closed) nativeFailure(token, UNAVAILABLE);
                            break;
                        }
                        for (int i = 0; i < count; ++i) floats[i] = samples[i] / 32768.0f;
                        if (count > 0) nativeAudio(token, rate, floats, count);
                    }
                } catch (RuntimeException exception) {
                    if (!closed) nativeFailure(token, UNAVAILABLE);
                } finally {
                    synchronized (recorderLock) {
                        active.release();
                        recorder = null;
                    }
                }
            }, "NXR Microphone");
            thread.start();
        }

        @Override public void close() {
            closed = true;
            synchronized (recorderLock) {
                if (recorder == null) return;
                try {
                    if (recorder.getRecordingState() == AudioRecord.RECORDSTATE_RECORDING) recorder.stop();
                } catch (IllegalStateException ignored) {
                    // The route can shut down before the release request reaches AudioRecord.
                }
                if (thread == null || thread.getState() == Thread.State.NEW) {
                    recorder.release();
                    recorder = null;
                    return;
                }
            }
            try { thread.join(1000); } catch (InterruptedException ignored) { Thread.currentThread().interrupt(); }
        }
    }

    private static native boolean nativeInstall(CaptureBridge bridge);
    private static native void nativeFailure(long token, int status);
    private static native void nativeRgba(long token, int width, int height, ByteBuffer pixels, int stride);
    private static native void nativeYuv(long token, int width, int height, ByteBuffer y, int yStride,
            ByteBuffer u, int uStride, int uStep, ByteBuffer v, int vStride, int vStep);
    private static native void nativeAudio(long token, int rate, float[] data, int count);
}
