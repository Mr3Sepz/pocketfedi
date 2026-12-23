package io.github.mr3sepz.pocketfedi;

import android.app.Activity;
import android.content.ActivityNotFoundException;
import android.content.ClipData;
import android.content.ContentResolver;
import android.content.ContentValues;
import android.content.Intent;
import android.content.SharedPreferences;
import android.content.pm.ApplicationInfo;
import android.content.res.AssetManager;
import android.graphics.Insets;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Environment;
import android.provider.MediaStore;
import android.util.Log;
import android.view.View;
import android.view.WindowInsets;

import androidx.core.content.FileProvider;

import org.json.JSONException;
import org.json.JSONObject;
import org.libsdl.app.SDLActivity;

import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.List;
import java.util.Locale;

/** Hosts the shared C++ program and does what only the system can do. */
public class MainActivity extends SDLActivity {
    private static final String TAG = "pocketfedi";

    /** False while the program itself is gone (process restarted behind an input screen). */
    static volatile boolean running;

    static native void toNative(byte[] json);

    /** Sends an event to the C++ side (see src/Platform.h). */
    static boolean send(JSONObject o) {
        try {
            toNative(o.toString().getBytes(StandardCharsets.UTF_8));
            return true;
        } catch (UnsatisfiedLinkError e) { // Android had ended the app behind an input screen
            Log.w(TAG, "native code not loaded", e);
            return false;
        }
    }

    static JSONObject obj(Object... kv) {
        JSONObject o = new JSONObject();
        try {
            for (int i = 0; i + 1 < kv.length; i += 2) o.put((String) kv[i], kv[i + 1]);
        } catch (JSONException ignored) {
        }
        return o;
    }

    @Override
    protected String[] getLibraries() {
        return new String[] {"SDL2", "main"};
    }

    @Override
    protected String[] getArguments() {
        List<String> a = new ArrayList<>();
        File base = new File(getFilesDir(), "data");
        a.add("--base");
        a.add(base.getPath());
        a.add("--size");
        a.add(String.format(Locale.ROOT, "0x0@%.4f", getResources().getDisplayMetrics().density));
        boolean debug = (getApplicationInfo().flags & ApplicationInfo.FLAG_DEBUGGABLE) != 0;
        if (debug && getIntent() != null && getIntent().hasExtra("hits")) { // automatic tests
            a.add("--hits");
            a.add(new File(getFilesDir(), "hits.txt").getPath());
        }
        return a.toArray(new String[0]);
    }

    @Override
    protected void onCreate(Bundle state) {
        extractAssets();
        super.onCreate(state);
        running = true;
        if (Build.VERSION.SDK_INT >= 30) getWindow().setDecorFitsSystemWindows(false);
        getWindow().getDecorView().setOnApplyWindowInsetsListener((v, in) -> {
            sendInsets(in);
            return v.onApplyWindowInsets(in);
        });
        handle(getIntent());
    }

    /** The system decides about rotation. SDL's request at start-up made Android 8 restart the activity. */
    @Override
    public void setOrientationBis(int w, int h, boolean resizable, String hint) {
    }

    private void sendInsets(WindowInsets in) {
        int top, bottom;
        if (Build.VERSION.SDK_INT >= 30) {
            Insets i = in.getInsets(WindowInsets.Type.systemBars() | WindowInsets.Type.displayCutout());
            top = i.top;
            bottom = Ui.bottomInset(this, in);
        } else { // the system keeps the window between the bars
            top = 0;
            bottom = 0;
        }
        send(obj("ev", "insets", "top", top, "bottom", bottom));
    }

    @Override
    protected void onResume() {
        super.onResume();
        View d = getWindow().getDecorView();
        if (d.getRootWindowInsets() != null) sendInsets(d.getRootWindowInsets());
        send(obj("ev", "resume"));
    }

    @Override
    protected void onDestroy() {
        running = false;
        destroying = true;
        super.onDestroy();
    }

    private volatile boolean destroying;

    /**
     * When Android replaces the activity (configuration change), SDL's old thread ends and calls finish().
     * That would close the new activity as well, because both share one token.
     */
    @Override
    public void finish() {
        if (destroying) return;
        super.finish();
    }

    @Override
    protected void onNewIntent(Intent i) {
        super.onNewIntent(i);
        setIntent(i);
        handle(i);
    }

    private void handle(Intent i) {
        if (i == null) return;
        String uri = i.getStringExtra("oauth");
        if (uri != null) {
            i.removeExtra("oauth");
            send(obj("ev", "oauth", "uri", uri));
        }
    }

    /** Copies fonts, certificates and demo data once per app version. */
    private void extractAssets() {
        File base = new File(getFilesDir(), "data");
        SharedPreferences p = getSharedPreferences("app", MODE_PRIVATE);
        long stamp;
        try {
            stamp = getPackageManager().getPackageInfo(getPackageName(), 0).lastUpdateTime;
        } catch (Exception e) {
            stamp = 1;
        }
        if (p.getLong("assets", 0) == stamp && new File(base, "fonts/DejaVuSans.ttf").exists()) return;
        try {
            copyDir(getAssets(), "data", base);
            p.edit().putLong("assets", stamp).apply();
        } catch (IOException e) {
            Log.e(TAG, "assets", e);
        }
    }

