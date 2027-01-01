#!/usr/bin/env python3
"""Feather for Linux: frame generation for Vulkan games, and a lower resolution for any of them.
Copyright (C) 2026 apklayer contributors. SPDX-License-Identifier: MIT"""
import argparse, glob, json, os, re, secrets, shlex, shutil, signal, subprocess, sys, time

LAYERS, LIBEXEC = "@layers@", "@libexec@"
RUN = os.environ.get("XDG_RUNTIME_DIR") or "/tmp"
HOME = os.path.expanduser("~")
CONFIG = os.path.join(os.environ.get("XDG_CONFIG_HOME") or os.path.join(HOME, ".config"), "feather")
DATA = os.environ.get("XDG_DATA_HOME") or os.path.join(HOME, ".local", "share")
FPS = os.path.join(os.environ.get("XDG_CACHE_HOME") or os.path.join(HOME, ".cache"), "feather", "fps")  # there while the window is open; the layer writes into it
STORE, CONF = os.path.join(CONFIG, "apps.json"), os.path.join(CONFIG, "layer.conf")
LAYER = os.path.join(DATA, "vulkan", "implicit_layer.d", "feather_desktop.json")
LAUNCH, MENU = os.path.join(DATA, "feather", "launch"), os.path.join(DATA, "applications")
DEFAULT = {"mult": 2, "lines": 0, "limit": 0}
MULTS = [("Off", 1), ("×2", 2), ("×3", 3), ("×4", 4), ("Max", 0)]
LINES = [("Screen", 0), ("1080p", 1080), ("900p", 900), ("720p", 720), ("540p", 540)]
LIMITS = [("None", 0), ("30", 30), ("40", 40), ("60", 60), ("72", 72), ("90", 90)]
PRESETS = [("Speed", "540p · max", 540, 0), ("Balanced", "720p · ×2", 720, 2), ("Quality", "Screen · ×2", 0, 2)]


def write(path, text, mode=0o644):
    path = os.path.realpath(path)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path + ".new", "w") as f:
        f.write(text)
    os.chmod(path + ".new", mode)
    os.replace(path + ".new", path)


def load():
    """The settings by key: "*" for every game, desktop:ID, steam:NUMBER, exe:NAME (a program left out of "*")."""
    try:
        with open(STORE) as f:
            d = json.load(f)
        return {k if ":" in k or k == "*" else "desktop:" + k: v for k, v in d.items() if isinstance(v, dict)}
    except (OSError, ValueError, AttributeError):
        return {}


def save(saved):
    """Keeps the settings, and gives them to the layer: games that run take them over at once."""
    write(STORE, json.dumps(saved, indent=1))
    lines, wanted = [], False
    for k, v in saved.items():
        v = {**DEFAULT, **v}
        # an app from the menu has its key only when Feather started it: that is its switch
        on = not v.get("out") and (k.startswith("desktop:") or bool(v.get("on")))
        if "\n" not in k and (on or k.startswith("exe:")):
            lines.append(f"{int(on)} {v['mult']} {v['limit']} {k}\n")
        wanted |= on and not k.startswith("desktop:")
    write(CONF, "".join(lines))
    # Without a launcher in front of a game the layer must be in all Vulkan programs, where it looks whether it is meant. It is only there while something needs it.
    if wanted:
        with open(os.path.join(LAYERS, "feather_layer.json")) as f:
            d = json.load(f)
        d["file_format_version"] = "1.2.1"
        d["layer"].update(name="VK_LAYER_FEATHER_desktop", library_arch="64", disable_environment={"FEATHER": "1"})  # with FEATHER the other one is in the game
        d["layer"].pop("enable_environment", None)
        write(LAYER, json.dumps(d, indent=1))
    elif os.path.exists(LAYER):
        os.unlink(LAYER)


def me():
    return os.path.abspath(sys.argv[0] if os.path.basename(sys.argv[0]).startswith("feather") else __file__)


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


