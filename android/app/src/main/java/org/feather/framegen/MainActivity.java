package org.feather.framegen;

import android.Manifest;
import android.annotation.SuppressLint;
import android.app.Activity;
import android.app.AlertDialog;
import android.content.Intent;
import android.content.pm.ActivityInfo;
import android.content.pm.ApplicationInfo;
import android.content.pm.PackageManager;
import android.content.pm.ResolveInfo;
import android.content.res.Configuration;
import android.graphics.drawable.Drawable;
import android.media.projection.MediaProjectionManager;
import android.os.Build;
import android.os.Bundle;
import android.provider.Settings.Global;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.widget.HorizontalScrollView;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;
import java.util.ArrayList;
import java.util.List;
import rikka.shizuku.Shizuku;

/** The games as cards, the picked one's settings, and Start. */
public class MainActivity extends Activity {
    private static final class Item { String name, component, pkg; Drawable icon; int orientation, color; boolean game; }
    private final List<Item> items = new ArrayList<>();
    private LinearLayout setup, cards, rows;
    private TextView title, chip, start;
    private Item picked, asked;  // asked: waits for the capture's consent
    private final Shizuku.OnBinderReceivedListener binder = () -> runOnUiThread(this::state);
    private final Shizuku.OnRequestPermissionResultListener allowed = (code, result) -> runOnUiThread(this::state);

