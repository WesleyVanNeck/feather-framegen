package org.feather.framegen;

import android.annotation.TargetApi;
import android.app.Notification;
import android.app.PendingIntent;
import android.app.Service;
import android.content.Context;
import android.content.Intent;
import android.content.pm.ServiceInfo;
import android.graphics.PixelFormat;
import android.graphics.drawable.Icon;
import android.hardware.display.DisplayManager;
import android.hardware.display.VirtualDisplay;
import android.media.projection.MediaProjection;
import android.media.projection.MediaProjectionManager;
import android.os.Handler;
import android.os.IBinder;
import android.os.Looper;
import android.util.DisplayMetrics;
import android.view.Display;
import android.view.Gravity;
import android.view.Surface;
import android.view.SurfaceHolder;
import android.view.SurfaceView;
import android.view.View;
import android.view.WindowManager;
import android.widget.Toast;

/** Without any helper: the game runs as ever, its picture is captured and drawn over it with more frames. The game's own resolution stays. Android 14, that can capture one app
 *  alone: a capture of the whole screen has our own pictures in it. */
@TargetApi(34)
public class CaptureService extends Service implements Floating.Host, SurfaceHolder.Callback {
    private final Handler h = new Handler(Looper.getMainLooper());
    private MediaProjection projection;
    private VirtualDisplay display;
    private long engine;
    private String game;
    private int cw, ch, vw, vh;  // the app's size, and the picture's
    private WindowManager wm;
    private SurfaceView picture;
    private View marker;
    private Floating floating;
    private WindowManager.LayoutParams floatAt;
    private boolean ended;

    @Override public int onStartCommand(Intent i, int flags, int id) {
        if (i == null || "stop".equals(i.getAction())) { stopSelf(); return START_NOT_STICKY; }
        PairService.channel(this);
        PendingIntent stop = PendingIntent.getService(this, 2, new Intent(this, CaptureService.class).setAction("stop"), PendingIntent.FLAG_IMMUTABLE);
        startForeground(2, new Notification.Builder(this, PairService.CHANNEL).setSmallIcon(R.drawable.note).setContentTitle("Feather is making frames")
            .addAction(new Notification.Action.Builder(Icon.createWithResource(this, R.drawable.note), "Stop", stop).build()).build(), ServiceInfo.FOREGROUND_SERVICE_TYPE_MEDIA_PROJECTION);
        OverlayService o = OverlayService.on;
        if (projection != null || o == null) { if (o == null) stopSelf(); return START_NOT_STICKY; }
        game = i.getStringExtra("game");
        projection = getSystemService(MediaProjectionManager.class).getMediaProjection(i.getIntExtra("code", 0), i.getParcelableExtra("data", Intent.class));
        projection.registerCallback(new MediaProjection.Callback() {
            @Override public void onStop() { stopSelf(); }
            @Override public void onCapturedContentResize(int w, int ht) { cw = w; ch = ht; resolution(); }
            @Override public void onCapturedContentVisibilityChanged(boolean on) { if (picture != null) { picture.setVisibility(on ? View.VISIBLE : View.GONE); floating.setVisibility(on ? View.VISIBLE : View.GONE); } }
        }, h);
        wm = o.getSystemService(WindowManager.class);
        DisplayMetrics m = new DisplayMetrics();
        Display d = getSystemService(DisplayManager.class).getDisplay(Display.DEFAULT_DISPLAY);
        d.getRealMetrics(m);
        cw = m.widthPixels; ch = m.heightPixels;
        int[] s = Prefs.size(game, cw, ch);
        vw = s[0]; vh = s[1];
        engine = Engine.create(vw, vh, PlayerActivity.fastest(d).getRefreshRate());
        if (engine == 0) { say("Feather cannot run on this phone's GPU."); return START_NOT_STICKY; }
        display = projection.createVirtualDisplay("Feather", vw, vh, m.densityDpi, DisplayManager.VIRTUAL_DISPLAY_FLAG_AUTO_MIRROR, Engine.input(engine), null, h);
        String name = i.getStringExtra("name");
        // is our own window in the capture? then it is of the whole screen
        marker = new View(o);
        marker.setBackgroundColor(0xFFFF00FF);
        int px = Settings.dp(o, 24);
        wm.addView(marker, params(px, px, WindowManager.LayoutParams.FLAG_NOT_TOUCHABLE, Gravity.CENTER));
        h.postDelayed(() -> {
            if (ended) return;
            boolean first = near(0xFF00FF);
            marker.setBackgroundColor(0xFF00FF00);
            h.postDelayed(() -> {
                if (ended) return;
                boolean whole = first && near(0x00FF00);
                wm.removeView(marker);
                marker = null;
                if (whole) say("Choose “A single app” instead of the whole screen, and pick the game."); else overlay(o, name);
            }, 500);
        }, 700);
        return START_NOT_STICKY;
    }

