package org.feather.framegen;

import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.PendingIntent;
import android.app.RemoteInput;
import android.app.Service;
import android.content.Intent;
import android.graphics.drawable.Icon;
import android.os.Bundle;
import android.os.Handler;
import android.os.IBinder;
import android.os.Looper;
import android.util.Log;
import io.github.muntashirakon.adb.android.AdbMdns;
import java.net.InetAddress;

/** Pairs with this phone's wireless debugging. The code is on a dialog of Android's settings that closes when one leaves it, so it is typed in a notification. */
public class PairService extends Service {
    static final String CHANNEL = "feather";
    private AdbMdns find;
    private String host;
    private int port = -1;
    private final Handler h = new Handler(Looper.getMainLooper());

    static void channel(android.content.Context c) { c.getSystemService(NotificationManager.class).createNotificationChannel(new NotificationChannel(CHANNEL, "Pairing and capture", NotificationManager.IMPORTANCE_HIGH)); }

    private Notification note(String text, boolean ask) {
        Notification.Builder b = new Notification.Builder(this, CHANNEL).setSmallIcon(R.drawable.note).setContentTitle("Feather pairing").setContentText(text)
            .setStyle(new Notification.BigTextStyle().bigText(text)).setOnlyAlertOnce(!ask);
        if (ask) {
            PendingIntent p = PendingIntent.getForegroundService(this, 1, new Intent(this, PairService.class), PendingIntent.FLAG_UPDATE_CURRENT | (android.os.Build.VERSION.SDK_INT >= 31 ? PendingIntent.FLAG_MUTABLE : 0));
            b.addAction(new Notification.Action.Builder(Icon.createWithResource(this, R.drawable.note), "Enter code", p).addRemoteInput(new RemoteInput.Builder("code").setLabel("6 digits").build()).build());
        }
        return b.build();
    }
    private void show(String text, boolean ask) { getSystemService(NotificationManager.class).notify(1, note(text, ask)); }

    @Override public int onStartCommand(Intent i, int flags, int id) {
        channel(this);
        startForeground(1, note(port > 0 ? "Pairing…" : "Open “Pair device with pairing code” in Wireless debugging.", false));
        Bundle r = i == null ? null : RemoteInput.getResultsFromIntent(i);
        if (r != null && r.getCharSequence("code") != null) { pair(r.getCharSequence("code").toString().trim()); return START_NOT_STICKY; }
        if (find == null) {
            find = new AdbMdns(this, AdbMdns.SERVICE_TYPE_TLS_PAIRING, (InetAddress a, int p) -> h.post(() -> {
                if (p <= 0 || a == null || p == port) return;
                host = a.getHostAddress(); port = p;
                show("Pairing found. Type the 6 digits of the dialog here.", true);
            }));
            find.start();
        }
        return START_NOT_STICKY;
    }

    private void pair(String code) {
        String to = host;
        int p = port;
        new Thread(() -> {
            String done;
            try {
                if (p <= 0) done = "The pairing dialog is closed. Open it again.";
                else if (!Adb.get(this).pair(to, p, code)) done = "That did not work. Open the pairing dialog again for a new code.";
                else { String e = Helper.start(this); done = e == null ? "Paired, and the helper runs. Go back to Feather and pick a game." : "Paired. " + e; }
            } catch (Throwable e) { Log.w("feather", "pair", e); done = "Pairing failed: open the dialog again for a new code. (" + e.getMessage() + ")"; }
            String text = done;
            h.post(() -> end(text));
        }).start();
    }

    private void end(String text) {
        stopForeground(STOP_FOREGROUND_DETACH);
        show(text, false);
        stopSelf();
    }
    @Override public void onTimeout(int id) { end("Pairing took too long. Start it again in Feather."); }
    @Override public void onDestroy() { if (find != null) find.stop(); super.onDestroy(); }
    @Override public IBinder onBind(Intent i) { return null; }
}
