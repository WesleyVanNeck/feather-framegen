#!/usr/bin/env python3
"""Feather for Linux: frame generation for Vulkan games, and a lower resolution for any of them.
Copyright (C) 2026 apklayer contributors. SPDX-License-Identifier: MIT"""
import argparse, json, os, re, secrets, shlex, shutil, signal, subprocess, sys, time

LAYERS, LIBEXEC = "@layers@", "@libexec@"
RUN = os.environ.get("XDG_RUNTIME_DIR") or "/tmp"
CONF, FPS = os.path.join(RUN, "feather-live.conf"), os.path.join(RUN, "feather-fps")
MULTS = [("Off", 1), ("×2", 2), ("×3", 3), ("×4", 4), ("Max", 0)]
LINES = [("Screen", 0), ("1080p", 1080), ("900p", 900), ("720p", 720), ("540p", 540)]
LIMITS = [("None", 0), ("30", 30), ("40", 40), ("60", 60), ("72", 72), ("90", 90)]
PRESETS = [("Speed", "540p · max", 540, 0), ("Balanced", "720p · ×2", 720, 2), ("Quality", "Screen · ×2", 0, 2)]


def write_conf(mult, limit):
    with open(CONF + ".new", "w") as f:
        f.write(f"mult={mult}\nlimit={limit}\n")
    os.replace(CONF + ".new", CONF)


def screen():
    """The size of the first screen in use, in pixels."""
    try:
        out = subprocess.run(["xrandr", "--current"], capture_output=True, text=True, timeout=5).stdout
        sizes = [(int(a), int(b), "primary" in l) for l in out.splitlines() for a, b in re.findall(r" connected.*?(\d+)x(\d+)\+", l)]
        if sizes:
            return max(sizes, key=lambda s: s[2])[:2]
    except (OSError, subprocess.SubprocessError):
        pass
    return 1920, 1080


def size(text):
    """'720p' or '1280x720' as (width, height)."""
    m = re.fullmatch(r"(\d+)x(\d+)", text)
    if m:
        w, h = int(m[1]), int(m[2])
    elif re.fullmatch(r"\d+p?", text):
        sw, sh = screen()
        h = int(text.rstrip("p"))
        w = round(sw * h / sh / 2) * 2
    else:
        raise argparse.ArgumentTypeError("a resolution is written as 720p or 1280x720")
    if not (160 <= w <= 16384 and 120 <= h <= 16384):
        raise argparse.ArgumentTypeError("that is no size for a screen")
    return w, h


