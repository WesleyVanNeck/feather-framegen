/* feather-wm: the window manager of the small screen a game runs on. Every window that is a program's main one fills the screen; dialogs are centred; the newest gets the keyboard.
 * Ends with the screen. SPDX-License-Identifier: MIT */
#include <X11/Xatom.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <stdio.h>
#include <string.h>

static Display *d;
static Window root;
static int W, H;
static Atom state, full, protocols, take_focus;

/* a window may be gone at any moment */
static int ignore(Display *x, XErrorEvent *e) { (void)x; (void)e; return 0; }

static void focus(Window w)
{
    Atom *p = NULL;
    int n = 0;
    XRaiseWindow(d, w);
    XSetInputFocus(d, w, RevertToPointerRoot, CurrentTime);
    if (XGetWMProtocols(d, w, &p, &n)) {
        for (int i = 0; i < n; i++) if (p[i] == take_focus) {
            XEvent e = { .xclient = { .type = ClientMessage, .window = w, .message_type = protocols, .format = 32, .data.l = { (long)take_focus, CurrentTime } } };
            XSendEvent(d, w, False, NoEventMask, &e);
        }
        XFree(p);
    }
    XChangeProperty(d, root, XInternAtom(d, "_NET_ACTIVE_WINDOW", False), XA_WINDOW, 32, PropModeReplace, (unsigned char *)&w, 1);
}

static void place(Window w)
{
    XWindowAttributes a;
    XSizeHints h;
    Window parent = None;
    long given;
    if (!XGetWindowAttributes(d, w, &a) || a.override_redirect) return;
    int fixed = XGetWMNormalHints(d, w, &h, &given) && (h.flags & PMaxSize) && (h.flags & PMinSize) && h.max_width == h.min_width && h.max_height == h.min_height;
    if (XGetTransientForHint(d, w, &parent) || (fixed && a.width < W / 2)) XMoveWindow(d, w, (W - a.width) / 2, (H - a.height) / 2);  /* a dialog, a small starter */
    else { XSetWindowBorderWidth(d, w, 0); XMoveResizeWindow(d, w, 0, 0, (unsigned)W, (unsigned)H); XChangeProperty(d, w, state, XA_ATOM, 32, PropModeReplace, (unsigned char *)&full, 1); }
}

int main(void)
{
    XEvent e;
    if (!(d = XOpenDisplay(NULL))) { fprintf(stderr, "feather-wm: no X display\n"); return 1; }
    XSetErrorHandler(ignore);
    root = DefaultRootWindow(d);
    W = DisplayWidth(d, DefaultScreen(d)); H = DisplayHeight(d, DefaultScreen(d));
    state = XInternAtom(d, "_NET_WM_STATE", False); full = XInternAtom(d, "_NET_WM_STATE_FULLSCREEN", False);
    protocols = XInternAtom(d, "WM_PROTOCOLS", False); take_focus = XInternAtom(d, "WM_TAKE_FOCUS", False);
    XSelectInput(d, root, SubstructureRedirectMask | SubstructureNotifyMask | StructureNotifyMask);
    /* games ask whether there is a window manager, and whether it knows fullscreen */
    Window me = XCreateSimpleWindow(d, root, -10, -10, 1, 1, 0, 0, 0);
    Atom check = XInternAtom(d, "_NET_SUPPORTING_WM_CHECK", False), known[] = { state, full, XInternAtom(d, "_NET_ACTIVE_WINDOW", False), check };
    XChangeProperty(d, root, check, XA_WINDOW, 32, PropModeReplace, (unsigned char *)&me, 1);
    XChangeProperty(d, me, check, XA_WINDOW, 32, PropModeReplace, (unsigned char *)&me, 1);
    XChangeProperty(d, me, XInternAtom(d, "_NET_WM_NAME", False), XInternAtom(d, "UTF8_STRING", False), 8, PropModeReplace, (const unsigned char *)"feather", 7);
    XChangeProperty(d, root, XInternAtom(d, "_NET_SUPPORTED", False), XA_ATOM, 32, PropModeReplace, (unsigned char *)known, 4);
    XDefineCursor(d, root, XCreateFontCursor(d, 68));  /* an arrow, not the X */
    while (!XNextEvent(d, &e)) switch (e.type) {
        case MapRequest: place(e.xmaprequest.window); XMapWindow(d, e.xmaprequest.window); focus(e.xmaprequest.window); break;
        case ConfigureRequest: {
            XConfigureRequestEvent *c = &e.xconfigurerequest;
            XWindowAttributes a;
            if (XGetWindowAttributes(d, c->window, &a) && a.map_state == IsViewable) {
                place(c->window);
                XGetWindowAttributes(d, c->window, &a);
                XEvent n = { .xconfigure = { .type = ConfigureNotify, .event = c->window, .window = c->window, .x = a.x, .y = a.y, .width = a.width, .height = a.height } };
                XSendEvent(d, c->window, False, StructureNotifyMask, &n);  /* the size it has, whatever it asked */
            } else {
                XWindowChanges ch = { .x = c->x, .y = c->y, .width = c->width, .height = c->height, .border_width = c->border_width, .sibling = c->above, .stack_mode = c->detail };
                XConfigureWindow(d, c->window, (unsigned)c->value_mask, &ch);
            }
            break; }
        case ClientMessage: if (e.xclient.message_type == state) { place(e.xclient.window); focus(e.xclient.window); } break;
        case ConfigureNotify: if (e.xconfigure.window == root) { W = e.xconfigure.width; H = e.xconfigure.height; } break;
        case UnmapNotify: case DestroyNotify: {  /* the keyboard to the window now on top */
            Window r, p, *l = NULL, top = None;
            unsigned n = 0;
            XWindowAttributes a;
            if (XQueryTree(d, root, &r, &p, &l, &n)) { for (unsigned i = 0; i < n; i++) if (l[i] != me && XGetWindowAttributes(d, l[i], &a) && a.map_state == IsViewable && !a.override_redirect) top = l[i]; if (l) XFree(l); }
            if (top != None) focus(top);
            break; }
        default: break;
    }
    return 0;
}
