package io.github.mr3sepz.pocketfedi;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.ActivityNotFoundException;
import android.content.Intent;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.ImageDecoder;
import android.graphics.Matrix;
import android.graphics.Typeface;
import android.media.ExifInterface;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.provider.MediaStore;
import android.text.Editable;
import android.text.InputType;
import android.text.TextWatcher;
import android.view.Gravity;
import android.view.View;
import android.widget.CheckBox;
import android.widget.EditText;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;
import android.widget.Toast;

import org.json.JSONArray;
import org.json.JSONException;
import org.json.JSONObject;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.text.BreakIterator;
import java.util.ArrayList;
import java.util.List;
import java.util.UUID;

/** Writing a post or a reply. Unsent text is kept as a draft. */
public class ComposeActivity extends Activity {
    private static final int PICK = 1;

    static class Image {
        String path, alt = "";
        int w, h;
    }

    private JSONObject spec;
    private String key;
    private EditText text, title, cw;
    private CheckBox sensitive;
    private TextView counter, send, visButton, imgButton;
    private LinearLayout imageBox;
    private final List<Image> images = new ArrayList<>();
    private JSONArray vis;
    private int visIndex, max, maxImages, working;
    private boolean sent;

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        try {
            spec = new JSONObject(getIntent().getStringExtra("spec"));
            key = spec.getString("key");
            build();
        } catch (Exception e) {
            finish();
        }
    }

    private void build() throws JSONException {
        max = spec.optInt("max", 500);
        maxImages = spec.optInt("images", 0);
        vis = spec.optJSONArray("visibilities");
        JSONObject draft = Drafts.get(this, key);
        int p = Ui.dp(this, 16);

        LinearLayout root = Ui.column(this);
        LinearLayout head = Ui.row(this);
        head.setBackgroundColor(Ui.BAR);
        head.setPadding(p, Ui.dp(this, 6), Ui.dp(this, 10), Ui.dp(this, 6));
        TextView close = Ui.text(this, "\u2715", 22, Ui.TEXT);
        close.setContentDescription("Schlie\u00DFen");
        close.setPadding(0, Ui.dp(this, 10), Ui.dp(this, 16), Ui.dp(this, 10));
        close.setOnClickListener(v -> finish());
        head.addView(close);
        LinearLayout names = Ui.column(this);
        TextView h = Ui.text(this, spec.optString("header"), 16, Ui.TEXT);
        h.setTypeface(Typeface.DEFAULT_BOLD);
        h.setSingleLine(true);
        h.setEllipsize(android.text.TextUtils.TruncateAt.END);
        TextView acc = Ui.text(this, spec.optString("account"), 13, Ui.DIM);
        acc.setSingleLine(true);
        acc.setEllipsize(android.text.TextUtils.TruncateAt.END);
        names.addView(h);
        names.addView(acc);
        head.addView(names, Ui.lp(0, -2, 1));
        send = Ui.button(this, "Senden", true, this::submit);
        head.addView(send);
        root.addView(head);

        LinearLayout col = Ui.column(this);
        col.setPadding(p, p, p, p);
        String quote = spec.optString("quote").trim();
        if (!quote.isEmpty()) {
            TextView q = Ui.text(this, quote, 14, Ui.DIM);
            q.setMaxLines(4);
            q.setEllipsize(android.text.TextUtils.TruncateAt.END);
            q.setBackground(Ui.round(this, Ui.CARD, 10));
            q.setPadding(Ui.dp(this, 12), Ui.dp(this, 10), Ui.dp(this, 12), Ui.dp(this, 10));
            col.addView(q, gap(12));
        }
        if (spec.optBoolean("titleField")) {
            title = Ui.edit(this, draft == null ? "" : draft.optString("title"), "Titel");
            title.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_FLAG_CAP_SENTENCES | InputType.TYPE_TEXT_FLAG_AUTO_CORRECT);
            title.setTypeface(Typeface.DEFAULT_BOLD);
            col.addView(title, gap(10));
        }
        cw = Ui.edit(this, draft == null ? spec.optString("cwText") : draft.optString("cw"), "Inhaltswarnung");
        cw.setSingleLine(true);
        cw.setVisibility(cw.length() > 0 ? View.VISIBLE : View.GONE);
        col.addView(cw, gap(10));
        text = Ui.edit(this, draft == null ? spec.optString("text") : draft.optString("text"),
                title != null ? "Text (optional)" : "Was m\u00F6chtest du schreiben?");
        text.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_FLAG_MULTI_LINE | InputType.TYPE_TEXT_FLAG_CAP_SENTENCES
                | InputType.TYPE_TEXT_FLAG_AUTO_CORRECT);
        text.setMinLines(5);
        text.setGravity(Gravity.TOP);
        text.setSelection(text.length());
        col.addView(text, gap(10));
        imageBox = Ui.column(this);
        col.addView(imageBox);
        sensitive = new CheckBox(this);
        sensitive.setText(spec.optBoolean("nsfw") ? "Nicht jugendfrei (NSFW)" : "Bilder als sensibel markieren");
        sensitive.setTextColor(Ui.DIM);
        sensitive.setChecked(draft != null && draft.optBoolean("sensitive"));
        col.addView(sensitive);
        ScrollView sv = new ScrollView(this);
        sv.addView(col);
        root.addView(sv, Ui.lp(-1, 0, 1));

        LinearLayout bar = Ui.row(this);
        bar.setBackgroundColor(Ui.BAR);
        bar.setPadding(Ui.dp(this, 8), 0, p, 0);
        if (maxImages > 0) {
            imgButton = tool("+ Bild", this::pick);
            bar.addView(imgButton);
        }
        if (spec.optBoolean("cw")) bar.addView(tool("Warnung", () -> {
            boolean show = cw.getVisibility() != View.VISIBLE;
            cw.setVisibility(show ? View.VISIBLE : View.GONE);
            if (show) cw.requestFocus();
            else cw.setText("");
        }));
        if (vis != null) {
            String want = draft == null ? spec.optString("visibility") : draft.optString("visibility", spec.optString("visibility"));
            for (int i = 0; i < vis.length(); i++) if (vis.getJSONObject(i).optString("value").equals(want)) visIndex = i;
            visButton = tool("", this::chooseVisibility);
            bar.addView(visButton);
            showVisibility();
        }
        bar.addView(new View(this), Ui.lp(0, 1, 1));
        counter = Ui.text(this, "", 14, Ui.DIM);
        bar.addView(counter);
        root.addView(bar, Ui.lp(-1, Ui.dp(this, 52), 0));

        JSONArray im = draft == null ? null : draft.optJSONArray("media");
        for (int i = 0; im != null && i < im.length(); i++) {
            JSONObject o = im.getJSONObject(i);
            Image x = new Image();
            x.path = o.optString("path");
            x.alt = o.optString("alt");
            x.w = o.optInt("w");
            x.h = o.optInt("h");
            if (new File(x.path).exists()) images.add(x);
        }
        TextWatcher w = new TextWatcher() {
            public void beforeTextChanged(CharSequence s, int a, int b, int c) {}
            public void onTextChanged(CharSequence s, int a, int b, int c) {}
            public void afterTextChanged(Editable e) {
                update();
            }
        };
        text.addTextChangedListener(w);
        cw.addTextChangedListener(w);
        if (title != null) title.addTextChangedListener(w);
        Ui.content(this, root);
        showImages();
        (title != null && title.length() == 0 ? title : text).requestFocus();
    }

    private LinearLayout.LayoutParams gap(int dp) {
        LinearLayout.LayoutParams l = Ui.lp(-1, -2, 0);
        l.bottomMargin = Ui.dp(this, dp);
        return l;
    }

    private TextView tool(String s, Runnable r) {
        TextView t = Ui.text(this, s, 15, Ui.ACCENT);
        t.setGravity(Gravity.CENTER);
        t.setSingleLine(true);
        t.setPadding(Ui.dp(this, 10), 0, Ui.dp(this, 10), 0);
        t.setMinHeight(Ui.dp(this, 52));
        t.setOnClickListener(v -> r.run());
        return t;
    }

    /** Characters as people count them (an emoji is one). */
    private static int count(CharSequence s) {
        BreakIterator b = BreakIterator.getCharacterInstance();
        b.setText(s.toString());
        int n = 0;
        while (b.next() != BreakIterator.DONE) n++;
        return n;
    }

    private void update() {
        int n = count(text.getText()) + (cw.getVisibility() == View.VISIBLE ? count(cw.getText()) : 0);
        counter.setText(String.valueOf(max - n));
        counter.setTextColor(n > max ? Ui.ERROR : max - n < 30 ? Ui.WARN : Ui.DIM);
        boolean ok = n <= max && working == 0;
        if (title != null) ok &= title.getText().toString().trim().length() > 0;
        else if (spec.optBoolean("needsImage")) ok &= !images.isEmpty();
        else ok &= text.getText().toString().trim().length() > 0 || !images.isEmpty();
        send.setEnabled(ok);
        send.setAlpha(ok ? 1f : 0.4f);
        sensitive.setVisibility(spec.optBoolean("nsfw") || (!images.isEmpty() && spec.optBoolean("cw")) ? View.VISIBLE : View.GONE);
        if (imgButton != null) imgButton.setAlpha(images.size() + working < maxImages ? 1f : 0.4f);
    }

    private void showVisibility() {
        visButton.setText(vis.optJSONObject(visIndex).optString("label") + " \u25BE");
    }

    private void chooseVisibility() {
        String[] names = new String[vis.length()];
        for (int i = 0; i < names.length; i++) names[i] = vis.optJSONObject(i).optString("label");
        new AlertDialog.Builder(this).setTitle("Wer darf das sehen?").setSingleChoiceItems(names, visIndex, (d, i) -> {
            visIndex = i;
            showVisibility();
            d.dismiss();
        }).show();
    }

    // ---------------------------------------------------------- pictures

    private void pick() {
        int left = maxImages - images.size() - working;
        if (left <= 0) {
            Toast.makeText(this, "Mehr als " + maxImages + (maxImages == 1 ? " Bild geht" : " Bilder gehen") + " hier nicht", Toast.LENGTH_SHORT).show();
            return;
        }
        Intent i;
        if (Build.VERSION.SDK_INT >= 33) {
            i = new Intent(MediaStore.ACTION_PICK_IMAGES).setType("image/*");
            if (left > 1) i.putExtra(MediaStore.EXTRA_PICK_IMAGES_MAX, left);
        } else {
            i = new Intent(Intent.ACTION_OPEN_DOCUMENT).setType("image/*").addCategory(Intent.CATEGORY_OPENABLE)
                    .putExtra(Intent.EXTRA_ALLOW_MULTIPLE, left > 1);
        }
        try {
            startActivityForResult(i, PICK);
        } catch (ActivityNotFoundException e) {
            Toast.makeText(this, "Keine Bildauswahl gefunden", Toast.LENGTH_SHORT).show();
        }
    }

    @Override
    protected void onActivityResult(int req, int res, Intent data) {
        if (req != PICK || res != RESULT_OK || data == null) return;
        List<Uri> uris = new ArrayList<>();
        if (data.getClipData() != null) for (int i = 0; i < data.getClipData().getItemCount(); i++) uris.add(data.getClipData().getItemAt(i).getUri());
        else if (data.getData() != null) uris.add(data.getData());
        for (Uri u : uris) {
            if (images.size() + working >= maxImages) break;
            working++;
            new Thread(() -> {
                Image x = null;
                String err = null;
                try {
                    x = prepare(u);
                } catch (Exception | OutOfMemoryError e) {
                    err = String.valueOf(e.getMessage());
                }
                final Image fx = x;
                final String fe = err;
                runOnUiThread(() -> {
                    working--;
                    if (fx != null) images.add(fx);
                    else Toast.makeText(this, "Bild nicht lesbar: " + fe, Toast.LENGTH_LONG).show();
                    if (!isDestroyed()) {
                        showImages();
                        save();
                    }
                });
            }).start();
        }
        update();
    }

    /** Scales to at most 2048 px and under 950 kB; the new file carries no metadata (no GPS position). */
    private Image prepare(Uri u) throws IOException {
        final int limit = 2048;
        Bitmap b;
        if (Build.VERSION.SDK_INT >= 28) {
            b = ImageDecoder.decodeBitmap(ImageDecoder.createSource(getContentResolver(), u), (d, info, src) -> {
                d.setAllocator(ImageDecoder.ALLOCATOR_SOFTWARE);
                int w = info.getSize().getWidth(), h = info.getSize().getHeight();
                float s = Math.min(1f, (float) limit / Math.max(w, h));
                d.setTargetSize(Math.max(1, Math.round(w * s)), Math.max(1, Math.round(h * s)));
            });
        } else {
            BitmapFactory.Options o = new BitmapFactory.Options();
            o.inJustDecodeBounds = true;
            try (InputStream in = getContentResolver().openInputStream(u)) {
                BitmapFactory.decodeStream(in, null, o);
            }
            o.inSampleSize = 1;
            while (Math.max(o.outWidth, o.outHeight) / o.inSampleSize > limit * 3 / 2) o.inSampleSize *= 2;
            o.inJustDecodeBounds = false;
            try (InputStream in = getContentResolver().openInputStream(u)) {
                b = BitmapFactory.decodeStream(in, null, o);
            }
            if (b == null) throw new IOException("unbekanntes Format");
            int rot = 0;
            try (InputStream in = getContentResolver().openInputStream(u)) {
                int e = new ExifInterface(in).getAttributeInt(ExifInterface.TAG_ORIENTATION, 1);
                rot = e == 6 ? 90 : e == 3 ? 180 : e == 8 ? 270 : 0;
            }
            float s = Math.min(1f, (float) limit / Math.max(b.getWidth(), b.getHeight()));
            Matrix m = new Matrix();
            m.postScale(s, s);
            m.postRotate(rot);
            b = Bitmap.createBitmap(b, 0, 0, b.getWidth(), b.getHeight(), m, true);
        }
        if (b.hasAlpha()) { // JPEG has no transparency
            Bitmap c = Bitmap.createBitmap(b.getWidth(), b.getHeight(), Bitmap.Config.ARGB_8888);
            Canvas cv = new Canvas(c);
            cv.drawColor(Color.WHITE);
            cv.drawBitmap(b, 0, 0, null);
            b = c;
        }
        byte[] out = null;
        for (int q = 92; q >= 40; q -= 8) {
            ByteArrayOutputStream bo = new ByteArrayOutputStream();
            b.compress(Bitmap.CompressFormat.JPEG, q, bo);
            out = bo.toByteArray();
            if (out.length < 950_000) break;
            if (q <= 60) b = Bitmap.createScaledBitmap(b, b.getWidth() * 4 / 5, b.getHeight() * 4 / 5, true);
        }
        Image x = new Image();
        File f = new File(Drafts.dir(this), UUID.randomUUID() + ".jpg");
        try (FileOutputStream fo = new FileOutputStream(f)) {
            fo.write(out);
        }
        x.path = f.getPath();
        x.w = b.getWidth();
        x.h = b.getHeight();
        return x;
    }

    private void showImages() {
        imageBox.removeAllViews();
        for (Image x : images) {
            LinearLayout r = Ui.row(this);
            r.setBackground(Ui.round(this, Ui.CARD, 12));
            int p = Ui.dp(this, 8);
            r.setPadding(p, p, p, p);
            ImageView iv = new ImageView(this);
            BitmapFactory.Options o = new BitmapFactory.Options();
            o.inSampleSize = Math.max(1, Math.max(x.w, x.h) / 400);
            iv.setImageBitmap(BitmapFactory.decodeFile(x.path, o));
            iv.setScaleType(ImageView.ScaleType.CENTER_CROP);
            r.addView(iv, Ui.lp(Ui.dp(this, 72), Ui.dp(this, 72), 0));
            EditText alt = Ui.edit(this, x.alt, "Bildbeschreibung");
            alt.setTextSize(15);
            alt.setMaxLines(3);
            alt.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_FLAG_MULTI_LINE | InputType.TYPE_TEXT_FLAG_CAP_SENTENCES);
            alt.addTextChangedListener(new TextWatcher() {
                public void beforeTextChanged(CharSequence s, int a, int b, int c) {}
                public void onTextChanged(CharSequence s, int a, int b, int c) {}
                public void afterTextChanged(Editable e) {
                    x.alt = e.toString();
                }
            });
            r.addView(alt, Ui.lp(0, -2, 1));
            TextView del = Ui.text(this, "\u2715", 18, Ui.DIM);
            del.setContentDescription("Bild entfernen");
            del.setPadding(p, p, p, p);
            del.setOnClickListener(v -> {
                images.remove(x);
                new File(x.path).delete();
                showImages();
            });
            r.addView(del);
            imageBox.addView(r, gap(8));
        }
        update();
    }

    // ------------------------------------------------------ draft, sending

    private JSONObject values() {
        JSONArray m = new JSONArray();
        for (Image x : images) m.put(MainActivity.obj("path", x.path, "alt", x.alt.trim(), "w", x.w, "h", x.h));
        return MainActivity.obj("text", text.getText().toString().trim(), "title", title == null ? "" : title.getText().toString().trim(),
                "cw", cw.getVisibility() == View.VISIBLE ? cw.getText().toString().trim() : "",
                "visibility", vis == null ? "" : vis.optJSONObject(visIndex).optString("value"), "sensitive",
                sensitive.getVisibility() == View.VISIBLE && sensitive.isChecked(), "media", m);
    }

    private boolean empty() {
        String t = text.getText().toString().trim();
        return images.isEmpty() && (t.isEmpty() || t.equals(spec.optString("text").trim())) && (title == null || title.length() == 0);
    }

    private void save() {
        if (spec == null || text == null) return;
        if (empty()) Drafts.remove(this, key);
        else Drafts.put(this, key, values());
    }

    @Override
    protected void onPause() {
        super.onPause();
        save();
        if (isFinishing() && !sent && text != null && !empty()) Toast.makeText(this, "Entwurf gespeichert", Toast.LENGTH_SHORT).show();
    }

    private void submit() {
        if (sent) return;
        sent = true;
        JSONObject v = values();
        JSONArray media = v.optJSONArray("media");
        v.remove("media");
        try {
            v.put("sensitive", v.optBoolean("sensitive") ? "1" : "");
        } catch (JSONException ignored) {
        }
        save(); // stays until the server has accepted the post
        boolean ok = MainActivity.running && MainActivity.send(MainActivity.obj("ev", "compose", "key", key, "values", v, "media", media));
        if (!ok) Toast.makeText(this, "Entwurf gespeichert. Bitte in der App noch einmal \u00F6ffnen und senden.", Toast.LENGTH_LONG).show();
        finish();
    }
}