def run(cmd, mult, limit, res):
    env = dict(os.environ, FEATHER="1", FEATHER_MULT=str(mult), FEATHER_LIMIT=str(limit), FEATHER_CONF=CONF)
    if os.path.isdir(LAYERS):  # also when it is not in a folder that Vulkan searches
        env["VK_ADD_IMPLICIT_LAYER_PATH"] = ":".join(filter(None, [LAYERS, env.get("VK_ADD_IMPLICIT_LAYER_PATH")]))
    write_conf(mult, limit)
    xserver = wm = auth = None
    try:
        if res:
            if not shutil.which("Xwayland") or not os.environ.get("WAYLAND_DISPLAY"):
                sys.exit("feather: --res needs a Wayland desktop and Xwayland")
            n = next(i for i in range(20, 200) if not os.path.exists(f"/tmp/.X11-unix/X{i}") and not os.path.exists(f"/tmp/.X{i}-lock"))
            auth = os.path.join(RUN, f"feather-xauth-{n}")
            os.close(os.open(auth, os.O_CREAT | os.O_WRONLY | os.O_TRUNC, 0o600))
            subprocess.run(["xauth", "-q", "-f", auth], input=f"add :{n} . {secrets.token_hex(16)}\n", text=True, check=True)
            xserver = subprocess.Popen(["Xwayland", f":{n}", "-geometry", f"{res[0]}x{res[1]}", "-fullscreen", "-noreset", "-nolisten", "tcp", "-auth", auth], stderr=subprocess.DEVNULL)
            for _ in range(100):
                if os.path.exists(f"/tmp/.X11-unix/X{n}") or xserver.poll() is not None:
                    break
                time.sleep(0.05)
            if xserver.poll() is not None:
                sys.exit("feather: the small screen (Xwayland) did not start")
            env.update(DISPLAY=f":{n}", XAUTHORITY=auth, XDG_SESSION_TYPE="x11", GDK_BACKEND="x11", QT_QPA_PLATFORM="xcb", SDL_VIDEODRIVER="x11", SDL_VIDEO_DRIVER="x11")
            env.pop("WAYLAND_DISPLAY")
            wm = subprocess.Popen([os.path.join(LIBEXEC, "feather-wm")], env=env)
        game = subprocess.Popen(cmd, env=env)
        for s in (signal.SIGINT, signal.SIGTERM):
            signal.signal(s, lambda *_: game.terminate())
        while game.poll() is None:
            if xserver and xserver.poll() is not None:  # its window was closed
                game.terminate()
                try:
                    game.wait(5)
                except subprocess.TimeoutExpired:
                    game.kill()
            time.sleep(0.1)
        return game.returncode if game.returncode >= 0 else 128 - game.returncode
    except FileNotFoundError as e:
        sys.exit(f"feather: {e.filename} was not found")
    finally:
        for p in (wm, xserver):
            if p and p.poll() is None:
                p.terminate()
        for f in (auth, CONF, FPS):
            if f and os.path.exists(f):
                os.unlink(f)


CSS = """
window.feather { background: linear-gradient(#10242a, #0a0d12 45%); color: #eff4f8; }
.dim { color: #93a1b0; } .name { font-size: 19px; font-weight: 600; } .number { font-size: 34px; font-weight: 800; } .shown { color: #22e3b0; }
.feather flowboxchild { padding: 0; border-radius: 18px; background: none; }
.card { background: linear-gradient(135deg, #263241, #151b24); border-radius: 18px; padding: 16px 10px; border: 2px solid transparent; }
.feather flowboxchild:selected .card { border-color: #22e3b0; }
.tile { background: #212a36; color: #eff4f8; border-radius: 12px; box-shadow: none; border: none; min-height: 40px; }
.tile:hover { background: #2b3645; }
.tile:checked { background: #22e3b0; color: #03241b; }
.start { background: #22e3b0; color: #03241b; border-radius: 14px; min-height: 54px; font-size: 18px; font-weight: 600; }
.start.stop { background: #212a36; color: #eff4f8; }
.side { background: #11171f; padding: 20px; }
"""