def run(cmd, mult, limit, res, key=None):
    env = dict(os.environ, FEATHER="1")
    for k in ("FEATHER_APP", "FEATHER_MULT", "FEATHER_LIMIT"):
        env.pop(k, None)
    if key:
        env["FEATHER_APP"] = key
        lines = load().get(key, {}).get("lines", 0)
        res = res or (size(f"{lines}p") if lines and os.environ.get("WAYLAND_DISPLAY") and shutil.which("Xwayland") else None)
    elif mult is not None or limit:
        env.update(FEATHER_MULT=str(2 if mult is None else mult), FEATHER_LIMIT=str(limit))
    if os.path.isdir(LAYERS):  # also when it is not in a folder that Vulkan searches
        env["VK_ADD_IMPLICIT_LAYER_PATH"] = ":".join(filter(None, [LAYERS, env.get("VK_ADD_IMPLICIT_LAYER_PATH")]))
    if not res:
        try:
            os.execvpe(cmd[0], cmd, env)
        except OSError as e:
            sys.exit(f"feather: {cmd[0]}: {e.strerror}")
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
        for f in (auth,):
            if f and os.path.exists(f):
                os.unlink(f)


def steam_games():
    """(number, name, picture) of the installed Steam games."""
    found, root = {}, next((r for r in (os.path.join(DATA, "Steam"), os.path.join(HOME, ".steam", "steam")) if os.path.isdir(os.path.join(r, "steamapps"))), None)
    if not root:
        return []
    text = lambda p: open(p, encoding="utf-8", errors="replace").read()
    try:
        libs = [root] + re.findall(r'"path"\s+"([^"]+)"', text(os.path.join(root, "steamapps", "libraryfolders.vdf")))
    except OSError:
        libs = [root]
    for f in [f for l in libs for f in glob.glob(os.path.join(glob.escape(l), "steamapps", "appmanifest_*.acf"))]:
        try:
            t = text(f)
        except OSError:
            continue
        num, name = re.search(r'"appid"\s+"(\d+)"', t), re.search(r'"name"\s+"([^"]+)"', t)
        if num and name and not re.match(r"Proton |Steam Linux Runtime|Steamworks Common|SteamVR", name[1]):
            cache = os.path.join(root, "appcache", "librarycache", num[1])
            art = [p for p in glob.glob(glob.escape(cache) + "/*.jpg") if re.fullmatch(r"[0-9a-f]{40}\.jpg", os.path.basename(p))]
            found[num[1]] = (num[1], name[1], art[0] if art else None)
    return list(found.values())


def desktop_class():
    import gi
    try:
        gi.require_version("GioUnix", "2.0")
        from gi.repository import GioUnix
        return GioUnix.DesktopAppInfo
    except (ImportError, ValueError, AttributeError):  # GLib before 2.80
        from gi.repository import Gio
        return Gio.DesktopAppInfo


def info(app, name, *args):
    """A method of an app's menu entry. PyGObject does not bind all of them to the object, so through the class."""
    return getattr(desktop_class(), name)(app, *args)


def menu_entry(app, on):
    """Puts Feather in front of an app in the desktop's menu, for this user, or takes it away. Returns an error's text."""
    from gi.repository import GLib
    G, key = "Desktop Entry", "desktop:" + app.get_id()
    path, k = info(app, "get_filename"), GLib.KeyFile()
    try:
        k.load_from_file(path, GLib.KeyFileFlags.KEEP_COMMENTS | GLib.KeyFileFlags.KEEP_TRANSLATIONS)
        has = lambda g, n: n in k.get_keys(g)[0]
        ours = has(G, "X-Feather")
        if on == ours:
            return None
        if on:
            write(LAUNCH, "#!/bin/sh\n# Feather puts this in front of the apps it is switched on for; without Feather they just start\n"
                          f"key=$1; shift\n[ -x {shlex.quote(me())} ] && exec {shlex.quote(me())} --app \"$key\" -- \"$@\"\nexec \"$@\"\n", 0o755)
        elif k.get_string(G, "X-Feather") == "new":
            os.unlink(path)
            return None
        quote = lambda t: t if re.fullmatch(r"[\w./:@+-]+", t) else '"' + re.sub(r'([\\"`$])', r"\\\1", t).replace("%", "%%") + '"'
        front = f"{quote(LAUNCH)} {quote(key)} "
        for g in k.get_groups()[0]:
            if g == G or g.startswith("Desktop Action "):
                if has(g, "Exec"):
                    e = k.get_string(g, "Exec")
                    k.set_string(g, "Exec", front + e if on else e.removeprefix(front))
        if on:
            local = os.path.realpath(path).startswith(os.path.realpath(MENU) + os.sep)
            k.set_string(G, "X-Feather", "changed" if local else "new")
            if not local:
                k.set_string(G, "X-Feather-From", path)
                path = os.path.join(MENU, app.get_id())
            if has(G, "DBusActivatable") and k.get_boolean(G, "DBusActivatable"):  # the desktop would start it without its command
                k.set_boolean(G, "DBusActivatable", False)
                k.set_boolean(G, "X-Feather-DBus", True)
        else:
            if has(G, "X-Feather-DBus"):
                k.set_boolean(G, "DBusActivatable", True)
                k.remove_key(G, "X-Feather-DBus")
            k.remove_key(G, "X-Feather")
        write(path, k.to_data()[0])
    except (GLib.Error, OSError) as e:
        return getattr(e, "message", None) or str(e)


