package org.feather.framegen;

import android.content.ContentProvider;
import android.content.ContentValues;
import android.database.Cursor;
import android.net.Uri;
import android.os.Binder;
import android.os.Bundle;
import android.os.Process;

/** Where the helper gives its binder to the app. */
public class HelperProvider extends ContentProvider {
    @Override public Bundle call(String method, String arg, Bundle extras) {
        int uid = Binder.getCallingUid();
        if ((uid == Process.SHELL_UID || uid == Process.ROOT_UID) && "game".equals(method) && extras != null) Helper.received(IGame.Stub.asInterface(extras.getBinder("game")), extras.getString("version"));
        return null;
    }
    @Override public boolean onCreate() { return true; }
    @Override public Cursor query(Uri u, String[] p, String s, String[] a, String o) { return null; }
    @Override public String getType(Uri u) { return null; }
    @Override public Uri insert(Uri u, ContentValues v) { return null; }
    @Override public int delete(Uri u, String s, String[] a) { return 0; }
    @Override public int update(Uri u, ContentValues v, String s, String[] a) { return 0; }
}
