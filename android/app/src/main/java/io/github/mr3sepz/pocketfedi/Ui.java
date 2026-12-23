package io.github.mr3sepz.pocketfedi;

import android.app.Activity;
import android.content.Context;
import android.content.res.ColorStateList;
import android.graphics.Color;
import android.graphics.Insets;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.graphics.drawable.RippleDrawable;
import android.os.Build;
import android.view.Gravity;
import android.view.View;
import android.view.WindowInsets;
import android.widget.EditText;
import android.widget.LinearLayout;
import android.widget.TextView;

/** Small helpers so that the system screens look like the rest of the app. */
final class Ui {
    static final int BG = 0xFF0E0E12, BAR = 0xFF14141A, CARD = 0xFF1C1C24, TEXT = 0xFFE8E8EE, DIM = 0xFF9494A2, ACCENT = 0xFF7DAFFF, WARN = 0xFFF0BE5A,
            ERROR = 0xFFF06464;

    static int dp(Context c, float v) {
        return Math.round(v * c.getResources().getDisplayMetrics().density);
    }

    static GradientDrawable round(Context c, int color, float radius) {
        GradientDrawable d = new GradientDrawable();
        d.setColor(color);
        d.setCornerRadius(dp(c, radius));
        return d;
    }

    static TextView text(Context c, String s, float size, int color) {
        TextView t = new TextView(c);
        t.setText(s);
        t.setTextSize(size);
        t.setTextColor(color);
        t.setLineSpacing(0, 1.12f);
        return t;
    }

    static TextView button(Context c, String s, boolean filled, Runnable r) {
        TextView b = text(c, s, 16, filled ? BG : TEXT);
        b.setTypeface(Typeface.DEFAULT_BOLD);
        b.setGravity(Gravity.CENTER);
        b.setMinHeight(dp(c, 48));
        b.setPadding(dp(c, 18), dp(c, 8), dp(c, 18), dp(c, 8));
        GradientDrawable d = round(c, filled ? ACCENT : CARD, 24);
        b.setBackground(new RippleDrawable(ColorStateList.valueOf(0x40FFFFFF), d, null));
        b.setClickable(true);
        b.setFocusable(true);
        b.setOnClickListener(v -> r.run());
        return b;
    }

    static EditText edit(Context c, String value, String hint) {
        EditText e = new EditText(c);
        e.setText(value);
        e.setHint(hint);
        e.setTextSize(17);
        e.setTextColor(TEXT);
        e.setHintTextColor(0xFF6A6A7A);
        e.setBackground(round(c, CARD, 12));
        int p = dp(c, 14);
        e.setPadding(p, dp(c, 12), p, dp(c, 12));
        return e;
    }

    static LinearLayout.LayoutParams lp(int w, int h, float weight) {
        return new LinearLayout.LayoutParams(w, h, weight);
    }

    static LinearLayout column(Context c) {
        LinearLayout l = new LinearLayout(c);
        l.setOrientation(LinearLayout.VERTICAL);
        return l;
    }

    static LinearLayout row(Context c) {
        LinearLayout l = new LinearLayout(c);
        l.setOrientation(LinearLayout.HORIZONTAL);
        l.setGravity(Gravity.CENTER_VERTICAL);
        return l;
    }

    /**
     * Height of the system's bar at the bottom. Samsung's gesture hints ("swipe from the bottom") lie over the app
     * but are reported as 0; there, some space is kept free for them.
     */
    static int bottomInset(Activity a, WindowInsets in) {
        if (Build.VERSION.SDK_INT < 30) return 0;
        int bar = in.getInsets(WindowInsets.Type.systemBars() | WindowInsets.Type.displayCutout()).bottom;
        int gestures = in.getInsets(WindowInsets.Type.mandatorySystemGestures()).bottom;
        return Math.max(bar, Math.min(gestures, dp(a, 16)));
    }

    /** Sets the content and keeps it clear of system bars and keyboard. */
    static void content(Activity a, View root) {
        root.setBackgroundColor(BG);
        a.setContentView(root);
        if (Build.VERSION.SDK_INT >= 30) {
            a.getWindow().setDecorFitsSystemWindows(false);
            root.setOnApplyWindowInsetsListener((v, in) -> {
                Insets i = in.getInsets(WindowInsets.Type.systemBars() | WindowInsets.Type.displayCutout() | WindowInsets.Type.ime());
                v.setPadding(i.left, i.top, i.right, Math.max(i.bottom, bottomInset(a, in)));
                return WindowInsets.CONSUMED;
            });
        } else {
            root.setFitsSystemWindows(true);
        }
        a.getWindow().setStatusBarColor(Color.TRANSPARENT);
        a.getWindow().setNavigationBarColor(Color.TRANSPARENT);
    }

    private Ui() {}
}
