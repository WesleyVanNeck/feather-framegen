/* Which picture to show at a vsync: the game's frame times smoothed, and a moment between two frames. Times in seconds. SPDX-License-Identifier: MIT */
#ifndef PACE_H
#define PACE_H
#include <math.h>

#define PACE_GAP 0.1  /* frames further apart than this are no motion: a menu, a pause */

struct pace {
    int n;        /* frames since the last gap */
    double iv;    /* time between two frames */
    double jit;   /* how far off their times are */
    double raw, last;  /* the newest frame's time: as it came, smoothed */
    double adj;   /* extra delay that puts the vsyncs on the frames */
};

/* a new frame's time: its smoothed one */
static double pace_frame(struct pace *p, double ts)
{
    double d = ts - p->raw, s = ts;
    p->raw = ts;
    if (p->n == 0 || d <= 0 || d > PACE_GAP) { p->n = 1; p->jit = 0; }
    else if (p->n == 1) { p->iv = d; p->n = 2; }
    else {
        double e = ts - (p->last + p->iv);
        if (fabs(e) < 0.6 * p->iv) {
            double k = p->n < 12 ? 1.0 / p->n : 0.05;
            p->iv += k * e;
            p->jit += 0.1 * (fabs(e) - p->jit);
            s = ts - 0.75 * e;
        } else p->iv += 0.3 * (d - p->iv);  /* a dropped frame, or another rate */
        p->n++;
    }
    if (s <= p->last && p->n > 1) s = p->last + 1e-4;
    p->last = s;
    return s;
}

/* the moment to show at vsync time now: one frame ago, so that the frame after it is there */
static double pace_moment(const struct pace *p, double now)
{
    double m = 2 * p->jit;
    if (m > 0.5 * p->iv) m = 0.5 * p->iv;
    return now - p->iv - m - 0.002 - p->adj;
}

/* how far between frames a and b (their times) the moment is: 0 is a itself, 1 is b. mult: at most so many pictures a frame, 0 for one every vsync */
static double pace_t(struct pace *p, double a, double b, double moment, double vsync, int mult)
{
    if (b - a <= 0 || b - a > PACE_GAP) return 1;
    double t = (moment - a) / (b - a), r = p->iv / vsync, R = floor(r + 0.5);
    if (t <= 0) return 0;
    if (t >= 1) return 1;
    if (r < 1.08 && R <= 1) return t < 0.5 ? 0 : 1;  /* the game is as fast as the screen */
    if (R >= 2 && fabs(r - R) < 0.1) {  /* a whole number of vsyncs a frame: real frames are shown too, and the steps are even */
        double k = t * R, e = k - floor(k + 0.5);
        p->adj += 0.1 * e * vsync;
        if (p->adj < 0) p->adj += vsync;
        if (p->adj > 1.5 * vsync) p->adj -= vsync;
        t = floor(k + 0.5) / R;
    }
    if (mult >= 2 && mult < r - 0.1) t = floor(t * mult + 1e-3) / mult;
    return t < 0.03 ? 0 : t > 0.97 ? 1 : t;
}
#endif
