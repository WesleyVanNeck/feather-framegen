package org.feather.framegen;

import android.annotation.SuppressLint;
import android.app.Activity;
import android.app.AlertDialog;
import android.content.Intent;
import android.content.pm.ActivityInfo;
import android.graphics.Matrix;
import android.os.Build;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.os.RemoteException;
import android.view.Display;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.Surface;
import android.view.SurfaceHolder;
import android.view.SurfaceView;
import android.view.View;
import android.view.WindowInsets;
import android.view.WindowInsetsController;
import android.view.WindowManager;
import android.widget.FrameLayout;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

/** Shows a game that runs on a display of its own, at its own resolution, and passes on the touches. */
public class PlayerActivity extends Activity implements SurfaceHolder.Callback, Floating.Host {
    private SurfaceView view;
    private FrameLayout root;
    private Floating floating;
    private String component, game, name;
    private boolean landscape, started, shown, toFloating, gone;
    private long engine;
    private IGame helper;
    private int vw, vh;  // the game's display
    private final Handler h = new Handler(Looper.getMainLooper());
    private final ExecutorService calls = Executors.newSingleThreadExecutor();  // the calls to the helper that wait, in order

    @Override protected void onCreate(Bundle state) {
        super.onCreate(state);
        Intent i = getIntent();
        component = i.getStringExtra("component");
        name = i.getStringExtra("name");
        landscape = i.getBooleanExtra("landscape", true);
        if (component == null || state != null) { finish(); return; }  // state: Android ended the app, and the game with it
        game = component.substring(0, component.indexOf('/'));
        setRequestedOrientation(landscape ? ActivityInfo.SCREEN_ORIENTATION_SENSOR_LANDSCAPE : ActivityInfo.SCREEN_ORIENTATION_PORTRAIT);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        WindowManager.LayoutParams p = getWindow().getAttributes();
        p.preferredDisplayModeId = fastest(getDisplay0()).getModeId();
        getWindow().setAttributes(p);
        root = new FrameLayout(this);
        view = new SurfaceView(this);
        view.getHolder().addCallback(this);
        root.addView(view);
        floating = new Floating(this, game, name, false, this);
        root.addView(floating, new FrameLayout.LayoutParams(FrameLayout.LayoutParams.WRAP_CONTENT, FrameLayout.LayoutParams.WRAP_CONTENT));
        setContentView(root);
        root.setFocusable(true);
        root.requestFocus();
        floating.place();
        immersive();
    }

    @SuppressWarnings("deprecation") private Display getDisplay0() { return getWindowManager().getDefaultDisplay(); }

    /** The screen's highest rate at the size it has now. */
    static Display.Mode fastest(Display d) {
        Display.Mode best = d.getMode();
        for (Display.Mode m : d.getSupportedModes())
            if (m.getPhysicalWidth() == best.getPhysicalWidth() && m.getPhysicalHeight() == best.getPhysicalHeight() && m.getRefreshRate() > best.getRefreshRate()) best = m;
        return best;
    }

    @SuppressWarnings("deprecation") private void immersive() {
        if (Build.VERSION.SDK_INT >= 30) {
            getWindow().setDecorFitsSystemWindows(false);
            WindowInsetsController c = getWindow().getDecorView().getWindowInsetsController();
            if (c != null) { c.setSystemBarsBehavior(WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE); c.hide(WindowInsets.Type.systemBars()); }
        } else getWindow().getDecorView().setSystemUiVisibility(View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY | View.SYSTEM_UI_FLAG_FULLSCREEN | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION
            | View.SYSTEM_UI_FLAG_LAYOUT_STABLE | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION);
    }
    @Override public void onWindowFocusChanged(boolean on) { super.onWindowFocusChanged(on); if (on) immersive(); }

    @Override public void surfaceCreated(SurfaceHolder s) { }
    @Override public void surfaceChanged(SurfaceHolder s, int format, int w, int ht) {
        if (Build.VERSION.SDK_INT >= 30) s.getSurface().setFrameRate(fastest(getDisplay0()).getRefreshRate(), Surface.FRAME_RATE_COMPATIBILITY_DEFAULT);
        shown = true;
        floating.place();
        if (engine != 0) { Engine.output(engine, s.getSurface()); on(true); }
        else if ((w > ht) == landscape) start(w, ht);
        else h.postDelayed(() -> { if (shown && !started && view.getWidth() > 0) start(view.getWidth(), view.getHeight()); }, 1000);  // a screen that does not turn
    }
    @Override public void surfaceDestroyed(SurfaceHolder s) { shown = false; if (engine != 0) { Engine.output(engine, null); on(false); } }

    /** The game pauses while it is not seen: its display goes off. */
    private void on(boolean on) { call(g -> g.visible(on)); }

    private interface Call { void to(IGame g) throws RemoteException; }
    private void call(Call c) { IGame g = helper; if (g != null && !calls.isShutdown()) calls.execute(() -> { try { c.to(g); } catch (RemoteException e) { runOnUiThread(() -> fail(Prefs.method() == Prefs.ROOT ? "The helper stopped. Press Start again." : "The helper stopped. Start it again on Feather's first page.")); } }); }

    private int dpi() { return Math.max(72, Math.round(getResources().getConfiguration().densityDpi * (float) Math.min(vw, vh) / Math.min(view.getWidth(), view.getHeight()))); }

