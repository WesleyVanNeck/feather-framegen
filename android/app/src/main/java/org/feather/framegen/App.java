package org.feather.framegen;

import android.app.Application;
import android.content.Context;

public class App extends Application {
    static Context context;
    @Override protected void attachBaseContext(Context base) { super.attachBaseContext(base); context = this; }
}