def tidy_menu():
    """Entries we made for apps that are gone since."""
    for f in glob.glob(os.path.join(glob.escape(MENU), "*.desktop")):
        try:
            with open(f, encoding="utf-8", errors="replace") as h:
                t = h.read()
        except OSError:
            continue
        m = re.search(r"^X-Feather-From=(.+)$", t, re.M)
        if m and re.search(r"^X-Feather=new$", t, re.M) and not os.path.exists(m[1]):
            os.unlink(f)


CSS = """
window.feather { background: linear-gradient(#10242a, #0a0d12 45%); color: #eff4f8; }
.dim { color: #93a1b0; } .name { font-size: 19px; font-weight: 600; } .number { font-size: 34px; font-weight: 800; } .shown { color: #22e3b0; }
.feather flowboxchild { padding: 0; border-radius: 18px; background: none; }
.card { background: linear-gradient(135deg, #263241, #151b24); border-radius: 18px; padding: 16px 10px; border: 2px solid transparent; }
.feather flowboxchild:selected .card { border-color: #22e3b0; }
.mark { color: #22e3b0; font-weight: 700; font-size: 12px; margin-top: -6px; }
.switch { background: #1a222d; border-radius: 14px; padding: 12px 14px; margin-top: 6px; }
.mono { font-family: monospace; }
.feather switch:checked { background: #22e3b0; }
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
    saved = load()

    class Item:
        """What a card stands for."""
        def __init__(self, key, name, icon, app=None, game=False):
            self.key, self.name, self.icon, self.app, self.game = key, name, icon, app, game
            self.flatpak = bool(app and re.search(r"(^|[/ ])flatpak run ", app.get_commandline()))

        def on(self):
            return app_on(self.app) if self.app else bool(saved.get(self.key, {}).get("on"))

    def app_on(app):
        try:
            with open(info(app, "get_filename"), encoding="utf-8", errors="replace") as f:
                return bool(re.search(r"^X-Feather=", f.read(), re.M))
        except OSError:
            return False

    def items():
        tidy_menu()
        out = [Item("steam:" + n, name, Gio.FileIcon.new(Gio.File.new_for_path(art)) if art else Gio.ThemedIcon.new("steam"), game=True) for n, name, art in steam_games()]
        for a in Gio.AppInfo.get_all():
            line = a.get_commandline()
            if line and a.get_id() and a.should_show() and "steam://rungameid/" not in line and a.get_id() != "org.feather.Feather.desktop":
                out.append(Item("desktop:" + a.get_id(), a.get_display_name(), a.get_icon() or Gio.ThemedIcon.new("application-x-executable"), a, "Game" in (info(a, "get_categories") or "").split(";")))
        out.sort(key=lambda i: (not i.game, i.name.casefold()))
        return [Item("*", "Every game", Gio.ThemedIcon.new("applications-games"))] + out

    class App(Adw.Application):
        def __init__(self):
            super().__init__(application_id="org.feather.Feather")
            self.proc = self.item = self.started = None
            self.seen = []

        def do_activate(self):
            if self.get_active_window():
                return self.get_active_window().present()
            os.makedirs(FPS, exist_ok=True)
            Adw.StyleManager.get_default().set_color_scheme(Adw.ColorScheme.FORCE_DARK)
            css = Gtk.CssProvider()
            css.load_from_data(CSS.encode())
            Gtk.StyleContext.add_provider_for_display(Gdk.Display.get_default(), css, Gtk.STYLE_PROVIDER_PRIORITY_USER)
            win = Adw.ApplicationWindow(application=self, title="Feather", default_width=1060, default_height=720)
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
            for item in items():
                card = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=8)
                card.add_css_class("card")
                icon = Gtk.Image(pixel_size=64)
                icon.set_from_gicon(item.icon)
                card.append(icon)
                card.append(Gtk.Label(label=item.name, ellipsize=3, max_width_chars=14))
                item.mark = Gtk.Label(label="On" if item.on() else "")
                item.mark.add_css_class("mark")
                card.append(item.mark)
                child = Gtk.FlowBoxChild(child=card)
                child.item = item
                self.grid.append(child)
            self.grid.set_filter_func(lambda c: find.get_text().casefold() in c.item.name.casefold())
            find.connect("search-changed", lambda *_: self.grid.invalidate_filter())
            self.grid.connect("selected-children-changed", self.picked)
            body.append(Gtk.ScrolledWindow(child=self.grid, hexpand=True, hscrollbar_policy=Gtk.PolicyType.NEVER))
            self.side = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=8)
            self.side.add_css_class("side")
            body.append(Gtk.ScrolledWindow(child=self.side, width_request=420, hscrollbar_policy=Gtk.PolicyType.NEVER))
            page.append(body)
            self.toast = Adw.ToastOverlay(child=page)
            win.set_content(self.toast)
            self.grid.select_child(self.grid.get_child_at_index(0))
            GLib.timeout_add(500, self.tick)
            win.connect("close-request", lambda *_: self.stop() and False)
            win.present()

        def do_shutdown(self):
            shutil.rmtree(FPS, ignore_errors=True)
            Adw.Application.do_shutdown(self)

        def say(self, text):
            self.toast.add_toast(Adw.Toast(title=GLib.markup_escape_text(text)))

        def value(self, name):
            return saved.get(self.item.key, {}).get(name, DEFAULT.get(name))

        def put(self, key=None, **kv):
            saved.setdefault(key or self.item.key, {}).update(kv)
            self.keep()

        def keep(self):
            try:
                save(saved)
            except (OSError, ValueError) as e:
                self.say(f"Not saved: {e}")
            GLib.idle_add(self.settings)

        def switch(self, sw, on):
            if on == self.item.on():
                return False
            if self.item.app:
                error = menu_entry(self.item.app, on)
                if error:
                    self.say(error)
                else:
                    f = os.path.join(MENU, self.item.app.get_id())
                    new = desktop_class()
                    self.item.app = (new.new_from_filename(f) if os.path.exists(f) else new.new(self.item.app.get_id())) or self.item.app
                self.keep()
            else:
                self.put(on=on)
            self.item.mark.set_label("On" if self.item.on() else "")
            return False

        def picked(self, *_):
            sel = self.grid.get_selected_children()
            if sel:
                self.item = sel[0].item
                self.settings()

        def text(self, text, dim=True, **kw):
            l = Gtk.Label(label=text, xalign=0, wrap=True, **kw)
            if dim:
                l.add_css_class("dim")
            self.side.append(l)
            return l

        def tiles(self, title, names, now, pick, live=True):
            if title:
                self.text(title, margin_top=8)
            row, group = Gtk.Box(spacing=6, homogeneous=True), None
            for i, n in enumerate(names):
                b = Gtk.ToggleButton(label=n, active=i == now, sensitive=live or not self.mine())
                b.get_child().set_justify(Gtk.Justification.CENTER)
                b.add_css_class("tile")
                if group:
                    b.set_group(group)
                group = group or b
                b.connect("clicked", lambda _b, i=i: pick(i))
                row.append(b)
            self.side.append(row)

        def mine(self):
            """This card's app runs, started from here."""
            return self.proc and self.started == self.item.key

        def settings(self):
            while self.side.get_first_child():
                self.side.remove(self.side.get_first_child())
            item, self.num = self.item, []
            self.text(item.name, dim=False, lines=1, ellipsize=3).add_css_class("name")
            row = Gtk.Box(spacing=12)
            row.add_css_class("switch")
            what = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, hexpand=True)
            what.append(Gtk.Label(label="Feather on", xalign=0))
            under = Gtk.Label(xalign=0, wrap=True, label="In every Vulkan game you start, from now on" if item.key == "*" else "Not possible: a Flatpak app is closed off from it" if item.flatpak
                              else "However you start it" if not item.app else "Also when you open it from the menu")
            under.add_css_class("dim")
            what.append(under)
            row.append(what)
            sw = Gtk.Switch(active=item.on(), valign=Gtk.Align.CENTER, sensitive=not item.flatpak or item.on())
            sw.update_property([Gtk.AccessibleProperty.LABEL], ["Feather on"])
            sw.connect("state-set", self.switch)
            row.append(sw)
            self.side.append(row)
            if item.key != "*":
                nums = Gtk.Box(homogeneous=True, margin_top=4, margin_bottom=8)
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
            if item.app and not item.flatpak:
                self.tiles("", [f"{p[0]}\n{p[1]}" for p in PRESETS], next((i for i, p in enumerate(PRESETS) if p[2:] == (lines, mult)), -1), lambda i: self.put(lines=PRESETS[i][2], mult=PRESETS[i][3]), live=False)
                self.tiles("Resolution (counts from the start)", [x[0] for x in LINES], at(LINES, lines), lambda i: self.put(lines=LINES[i][1]), live=False)
            if not item.flatpak:
                self.tiles("Frame generation (Vulkan games)", [x[0] for x in MULTS], at(MULTS, mult), lambda i: self.put(mult=MULTS[i][1]))
                self.tiles("Game fps limit (Vulkan games)", [x[0] for x in LIMITS], at(LIMITS, limit), lambda i: self.put(limit=LIMITS[i][1]))
            if item.key == "*":
                self.text("A game with a switch of its own keeps its own settings. The desktop, browsers and video players are left out.\n\n"
                          "Online games with anti-cheat may object to anything inside them: leave those out.", margin_top=10)
                self.now = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=6, margin_top=10)
                self.side.append(self.now)
                self.running(True)
                return
            if not item.app:
                self.text("A lower resolution: set it in the game, or put this in its launch options in Steam:", margin_top=14)
                self.text("feather-framegen --res 720p %command%", selectable=True).add_css_class("mono")
            self.side.append(Gtk.Box(vexpand=True))
            start = Gtk.Button(label="Stop" if self.mine() else "Start", margin_top=12)
            start.add_css_class("start")
            if self.mine():
                start.add_css_class("stop")
            start.connect("clicked", lambda *_: self.stop() if self.mine() else self.start())
            self.side.append(start)

        def running(self, anew=False):
            """Under "Every game": the programs Feather is in now, each with a button to leave it out, and those left out."""
            left = [k for k, v in saved.items() if k.startswith("exe:") and v.get("out")]
            rows = [(f"exe:{n}", n, f"{a} → {b} fps", "Leave out") for a, b, _, n in self.seen if f"exe:{n}" not in left] + [(k, k[4:], "left out", "Allow again") for k in left]
            names = [r[0] + r[3] for r in rows]
            if anew or names != self.names:
                self.names, self.labels = names, []
                while self.now.get_first_child():
                    self.now.remove(self.now.get_first_child())
                for key, name, info, act in rows:
                    row, l = Gtk.Box(spacing=10), Gtk.Label(xalign=0, hexpand=True, ellipsize=3)
                    b = Gtk.Button(label=act)
                    b.add_css_class("tile")
                    b.connect("clicked", lambda _b, k=key, a=act: self.leave(k, a == "Leave out"))
                    row.append(l)
                    row.append(b)
                    self.now.append(row)
                    self.labels.append(l)
            for l, r in zip(self.labels, rows):
                l.set_label(f"{r[1]}  ·  {r[2]}")

        def leave(self, key, out):
            if out:
                self.put(key, out=True)
            else:
                saved.pop(key, None)
                self.keep()

        def start(self):
            if not self.item.app:  # Steam starts it: the switch is what gets Feather into it
                if not self.item.on():
                    self.put(on=True)
                    self.item.mark.set_label("On")
                try:
                    subprocess.Popen(["steam", "steam://rungameid/" + self.item.key[6:]], start_new_session=True)
                except OSError as e:
                    self.say(f"Steam did not start: {e.strerror}")
                return
            if self.proc:
                return self.say("Stop the other app first")
            try:
                cmd = shlex.split(re.sub(r"%(.)", lambda m: "%" if m[1] == "%" else "", self.item.app.get_commandline()))  # %U and the like: no files
            except ValueError as e:
                return self.say(str(e))
            if cmd[:2] == [LAUNCH, self.item.key]:
                cmd = cmd[2:]
            if not self.item.flatpak:
                self.put()  # the layer reads the file
                cmd = [sys.executable, me(), "--app", self.item.key, "--"] + cmd
            try:
                self.proc = subprocess.Popen(cmd, cwd=info(self.item.app, "get_string", "Path") or None)
            except OSError as e:
                return self.say(str(e))
            self.started = self.item.key
            self.settings()

        def stop(self):
            if self.proc:
                self.proc.terminate()
            return True

        def tick(self):
            if self.proc and self.proc.poll() is not None:
                self.proc = None
                self.settings()
            self.seen = []
            for f in glob.glob(os.path.join(glob.escape(FPS), "*")):
                try:
                    if time.time() - os.stat(f).st_mtime > 3:
                        continue
                    with open(f, errors="replace") as h:
                        l = h.read().split("\n")
                    self.seen.append((*l[0].split(), l[1], l[2]))
                except (OSError, ValueError, IndexError):
                    pass
            self.seen = sorted((s for s in self.seen if len(s) == 4), key=lambda s: s[3])
            if self.item and self.item.key == "*":
                self.running()
            else:
                v = next((s for s in self.seen if s[2] == self.item.key), ("–", "–"))
                for l, t in zip(self.num, v):
                    l.set_label(t)
            return True

    return App().run([sys.argv[0]])


