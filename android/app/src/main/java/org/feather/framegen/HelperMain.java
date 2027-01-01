package org.feather.framegen;

import android.annotation.SuppressLint;
import android.app.ActivityManager;
import android.content.ContentResolver;
import android.content.Context;
import android.content.IContentProvider;
import android.net.Uri;
import android.os.Binder;
import android.os.Bundle;
import android.os.IBinder;
import android.os.Looper;
import java.io.File;
import java.lang.reflect.Method;

/** Feather's own helper: a process of the shell user, started with app_process, with root or over wireless debugging. It stays until the phone restarts, and gives itself to the app each time
 *  the app starts. Arguments: the app's uid, its version. */
@SuppressLint({ "PrivateApi", "BlockedPrivateApi", "DiscouragedPrivateApi", "SoonBlockedPrivateApi" })
public final class HelperMain {
    private static volatile IBinder token;

    /** Finds the app's provider as the shell does: by the activity manager, without an app process of its own. */
    private static final class Resolver extends ContentResolver {
        private final Object am;
        private final Method get;
        Resolver(Context c) throws ReflectiveOperationException {
            super(c);
            am = ActivityManager.class.getMethod("getService").invoke(null);
            get = am.getClass().getMethod("getContentProviderExternal", String.class, int.class, IBinder.class, String.class);
        }
        @SuppressWarnings("unused") protected IContentProvider acquireProvider(Context c, String name) {
            try {
                Object holder = get.invoke(am, name, 0, new Binder(), "feather");
                return holder == null ? null : (IContentProvider) holder.getClass().getField("provider").get(holder);
            } catch (ReflectiveOperationException e) { return null; }
        }
        @SuppressWarnings("unused") protected IContentProvider acquireUnstableProvider(Context c, String name) { return acquireProvider(c, name); }
        @SuppressWarnings("unused") public boolean releaseProvider(IContentProvider p) { return true; }
        @SuppressWarnings("unused") public boolean releaseUnstableProvider(IContentProvider p) { return true; }
        @SuppressWarnings("unused") public void unstableProviderDied(IContentProvider p) { }
    }

    public static void main(String[] args) {
        int uid = Integer.parseInt(args[0]);
        String version = args[1], apk = System.getenv("CLASSPATH");
        Looper.prepareMainLooper();
        try {
            GameService.Shell shell = new GameService.Shell();
            GameService game = new GameService(uid) {
                @Override public void attach(IBinder t) {
                    super.attach(t);
                    try { t.linkToDeath(() -> { close(); token = null; }, 0); token = t; } catch (Exception e) { token = null; }
                }
            };
            Resolver resolver = new Resolver(shell);
            ActivityManager am = shell.getSystemService(ActivityManager.class);
            Method importance = ActivityManager.class.getMethod("getUidImportance", int.class);
            Thread t = new Thread(() -> {
                while (new File(apk).exists()) {  // an update or removal of the app ends the helper
                    try {
                        if (token == null && (int) importance.invoke(am, uid) < ActivityManager.RunningAppProcessInfo.IMPORTANCE_GONE) {
                            Bundle b = new Bundle();
                            b.putBinder("game", game);
                            b.putString("version", version);
                            resolver.call(Uri.parse("content://" + BuildConfig.APPLICATION_ID + ".helper"), "game", null, b);
                        }
                    } catch (Throwable e) { e.printStackTrace(); }
                    try { Thread.sleep(1000); } catch (InterruptedException e) { break; }
                }
                game.close();
                System.exit(0);
            });
            t.start();
        } catch (Throwable e) { e.printStackTrace(); System.exit(1); }
        Looper.loop();
    }
    private HelperMain() { }
}
