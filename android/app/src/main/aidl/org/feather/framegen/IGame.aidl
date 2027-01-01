package org.feather.framegen;

import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.Surface;

/** The part that runs as Android's shell user, started with root, over wireless debugging or by Shizuku. */
interface IGame {
    void destroy() = 16777114;  // Shizuku's number for it
    /** Opens a display of w x h on the surface and starts the app on it; returns the display's id. */
    int start(in Surface surface, int w, int h, int dpi, float hz, String component) = 1;
    /** Another resolution, and the surface for it, with the game running. */
    void resize(in Surface surface, int w, int h, int dpi) = 7;
    /** false: the display goes off, and the game pauses. */
    void visible(boolean on) = 2;
    void stop() = 3;
    /** false: the app closed itself, and nothing is on its display any more. */
    boolean alive() = 8;
    oneway void motion(in MotionEvent event) = 4;
    oneway void key(in KeyEvent event) = 5;
    /** The app's life: when it ends, so does the game's display. */
    void attach(IBinder token) = 6;
}