    private static void copyDir(AssetManager am, String from, File to) throws IOException {
        String[] list = am.list(from);
        if (list == null) return;
        to.mkdirs();
        for (String n : list) {
            String path = from + "/" + n;
            String[] sub = am.list(path);
            if (sub != null && sub.length > 0) {
                copyDir(am, path, new File(to, n));
                continue;
            }
            File tmp = new File(to, n + ".tmp");
            try (InputStream in = am.open(path); OutputStream out = new FileOutputStream(tmp)) {
                copy(in, out);
            }
            if (!tmp.renameTo(new File(to, n))) throw new IOException("rename " + n);
        }
    }

    static void copy(InputStream in, OutputStream out) throws IOException {
        byte[] b = new byte[65536];
        int n;
        while ((n = in.read(b)) > 0) out.write(b, 0, n);
    }

    /** Called by the C++ side (its own thread). */
    @SuppressWarnings("unused")
    public void fromNative(byte[] json) {
        final JSONObject m;
        try {
            m = new JSONObject(new String(json, StandardCharsets.UTF_8));
        } catch (JSONException e) {
            Log.e(TAG, "message", e);
            return;
        }
        runOnUiThread(() -> {
            try {
                run(m);
            } catch (Exception e) {
                Log.e(TAG, "action " + m.optString("do"), e);
                send(obj("ev", "toast", "text", "Das hat nicht geklappt: " + e.getMessage()));
            }
        });
    }

    private void run(JSONObject m) throws Exception {
        switch (m.optString("do")) {
            case "form":
                startActivity(new Intent(this, FormActivity.class).putExtra("spec", m.toString()));
                break;
            case "compose":
                startActivity(new Intent(this, ComposeActivity.class).putExtra("spec", m.toString()));
                break;
            case "composeSent":
                Drafts.remove(this, m.optString("key"));
                break;
            case "url":
                openUrl(this, m.optString("url"));
                break;
            case "share":
                startActivity(Intent.createChooser(new Intent(Intent.ACTION_SEND).setType("text/plain")
                        .putExtra(Intent.EXTRA_TEXT, m.optString("text")), "Teilen"));
                break;
            case "video":
                startActivity(new Intent(this, PlayerActivity.class).putExtra("url", m.optString("url"))
                        .putExtra("title", m.optString("title")).putExtra("loop", m.optBoolean("loop")));
                break;
            case "saveImage":
                saveImage(new File(m.optString("path")));
                break;
            case "shareImage":
                shareImage(new File(m.optString("path")));
                break;
            default:
                Log.w(TAG, "unknown action " + m);
        }
    }

    static void openUrl(Activity a, String url) {
        Uri u = Uri.parse(url);
        String s = u.getScheme();
        if (!"https".equalsIgnoreCase(s) && !"http".equalsIgnoreCase(s)) return; // links come from other people
        try {
            a.startActivity(new Intent(Intent.ACTION_VIEW, u).addCategory(Intent.CATEGORY_BROWSABLE));
        } catch (ActivityNotFoundException e) {
            send(obj("ev", "toast", "text", "Kein Browser gefunden"));
        }
    }

    private static String[] imageType(File f) throws IOException {
        byte[] h = new byte[12];
        try (InputStream in = new FileInputStream(f)) {
            if (in.read(h) < 12) throw new IOException("leere Datei");
        }
        if ((h[0] & 0xFF) == 0x89 && h[1] == 'P') return new String[] {"image/png", "png"};
        if (h[0] == 'G' && h[1] == 'I') return new String[] {"image/gif", "gif"};
        if (h[0] == 'R' && h[8] == 'W') return new String[] {"image/webp", "webp"};
        return new String[] {"image/jpeg", "jpg"};
    }

    private void saveImage(File f) throws IOException {
        if (Build.VERSION.SDK_INT < 29) { // would need a storage permission
            shareImage(f);
            return;
        }
        String[] t = imageType(f);
        ContentResolver r = getContentResolver();
        ContentValues v = new ContentValues();
        v.put(MediaStore.Images.Media.DISPLAY_NAME, "pocketfedi_" + System.currentTimeMillis() + "." + t[1]);
        v.put(MediaStore.Images.Media.MIME_TYPE, t[0]);
        v.put(MediaStore.Images.Media.RELATIVE_PATH, Environment.DIRECTORY_PICTURES + "/pocketfedi");
        Uri u = r.insert(MediaStore.Images.Media.EXTERNAL_CONTENT_URI, v);
        if (u == null) throw new IOException("kein Speicherplatz");
        try (InputStream in = new FileInputStream(f); OutputStream out = r.openOutputStream(u)) {
            copy(in, out);
        }
        send(obj("ev", "toast", "text", "Bild gespeichert (Bilder/pocketfedi)"));
    }

    private void shareImage(File f) throws IOException {
        String[] t = imageType(f);
        File dir = new File(getCacheDir(), "share");
        File[] old = dir.listFiles();
        if (old != null) for (File o : old) if (System.currentTimeMillis() - o.lastModified() > 3600_000) o.delete();
        dir.mkdirs();
        File c = new File(dir, "bild_" + System.currentTimeMillis() + "." + t[1]);
        try (InputStream in = new FileInputStream(f); OutputStream out = new FileOutputStream(c)) {
            copy(in, out);
        }
        Uri u = FileProvider.getUriForFile(this, getPackageName() + ".files", c);
        Intent i = new Intent(Intent.ACTION_SEND).setType(t[0]).putExtra(Intent.EXTRA_STREAM, u);
        i.setClipData(ClipData.newRawUri("", u));
        i.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION);
        startActivity(Intent.createChooser(i, "Bild teilen"));
    }
}
