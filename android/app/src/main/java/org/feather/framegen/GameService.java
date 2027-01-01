package org.feather.framegen;

import android.annotation.SuppressLint;
import android.content.AttributionSource;
import android.content.Context;
import android.content.ContextWrapper;
import android.hardware.display.DisplayManager;
import android.hardware.display.VirtualDisplay;
import android.hardware.display.VirtualDisplayConfig;
import android.os.Binder;
import android.os.Build;
import android.os.IBinder;
import android.os.Process;
import android.util.Log;
import android.view.InputEvent;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.Surface;
import java.io.ByteArrayOutputStream;
import java.io.InputStream;
import java.lang.reflect.Method;

/** Runs as the shell user, not in the app: a display for the game, the game on it, and the touches to it. */
@SuppressLint({ "PrivateApi", "BlockedPrivateApi", "DiscouragedPrivateApi", "SoonBlockedPrivateApi" })
public class GameService extends IGame.Stub {
    private static final int TOUCH = 1 << 6, DESTROY_CONTENT = 1 << 8, TRUSTED = 1 << 10, OWN_GROUP = 1 << 11, ALWAYS_UNLOCKED = 1 << 12, NO_TOUCH_FEEDBACK = 1 << 13,
        OWN_FOCUS = 1 << 14, DEVICE_GROUP = 1 << 15;  // hidden in DisplayManager
    private int app = -1;  // the only uid that may call
    private VirtualDisplay display;
    private Surface surface;
    private Object input;
    private Method inject, setDisplay;

    /** Shizuku's constructor: it gives the binder to its app alone. */
    public GameService() { }

    GameService(int uid) { app = uid; }

    /** The shell's context: the display service checks that the package belongs to the caller. */
    static class Shell extends ContextWrapper {
        Shell() throws ReflectiveOperationException { super(system()); }
        private static Context system() throws ReflectiveOperationException {
            Class<?> t = Class.forName("android.app.ActivityThread");
            Object now = t.getMethod("currentActivityThread").invoke(null);
            if (now == null) now = t.getMethod("systemMain").invoke(null);
            return (Context) t.getMethod("getSystemContext").invoke(now);
        }
        @Override public String getPackageName() { return "com.android.shell"; }
        @Override public String getOpPackageName() { return "com.android.shell"; }
        @Override public Context getApplicationContext() { return this; }
        @Override public AttributionSource getAttributionSource() { return new AttributionSource.Builder(Process.myUid()).setPackageName("com.android.shell").build(); }
        @Override public int getDeviceId() { return 0; }
    }

    private void check() { if (app != -1 && Binder.getCallingUid() != app) throw new SecurityException("not Feather"); }

    @Override public void attach(IBinder token) { check(); }

    @Override public synchronized int start(Surface s, int w, int h, int dpi, float hz, String component) {
        check();
        long id = Binder.clearCallingIdentity();
        try {
            close();
            var ctor = DisplayManager.class.getDeclaredConstructor(Context.class);
            ctor.setAccessible(true);
            DisplayManager dm = ctor.newInstance(new Shell());
            int flags = DisplayManager.VIRTUAL_DISPLAY_FLAG_PUBLIC | DisplayManager.VIRTUAL_DISPLAY_FLAG_PRESENTATION | DisplayManager.VIRTUAL_DISPLAY_FLAG_OWN_CONTENT_ONLY | TOUCH | DESTROY_CONTENT;
            if (Build.VERSION.SDK_INT >= 33) flags |= TRUSTED | OWN_GROUP | ALWAYS_UNLOCKED | NO_TOUCH_FEEDBACK;
            if (Build.VERSION.SDK_INT >= 34) {
                flags |= OWN_FOCUS | DEVICE_GROUP;
                display = dm.createVirtualDisplay(new VirtualDisplayConfig.Builder("Feather", w, h, dpi).setSurface(s).setFlags(flags).setRequestedRefreshRate(hz).build());
            } else display = dm.createVirtualDisplay("Feather", w, h, dpi, s, flags);
            if (display == null) throw new IllegalStateException("Android gave no display");
            surface = s;
            int d = display.getDisplay().getDisplayId();
            String out = run("am", "start", "--display", "" + d, "--windowingMode", "1", "-a", "android.intent.action.MAIN", "-c", "android.intent.category.LAUNCHER", "-f", "0x10000000", "-n", component);
            if (out.contains("Error") || out.contains("Exception")) { close(); throw new IllegalStateException(out.trim()); }
            return d;
        } catch (IllegalStateException e) {
            throw e;
        } catch (Throwable e) {
            Log.e("feather", "start", e);
            close();
            Throwable c = e.getCause() != null ? e.getCause() : e;
            throw new IllegalStateException(c.toString());  // one of the few that cross the binder
        } finally { Binder.restoreCallingIdentity(id); }
    }

    @Override public synchronized void resize(Surface s, int w, int h, int dpi) {
        check();
        if (display == null) return;
        display.setSurface(null);
        display.resize(w, h, dpi);
        display.setSurface(s);
        if (surface != null) surface.release();
        surface = s;
    }

    private static String run(String... cmd) throws Exception {
        java.lang.Process p = new ProcessBuilder(cmd).redirectErrorStream(true).start();
        p.getOutputStream().close();
        ByteArrayOutputStream o = new ByteArrayOutputStream();
        byte[] b = new byte[4096];
        try (InputStream i = p.getInputStream()) { for (int n; (n = i.read(b)) > 0; ) o.write(b, 0, n); }
        p.waitFor();
        return o.toString();
    }

    @Override public synchronized void visible(boolean on) { check(); if (display != null) display.setSurface(on ? surface : null); }

    @Override public synchronized boolean alive() {
        check();
        if (display == null) return false;
        long id = Binder.clearCallingIdentity();
        try {
            int d = display.getDisplay().getDisplayId();
            var where = Class.forName("android.app.TaskInfo").getField("displayId");
            for (Object t : new Shell().getSystemService(android.app.ActivityManager.class).getRunningTasks(100)) if (where.getInt(t) == d) return true;
            return false;
        } catch (Throwable e) { Log.w("feather", "alive", e); return true; }  // unknown: goes on
        finally { Binder.restoreCallingIdentity(id); }
    }

    @Override public synchronized void stop() { check(); close(); }

    synchronized void close() {
        if (display != null) display.release();
        if (surface != null) surface.release();
        display = null;
        surface = null;
    }

    private void send(InputEvent e) {
        VirtualDisplay d;
        synchronized (this) { d = display; }
        if (d == null) return;
        long id = Binder.clearCallingIdentity();
        try {
            if (inject == null) {
                Class<?> c;
                try { c = Class.forName("android.hardware.input.InputManagerGlobal"); } catch (ClassNotFoundException x) { c = Class.forName("android.hardware.input.InputManager"); }
                input = c.getDeclaredMethod("getInstance").invoke(null);
                setDisplay = InputEvent.class.getMethod("setDisplayId", int.class);
                inject = c.getMethod("injectInputEvent", InputEvent.class, int.class);
            }
            setDisplay.invoke(e, d.getDisplay().getDisplayId());
            inject.invoke(input, e, 0);  // 0: does not wait for the game
        } catch (ReflectiveOperationException x) { Log.e("feather", "input", x); }
        finally { Binder.restoreCallingIdentity(id); }
    }

    @Override public void motion(MotionEvent e) { check(); send(e); }
    @Override public void key(KeyEvent e) { check(); send(e); }

    @Override public void destroy() { check(); close(); System.exit(0); }
}
