package io.github.mr3sepz.pocketfedi;

import android.app.Activity;
import android.os.Bundle;
import android.text.InputType;
import android.text.method.HideReturnsTransformationMethod;
import android.text.method.PasswordTransformationMethod;
import android.view.Gravity;
import android.view.KeyEvent;
import android.view.View;
import android.view.inputmethod.EditorInfo;
import android.widget.EditText;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;

import org.json.JSONArray;
import org.json.JSONException;
import org.json.JSONObject;

import java.util.LinkedHashMap;
import java.util.Map;

/** Generic input screen: logins and search. */
public class FormActivity extends Activity {
    private final Map<String, EditText> fields = new LinkedHashMap<>();
    private JSONObject spec;
    private boolean done;
    private EditText typing; // the field used last

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        try {
            spec = new JSONObject(getIntent().getStringExtra("spec"));
            build(state);
        } catch (Exception e) {
            finish();
        }
    }

    private void build(Bundle state) throws JSONException {
        int p = Ui.dp(this, 20);
        LinearLayout col = Ui.column(this);
        col.setPadding(p, Ui.dp(this, 8), p, p);

        LinearLayout head = Ui.row(this);
        TextView close = Ui.text(this, "\u2715", 22, Ui.TEXT);
        close.setContentDescription("Schlie\u00DFen");
        close.setPadding(0, Ui.dp(this, 12), Ui.dp(this, 18), Ui.dp(this, 12));
        close.setOnClickListener(v -> finish());
        TextView title = Ui.text(this, spec.optString("title"), 20, Ui.TEXT);
        title.setTypeface(android.graphics.Typeface.DEFAULT_BOLD);
        head.addView(close);
        head.addView(title, Ui.lp(0, -2, 1));
        col.addView(head);

        JSONArray fs = spec.getJSONArray("fields");
        boolean search = fs.length() == 1 && "search".equals(fs.getJSONObject(0).optString("type"));
        TextView note = Ui.text(this, spec.optString("note"), 15, Ui.DIM);
        note.setPadding(0, Ui.dp(this, 8), 0, Ui.dp(this, 14));
        if (!search) col.addView(note);

        JSONArray links = spec.optJSONArray("links");
        for (int i = 0; links != null && i < links.length(); i++) {
            JSONObject l = links.getJSONObject(i);
            TextView t = Ui.text(this, l.optString("label") + "  \u2197", 16, Ui.ACCENT);
            t.setPadding(0, 0, 0, Ui.dp(this, 14));
            t.setOnClickListener(v -> MainActivity.openUrl(this, l.optString("url")));
            col.addView(t);
        }
        EditText first = null;
        for (int i = 0; i < fs.length(); i++) {
            JSONObject f = fs.getJSONObject(i);
            String type = f.optString("type");
            if (!search) {
                TextView l = Ui.text(this, f.optString("label"), 14, Ui.DIM);
                l.setPadding(Ui.dp(this, 2), Ui.dp(this, 6), 0, Ui.dp(this, 6));
                col.addView(l);
            }
            String value = state != null ? state.getString("f_" + f.getString("key"), f.optString("value")) : f.optString("value");
            EditText e = Ui.edit(this, value, search ? f.optString("label") : f.optString("hint"));
            e.setSingleLine(true);
            e.setContentDescription(f.optString("label"));
            boolean last = i == fs.length() - 1;
            boolean sends = last || type.equals("search");
            e.setImeOptions(type.equals("search") ? EditorInfo.IME_ACTION_SEARCH : last ? EditorInfo.IME_ACTION_GO : EditorInfo.IME_ACTION_NEXT);
            e.setOnEditorActionListener((v, action, ev) -> {
                if (!sends) return false;
                submit();
                return true;
            });
            // Enter on a real keyboard; otherwise it may only move on to the next button.
            e.setOnKeyListener((v, code, ev) -> {
                if (!sends || (code != KeyEvent.KEYCODE_ENTER && code != KeyEvent.KEYCODE_NUMPAD_ENTER)) return false;
                if (ev.getAction() == KeyEvent.ACTION_DOWN && ev.getRepeatCount() == 0) submit();
                return true;
            });
            LinearLayout row = Ui.row(this);
            row.addView(e, Ui.lp(0, -2, 1));
            if (type.equals("password")) {
                e.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_VARIATION_PASSWORD);
                TextView eye = Ui.text(this, "Zeigen", 14, Ui.ACCENT);
                eye.setPadding(Ui.dp(this, 14), Ui.dp(this, 12), 0, Ui.dp(this, 12));
                eye.setOnClickListener(v -> {
                    boolean hidden = e.getTransformationMethod() instanceof PasswordTransformationMethod;
                    e.setTransformationMethod(hidden ? HideReturnsTransformationMethod.getInstance() : PasswordTransformationMethod.getInstance());
                    e.setSelection(e.length());
                    eye.setText(hidden ? "Verbergen" : "Zeigen");
                });
                row.addView(eye);
            } else if (type.equals("url")) {
                e.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_VARIATION_URI | InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS);
            } else if (type.equals("date")) {
                // Typed or chosen from the calendar
                e.setKeyListener(android.text.method.DigitsKeyListener.getInstance("0123456789.-"));
                TextView cal = Ui.text(this, "Kalender", 14, Ui.ACCENT);
                cal.setPadding(Ui.dp(this, 14), Ui.dp(this, 12), 0, Ui.dp(this, 12));
                cal.setOnClickListener(v -> pickDate(e));
                row.addView(cal);
            } else if (type.equals("number")) {
                e.setInputType(InputType.TYPE_CLASS_NUMBER);
            } else {
                e.setInputType(InputType.TYPE_CLASS_TEXT);
            }
            LinearLayout.LayoutParams rp = Ui.lp(-1, -2, 0);
            rp.bottomMargin = Ui.dp(this, 10);
            col.addView(row, rp);
            fields.put(f.getString("key"), e);
            if (first == null && value.isEmpty()) first = e;
        }
        LinearLayout.LayoutParams bp = Ui.lp(-1, -2, 0);
        bp.topMargin = Ui.dp(this, 10);
        TextView ok = Ui.button(this, spec.optString("button", "OK"), true, this::submit);
        col.addView(ok, bp);
        if (search) {
            note.setGravity(Gravity.START);
            col.addView(note);
            JSONArray recent = spec.optJSONArray("recent");
            for (int i = 0; recent != null && i < recent.length(); i++) {
                String q = recent.getString(i);
                TextView t = Ui.text(this, q, 17, Ui.TEXT);
                t.setPadding(Ui.dp(this, 2), Ui.dp(this, 12), 0, Ui.dp(this, 12));
                t.setOnClickListener(v -> {
                    fields.values().iterator().next().setText(q);
                    submit();
                });
                col.addView(t);
            }
        }
        ScrollView sv = new ScrollView(this);
        sv.addView(col);
        Ui.content(this, sv);
        if (first == null) first = fields.values().iterator().next();
        first.requestFocus();
        typing = first;
    }

    // Real keyboards: with the first key Android can move the focus to a
    // button. Letters belong into the field that was used last.
    @Override
    public boolean dispatchKeyEvent(KeyEvent ev) {
        View f = getCurrentFocus();
        if (f instanceof EditText) {
            typing = (EditText) f;
        } else if (typing != null && ev.getAction() == KeyEvent.ACTION_DOWN && ev.getUnicodeChar() > ' ' && !ev.isCtrlPressed() && !ev.isAltPressed()) {
            typing.requestFocus();
            typing.setSelection(typing.getText().length());
        }
        return super.dispatchKeyEvent(ev);
    }

    private void pickDate(EditText e) {
        java.util.Calendar c = java.util.Calendar.getInstance();
        java.util.regex.Matcher m = java.util.regex.Pattern.compile("(\\d{1,2})\\D(\\d{1,2})\\D(\\d{4})").matcher(e.getText().toString());
        if (m.find()) c.set(Integer.parseInt(m.group(3)), Integer.parseInt(m.group(2)) - 1, Integer.parseInt(m.group(1)));
        android.app.DatePickerDialog d = new android.app.DatePickerDialog(this, android.R.style.Theme_DeviceDefault_Dialog_Alert,
                (view, year, month, day) -> e.setText(String.format(java.util.Locale.ROOT, "%02d.%02d.%04d", day, month + 1, year)),
                c.get(java.util.Calendar.YEAR), c.get(java.util.Calendar.MONTH), c.get(java.util.Calendar.DAY_OF_MONTH));
        d.show();
    }

    private void submit() {
        if (done) return;
        done = true;
        JSONObject values = new JSONObject();
        try {
            for (Map.Entry<String, EditText> f : fields.entrySet()) values.put(f.getKey(), f.getValue().getText().toString());
        } catch (JSONException ignored) {
        }
        MainActivity.send(MainActivity.obj("ev", "form", "id", spec.optString("id"), "ok", true, "values", values));
        finish();
    }

    @Override
    protected void onSaveInstanceState(Bundle out) {
        super.onSaveInstanceState(out);
        // Passwords stay out of the saved state.
        for (Map.Entry<String, EditText> f : fields.entrySet())
            if (!(f.getValue().getTransformationMethod() instanceof PasswordTransformationMethod) && !f.getKey().contains("password") && !f.getKey().equals("token"))
                out.putString("f_" + f.getKey(), f.getValue().getText().toString());
    }
}
