package org.feather.framegen;

import android.view.Surface;

/** cpp/engine.c. */
final class Engine {
    static { System.loadLibrary("feather_app"); }
    static native long create(int w, int h, float hz);
    static native void destroy(long engine);
    static native Surface input(long engine);
    static native boolean resize(long engine, int w, int h);
    static native void output(long engine, Surface surface);
    static native void config(long engine, int mult, float sharp);
    static native float[] stats(long engine);
    static native int middle(long engine);
    private Engine() { }
}