    private void start(int w, int ht) {
        if (started) return;
        started = true;
        int[] s = Prefs.size(game, w, ht);
        vw = s[0]; vh = s[1];
        float hz = fastest(getDisplay0()).getRefreshRate(), limit = Prefs.limit(game);
        engine = Engine.create(vw, vh, hz);
        if (engine == 0) { fail("Feather cannot run on this phone's GPU: it needs OpenGL ES 3 with half float targets."); return; }
        floating.apply();
        Engine.output(engine, view.getHolder().getSurface());
        Surface in = Engine.input(engine);
        int dpi = dpi();
        Helper.get(this, (g, error) -> {
            if (gone) return;
            if (g == null) { fail(error); return; }
            helper = g;
            calls.execute(() -> {
                try { g.start(in, vw, vh, dpi, limit > 0 ? limit : hz, component); in.release(); if (!shown) g.visible(false); h.postDelayed(this::look, 4000); }
                catch (RemoteException | RuntimeException e) { runOnUiThread(() -> fail(name + " did not start on a display of its own:\n" + e.getMessage())); }
            });
        });
    }

    /** Closes with the game. */
    private void look() {
        if (gone) return;
        call(g -> { boolean on = g.alive(); runOnUiThread(() -> { if (on) h.postDelayed(this::look, 2000); else finish(); }); });
    }

    private void fail(String why) {
        if (gone || isFinishing()) return;
        new AlertDialog.Builder(this).setMessage(why).setPositiveButton(android.R.string.ok, null).setOnDismissListener(d -> finish()).show();
    }

    @Override public long engine() { return engine; }
    @Override public void move(int x, int y) {
        if (floating.isOpen()) return;
        FrameLayout.LayoutParams p = (FrameLayout.LayoutParams) floating.getLayoutParams();  // no translation: over a SurfaceView only a layout tells Android what is to be drawn
        p.leftMargin = x; p.topMargin = y;
        floating.setLayoutParams(p);
    }
    @Override public void panel(boolean open) {
        FrameLayout.LayoutParams p = (FrameLayout.LayoutParams) floating.getLayoutParams();
        p.width = p.height = open ? FrameLayout.LayoutParams.MATCH_PARENT : FrameLayout.LayoutParams.WRAP_CONTENT;
        if (open) p.leftMargin = p.topMargin = 0;
        floating.setLayoutParams(p);
        if (!open) floating.place();
    }
    @Override public void exit() { finish(); }

    /** Another resolution while the game runs. */
    @Override public void resolution() {
        if (engine == 0 || helper == null) return;
        int[] s = Prefs.size(game, view.getWidth(), view.getHeight());
        if (s[0] == vw && s[1] == vh) return;
        vw = s[0]; vh = s[1];
        int w = vw, ht = vh, dpi = dpi();
        long e = engine;
        // the display lets go of the old surface before it is gone
        call(g -> { g.visible(false); if (!Engine.resize(e, w, ht)) throw new RemoteException(); Surface in = Engine.input(e); g.resize(in, w, ht, dpi); in.release(); });
    }

    @Override public boolean dispatchTouchEvent(MotionEvent e) {
        if (floating == null) return super.dispatchTouchEvent(e);
        if (e.getActionMasked() == MotionEvent.ACTION_DOWN) toFloating = floating.covers(e.getX(), e.getY());
        if (toFloating) return super.dispatchTouchEvent(e);
        forward(e, true);
        return true;
    }
    @Override public boolean dispatchGenericMotionEvent(MotionEvent e) {
        if (floating == null || floating.isOpen()) return super.dispatchGenericMotionEvent(e);
        forward(e, e.isFromSource(android.view.InputDevice.SOURCE_CLASS_POINTER));
        return true;
    }

    private void forward(MotionEvent e, boolean scale) {
        if (helper == null || view.getWidth() == 0) return;
        MotionEvent c = MotionEvent.obtain(e);
        if (scale) { Matrix m = new Matrix(); m.setScale((float) vw / view.getWidth(), (float) vh / view.getHeight()); c.transform(m); }
        try { helper.motion(c); } catch (RemoteException x) { /* call() tells */ }
        c.recycle();
    }

    @SuppressLint("RestrictedApi")
    @Override public boolean dispatchKeyEvent(KeyEvent e) {
        int k = e.getKeyCode();
        if (floating != null && floating.isOpen()) { if (k == KeyEvent.KEYCODE_BACK && e.getAction() == KeyEvent.ACTION_UP) floating.open(false); return true; }
        if (helper == null || k == KeyEvent.KEYCODE_VOLUME_UP || k == KeyEvent.KEYCODE_VOLUME_DOWN || k == KeyEvent.KEYCODE_VOLUME_MUTE) return super.dispatchKeyEvent(e);
        try { helper.key(e); } catch (RemoteException x) { /* call() tells */ }
        return true;
    }

    /** Another game was picked while one runs: that one goes. */
    @Override protected void onNewIntent(Intent i) {
        super.onNewIntent(i);
        String c = i.getStringExtra("component");
        if (c == null || c.equals(component)) return;
        finish();
        Intent again = new Intent(i).setFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        new Handler(Looper.getMainLooper()).postDelayed(() -> App.context.startActivity(again), 500);
    }

    @Override protected void onDestroy() {
        gone = true;
        super.onDestroy();
        long e = engine;
        IGame g = helper;
        engine = 0;
        helper = null;
        calls.execute(() -> { try { if (g != null) g.stop(); } catch (RemoteException x) { /* gone already */ } if (e != 0) Engine.destroy(e); });
        calls.shutdown();
    }
}
