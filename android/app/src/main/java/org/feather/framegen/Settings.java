package org.feather.framegen;

import android.content.Context;
import android.content.res.ColorStateList;
import android.graphics.Typeface;
import android.graphics.drawable.Drawable;
import android.graphics.drawable.GradientDrawable;
import android.graphics.drawable.RippleDrawable;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.widget.LinearLayout;
import android.widget.SeekBar;
import android.widget.TextView;
import java.util.ArrayList;
import java.util.List;
import java.util.function.Consumer;
import java.util.function.IntConsumer;

/** The look, and a game's settings: on the first page and in the panel over the game. */
final class Settings {
    static final int BACK = 0xFF0A0D12, CARD = 0xFF151B24, TILE = 0xFF212A36, INK = 0xFFEFF4F8, DIM = 0xFF93A1B0, ACCENT = 0xFF22E3B0, ON_ACCENT = 0xFF03241B;
    static final Typeface BOLD = Typeface.create("sans-serif-medium", Typeface.NORMAL), NUMBERS = Typeface.create("sans-serif-condensed", Typeface.BOLD);

    static int dp(Context c, float v) { return Math.round(v * c.getResources().getDisplayMetrics().density); }

    static TextView text(Context c, String s, float sp, int color) {
        TextView t = new TextView(c);
        t.setText(s); t.setTextSize(sp); t.setTextColor(color);
        return t;
    }
    static LinearLayout box(Context c, int orientation) { LinearLayout l = new LinearLayout(c); l.setOrientation(orientation); return l; }

    static GradientDrawable round(Context c, float radius, int... colors) {
        GradientDrawable d = colors.length > 1 ? new GradientDrawable(GradientDrawable.Orientation.TL_BR, colors) : new GradientDrawable();
        if (colors.length == 1) d.setColor(colors[0]);
        d.setCornerRadius(dp(c, radius));
        return d;
    }
    static Drawable pressed(Context c, float radius, Drawable d) { return new RippleDrawable(ColorStateList.valueOf(0x33FFFFFF), d, round(c, radius, 0xFFFFFFFF)); }

    static TextView button(Context c, String s, boolean main, Runnable r) {
        TextView b = text(c, s, 16, main ? ON_ACCENT : INK);
        b.setTypeface(BOLD);
        b.setGravity(Gravity.CENTER);
        b.setPadding(dp(c, 20), 0, dp(c, 20), 0);
        b.setMinHeight(dp(c, 48));
        b.setBackground(pressed(c, 14, round(c, 14, main ? ACCENT : TILE)));
        b.setOnClickListener(v -> r.run());
        return b;
    }