    @Override protected void onCreate(Bundle state) {
        super.onCreate(state);
        int p = Settings.dp(this, 16);
        LinearLayout page = Settings.box(this, LinearLayout.VERTICAL);
        page.setBackground(new android.graphics.drawable.GradientDrawable(android.graphics.drawable.GradientDrawable.Orientation.TOP_BOTTOM, new int[] { 0xFF10242A, Settings.BACK, Settings.BACK }));
        page.setFitsSystemWindows(true);
        LinearLayout top = Settings.box(this, LinearLayout.HORIZONTAL);
        top.setGravity(Gravity.CENTER_VERTICAL);
        top.setPadding(p, p, p, p / 2);
        TextView name = Settings.text(this, "Feather", 24, Settings.INK);
        name.setTypeface(Settings.BOLD);
        top.addView(name, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1));
        chip = Settings.button(this, "", false, this::method);
        chip.setTextSize(14);
        top.addView(chip);
        page.addView(top);
        LinearLayout body = Settings.box(this, LinearLayout.VERTICAL);
        setup = Settings.box(this, LinearLayout.VERTICAL);
        setup.setBackground(Settings.round(this, 18, Settings.CARD));
        setup.setPadding(p, p, p, p);
        LinearLayout.LayoutParams sp = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        sp.setMargins(p, p / 2, p, p / 2);
        body.addView(setup, sp);
        HorizontalScrollView strip = new HorizontalScrollView(this);
        strip.setHorizontalScrollBarEnabled(false);
        strip.setClipToPadding(false);
        strip.setPadding(p, p / 2, p, p / 2);
        cards = Settings.box(this, LinearLayout.HORIZONTAL);
        strip.addView(cards);
        body.addView(strip);
        title = Settings.text(this, "", 20, Settings.INK);
        title.setTypeface(Settings.BOLD);
        title.setPadding(p, p / 2, p, p * 3 / 4);
        body.addView(title);
        rows = Settings.box(this, LinearLayout.VERTICAL);
        rows.setPadding(p, 0, p, p);
        body.addView(rows);
        ScrollView scroll = new ScrollView(this);
        scroll.setVerticalScrollBarEnabled(false);
        scroll.addView(body);
        page.addView(scroll, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, 0, 1));
        start = Settings.button(this, "Start", true, () -> { if (picked != null) open(picked); });
        start.setTextSize(18);
        start.setMinHeight(Settings.dp(this, 56));
        LinearLayout.LayoutParams bp = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        bp.setMargins(p, p / 2, p, p / 2);
        page.addView(start, bp);
        setContentView(page);
        Shizuku.addBinderReceivedListenerSticky(binder);
        Shizuku.addRequestPermissionResultListener(allowed);
        new Thread(this::load).start();
    }
    @Override protected void onDestroy() { super.onDestroy(); Shizuku.removeBinderReceivedListener(binder); Shizuku.removeRequestPermissionResultListener(allowed); }
    @Override protected void onResume() { super.onResume(); Helper.changed = () -> runOnUiThread(this::state); state(); pick(picked); }
    @Override protected void onPause() { super.onPause(); Helper.changed = null; }

    private boolean listed(Item x) { int l = Prefs.listed(x.pkg); return l == 1 || l == 0 && x.game; }

    /** The cards: the games, and one to add others. */
    private void cards() {
        cards.removeAllViews();
        Item first = null;
        boolean there = false;
        for (Item x : items) if (listed(x)) { if (first == null) first = x; there |= x == picked; cards.addView(card(x, x.name, x.icon, x.color, () -> pick(x))); }
        cards.addView(card(null, "Add apps", null, Settings.TILE, this::add));
        pick(there ? picked : first);
    }

    private View card(Item x, String name, Drawable icon, int color, Runnable tap) {
        LinearLayout c = Settings.box(this, LinearLayout.VERTICAL);
        int p = Settings.dp(this, 14), s = Settings.dp(this, 72);
        c.setGravity(Gravity.CENTER);
        c.setPadding(p, p, p, p);
        c.setTag(x);
        if (icon != null) { ImageView i = new ImageView(this); i.setImageDrawable(icon); c.addView(i, new LinearLayout.LayoutParams(s, s)); }
        else { TextView t = Settings.text(this, "+", 44, Settings.ACCENT); t.setGravity(Gravity.CENTER); c.addView(t, new LinearLayout.LayoutParams(s, s)); }
        TextView t = Settings.text(this, name, 14, Settings.INK);
        t.setGravity(Gravity.CENTER);
        t.setMaxLines(2);
        t.setEllipsize(android.text.TextUtils.TruncateAt.END);
        t.setPadding(0, p, 0, 0);
        c.addView(t);
        c.setOnClickListener(v -> tap.run());
        c.setBackground(back(color, false));
        LinearLayout.LayoutParams l = new LinearLayout.LayoutParams(Settings.dp(this, 136), Settings.dp(this, 176));
        l.rightMargin = Settings.dp(this, 10);
        c.setLayoutParams(l);
        return c;
    }
    private Drawable back(int color, boolean on) {
        android.graphics.drawable.GradientDrawable d = Settings.round(this, 20, color, Settings.CARD);
        if (on) d.setStroke(Settings.dp(this, 2), Settings.ACCENT);
        return Settings.pressed(this, 20, d);
    }

    private void pick(Item x) {
        picked = x;
        for (int i = 0; i < cards.getChildCount(); i++) { View v = cards.getChildAt(i); Item y = (Item) v.getTag(); v.setBackground(back(y == null ? Settings.TILE : y.color, y != null && y == x)); }
        title.setText(x == null ? "No games yet: add an app" : x.name);
        start.setEnabled(x != null);
        start.setAlpha(x != null ? 1 : 0.4f);
        rows.removeAllViews();
        if (x != null) Settings.fill(rows, x.pkg, false, Prefs.method() == Prefs.CAPTURE, w -> { });
    }

    private void add() {
        String[] n = new String[items.size()];
        boolean[] on = new boolean[n.length];
        for (int i = 0; i < n.length; i++) { n[i] = items.get(i).name; on[i] = listed(items.get(i)); }
        new AlertDialog.Builder(this).setTitle("Apps on the first page").setMultiChoiceItems(n, on, (d, i, v) -> Prefs.listed(items.get(i).pkg, v))
            .setPositiveButton("Done", null).setOnDismissListener(d -> cards()).show();
    }

    /** The middle colour of an icon, darkened, for its card. */
    private static int color(Drawable d) {
        android.graphics.Bitmap b = android.graphics.Bitmap.createBitmap(24, 24, android.graphics.Bitmap.Config.ARGB_8888);
        android.graphics.Rect old = d.copyBounds();
        d.setBounds(0, 0, 24, 24);
        d.draw(new android.graphics.Canvas(b));
        d.setBounds(old);
        double r = 0, g = 0, l = 0, n = 0.001;
        for (int i = 0; i < 576; i++) {
            int c = b.getPixel(i % 24, i / 24), R = c >> 16 & 255, G = c >> 8 & 255, B = c & 255;
            double w = (c >>> 24) / 255.0 * (8 + Math.max(R, Math.max(G, B)) - Math.min(R, Math.min(G, B)));  // colourful ones count more
            r += w * R; g += w * G; l += w * B; n += w;
        }
        return 0xFF000000 | (int) (r / n * 0.6) << 16 | (int) (g / n * 0.6) << 8 | (int) (l / n * 0.6);
    }

    private void load() {
        PackageManager pm = getPackageManager();
        List<Item> l = new ArrayList<>();
        for (ResolveInfo r : pm.queryIntentActivities(new Intent(Intent.ACTION_MAIN).addCategory(Intent.CATEGORY_LAUNCHER), 0)) {
            ActivityInfo a = r.activityInfo;
            if (a.packageName.equals(getPackageName())) continue;
            Item x = new Item();
            x.name = String.valueOf(r.loadLabel(pm)); x.pkg = a.packageName; x.component = a.packageName + "/" + a.name;
            x.icon = r.loadIcon(pm); x.orientation = a.screenOrientation; x.game = a.applicationInfo.category == ApplicationInfo.CATEGORY_GAME; x.color = color(x.icon);
            l.add(x);
        }
        l.sort((a, b) -> a.game != b.game ? (a.game ? -1 : 1) : a.name.compareToIgnoreCase(b.name));
        runOnUiThread(() -> { items.clear(); items.addAll(l); cards(); });
    }

    private void say(String s) { setup.addView(Settings.text(this, s, 14, Settings.DIM)); }
    private void button(String s, Runnable r) {
        LinearLayout.LayoutParams p = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        p.topMargin = Settings.dp(this, 10);
        setup.addView(Settings.button(this, s, false, r), p);
    }

    /** How games run. */
    private void method() {
        String[] n = { "Feather's helper\nLowers the resolution; pair once", "Shizuku\nLowers the resolution; needs the Shizuku app", "Screen capture\nOnly adds frames; no adb", "Root\nLowers the resolution; Magisk, KernelSU or APatch" };
        new AlertDialog.Builder(this).setTitle("How games run").setSingleChoiceItems(n, Prefs.method(), (d, i) -> { Prefs.method(i); d.dismiss(); state(); pick(picked); }).show();
    }

    /** The chip at the top, and what is still to be set up. */
    private void state() {
        int m = Prefs.method();
        setup.removeAllViews();
        boolean ready;
        if (m == Prefs.HELPER) {
            ready = Helper.running();
            if (!ready) {
                say("Once: turn on Wireless debugging in Android's developer options (Android 11 or newer, Wi-Fi on), press Pair, and type the code in Feather's notification.\n\nAfter a restart of the phone: turn on Wireless debugging again and press Start helper.");
                button("Pair", this::pair);
                button("Start helper", this::helper);
            }
        } else if (m == Prefs.ROOT) {
            ready = Helper.running() || Prefs.rooted();
            if (!ready) {
                say("Once: allow Feather in the app that manages root, then press Use root.\n\n• Magisk 31.1 or newer: Superuser, then +\n• Older Magisk: it asks when you press Use root\n• KernelSU and APatch: the list of apps\n\nNothing to do after a restart of the phone.");
                button("Use root", this::helper);
            }
        } else if (m == Prefs.SHIZUKU) {
            ready = Helper.shizukuReady();
            if (!ready) { say("Start Shizuku in its own app, then allow Feather."); button("Allow in Shizuku", this::allow); }
        } else {
            ready = OverlayService.on != null;
            say("Only adds frames: the game keeps its own resolution, so it does not run faster itself. Android 14 or newer. When Android asks, choose “A single app” and pick the game.");
            if (!ready) button("Turn on Feather overlay", () -> startActivity(new Intent(android.provider.Settings.ACTION_ACCESSIBILITY_SETTINGS)));
        }
        setup.setVisibility(setup.getChildCount() > 0 ? View.VISIBLE : View.GONE);
        chip.setText((m == Prefs.HELPER ? "Helper" : m == Prefs.ROOT ? "Root" : m == Prefs.SHIZUKU ? "Shizuku" : "Capture") + (ready ? " ready" : " not set up"));
        chip.setTextColor(ready ? Settings.ACCENT : 0xFFFFC46B);
    }

    private void helper() { Helper.get(this, (g, e) -> { if (isFinishing()) return; if (e != null) alert(e); state(); }); }

    private void alert(String s) { new AlertDialog.Builder(this).setMessage(s).setPositiveButton(android.R.string.ok, null).show(); }

    @SuppressLint("InlinedApi") private void pair() {
        if (Build.VERSION.SDK_INT < 30) { alert("Wireless debugging needs Android 11."); return; }
        if (Build.VERSION.SDK_INT >= 33 && checkSelfPermission(Manifest.permission.POST_NOTIFICATIONS) != PackageManager.PERMISSION_GRANTED) { requestPermissions(new String[] { Manifest.permission.POST_NOTIFICATIONS }, 1); return; }
        startForegroundService(new Intent(this, PairService.class));
        boolean dev = Global.getInt(getContentResolver(), Global.DEVELOPMENT_SETTINGS_ENABLED, 0) != 0;
        Bundle at = new Bundle();  // scrolls to Wireless debugging, where Android's own settings app is used
        at.putString(":settings:fragment_args_key", "toggle_adb_wireless");
        try { startActivity(new Intent(dev ? android.provider.Settings.ACTION_APPLICATION_DEVELOPMENT_SETTINGS : android.provider.Settings.ACTION_DEVICE_INFO_SETTINGS).putExtra(":settings:fragment_args_key", "toggle_adb_wireless").putExtra(":settings:show_fragment_args", at)); } catch (RuntimeException e) { alert("Open Android's developer options yourself."); }
        if (!dev) android.widget.Toast.makeText(this, "First tap “Build number” seven times", android.widget.Toast.LENGTH_LONG).show();
    }
    @Override public void onRequestPermissionsResult(int code, String[] p, int[] r) {
        super.onRequestPermissionsResult(code, p, r);
        if (r.length > 0 && r[0] == PackageManager.PERMISSION_GRANTED) pair(); else alert("The pairing code is typed in a notification, so Feather needs to show one.");
    }

    private void allow() {
        try { if (Shizuku.pingBinder()) { Shizuku.requestPermission(1); return; } } catch (RuntimeException e) { /* not there */ }
        alert("Shizuku is not running. Install it, and start it in its app.");
    }

    private boolean landscape(Item x) {
        int t = Prefs.turn(x.pkg);
        if (t != 0) return t == 1;
        switch (x.orientation) {
            case ActivityInfo.SCREEN_ORIENTATION_LANDSCAPE: case ActivityInfo.SCREEN_ORIENTATION_REVERSE_LANDSCAPE: case ActivityInfo.SCREEN_ORIENTATION_SENSOR_LANDSCAPE: case ActivityInfo.SCREEN_ORIENTATION_USER_LANDSCAPE: return true;
            case ActivityInfo.SCREEN_ORIENTATION_PORTRAIT: case ActivityInfo.SCREEN_ORIENTATION_REVERSE_PORTRAIT: case ActivityInfo.SCREEN_ORIENTATION_SENSOR_PORTRAIT: case ActivityInfo.SCREEN_ORIENTATION_USER_PORTRAIT: return false;
            default: return x.game || getResources().getConfiguration().orientation == Configuration.ORIENTATION_LANDSCAPE;
        }
    }

    private void open(Item x) {
        if (Prefs.method() != Prefs.CAPTURE) {
            startActivity(new Intent(this, PlayerActivity.class).putExtra("component", x.component).putExtra("name", x.name).putExtra("landscape", landscape(x)));
            return;
        }
        if (Build.VERSION.SDK_INT < 34) { alert("Screen capture mode needs Android 14: older versions cannot capture one app alone."); return; }
        if (OverlayService.on == null) { alert("Turn on Feather overlay in Android's accessibility settings first. If Android refuses: App info of Feather, the menu at the top, “Allow restricted settings”."); return; }
        asked = x;
        startActivityForResult(getSystemService(MediaProjectionManager.class).createScreenCaptureIntent(), 1);
    }

    @Override protected void onActivityResult(int request, int result, Intent data) {
        super.onActivityResult(request, result, data);
        if (request == 1 && result == RESULT_OK && asked != null)
            startForegroundService(new Intent(this, CaptureService.class).putExtra("code", result).putExtra("data", data).putExtra("game", asked.pkg).putExtra("name", asked.name));
        asked = null;
    }
}