    private boolean near(int c) {
        int p = Engine.middle(engine);
        return p >= 0 && Math.abs((p >> 16 & 255) - (c >> 16 & 255)) < 60 && Math.abs((p >> 8 & 255) - (c >> 8 & 255)) < 60 && Math.abs((p & 255) - (c & 255)) < 60;
    }

    private static WindowManager.LayoutParams params(int w, int h, int flags, int gravity) {
        WindowManager.LayoutParams p = new WindowManager.LayoutParams(w, h, WindowManager.LayoutParams.TYPE_ACCESSIBILITY_OVERLAY, WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE
            | WindowManager.LayoutParams.FLAG_LAYOUT_IN_SCREEN | WindowManager.LayoutParams.FLAG_LAYOUT_NO_LIMITS | WindowManager.LayoutParams.FLAG_HARDWARE_ACCELERATED | flags, PixelFormat.TRANSLUCENT);
        p.gravity = gravity;
        p.layoutInDisplayCutoutMode = WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_ALWAYS;
        return p;
    }

    private void overlay(Context o, String name) {
        picture = new SurfaceView(o);
        picture.getHolder().addCallback(this);
        WindowManager.LayoutParams p = params(WindowManager.LayoutParams.MATCH_PARENT, WindowManager.LayoutParams.MATCH_PARENT, WindowManager.LayoutParams.FLAG_NOT_TOUCHABLE, Gravity.FILL);
        p.setFitInsetsTypes(0);
        p.preferredDisplayModeId = PlayerActivity.fastest(getSystemService(DisplayManager.class).getDisplay(Display.DEFAULT_DISPLAY)).getModeId();
        wm.addView(picture, p);
        floating = new Floating(o, game, name, true, this);
        floatAt = params(WindowManager.LayoutParams.WRAP_CONTENT, WindowManager.LayoutParams.WRAP_CONTENT, 0, Gravity.TOP | Gravity.LEFT);
        floatAt.setFitInsetsTypes(0);
        wm.addView(floating, floatAt);
        floating.place();
        floating.apply();
    }

    @Override public void surfaceCreated(SurfaceHolder s) { }
    @Override public void surfaceChanged(SurfaceHolder s, int f, int w, int ht) {
        s.getSurface().setFrameRate(PlayerActivity.fastest(getSystemService(DisplayManager.class).getDisplay(Display.DEFAULT_DISPLAY)).getRefreshRate(), Surface.FRAME_RATE_COMPATIBILITY_DEFAULT);
        if (engine != 0) Engine.output(engine, s.getSurface());
        if (floating != null) floating.place();
    }
    @Override public void surfaceDestroyed(SurfaceHolder s) { if (engine != 0) Engine.output(engine, null); }

    @Override public long engine() { return engine; }
    @Override public void move(int x, int y) { if (floating.isOpen()) return; floatAt.x = x; floatAt.y = y; wm.updateViewLayout(floating, floatAt); }
    @Override public void panel(boolean open) {
        floatAt.width = floatAt.height = open ? WindowManager.LayoutParams.MATCH_PARENT : WindowManager.LayoutParams.WRAP_CONTENT;
        if (open) floatAt.x = floatAt.y = 0;
        wm.updateViewLayout(floating, floatAt);
        if (!open) floating.place();
    }
    @Override public void exit() { stopSelf(); }

    @Override public void resolution() {
        if (display == null || cw <= 0 || ch <= 0) return;
        int[] s = Prefs.size(game, cw, ch);
        if (s[0] == vw && s[1] == vh) return;
        vw = s[0]; vh = s[1];
        display.setSurface(null);
        if (!Engine.resize(engine, vw, vh)) { stopSelf(); return; }
        display.resize(vw, vh, getResources().getConfiguration().densityDpi);
        display.setSurface(Engine.input(engine));
    }

    private void say(String s) { Toast.makeText(this, s, Toast.LENGTH_LONG).show(); stopSelf(); }

    @Override public void onDestroy() {
        ended = true;
        for (View v : new View[] { floating, picture, marker }) if (v != null) try { wm.removeViewImmediate(v); } catch (IllegalArgumentException e) { /* the service that held it is gone */ }
        if (display != null) display.release();
        if (projection != null) projection.stop();
        if (engine != 0) Engine.destroy(engine);
        engine = 0;
        super.onDestroy();
    }
    @Override public IBinder onBind(Intent i) { return null; }
}
