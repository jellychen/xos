package com.nxr.platform;

import android.app.Activity;
import android.app.Application;
import android.content.ActivityNotFoundException;
import android.content.ClipData;
import android.content.ContentProvider;
import android.content.ContentValues;
import android.content.Context;
import android.content.Intent;
import android.database.Cursor;
import android.database.MatrixCursor;
import android.net.Uri;
import android.os.Bundle;
import android.os.ParcelFileDescriptor;
import android.provider.OpenableColumns;
import android.webkit.MimeTypeMap;

import java.io.File;
import java.io.FileNotFoundException;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.util.List;
import java.util.Locale;
import java.util.concurrent.atomic.AtomicInteger;

/** Shares a single app-private document with Android's ACTION_VIEW handler. */
public final class PlatformFileOpenProvider extends ContentProvider {
    // Foreground services can have high process importance without any visible activity.
    private static final AtomicInteger startedActivities = new AtomicInteger();

    private static String authority(Context context) {
        return context.getPackageName() + ".nxr-platform-files";
    }

    /** Probes the installed bridge or submits a read-only document handoff to the system. */
    static int open(Context context, byte[] path, String packageName, boolean chooser) {
        if (context.getPackageManager().resolveContentProvider(authority(context), 0) == null) {
            return 3;
        }
        if (startedActivities.get() == 0) {
            return 1;
        }
        if (path == null) {
            return 0;
        }
        try {
            File file = new File(new String(path, StandardCharsets.UTF_8)).getCanonicalFile();
            if (!file.isFile()) {
                return 1;
            }
            Uri uri = null;
            for (String name : new String[]{"files", "cache"}) {
                String prefix = root(context, name).getCanonicalPath() + File.separator;
                if (file.getPath().startsWith(prefix)) {
                    uri = new Uri.Builder().scheme("content").authority(authority(context))
                        .appendPath(name).appendPath(file.getPath().substring(prefix.length())).build();
                    break;
                }
            }
            if (uri == null) {
                return 2;
            }
            Intent view = new Intent(Intent.ACTION_VIEW).setDataAndType(uri, mimeType(file));
            view.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION);
            view.setClipData(ClipData.newRawUri("Document", uri));
            if (!packageName.isEmpty()) {
                view.setPackage(packageName);
            }
            // Let startActivity resolve the handler, including packages hidden from app queries.
            Intent request = chooser ? Intent.createChooser(view, null) : view;
            context.startActivity(request.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK));
            return 0;
        } catch (ActivityNotFoundException | IOException error) {
            return 1;
        } catch (SecurityException error) {
            return 2;
        }
    }

    /** Limits content URIs to directories privately owned by this application. */
    private static File root(Context context, String name) {
        switch (name) {
            case "files": return context.getFilesDir();
            case "cache": return context.getCacheDir();
            default: throw new IllegalArgumentException("Unknown document root");
        }
    }

    /** Revalidates the canonical file against its root at every provider entry point. */
    private File resolve(Uri uri) throws FileNotFoundException {
        List<String> segments = uri.getPathSegments();
        if (segments.size() != 2 || !authority(getContext()).equals(uri.getAuthority())) {
            throw new FileNotFoundException("Invalid document URI");
        }
        try {
            File directory = root(getContext(), segments.get(0)).getCanonicalFile();
            File file = new File(directory, segments.get(1)).getCanonicalFile();
            if (file.isFile() && file.getPath().startsWith(directory.getPath() + File.separator)) {
                return file;
            }
        } catch (IOException | IllegalArgumentException error) {
            throw new FileNotFoundException("Invalid document URI");
        }
        throw new FileNotFoundException("The document is unavailable");
    }

    private static String mimeType(File file) {
        String name = file.getName();
        int dot = name.lastIndexOf('.');
        String type = dot < 0 ? null : MimeTypeMap.getSingleton()
            .getMimeTypeFromExtension(name.substring(dot + 1).toLowerCase(Locale.ROOT));
        return type == null ? "application/octet-stream" : type;
    }

    @Override public boolean onCreate() {
        Context context = getContext().getApplicationContext();
        if (context instanceof Application) {
            // Providers are initialized before the first activity starts. Keep the count usable
            // from JNI worker threads and across paused but visible multi-window activities.
            ((Application) context).registerActivityLifecycleCallbacks(
                new Application.ActivityLifecycleCallbacks() {
                    @Override public void onActivityStarted(Activity activity) {
                        startedActivities.incrementAndGet();
                    }

                    @Override public void onActivityStopped(Activity activity) {
                        startedActivities.decrementAndGet();
                    }

                    @Override public void onActivityCreated(Activity activity, Bundle state) {}
                    @Override public void onActivityResumed(Activity activity) {}
                    @Override public void onActivityPaused(Activity activity) {}
                    @Override public void onActivitySaveInstanceState(Activity activity, Bundle state) {}
                    @Override public void onActivityDestroyed(Activity activity) {}
                });
        }
        return true;
    }

    @Override public ParcelFileDescriptor openFile(Uri uri, String mode) throws FileNotFoundException {
        if (!"r".equals(mode)) {
            throw new FileNotFoundException("Documents are shared as read-only");
        }
        return ParcelFileDescriptor.open(resolve(uri), ParcelFileDescriptor.MODE_READ_ONLY);
    }

    @Override public String getType(Uri uri) {
        try {
            return mimeType(resolve(uri));
        } catch (FileNotFoundException error) {
            return null;
        }
    }

    @Override public Cursor query(Uri uri, String[] projection, String selection,
                                  String[] selectionArgs, String sortOrder) {
        String[] fields = projection == null
            ? new String[]{OpenableColumns.DISPLAY_NAME, OpenableColumns.SIZE} : projection;
        try {
            File file = resolve(uri);
            MatrixCursor result = new MatrixCursor(fields, 1);
            MatrixCursor.RowBuilder row = result.newRow();
            for (String field : fields) {
                if (OpenableColumns.DISPLAY_NAME.equals(field)) {
                    row.add(file.getName());
                } else if (OpenableColumns.SIZE.equals(field)) {
                    row.add(file.length());
                } else {
                    row.add(null);
                }
            }
            return result;
        } catch (FileNotFoundException error) {
            return new MatrixCursor(fields, 0);
        }
    }

    @Override public Uri insert(Uri uri, ContentValues values) {
        throw new UnsupportedOperationException("Read-only documents");
    }

    @Override public int delete(Uri uri, String selection, String[] selectionArgs) {
        throw new UnsupportedOperationException("Read-only documents");
    }

    @Override public int update(Uri uri, ContentValues values, String selection, String[] selectionArgs) {
        throw new UnsupportedOperationException("Read-only documents");
    }
}
