package org.feather.framegen;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.IOException;
import java.io.InputStream;
import java.util.concurrent.TimeUnit;

/** su, as Magisk, KernelSU and APatch have it. */
final class Root {
    static final String HOW = "Allow Feather in the app that manages root (Magisk: Superuser, Feather's switch there or +; KernelSU and APatch: the list of apps), and try again.";
    private static final String GRANTED = "feather:root";
    private static Boolean found;

    /** Is there a su to be seen? KernelSU and APatch show it only to apps that are allowed. */
    static synchronized boolean found() {
        if (found == null) {
            found = false;
            String path = System.getenv("PATH");
            if (path != null) for (String d : path.split(":")) if (new File(d, "su").exists()) found = true;
        }
        return found;
    }

    /** The command for root that runs another as the shell user, as adb does: the helper needs no more than that. Where su cannot change to that user, it runs as root.
     *  First out of the app's process group, which Android ends with the app, and safe from the low memory killer as adb's processes are. */
    static String asShell(String command) {
        String quoted = "'" + command.replace("'", "'\\''") + "'";
        return "for g in /sys/fs/cgroup /dev/cg2_bpf /acct; do [ -e $g/cgroup.procs ] && echo $$ >$g/cgroup.procs; done 2>/dev/null; echo -950 2>/dev/null >/proc/$$/oom_score_adj; cd /; "
            + "if [ \"$(su 2000 -c 'id -u' 2>/dev/null </dev/null)\" = 2000 ]; then su 2000 -c " + quoted + "; else sh -c " + quoted + "; fi";
    }

    /** Runs a command as root and returns what it printed; null: not allowed. IOException: there is no su. Magisk before 31.1 asks the user: waits for the answer, a minute at most. */
    static String run(String command) throws IOException, InterruptedException {
        Process p = new ProcessBuilder("su", "-c", "echo " + GRANTED + "; " + command).redirectErrorStream(true).start();
        Thread limit = new Thread(() -> { try { if (!p.waitFor(60, TimeUnit.SECONDS)) p.destroy(); } catch (InterruptedException e) { /* not needed any more */ } });
        limit.start();
        ByteArrayOutputStream o = new ByteArrayOutputStream();
        try (InputStream i = p.getInputStream()) {
            p.getOutputStream().close();
            byte[] b = new byte[4096];
            for (int n; (n = i.read(b)) > 0; ) o.write(b, 0, n);
        } catch (IOException e) { /* stopped after the minute */ }
        p.waitFor();
        limit.interrupt();
        String out = o.toString();
        int at = out.indexOf(GRANTED);
        return at < 0 ? null : out.substring(at + GRANTED.length()).trim();
    }
    private Root() { }
}
