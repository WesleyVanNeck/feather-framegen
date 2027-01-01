package org.feather.framegen;

import android.content.Context;
import android.os.Build;
import io.github.muntashirakon.adb.AbsAdbConnectionManager;
import io.github.muntashirakon.adb.AdbStream;
import java.io.ByteArrayInputStream;
import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.InputStream;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.security.KeyFactory;
import java.security.KeyPair;
import java.security.KeyPairGenerator;
import java.security.PrivateKey;
import java.security.Signature;
import java.security.cert.Certificate;
import java.security.cert.CertificateFactory;
import java.security.spec.PKCS8EncodedKeySpec;

/** This phone's own adb, over wireless debugging. The key is made on the phone and stays in the app's private files. */
final class Adb extends AbsAdbConnectionManager {
    private final PrivateKey key;
    private final Certificate cert;

    private Adb(Context c) throws Exception {
        setApi(Build.VERSION.SDK_INT);
        File k = new File(c.getFilesDir(), "adb.key"), x = new File(c.getFilesDir(), "adb.crt");
        if (!k.exists() || !x.exists()) {
            KeyPairGenerator g = KeyPairGenerator.getInstance("RSA");
            g.initialize(2048);
            KeyPair p = g.generateKeyPair();
            Files.write(x.toPath(), certificate(p));
            Files.write(k.toPath(), p.getPrivate().getEncoded());
        }
        key = KeyFactory.getInstance("RSA").generatePrivate(new PKCS8EncodedKeySpec(Files.readAllBytes(k.toPath())));
        cert = CertificateFactory.getInstance("X.509").generateCertificate(new ByteArrayInputStream(Files.readAllBytes(x.toPath())));
    }
    private static Adb one;
    static synchronized Adb get(Context c) throws Exception { if (one == null) one = new Adb(c); return one; }

    @Override protected PrivateKey getPrivateKey() { return key; }
    @Override protected Certificate getCertificate() { return cert; }
    @Override protected String getDeviceName() { return "Feather"; }

    /** Runs a command and returns what it printed. */
    String run(String command) throws Exception {
        try (AdbStream s = openStream("shell:" + command)) {
            ByteArrayOutputStream o = new ByteArrayOutputStream();
            byte[] b = new byte[4096];
            try (InputStream i = s.openInputStream()) { for (int n; (n = i.read(b)) > 0; ) o.write(b, 0, n); }
            catch (java.io.IOException e) { /* adb closes the stream at the end */ }
            return o.toString();
        }
    }

    /* a self-signed certificate, which adb wants round the key: DER by hand, as Android has no public class that makes one */
    private static byte[] der(int tag, byte[]... parts) {
        ByteArrayOutputStream v = new ByteArrayOutputStream(), o = new ByteArrayOutputStream();
        for (byte[] p : parts) v.write(p, 0, p.length);
        int n = v.size();
        o.write(tag);
        if (n > 255) { o.write(0x82); o.write(n >> 8); } else if (n > 127) o.write(0x81);
        o.write(n);
        o.write(v.toByteArray(), 0, n);
        return o.toByteArray();
    }
    private static byte[] certificate(KeyPair p) throws Exception {
        byte[] sha256rsa = der(0x30, new byte[] { 6, 9, 0x2A, (byte) 0x86, 0x48, (byte) 0x86, (byte) 0xF7, 0x0D, 1, 1, 0x0B, 5, 0 });
        byte[] name = der(0x30, der(0x31, der(0x30, new byte[] { 6, 3, 0x55, 4, 3 }, der(0x0C, "Feather".getBytes(StandardCharsets.UTF_8)))));
        byte[] dates = der(0x30, der(0x17, "200101000000Z".getBytes(StandardCharsets.UTF_8)), der(0x17, "491231235959Z".getBytes(StandardCharsets.UTF_8)));
        byte[] body = der(0x30, der(0xA0, new byte[] { 2, 1, 2 }), new byte[] { 2, 1, 1 }, sha256rsa, name, dates, name, p.getPublic().getEncoded());
        Signature s = Signature.getInstance("SHA256withRSA");
        s.initSign(p.getPrivate());
        s.update(body);
        return der(0x30, body, sha256rsa, der(3, new byte[] { 0 }, s.sign()));
    }
}
