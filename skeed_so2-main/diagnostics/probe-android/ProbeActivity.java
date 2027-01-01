package dev.skeed.vmmprobe;

import android.app.Activity;
import android.os.Bundle;
import android.os.SystemClock;
import android.util.AtomicFile;
import android.util.Log;
import android.view.WindowManager;
import android.widget.TextView;
import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.nio.charset.StandardCharsets;

public final class ProbeActivity extends Activity {
    private static final String TAG = "VmmProbe";
    private static native String buildReport();
    private static native void touchMarkers();
    private boolean reportReady;
    private Thread sampler;

    @Override public void onCreate(Bundle state) {
        super.onCreate(state);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        TextView view = new TextView(this);
        view.setPadding(24, 48, 24, 24);
        setContentView(view);

        AtomicFile file = new AtomicFile(new File(getFilesDir(), "probe-report.txt"));
        file.delete();
        FileOutputStream stream = null;
        try {
            System.loadLibrary("probe");
            String report = buildReport();
            if (report == null) {
                throw new IOException("Unable to find libprobe.so and both markers in its PT_LOAD ranges");
            }
            stream = file.startWrite();
            stream.write(report.getBytes(StandardCharsets.UTF_8));
            file.finishWrite(stream);
            stream = null;
            reportReady = true;
            view.setText(report);
            Log.i(TAG, "Report ready in files/probe-report.txt; PID " + android.os.Process.myPid());
        } catch (IOException | UnsatisfiedLinkError error) {
            if (stream != null) {
                file.failWrite(stream);
            }
            view.setText(error.toString());
            Log.e(TAG, "Probe report failed", error);
        }
    }

    @Override protected void onResume() {
        super.onResume();
        if (!reportReady) {
            return;
        }
        sampler = new Thread(new Runnable() {
            @Override public void run() {
                final long deadline = SystemClock.elapsedRealtime() + 120_000L;
                while (!Thread.currentThread().isInterrupted() && SystemClock.elapsedRealtime() < deadline) {
                    touchMarkers();
                    try {
                        Thread.sleep(2);
                    } catch (InterruptedException stopped) {
                        break;
                    }
                }
            }
        }, "probe-marker-sampler");
        sampler.start();
    }

    @Override protected void onPause() {
        if (sampler != null) {
            sampler.interrupt();
            try {
                sampler.join();
            } catch (InterruptedException stopped) {
                Thread.currentThread().interrupt();
            }
            sampler = null;
        }
        super.onPause();
    }
}
