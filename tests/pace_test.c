/* The pacing against made-up games: the pictures must move in even steps. SPDX-License-Identifier: MIT */
#include "../common/pace.h"
#include <stdio.h>
#include <stdlib.h>

/* a game of fps with jitter (s) on a screen of hz; mult as pace_t's: the mean step error in vsyncs of content time after 2 s, *per: pictures a game frame */
static double run(double fps, double jitter, double hz, int mult, double *per)
{
    struct pace p = { 0 };
    double q[64], real[64], vs = 1 / hz, err = 0, prev = -1, pics = 0;
    int n = 0, count = 0;
    long made = 0;
    srand(1);
    for (long v = 0; v < (long)(10 * hz); v++) {
        double now = (double)v * vs + 0.0031;
        for (;;) {
            double at = (double)made / fps, came = at + jitter * ((double)rand() / RAND_MAX);
            if (at + jitter > now) break;
            q[n] = pace_frame(&p, came); real[n++] = at; made++;
        }
        double m = pace_moment(&p, now);
        int i = 0;
        while (i + 1 < n && q[i + 1] <= m) i++;
        for (int j = i; j < n; j++) { q[j - i] = q[j]; real[j - i] = real[j]; }
        n -= i;
        if (n > 60) return 99;
        double t = n > 1 ? pace_t(&p, q[0], q[1], m, vs, mult) : 0, c = n > 1 ? real[0] + t * (real[1] - real[0]) : real[0];
        if (now > 2) { if (c != prev) pics++; err += fabs((c - prev) / vs - 1); count++; }
        prev = c;
    }
    *per = pics / (8 * fps);
    return err / count;
}

int main(void)
{
    static const struct { double fps, jit, hz; int mult; double per, max; } c[] = {
        { 60, 0, 120, 0, 2, 0.05 }, { 60, 0.003, 120, 0, 2, 0.05 }, { 60, 0.003, 120, 2, 2, 0.05 }, { 30, 0.004, 120, 0, 4, 0.05 }, { 30, 0.004, 60, 2, 2, 0.05 },
        { 45, 0.003, 120, 0, 120 / 45., 0.25 }, { 40, 0, 120, 0, 3, 0.05 }, { 30, 0.002, 120, 2, 2, 1.1 }, { 60, 0.002, 60, 0, 1, 0.1 }, { 50, 0.002, 144, 0, 2.88, 0.25 },
    };
    int bad = 0;
    for (unsigned i = 0; i < sizeof c / sizeof *c; i++) {
        double per, e = run(c[i].fps, c[i].jit, c[i].hz, c[i].mult, &per);
        int ok = e <= c[i].max && fabs(per - c[i].per) < 0.12 * c[i].per;
        printf("%s %3.0f fps +-%.0f ms on %3.0f Hz x%d: %.2f pictures a frame, step error %.3f\n", ok ? "ok  " : "FAIL", c[i].fps, c[i].jit * 1000, c[i].hz, c[i].mult, per, e);
        bad += !ok;
    }
    return bad != 0;
}