def window():
    try:
        import gi
        gi.require_version("Gtk", "4.0")
        gi.require_version("Adw", "1")
        from gi.repository import Adw, Gdk, Gio, GLib, Gtk
    except (ImportError, ValueError):
        sys.exit("feather: the window needs GTK 4, libadwaita and PyGObject (Debian: python3-gi gir1.2-gtk-4.0 gir1.2-adw-1).\nWithout them: feather-framegen --help")
    store = os.path.join(GLib.get_user_config_dir(), "feather", "apps.json")
    try:
        with open(store) as f:
            saved = json.load(f)
    except (OSError, ValueError):
        saved = {}
    default = {"mult": 2, "lines": 0, "limit": 0}

    class App(Adw.Application):
        def __init__(self):
            super().__init__(application_id="org.feather.Feather")
            self.proc = self.app = None

        def do_activate(self):
            if self.get_active_window():
                return self.get_active_window().present()
            Adw.StyleManager.get_default().set_color_scheme(Adw.ColorScheme.FORCE_DARK)
            css = Gtk.CssProvider()
            css.load_from_data(CSS.encode())
            Gtk.StyleContext.add_provider_for_display(Gdk.Display.get_default(), css, Gtk.STYLE_PROVIDER_PRIORITY_USER)
            win = Adw.ApplicationWindow(application=self, title="Feather", default_width=1040, default_height=680)
            win.add_css_class("feather")
            page = Gtk.Box(orientation=Gtk.Orientation.VERTICAL)
            bar = Adw.HeaderBar()
            bar.add_css_class("flat")
            find = Gtk.SearchEntry(placeholder_text="Find a game or app")
            bar.set_title_widget(find)
            page.append(bar)
            body = Gtk.Box(vexpand=True)
            self.grid = Gtk.FlowBox(selection_mode=Gtk.SelectionMode.SINGLE, homogeneous=True, min_children_per_line=2, max_children_per_line=8, valign=Gtk.Align.START,
                                    column_spacing=10, row_spacing=10, margin_start=20, margin_end=20, margin_top=10, margin_bottom=20)
            apps = [a for a in Gio.AppInfo.get_all() if a.should_show() and a.get_commandline()]
            game = lambda a: "Game" in (a.get_categories() or "").split(";")
            for a in sorted(apps, key=lambda a: (not game(a), a.get_display_name().casefold())):
                card = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=10)
                card.add_css_class("card")
                icon = Gtk.Image(pixel_size=64)
                icon.set_from_gicon(a.get_icon() or Gio.ThemedIcon.new("application-x-executable"))
                card.append(icon)
                card.append(Gtk.Label(label=a.get_display_name(), ellipsize=3, max_width_chars=14))
                child = Gtk.FlowBoxChild(child=card)
                child.app = a
                self.grid.append(child)
            self.grid.set_filter_func(lambda c: find.get_text().casefold() in c.app.get_display_name().casefold())
            find.connect("search-changed", lambda *_: self.grid.invalidate_filter())
            self.grid.connect("selected-children-changed", self.picked)
            body.append(Gtk.ScrolledWindow(child=self.grid, hexpand=True, hscrollbar_policy=Gtk.PolicyType.NEVER))
            self.side = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=8, width_request=400)
            self.side.add_css_class("side")
            body.append(self.side)
            page.append(body)
            win.set_content(page)
            first = self.grid.get_child_at_index(0)
            if first:
                self.grid.select_child(first)
            GLib.timeout_add(500, self.tick)
            win.connect("close-request", lambda *_: self.stop() and False)
            win.present()

        def value(self, key):
            return saved.get(self.app.get_id(), {}).get(key, default[key])

        def put(self, **kv):
            saved.setdefault(self.app.get_id(), {}).update(kv)
            os.makedirs(os.path.dirname(store), exist_ok=True)
            with open(store, "w") as f:
                json.dump(saved, f, indent=1)
            if self.proc:
                write_conf(self.value("mult"), self.value("limit"))
            GLib.idle_add(self.settings)

        def picked(self, *_):
            sel = self.grid.get_selected_children()
            if sel and not self.proc:
                self.app = sel[0].app
                self.settings()

        def tiles(self, title, names, now, pick, live=True):
            if title:
                l = Gtk.Label(label=title, xalign=0, margin_top=8)
                l.add_css_class("dim")
                self.side.append(l)
            row, group = Gtk.Box(spacing=6, homogeneous=True), None
            for i, n in enumerate(names):
                b = Gtk.ToggleButton(label=n, active=i == now, sensitive=live or not self.proc)
                b.get_child().set_justify(Gtk.Justification.CENTER)
                b.add_css_class("tile")
                if group:
                    b.set_group(group)
                group = group or b
                b.connect("clicked", lambda _b, i=i: pick(i))
                row.append(b)
            self.side.append(row)

        def settings(self):
            while self.side.get_first_child():
                self.side.remove(self.side.get_first_child())
            if not self.app:
                return
            name = Gtk.Label(label=self.app.get_display_name(), xalign=0, ellipsize=3)
            name.add_css_class("name")
            self.side.append(name)
            nums = Gtk.Box(homogeneous=True, margin_top=4, margin_bottom=8)
            self.num = []
            for t, c in (("Game fps", ""), ("Shown fps", "shown")):
                b, v, l = Gtk.Box(orientation=Gtk.Orientation.VERTICAL), Gtk.Label(label="–", xalign=0), Gtk.Label(label=t, xalign=0)
                v.add_css_class("number")
                l.add_css_class("dim")
                if c:
                    v.add_css_class(c)
                b.append(v)
                b.append(l)
                nums.append(b)
                self.num.append(v)
            self.side.append(nums)
            mult, lines, limit = self.value("mult"), self.value("lines"), self.value("limit")
            at = lambda l, v: next((i for i, x in enumerate(l) if x[1] == v), -1)
            self.tiles("", [f"{p[0]}\n{p[1]}" for p in PRESETS], next((i for i, p in enumerate(PRESETS) if p[2:] == (lines, mult)), -1), lambda i: self.put(lines=PRESETS[i][2], mult=PRESETS[i][3]), live=False)
            self.tiles("Resolution (counts from the start)", [x[0] for x in LINES], at(LINES, lines), lambda i: self.put(lines=LINES[i][1]), live=False)
            self.tiles("Frame generation (Vulkan games)", [x[0] for x in MULTS], at(MULTS, mult), lambda i: self.put(mult=MULTS[i][1]))
            self.tiles("Game fps limit (Vulkan games)", [x[0] for x in LIMITS], at(LIMITS, limit), lambda i: self.put(limit=LIMITS[i][1]))
            tip = Gtk.Label(label="Steam games: set this in the game's launch options\n<tt>feather-framegen --mult 2 --res 720p %command%</tt>", use_markup=True, xalign=0, wrap=True, selectable=True, margin_top=14, vexpand=True, valign=Gtk.Align.START)
            tip.add_css_class("dim")
            self.side.append(tip)
            start = Gtk.Button(label="Stop" if self.proc else "Start")
            start.add_css_class("start")
            if self.proc:
                start.add_css_class("stop")
            start.connect("clicked", lambda *_: self.stop() if self.proc else self.start())
            self.side.append(start)

        def start(self):
            line = re.sub(r"%[a-zA-Z]", "", self.app.get_commandline())  # %U and the like: no files
            args = [sys.executable, os.path.abspath(__file__), "--mult", str(self.value("mult")), "--limit", str(self.value("limit"))]
            if self.value("lines"):
                args += ["--res", f"{self.value('lines')}p"]
            self.proc = subprocess.Popen(args + ["--"] + shlex.split(line))
            self.settings()

        def stop(self):
            if self.proc:
                self.proc.terminate()
            return True

        def tick(self):
            if self.proc and self.proc.poll() is not None:
                self.proc = None
                self.settings()
            try:
                with open(FPS) as f:
                    v = f.read().split() if self.proc and time.time() - os.fstat(f.fileno()).st_mtime < 3 else []
            except OSError:
                v = []
            for l, t in zip(getattr(self, "num", []), v if len(v) == 2 else ("–", "–")):
                l.set_label(t)
            return True

    return App().run([sys.argv[0]])


def main():
    p = argparse.ArgumentParser(prog="feather-framegen", description="Runs a game with Feather. Without a command: opens the window.",
                                epilog="Frame generation works in 64-bit Vulkan games, and Windows games through Proton. In Steam's launch options: feather-framegen --mult 2 %command%")
    p.add_argument("--mult", type=int, default=2, choices=range(0, 9), metavar="N", help="pictures shown for each of the game's: 1 is off, 0 as many as the screen shows (default 2)")
    p.add_argument("--limit", type=int, default=0, metavar="FPS", help="the game's own frames a second at most (0: no limit)")
    p.add_argument("--res", type=size, metavar="720p", help="runs the game on a screen of this size, shown enlarged: 720p or 1280x720")
    p.add_argument("command", nargs=argparse.REMAINDER)
    a = p.parse_args()
    cmd = a.command[1:] if a.command[:1] == ["--"] else a.command
    sys.exit(run(cmd, a.mult, max(0, a.limit), a.res) if cmd else window())


if __name__ == "__main__":
    main()
