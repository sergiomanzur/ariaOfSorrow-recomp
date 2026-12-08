package com.antigravity.ariarecomp;

import android.app.Activity;
import android.content.ActivityNotFoundException;
import android.content.Intent;
import android.database.Cursor;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.provider.OpenableColumns;
import android.util.Log;
import android.view.View;
import android.view.WindowInsets;
import android.view.WindowInsetsController;
import android.view.WindowManager;

import org.libsdl.app.SDLActivity;

import java.io.File;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.util.Locale;

public class AriaActivity extends SDLActivity {
    private static final String TAG = "AriaRecomp";
    private static final int REQUEST_CODE_PICK_ROM = 0x4152; // "AR"
    private static final long MAX_ROM_IMPORT_BYTES = 32L * 1024L * 1024L; // 32 MiB ceiling (max GBA cart size)

    // Keep state constants synchronized with src/platform/rom_picker.cpp
    public static final int ROM_PICKER_IDLE        = 0;
    public static final int ROM_PICKER_PICKING     = 1;
    public static final int ROM_PICKER_IMPORTING   = 2;
    public static final int ROM_PICKER_SELECTED    = 3;
    public static final int ROM_PICKER_CANCELLED   = 4;
    public static final int ROM_PICKER_ERROR       = 5;
    public static final int ROM_PICKER_UNAVAILABLE = 6;

    private final Object mRomPickerLock = new Object();
    private int mRomPickerState = ROM_PICKER_IDLE;
    private String mRomStagingPath = "";
    private String mRomPickedPath = "";
    private String mRomPickedDisplayName = "";
    private String mRomPickerError = "";

