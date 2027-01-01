package org.feather.framegen;

import android.annotation.SuppressLint;
import android.content.Context;
import android.graphics.drawable.GradientDrawable;
import android.os.Handler;
import android.os.Looper;
import android.view.Gravity;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewConfiguration;
import android.widget.FrameLayout;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;

/** The floating icon over a game, with the fps under it: a drag moves it, a tap opens the panel. Its holder puts it on the screen. */
@SuppressLint("ViewConstructor")
final class Floating extends FrameLayout {
    interface Host {
        long engine();
        /** The icon wants its left top corner here. */
        void move(int x, int y);
        /** The panel came or went: the size changed, and touches beside it belong to the game only while it is closed. */
        void panel(boolean open);
        void resolution();
        void exit();
    }
    private static final int INK = Settings.INK;
    private final Host host;
    private final String game;
    private final Handler h = new Handler(Looper.getMainLooper());
    private final LinearLayout bubble, card;
    private final TextView fps, in, out, charge, heat;
    private boolean open;
    private float downX, downY;
    private int x, y, startX, startY;
    private boolean moved;
    private final Runnable tick = this::tick;

    @SuppressLint("ClickableViewAccessibility")
    Floating(Context c, String game, String name, boolean capture, Host host) {
        super(c);
        this.host = host;
        this.game = game;
        bubble = new LinearLayout(c);
        bubble.setOrientation(LinearLayout.VERTICAL);
        bubble.setGravity(Gravity.CENTER_HORIZONTAL);
        ImageView i = new ImageView(c);
        i.setImageResource(R.drawable.icon);
        i.setContentDescription("Feather settings");
        i.setOutlineProvider(new android.view.ViewOutlineProvider() { @Override public void getOutline(View v, android.graphics.Outline o) { o.setOval(0, 0, v.getWidth(), v.getHeight()); } });
        i.setClipToOutline(true);
        int s = Settings.dp(c, 44);
        bubble.addView(i, new LinearLayout.LayoutParams(s, s));
        fps = Settings.text(c, "", 11, INK);
        fps.setShadowLayer(4, 0, 0, 0xFF000000);
        fps.setGravity(Gravity.CENTER);
        bubble.addView(fps, new LinearLayout.LayoutParams(Settings.dp(c, 64), LinearLayout.LayoutParams.WRAP_CONTENT));
        bubble.setAlpha(0.75f);
        int slop = ViewConfiguration.get(c).getScaledTouchSlop();
        bubble.setOnTouchListener((v, e) -> {
            switch (e.getActionMasked()) {
                case MotionEvent.ACTION_DOWN: downX = e.getRawX(); downY = e.getRawY(); startX = x; startY = y; moved = false; return true;
                case MotionEvent.ACTION_MOVE:
                    if (!moved && Math.hypot(e.getRawX() - downX, e.getRawY() - downY) < slop) return true;
                    moved = true;
                    place(startX + Math.round(e.getRawX() - downX), startY + Math.round(e.getRawY() - downY));
                    return true;
                case MotionEvent.ACTION_UP: if (moved) { Prefs.set(null, "x", x); Prefs.set(null, "y", y); } else v.performClick(); return true;
                default: return true;
            }
        });
        bubble.setOnClickListener(v -> open(true));
        addView(bubble, new LayoutParams(LayoutParams.WRAP_CONTENT, LayoutParams.WRAP_CONTENT));

        card = Settings.box(c, LinearLayout.VERTICAL);
        int p = Settings.dp(c, 16);
        card.setPadding(p, p, p, p);
        TextView title = Settings.text(c, name, 15, Settings.DIM);
        title.setSingleLine();
        card.addView(title);
        LinearLayout gauges = Settings.box(c, LinearLayout.HORIZONTAL);
        gauges.setPadding(0, p / 2, 0, p / 2);
        in = gauge(gauges, "Game fps", INK);
        out = gauge(gauges, "Shown fps", Settings.ACCENT);
        charge = gauge(gauges, "Battery", INK);
        heat = gauge(gauges, "Battery °C", INK);
        card.addView(gauges);
        LinearLayout rows = Settings.box(c, LinearLayout.VERTICAL);
        Settings.fill(rows, game, true, capture, what -> { if ("size".equals(what)) host.resolution(); else if ("fps".equals(what)) tick(); else apply(); });
        ScrollView scroll = new ScrollView(c);
        scroll.setVerticalScrollBarEnabled(false);
        scroll.addView(rows);
        card.addView(scroll, new LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, 0, 1));
        LinearLayout foot = Settings.box(c, LinearLayout.HORIZONTAL);
        foot.setPadding(0, p / 2, 0, 0);
        foot.addView(Settings.button(c, capture ? "Stop Feather" : "Exit game", false, host::exit), new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1));
        LinearLayout.LayoutParams back = new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1);
        back.leftMargin = p / 2;
        foot.addView(Settings.button(c, "Back to game", true, () -> open(false)), back);
        card.addView(foot);
        card.setVisibility(GONE);
        card.setClickable(true);
        addView(card, new LayoutParams(Settings.dp(c, 360), LayoutParams.MATCH_PARENT));
        setOnClickListener(v -> open(false));
        setClickable(false);
        x = Prefs.get(null, "x", Settings.dp(c, 12));
        y = Prefs.get(null, "y", Settings.dp(c, 60));
    }

    private static TextView gauge(LinearLayout to, String name, int color) {
        Context c = to.getContext();
        LinearLayout g = Settings.box(c, LinearLayout.VERTICAL);
        TextView v = Settings.text(c, "–", 30, color);
        v.setTypeface(Settings.NUMBERS);
        g.addView(v);
        g.addView(Settings.text(c, name, 11, Settings.DIM));
        to.addView(g, new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1));
        return v;
    }

    /** Again after the screen turned: keeps the icon on it. */
    void place() { place(x, y); }

    private android.util.DisplayMetrics screen() {
        android.util.DisplayMetrics m = new android.util.DisplayMetrics();
        getContext().getSystemService(android.hardware.display.DisplayManager.class).getDisplay(android.view.Display.DEFAULT_DISPLAY).getRealMetrics(m);
        return m;
    }

    private void place(int nx, int ny) {
        android.util.DisplayMetrics m = screen();
        int s = Settings.dp(getContext(), 64);
        x = Math.max(0, Math.min(nx, m.widthPixels - s));
        y = Math.max(0, Math.min(ny, m.heightPixels - s));
        host.move(x, y);
    }

    boolean isOpen() { return open; }

    void open(boolean on) {
        open = on;
        bubble.setVisibility(on ? GONE : VISIBLE);
        card.setVisibility(on ? VISIBLE : GONE);
        setClickable(on);
        host.panel(on);
        if (!on) return;
        // on the icon's side of the screen
        android.util.DisplayMetrics m = screen();
        boolean right = x > m.widthPixels / 2;
        int w = Math.min(Settings.dp(getContext(), 360), m.widthPixels), r = Settings.dp(getContext(), 22);
        LayoutParams p = (LayoutParams) card.getLayoutParams();
        p.width = w;
        p.gravity = right ? Gravity.RIGHT : Gravity.LEFT;
        card.setLayoutParams(p);
        GradientDrawable d = new GradientDrawable(GradientDrawable.Orientation.TOP_BOTTOM, new int[] { 0xF5122029, 0xF50A0D12 });
        d.setCornerRadii(right ? new float[] { r, r, 0, 0, 0, 0, r, r } : new float[] { 0, 0, r, r, r, r, 0, 0 });
        card.setBackground(d);
        card.setAlpha(0);  // no slide from outside: over a SurfaceView Android skips what lay there at the layout
        card.animate().alpha(1).setDuration(150);
        tick();
    }

    /** The settings to the engine. */
    void apply() { if (host.engine() != 0) Engine.config(host.engine(), Prefs.mult(game), Prefs.sharp(game) / 100f); }

    /** Is this point (of the screen) on the icon? */
    boolean covers(float px, float py) { return open || (px >= x && py >= y && px < x + bubble.getWidth() && py < y + bubble.getHeight()); }

    private void tick() {
        h.removeCallbacks(tick);
        if (!isAttachedToWindow()) return;
        boolean on = Prefs.fps(game) && host.engine() != 0;
        fps.setVisibility(on ? VISIBLE : INVISIBLE);
        if (on) { float[] f = Engine.stats(host.engine()); fps.setText(Math.round(f[0]) + " → " + Math.round(f[1])); }
        if (open) {
            float[] f = host.engine() != 0 ? Engine.stats(host.engine()) : new float[2];
            in.setText("" + Math.round(f[0]));
            out.setText("" + Math.round(f[1]));
            android.content.Intent b = getContext().registerReceiver(null, new android.content.IntentFilter(android.content.Intent.ACTION_BATTERY_CHANGED));
            if (b != null) {
                charge.setText(b.getIntExtra("level", 0) * 100 / Math.max(1, b.getIntExtra("scale", 100)) + "%");
                heat.setText("" + Math.round(b.getIntExtra("temperature", 0) / 10f));
            }
        }
        h.postDelayed(tick, 1000);
    }

    @Override protected void onAttachedToWindow() { super.onAttachedToWindow(); tick(); }
    @Override protected void onDetachedFromWindow() { super.onDetachedFromWindow(); h.removeCallbacks(tick); }
}
