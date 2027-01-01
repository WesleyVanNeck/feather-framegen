package org.feather.framegen;

import android.accessibilityservice.AccessibilityService;
import android.content.Intent;
import android.view.accessibility.AccessibilityEvent;

/** Its windows may lie over a game and let the touches through, which Android gives to no other kind of app. It listens to nothing. */
public class OverlayService extends AccessibilityService {
    static OverlayService on;
    @Override protected void onServiceConnected() { on = this; if (Helper.changed != null) Helper.changed.run(); }
    @Override public boolean onUnbind(Intent i) { on = null; stopService(new Intent(this, CaptureService.class)); return false; }
    @Override public void onAccessibilityEvent(AccessibilityEvent e) { }
    @Override public void onInterrupt() { }
}