    @Override
    protected String[] getLibraries() {
        return new String[] {
            "SDL2",
            "main"
        };
    }

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        // Keep screen on during gameplay and use true edge-to-edge immersive fullscreen.
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        applyImmersiveFullscreen();
    }

    @Override
    protected void onResume() {
        super.onResume();
        applyImmersiveFullscreen();
    }

    @Override
    public void onWindowFocusChanged(boolean hasFocus) {
        super.onWindowFocusChanged(hasFocus);
        if (hasFocus) {
            applyImmersiveFullscreen();
        }
    }

    @SuppressWarnings("deprecation")
    private void applyImmersiveFullscreen() {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.P) {
            WindowManager.LayoutParams lp = getWindow().getAttributes();
            lp.layoutInDisplayCutoutMode =
                    WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES;
            getWindow().setAttributes(lp);
        }
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            getWindow().setDecorFitsSystemWindows(false);
            WindowInsetsController controller = getWindow().getInsetsController();
            if (controller != null) {
                controller.hide(WindowInsets.Type.statusBars() | WindowInsets.Type.navigationBars());
                controller.setSystemBarsBehavior(
                        WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE);
            }
        } else {
            View decor = getWindow().getDecorView();
            if (decor != null) {
                decor.setSystemUiVisibility(
                        View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY
                        | View.SYSTEM_UI_FLAG_FULLSCREEN
                        | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION
                        | View.SYSTEM_UI_FLAG_LAYOUT_STABLE
                        | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION
                        | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN);
            }
        }
    }

    @Override
    protected void onDestroy() {
        // Wake up any native thread waiting on a blocking picker before
        // SDLActivity.onDestroy() joins SDLThread (prevents ANR/deadlock).
        synchronized (mRomPickerLock) {
            if (mRomPickerState == ROM_PICKER_PICKING || mRomPickerState == ROM_PICKER_IMPORTING) {
                mRomPickerState = ROM_PICKER_CANCELLED;
                mRomPickerError = "";
                mRomPickerLock.notifyAll();
            }
        }
        super.onDestroy();
    }

    /**
     * Launches Android's Storage Access Framework document picker without blocking
     * SDLThread, so SDL2 can cleanly pause/backup and restore its EGL context
     * across Activity transitions.
     */
    public boolean startRomPickerAsync(final String stagingPath) {
        final String resolvedStaging = (stagingPath != null && !stagingPath.isEmpty())
                ? stagingPath
                : new File(getFilesDir(), "rom_import.tmp").getAbsolutePath();

        synchronized (mRomPickerLock) {
            if (mRomPickerState == ROM_PICKER_PICKING || mRomPickerState == ROM_PICKER_IMPORTING) {
                return true;
            }
            mRomStagingPath = resolvedStaging;
            mRomPickedPath = "";
            mRomPickedDisplayName = "";
            mRomPickerError = "";
            mRomPickerState = ROM_PICKER_PICKING;
        }

        runOnUiThread(new Runnable() {
            @Override
            public void run() {
                launchDocumentPickerOnUiThread();
            }
        });
        return true;
    }

    /**
     * Blocking fallback used only when no SDL window/event loop is running.
     */
    public int pickRomFileBlocking(final String stagingPath) {
        if (!startRomPickerAsync(stagingPath)) {
            return ROM_PICKER_UNAVAILABLE;
        }
        synchronized (mRomPickerLock) {
            while (mRomPickerState == ROM_PICKER_PICKING || mRomPickerState == ROM_PICKER_IMPORTING) {
                try {
                    mRomPickerLock.wait();
                } catch (InterruptedException e) {
                    Thread.currentThread().interrupt();
                    mRomPickerState = ROM_PICKER_CANCELLED;
                    break;
                }
            }
            return mRomPickerState;
        }
    }

    public int getRomPickerState() {
        synchronized (mRomPickerLock) {
            return mRomPickerState;
        }
    }

    public String getRomPickerResultPath() {
        synchronized (mRomPickerLock) {
            return mRomPickedPath != null ? mRomPickedPath : "";
        }
    }

    public String getRomPickerDisplayName() {
        synchronized (mRomPickerLock) {
            return mRomPickedDisplayName != null ? mRomPickedDisplayName : "";
        }
    }

    public String getRomPickerError() {
        synchronized (mRomPickerLock) {
            return mRomPickerError != null ? mRomPickerError : "";
        }
    }

    public void resetRomPickerState() {
        synchronized (mRomPickerLock) {
            if (mRomPickerState != ROM_PICKER_PICKING && mRomPickerState != ROM_PICKER_IMPORTING) {
                mRomPickerState = ROM_PICKER_IDLE;
                mRomPickedPath = "";
                mRomPickedDisplayName = "";
                mRomPickerError = "";
            }
        }
    }

    @SuppressWarnings("deprecation")
    private void launchDocumentPickerOnUiThread() {
        // Use "*/*" because Android has no standard registered MIME type for .gba ROMs;
        // narrowing the MIME type greys out .gba files on many Android OEMs.
        Intent openDoc = new Intent(Intent.ACTION_OPEN_DOCUMENT);
        openDoc.addCategory(Intent.CATEGORY_OPENABLE);
        openDoc.setType("*/*");
        openDoc.putExtra(Intent.EXTRA_ALLOW_MULTIPLE, false);

        try {
            startActivityForResult(openDoc, REQUEST_CODE_PICK_ROM);
            return;
        } catch (ActivityNotFoundException e) {
            Log.w(TAG, "ACTION_OPEN_DOCUMENT unavailable, trying ACTION_GET_CONTENT", e);
        } catch (Exception e) {
            Log.e(TAG, "Failed to launch ACTION_OPEN_DOCUMENT", e);
        }

        Intent getContent = new Intent(Intent.ACTION_GET_CONTENT);
        getContent.addCategory(Intent.CATEGORY_OPENABLE);
        getContent.setType("*/*");
        try {
            startActivityForResult(getContent, REQUEST_CODE_PICK_ROM);
        } catch (Exception e) {
            Log.e(TAG, "No Android document picker available", e);
            synchronized (mRomPickerLock) {
                mRomPickerError = "No system file picker app is installed on this Android device.";
                mRomPickerState = ROM_PICKER_UNAVAILABLE;
                mRomPickerLock.notifyAll();
            }
        }
    }

    @Override
    @SuppressWarnings("deprecation")
    protected void onActivityResult(int requestCode, int resultCode, Intent data) {
        if (requestCode == REQUEST_CODE_PICK_ROM) {
            if (resultCode != Activity.RESULT_OK || data == null || data.getData() == null) {
                synchronized (mRomPickerLock) {
                    mRomPickedPath = "";
                    mRomPickedDisplayName = "";
                    mRomPickerError = "";
                    mRomPickerState = ROM_PICKER_CANCELLED;
                    mRomPickerLock.notifyAll();
                }
                return;
            }

            final Uri uri = data.getData();
            final String destPath;
            synchronized (mRomPickerLock) {
                destPath = mRomStagingPath;
                mRomPickerState = ROM_PICKER_IMPORTING;
            }

            Thread importThread = new Thread(new Runnable() {
                @Override
                public void run() {
                    importUriToStagingFile(uri, destPath);
                }
            }, "AriaRomImport");
            importThread.start();
            return;
        }
        super.onActivityResult(requestCode, resultCode, data);
    }

    private void importUriToStagingFile(final Uri uri, final String destPath) {
        String displayName = "";
        long reportedSize = -1L;

        Cursor cursor = null;
        try {
            cursor = getContentResolver().query(
                    uri,
                    new String[] { OpenableColumns.DISPLAY_NAME, OpenableColumns.SIZE },
                    null, null, null);
            if (cursor != null && cursor.moveToFirst()) {
                int nameIdx = cursor.getColumnIndex(OpenableColumns.DISPLAY_NAME);
                if (nameIdx >= 0 && !cursor.isNull(nameIdx)) {
                    displayName = cursor.getString(nameIdx);
                }
                int sizeIdx = cursor.getColumnIndex(OpenableColumns.SIZE);
                if (sizeIdx >= 0 && !cursor.isNull(sizeIdx)) {
                    reportedSize = cursor.getLong(sizeIdx);
                }
            }
        } catch (Exception e) {
            Log.w(TAG, "Unable to query display name/size for picked URI", e);
        } finally {
            if (cursor != null) {
                cursor.close();
            }
        }

        if (displayName == null || displayName.isEmpty()) {
            String lastSeg = uri.getLastPathSegment();
            displayName = (lastSeg != null) ? lastSeg : "selected_file";
        }

        if (reportedSize > MAX_ROM_IMPORT_BYTES) {
            double mb = reportedSize / (1024.0 * 1024.0);
            finishRomImportError(String.format(
                    Locale.US,
                    "Selected file '%s' is too large (%.1f MB). Castlevania: Aria of Sorrow (USA) is an 8 MB .gba ROM.",
                    displayName, mb));
            return;
        }

        File outFile = new File(destPath);
        File parent = outFile.getParentFile();
        if (parent != null && !parent.exists()) {
            parent.mkdirs();
        }

        InputStream in = null;
        FileOutputStream out = null;
        try {
            in = getContentResolver().openInputStream(uri);
            if (in == null) {
                finishRomImportError("Could not open the selected file for reading.");
                return;
            }
            out = new FileOutputStream(outFile, false);
            byte[] buffer = new byte[65536];
            long totalRead = 0L;
            int n;
            while ((n = in.read(buffer)) != -1) {
                totalRead += n;
                if (totalRead > MAX_ROM_IMPORT_BYTES) {
                    out.close();
                    out = null;
                    outFile.delete();
                    finishRomImportError(String.format(
                            Locale.US,
                            "Selected file '%s' exceeds 32 MB. Please select an uncompressed 8 MB .gba ROM.",
                            displayName));
                    return;
                }
                out.write(buffer, 0, n);
            }
            out.getFD().sync();
            out.close();
            out = null;
            in.close();
            in = null;

            if (totalRead == 0L) {
                outFile.delete();
                finishRomImportError("Selected file '" + displayName + "' is empty (0 bytes).");
                return;
            }

            synchronized (mRomPickerLock) {
                mRomPickedPath = outFile.getAbsolutePath();
                mRomPickedDisplayName = displayName;
                mRomPickerError = "";
                mRomPickerState = ROM_PICKER_SELECTED;
                mRomPickerLock.notifyAll();
            }
        } catch (Exception e) {
            Log.e(TAG, "Failed importing ROM from URI", e);
            try {
                if (out != null) out.close();
            } catch (Exception ignored) {
            }
            try {
                if (in != null) in.close();
            } catch (Exception ignored) {
            }
            outFile.delete();
            String msg = e.getMessage();
            finishRomImportError("Failed to read '" + displayName + "'"
                    + (msg != null && !msg.isEmpty() ? (": " + msg) : "."));
        }
    }

    private void finishRomImportError(final String message) {
        synchronized (mRomPickerLock) {
            mRomPickedPath = "";
            mRomPickerError = message != null ? message : "Unknown ROM import error.";
            mRomPickerState = ROM_PICKER_ERROR;
            mRomPickerLock.notifyAll();
        }
    }
}