    /** One of a few: tiles of the same width, with a second line where sub has any. */
    static LinearLayout tiles(Context c, String[] names, String[] sub, int now, IntConsumer pick) {
        LinearLayout row = box(c, LinearLayout.HORIZONTAL);
        List<LinearLayout> all = new ArrayList<>();
        for (int i = 0; i < names.length; i++) {
            LinearLayout t = box(c, LinearLayout.VERTICAL);
            int at = i;
            t.setGravity(Gravity.CENTER);
            t.setMinimumHeight(dp(c, sub == null ? 44 : 60));
            TextView n = text(c, names[i], sub == null ? 14 : 15, INK);
            n.setTypeface(BOLD);
            n.setSingleLine();
            n.setGravity(Gravity.CENTER);
            t.addView(n);
            if (sub != null) { TextView s = text(c, sub[i], 12, DIM); s.setSingleLine(); s.setGravity(Gravity.CENTER); t.addView(s); }
            t.setOnClickListener(v -> { paint(all, at); pick.accept(at); });
            LinearLayout.LayoutParams p = new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1);
            if (i > 0) p.leftMargin = dp(c, 6);
            all.add(t);
            row.addView(t, p);
        }
        paint(all, now);
        return row;
    }
    private static void paint(List<LinearLayout> all, int now) {
        for (int i = 0; i < all.size(); i++) {
            LinearLayout t = all.get(i);
            boolean on = i == now;
            t.setBackground(pressed(t.getContext(), 12, round(t.getContext(), 12, on ? ACCENT : TILE)));
            t.setSelected(on);
            ((TextView) t.getChildAt(0)).setTextColor(on ? ON_ACCENT : INK);
            if (t.getChildCount() > 1) ((TextView) t.getChildAt(1)).setTextColor(on ? ON_ACCENT : DIM);
        }
    }

    private static void section(LinearLayout l, String title, View v) {
        Context c = l.getContext();
        TextView t = text(c, title, 13, DIM);
        t.setPadding(0, dp(c, 14), 0, dp(c, 6));
        l.addView(t);
        if (v != null) l.addView(v);
    }

    private static int index(int[] a, int v) { for (int i = 0; i < a.length; i++) if (a[i] == v) return i; return -1; }

    /** Fills l with the game's settings. changed gets "look" for what the engine alone changes, "size" for another resolution, "fps" for the counter. running: the game is on, so
     *  what only counts from its start is left out. */
    static void fill(LinearLayout l, String game, boolean running, boolean capture, Consumer<String> changed) {
        Context c = l.getContext();
        l.removeAllViews();
        String[] names = new String[Prefs.PRESETS.length], sub = new String[names.length];
        for (int i = 0; i < names.length; i++) { names[i] = Prefs.PRESETS[i][0]; sub[i] = Prefs.PRESETS[i][1]; }
        Runnable again = () -> fill(l, game, running, capture, changed);
        l.addView(tiles(c, names, sub, Prefs.preset(game), i -> { Prefs.preset(game, i); changed.accept("size"); changed.accept("look"); l.post(again); }));
        android.util.DisplayMetrics m = c.getResources().getDisplayMetrics();
        int own = Math.min(m.widthPixels, m.heightPixels);
        int[] lines = java.util.Arrays.stream(Prefs.LINES).filter(v -> v == 0 || v < own && v <= 1080 && v != 360).toArray();
        String[] ln = new String[lines.length];
        for (int i = 0; i < lines.length; i++) ln[i] = lines[i] == 0 ? "Screen" : lines[i] + "p";
        section(l, capture ? "Picture resolution (the game keeps its own)" : "Resolution", tiles(c, ln, null, index(lines, Prefs.lines(game)), i -> { Prefs.set(game, "lines", lines[i]); changed.accept("size"); l.post(again); }));
        section(l, "Frame generation", tiles(c, Prefs.MULT_NAMES, null, index(Prefs.MULTS, Prefs.mult(game)), i -> { Prefs.set(game, "mult", Prefs.MULTS[i]); changed.accept("look"); l.post(again); }));
        if (!running && !capture && android.os.Build.VERSION.SDK_INT >= 34) {
            String[] f = new String[Prefs.LIMITS.length];
            for (int i = 0; i < f.length; i++) f[i] = i == 0 ? "None" : "" + Prefs.LIMITS[i];
            section(l, "Game fps limit", tiles(c, f, null, index(Prefs.LIMITS, Prefs.limit(game)), i -> Prefs.set(game, "limit", Prefs.LIMITS[i])));
        }
        if (!running && !capture) section(l, "Orientation", tiles(c, new String[] { "Auto", "Landscape", "Portrait" }, null, Prefs.turn(game), i -> Prefs.set(game, "turn", i)));
        section(l, "Sharpness " + Prefs.sharp(game) + " %", null);
        TextView title = (TextView) l.getChildAt(l.getChildCount() - 1);
        SeekBar s = new SeekBar(c);
        s.setMax(100);
        s.setProgress(Prefs.sharp(game));
        s.setMinimumHeight(dp(c, 40));
        s.setProgressTintList(ColorStateList.valueOf(ACCENT));
        s.setThumbTintList(ColorStateList.valueOf(ACCENT));
        s.setOnSeekBarChangeListener(new SeekBar.OnSeekBarChangeListener() {
            @Override public void onProgressChanged(SeekBar b, int v, boolean user) { if (user) { title.setText("Sharpness " + v + " %"); Prefs.set(game, "sharp", v); changed.accept("look"); } }
            @Override public void onStartTrackingTouch(SeekBar b) { }
            @Override public void onStopTrackingTouch(SeekBar b) { }
        });
        l.addView(s);
        section(l, "Fps under the floating icon", tiles(c, new String[] { "Show", "Hide" }, null, Prefs.fps(game) ? 0 : 1, i -> { Prefs.set(game, "fps", 1 - i); changed.accept("fps"); }));
    }
    private Settings() { }
}