def main():
    p = argparse.ArgumentParser(prog="feather-framegen", description="Runs a game with Feather. Without a command: opens the window.",
                                epilog="Frame generation works in 64-bit Vulkan games, and Windows games through Proton. In Steam's launch options: feather-framegen --mult 2 %command%")
    p.add_argument("--mult", type=int, choices=range(0, 9), metavar="N", help="pictures shown for each of the game's: 1 is off, 0 as many as the screen shows (default: what the window says for the game, or 2)")
    p.add_argument("--limit", type=int, default=0, metavar="FPS", help="the game's own frames a second at most (0: no limit)")
    p.add_argument("--res", type=size, metavar="720p", help="runs the game on a screen of this size, shown enlarged: 720p or 1280x720")
    p.add_argument("--global", dest="all", choices=("on", "off"), help="frame generation in every Vulkan game, however it is started")
    p.add_argument("--app", help=argparse.SUPPRESS)  # the window's settings for this key
    p.add_argument("command", nargs=argparse.REMAINDER)
    a = p.parse_args()
    cmd = a.command[1:] if a.command[:1] == ["--"] else a.command
    if a.all:
        saved = load()
        saved.setdefault("*", {})["on"] = a.all == "on"
        try:
            save(saved)
        except OSError as e:
            sys.exit(f"feather: {e}")
        print(f"Feather in every Vulkan game: {a.all}, for games started from now on")
        if not cmd:
            return
    sys.exit(run(cmd, a.mult, max(0, a.limit), a.res, a.app) if cmd else window())


if __name__ == "__main__":
    main()
