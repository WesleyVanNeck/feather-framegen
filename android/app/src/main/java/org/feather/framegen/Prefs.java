package org.feather.framegen;

import android.content.Context;
import android.content.SharedPreferences;

/** The settings: the app's, and each game's own where it has any. */
final class Prefs {
    static final int HELPER = 0, SHIZUKU = 1, CAPTURE = 2, ROOT = 3;             // method
    static final int[] LINES = { 0, 1440, 1080, 900, 720, 540, 480, 360 };       // resolution: the short side, 0 is the screen's own
    static final int[] MULTS = { 1, 2, 3, 4, 0 };                                // Engine.config
    static final String[] MULT_NAMES = { "Off", "×2", "×3", "×4", "Max" };
    static final int[] LIMITS = { 0, 30, 40, 45, 60 };

    private static SharedPreferences p() { return App.context.getSharedPreferences("feather", Context.MODE_PRIVATE); }
    /** Until one is chosen: root, on a phone that shows a su. */
    static int method() { return p().getInt("method", Root.found() ? ROOT : HELPER); }
    static void method(int v) { p().edit().putInt("method", v).apply(); }

    /** Root worked the last time. */
    static boolean rooted() { return p().getBoolean("rooted", false); }
    static void rooted(boolean v) { p().edit().putBoolean("rooted", v).apply(); }

    /** game: its package, or null for the default of all games */
    static int get(String game, String key, int def) { int d = p().getInt(key, def); return game == null ? d : p().getInt(key + "/" + game, d); }
    static void set(String game, String key, int v) { p().edit().putInt(game == null ? key : key + "/" + game, v).apply(); }
    static int lines(String g) { return get(g, "lines", 720); }
    static int mult(String g) { return get(g, "mult", 2); }
    /** The quick choices: name, what it is, resolution, frame generation. */
    static final String[][] PRESETS = { { "Speed", "540p · max" }, { "Balanced", "720p · ×2" }, { "Quality", "Screen · ×2" } };
    private static final int[][] PRESET = { { 540, 0 }, { 720, 2 }, { 0, 2 } };
    static int preset(String g) { for (int i = 0; i < PRESET.length; i++) if (lines(g) == PRESET[i][0] && mult(g) == PRESET[i][1]) return i; return -1; }
    static void preset(String g, int i) { set(g, "lines", PRESET[i][0]); set(g, "mult", PRESET[i][1]); }
    /** Is it among the games of the first page? 0: when Android calls it a game, 1: yes, 2: no */
    static int listed(String g) { return p().getInt("listed/" + g, 0); }
    static void listed(String g, boolean on) { p().edit().putInt("listed/" + g, on ? 1 : 2).apply(); }
    static int sharp(String g) { return get(g, "sharp", 100); }  // %
    static int limit(String g) { return get(g, "limit", 0); }
    static int turn(String g) { return get(g, "turn", 0); }  // 0: as the app says, 1: landscape, 2: portrait
    static boolean fps(String g) { return get(g, "fps", 1) != 0; }

    /** The picture's size for a screen of w x h: { width, height }, multiples of 4. */
    static int[] size(String g, int w, int h) {
        int l = lines(g), s = Math.min(w, h);
        if (l == 0 || l >= s) return new int[] { w, h };
        return new int[] { Math.round(w * (float) l / s / 4) * 4, Math.round(h * (float) l / s / 4) * 4 };
    }
    private Prefs() { }
}
