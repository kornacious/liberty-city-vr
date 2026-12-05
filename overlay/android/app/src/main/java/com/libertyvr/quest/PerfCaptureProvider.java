package com.libertyvr.quest;

import android.content.ContentProvider;
import android.content.ContentValues;
import android.database.Cursor;
import android.database.MatrixCursor;
import android.net.Uri;
import android.os.Binder;
import android.os.ParcelFileDescriptor;
import android.os.Process;
import android.provider.OpenableColumns;
import java.io.File;
import java.io.FileNotFoundException;
import java.io.IOException;
import java.util.Arrays;

/** ADB diagnostics provider. Captures, RenderDoc files, and asset reports are
 * strictly read-only; only recorded simulation replay routes (*.sim.csv) may
 * be written into simulation-replays for matching cross-device benchmarks. */
public final class PerfCaptureProvider extends ContentProvider {
    private void enforce() {
        int caller = Binder.getCallingUid();
        if (caller != 0 && caller != 2000 && caller != Process.myUid()) {
            throw new SecurityException("Performance exports require ADB");
        }
    }

    @Override public boolean onCreate() { return true; }

    private File capture(Uri uri) throws IOException {
        if (uri.getPathSegments().size() != 2) throw new IOException("Expected diagnostics/name");
        String scope = uri.getPathSegments().get(0);
        if ("asset".equals(scope)) {
            return BenchmarkAssets.resolve(getContext().getExternalFilesDir(null), uri.getLastPathSegment());
        }
        if ("renderdoc".equals(scope)) {
            return PerfCaptureFiles.resolveRenderDoc(getContext().getExternalFilesDir(null), uri.getLastPathSegment());
        }
        if (!"capture".equals(scope) && !"replay".equals(scope)) {
            throw new IOException("Expected capture/name or replay/name");
        }
        return PerfCaptureFiles.resolve(getContext().getExternalFilesDir(null), uri.getLastPathSegment(), "replay".equals(scope));
    }

    @Override public ParcelFileDescriptor openFile(Uri uri, String mode) throws FileNotFoundException {
        enforce();
        try {
            if ("r".equals(mode)) {
                File file = capture(uri);
                if (!file.isFile()) throw new IOException("Capture not found");
                return ParcelFileDescriptor.open(file, ParcelFileDescriptor.MODE_READ_ONLY);
            }
            if (!"w".equals(mode) && !"wt".equals(mode)) {
                throw new FileNotFoundException("Unsupported mode");
            }
            if (uri == null || uri.getPathSegments().size() != 2
                    || !"replay".equals(uri.getPathSegments().get(0))
                    || !PerfCaptureFiles.validWritableReplayName(uri.getLastPathSegment())) {
                throw new FileNotFoundException("Performance exports are read-only");
            }
            File file = PerfCaptureFiles.resolve(getContext().getExternalFilesDir(null), uri.getLastPathSegment(), true);
            File parent = file.getParentFile();
            if (parent != null && !parent.exists() && !parent.mkdirs()) {
                throw new IOException("Unable to create simulation-replays directory");
            }
            return ParcelFileDescriptor.open(file,
                    ParcelFileDescriptor.MODE_WRITE_ONLY
                            | ParcelFileDescriptor.MODE_CREATE
                            | ParcelFileDescriptor.MODE_TRUNCATE);
        } catch (IOException error) {
            throw new FileNotFoundException(error.getMessage());
        }
    }

    @Override public Cursor query(Uri uri, String[] projection, String selection,
            String[] selectionArgs, String sortOrder) {
        enforce();
        if (uri.getPathSegments().size() == 1 && "assets".equals(uri.getLastPathSegment())) {
            MatrixCursor inventory = new MatrixCursor(new String[] {"path_b64", "_size", "sha256"});
            try {
                for (BenchmarkAssets.Entry entry : BenchmarkAssets.inventory(getContext().getExternalFilesDir(null)))
                    inventory.addRow(new Object[] {entry.token, entry.size, entry.sha256});
            } catch (IOException error) { throw new IllegalArgumentException("Cannot inventory benchmark assets"); }
            return inventory;
        }
        if (uri.getPathSegments().size() != 1 ||
                (!"captures".equals(uri.getLastPathSegment()) && !"replays".equals(uri.getLastPathSegment()) &&
                 !"renderdocs".equals(uri.getLastPathSegment()))) {
            throw new IllegalArgumentException("Expected captures, replays or renderdocs listing");
        }
        boolean replay = "replays".equals(uri.getLastPathSegment());
        boolean renderdoc = "renderdocs".equals(uri.getLastPathSegment());
        MatrixCursor cursor = new MatrixCursor(new String[] {OpenableColumns.DISPLAY_NAME, OpenableColumns.SIZE});
        try {
            File root = renderdoc ? PerfCaptureFiles.renderDocDirectory(getContext().getExternalFilesDir(null)) :
                    PerfCaptureFiles.directory(getContext().getExternalFilesDir(null), replay);
            String[] names = root.list();
            if (names == null) return cursor;
            Arrays.sort(names);
            for (String name : names) {
                if (renderdoc ? !PerfCaptureFiles.validRenderDocName(name) : !PerfCaptureFiles.validName(name, replay)) continue;
                File file = renderdoc ? PerfCaptureFiles.resolveRenderDoc(getContext().getExternalFilesDir(null), name) :
                        PerfCaptureFiles.resolve(getContext().getExternalFilesDir(null), name, replay);
                if (file.isFile()) cursor.addRow(new Object[] {name, file.length()});
            }
            return cursor;
        } catch (IOException error) {
            throw new IllegalArgumentException("Cannot list performance captures");
        }
    }

    @Override public String getType(Uri uri) {
        enforce();
        return uri.getPathSegments().size() == 2 && ("renderdoc".equals(uri.getPathSegments().get(0)) || "asset".equals(uri.getPathSegments().get(0))) ?
                "application/octet-stream" : "text/csv";
    }
    @Override public Uri insert(Uri uri, ContentValues values) { throw new UnsupportedOperationException("Read-only"); }
    @Override public int update(Uri uri, ContentValues values, String s, String[] a) { throw new UnsupportedOperationException("Read-only"); }
    @Override public int delete(Uri uri, String s, String[] a) { throw new UnsupportedOperationException("Read-only"); }
}
