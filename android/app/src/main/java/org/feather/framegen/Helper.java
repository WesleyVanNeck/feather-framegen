package org.feather.framegen;

import android.content.ComponentName;
import android.content.Context;
import android.content.ServiceConnection;
import android.content.pm.PackageManager;
import android.os.Binder;
import android.os.Build;
import android.os.Handler;
import android.os.IBinder;
import android.os.Looper;
import android.util.Log;
import io.github.muntashirakon.adb.AdbPairingRequiredException;
import rikka.shizuku.Shizuku;

/** Gets the game service: Feather's own helper, started with root or over wireless debugging, or Shizuku's. */
final class Helper {
    interface Got { void game(IGame g, String error); }  // on the main thread; one of the two is null

    private static final Handler h = new Handler(Looper.getMainLooper());
    private static final Binder token = new Binder();
    private static IGame own, shizuku;
    static Runnable changed;  // the first page looks again

    static synchronized boolean running() { return own != null && own.asBinder().pingBinder(); }

    /** From the helper itself, by HelperProvider. */
    static synchronized void received(IGame g, String version) {
        if (g == null) return;
        try {
            if (!String.valueOf(BuildConfig.VERSION_CODE).equals(version)) { g.destroy(); return; }  // of another version of the app
            g.attach(token);
            own = g;
            g.asBinder().linkToDeath(() -> { Runnable r = changed; if (r != null) h.post(r); }, 0);
            Helper.class.notifyAll();
            if (changed != null) h.post(changed);
        } catch (android.os.RemoteException e) { Log.w("feather", "helper", e); }
    }

    static void get(Context c, Got got) { if (Prefs.method() == Prefs.SHIZUKU) shizuku(got); else own(c, got); }

    private static void own(Context c, Got got) {
        Context app = c.getApplicationContext();
        new Thread(() -> {
            String error = null;
            try { if (!await(running() ? 0 : 1200)) error = Prefs.method() == Prefs.ROOT ? root(app) : start(app); }  // one that runs already comes by itself within a second
            catch (AdbPairingRequiredException e) { error = "This phone does not know Feather yet: pair it on Feather's first page."; }
            catch (Throwable e) { Log.w("feather", "adb", e); error = "Wireless debugging did not answer. Turn it on in the developer options, with Wi-Fi on, and try again.\n(" + e + ")"; }
            String why = error;
            IGame g;
            synchronized (Helper.class) { g = why == null ? own : null; }
            h.post(() -> got.game(g, why));
        }).start();
    }

    private static boolean await(long ms) throws InterruptedException {
        long end = System.currentTimeMillis() + ms;
        synchronized (Helper.class) {
            while (!running()) { long left = end - System.currentTimeMillis(); if (left <= 0) return false; Helper.class.wait(left); }
            return true;
        }
    }

    /** Starts the helper through this phone's adb: null, or what went wrong. */
    static String start(Context c) throws Exception {
        Adb adb = Adb.get(c);
        try { adb.disconnect(); } catch (java.io.IOException e) { /* was not connected */ }
        if (Build.VERSION.SDK_INT < 30) return "Wireless debugging needs Android 11. Use Shizuku, or the command for a computer in Feather's README.";
        if (!adb.connectTls(c, 10000)) return "Wireless debugging was not found. Turn it on in the developer options, with Wi-Fi on.";
        String out = adb.run(command(c));
        boolean ok = await(10000);
        try { adb.disconnect(); } catch (java.io.IOException e) { /* closed */ }
        return ok ? null : "The helper did not start. " + out;
    }

    /** Starts the helper with root: null, or what went wrong. */
    private static String root(Context c) throws Exception {
        String out;
        try { out = Root.run(Root.asShell(command(c))); }
        catch (java.io.IOException e) { Prefs.rooted(false); return "No su was found. " + Root.HOW; }  // KernelSU and APatch hide it from apps that are not allowed
        if (out == null) { Prefs.rooted(false); return "Feather did not get root. " + Root.HOW; }
        boolean ok = await(10000);
        Prefs.rooted(ok);
        return ok ? null : "The helper did not start. " + out;
    }

    /** setsid: it outlives the adb connection, or su. rm: another user's log cannot be written. */
    static String command(Context c) {
        return "rm -f /data/local/tmp/feather.log; CLASSPATH='" + c.getApplicationInfo().sourceDir + "' setsid app_process /system/bin --nice-name=feather_helper " + HelperMain.class.getName() + " " + android.os.Process.myUid() + " " + BuildConfig.VERSION_CODE
            + " </dev/null >/data/local/tmp/feather.log 2>&1 & sleep 1";
    }

    private static Got waiting;
    private static final Shizuku.UserServiceArgs ARGS = new Shizuku.UserServiceArgs(new ComponentName(BuildConfig.APPLICATION_ID, GameService.class.getName()))
        .daemon(false).processNameSuffix("game").version(BuildConfig.VERSION_CODE);
    private static final ServiceConnection CONN = new ServiceConnection() {
        @Override public void onServiceConnected(ComponentName n, IBinder b) { shizuku = IGame.Stub.asInterface(b); answer(shizuku, null); }
        @Override public void onServiceDisconnected(ComponentName n) { shizuku = null; }
    };
    private static void answer(IGame g, String error) { Got w = waiting; waiting = null; if (w != null) h.post(() -> w.game(g, error)); }

    static boolean shizukuReady() {
        try { return Shizuku.pingBinder() && !Shizuku.isPreV11() && Shizuku.checkSelfPermission() == PackageManager.PERMISSION_GRANTED; } catch (RuntimeException e) { return false; }
    }

    private static void shizuku(Got got) {
        if (!shizukuReady()) { got.game(null, "Shizuku is not running, or did not allow Feather yet. See Feather's first page."); return; }
        if (shizuku != null && shizuku.asBinder().pingBinder()) { got.game(shizuku, null); return; }
        waiting = got;
        try { Shizuku.bindUserService(ARGS, CONN); } catch (RuntimeException e) { answer(null, "Shizuku: " + e.getMessage()); return; }
        h.postDelayed(() -> { if (waiting == got) answer(null, "Shizuku did not start Feather's service."); }, 10000);
    }
    private Helper() { }
}
