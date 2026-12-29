"""Repatched Companion Launcher for Dark Souls Remastered (offline play only)."""
import io, os, queue, re, shutil, sys, threading, traceback, webbrowser
from pathlib import Path

BUG_REPORT_URL = "https://discord.gg/YOUR-INVITE"  # put your Discord invite here

# A --windowed exe has no console; give libraries something to write to before importing them.
sys.stdout = sys.stdout or io.StringIO()
sys.stderr = sys.stderr or io.StringIO()

import tkinter as tk
import tkinter.font as tkfont
from tkinter import filedialog, messagebox, ttk
import repatched_minimal_msb as patcher

BUNDLE = Path(getattr(sys, "_MEIPASS", Path(__file__).resolve().parent))
EXE_NAME = "DarkSoulsRemastered.exe"
BG, CARD, FIELD, LINE = "#0f1013", "#17191e", "#1f2228", "#2b2f37"
FG, MUTED, RED, RED_HOVER, RED_DARK = "#eceef1", "#8a909b", "#c8192e", "#e0243b", "#4a1018"


def find_game():
    roots = [Path(f"{d}:/{p}") for d in "CDEFG"
             for p in ("Program Files (x86)/Steam", "Program Files/Steam", "Steam", "SteamLibrary")]
    try:
        import winreg
        with winreg.OpenKey(winreg.HKEY_CURRENT_USER, r"Software\Valve\Steam") as key:
            roots.insert(0, Path(winreg.QueryValueEx(key, "SteamPath")[0]))
    except (ImportError, OSError):
        pass
    for root in list(roots):  # other Steam library folders
        try:
            text = (root / "steamapps/libraryfolders.vdf").read_text(encoding="utf-8", errors="ignore")
            roots += [Path(p.replace("\\\\", "\\")) for p in re.findall(r'"path"\s+"([^"]+)"', text)]
        except OSError:
            pass
    for root in roots:
        exe = root / "steamapps/common/DARK SOULS REMASTERED" / EXE_NAME
        if exe.is_file():
            return str(exe)
    return ""


def is_ours(dll):
    if not dll.is_file():
        return False
    data = dll.read_bytes()
    return b"repatched_companion.log" in data or b"bk_companion.log" in data  # second: old builds


def install_dll(game):
    target, chain = game / "dinput8.dll", game / "dinput8_chain.dll"
    if target.exists() and not is_ours(target):
        if chain.exists():
            raise ValueError("Both dinput8.dll and dinput8_chain.dll belong to other mods. Remove one first.")
        target.rename(chain)
        print("Kept your other mod as dinput8_chain.dll")
    shutil.copy2(BUNDLE / "dinput8.dll", target)
    print("Installed dinput8.dll")


def remove_old_files(game):
    """Removes what the pre-rename builds left in the game folder."""
    for name in ("bk_knights.txt", "bk_map_points.txt", "bk_config.txt", "bk_companion.log"):
        (game / name).unlink(missing_ok=True)
    chain = game / "dinput8_chain.dll"
    if is_ours(chain):  # never chain to a copy of ourselves
        chain.unlink()


def remove_dll(game):
    target, chain = game / "dinput8.dll", game / "dinput8_chain.dll"
    if is_ours(target):
        target.unlink()
    if chain.exists() and not target.exists():
        chain.rename(target)
        print("Restored your other dinput8.dll")


def save_error(details):
    """Keeps the traceback in a file next to the launcher, so it can be attached to a bug report."""
    here = Path(sys.executable if getattr(sys, "frozen", False) else __file__).resolve().parent
    try:
        with open(here / "repatched_launcher_error.log", "a", encoding="utf-8") as f:
            f.write(details + "\n")
    except OSError:
        pass  # read-only folder: the status log still shows it


class Writer:
    def __init__(self, q): self.q = q
    def write(self, text): self.q.put(text)
    def flush(self): pass


def dark_title_bar(window):
    """Ask Windows for a dark title bar; does nothing elsewhere."""
    try:
        import ctypes
        window.update_idletasks()
        hwnd = ctypes.windll.user32.GetParent(window.winfo_id())
        on = ctypes.c_int(1)
        for attribute in (20, 19):  # DWMWA_USE_IMMERSIVE_DARK_MODE (19 on older Windows 10)
            if ctypes.windll.dwmapi.DwmSetWindowAttribute(hwnd, attribute, ctypes.byref(on), ctypes.sizeof(on)) == 0:
                break
    except (AttributeError, OSError):
        pass


class BusyBar(ttk.Progressbar):
    """Empty while idle; slides only while a job is running."""
    def start(self, interval=None):
        self.config(mode="indeterminate")
        super().start(interval)

    def stop(self):
        super().stop()
        self.config(mode="determinate", value=0)


class App(tk.Tk):
    def __init__(self):
        super().__init__()
        self.title("Repatched Companion Launcher")
        self.configure(bg=BG, padx=20, pady=16)
        self.resizable(True, True)
        self.messages = queue.Queue()
        self.busy = False
        self.style_widgets()

        self.game = tk.StringVar(value=find_game())
        self.preset = tk.StringVar(value="Black Knight")
        self.ai = tk.StringVar(value="Solaire (Default)")
        self.hp, self.infinite_hp = tk.StringVar(value="1291"), tk.BooleanVar(value=True)
        self.damage, self.one_shot = tk.StringVar(value="1.0"), tk.BooleanVar(value=False)

        self.header()
        self.columns = tk.Frame(self, bg=BG)  # packed after the footer, see below
        self.left = tk.Frame(self.columns, bg=BG)
        self.wide = None

        card = self.card("Game path", self.left)
        card.columnconfigure(0, weight=1)
        ttk.Entry(card, textvariable=self.game, width=52).grid(row=0, column=0, sticky="ew")
        ttk.Button(card, text="Browse", command=self.browse).grid(row=0, column=1, padx=(8, 0))

        card = self.card("Companion and AI", self.left)
        card.columnconfigure(1, weight=1)
        self.label(card, 0, "Companion")
        self.combo(card, 0, self.preset, list(patcher.PRESETS))
        self.label(card, 1, "Fighting style")
        self.combo(card, 1, self.ai, list(patcher.AIS))
        note = ttk.Label(card, style="Muted.TLabel")
        note.grid(row=2, column=1, sticky="w")
        self.ai.trace_add("write", lambda *_: note.config(text=patcher.AIS[self.ai.get()][1]))
        self.ai.set(self.ai.get())

        card = self.card("Stats", self.left)
        card.columnconfigure(2, weight=1)
        self.number(card, 0, "Health", self.hp, 100, 999999, 100, "Infinite health", self.infinite_hp)
        self.number(card, 1, "Damage multiplier", self.damage, 0.5, 10, 0.5, "One-shot", self.one_shot)

        links = tk.Frame(self, bg=BG)
        links.pack(side="bottom", fill="x")
        ttk.Button(links, text="Report a Bug", style="Link.TButton",
                   command=lambda: webbrowser.open(BUG_REPORT_URL)).pack(side="left")
        ttk.Button(links, text="Open Log", style="Link.TButton", command=self.open_log).pack(side="left", padx=4)
        self.patch_button = ttk.Button(links, text="Patch", style="Accent.TButton", command=self.patch)
        self.patch_button.pack(side="right")
        self.restore_button = ttk.Button(links, text="Restore to Vanilla", command=self.restore)
        self.restore_button.pack(side="right", padx=10)
        self.progress = BusyBar(self, mode="determinate")
        self.progress.pack(side="bottom", fill="x", pady=(2, 14))

        card = self.card("Status log", self.columns, grow=True)
        self.log_card = card.master
        card.columnconfigure(0, weight=1)
        card.rowconfigure(0, weight=1)
        self.log = tk.Text(card, height=3, width=64, bg=BG, fg=MUTED, relief="flat", state="disabled",
                           font=("Consolas", 9), padx=10, pady=8, highlightthickness=1,
                           highlightbackground=LINE, highlightcolor=RED, selectbackground=RED_DARK)
        self.log.grid(row=0, column=0, sticky="nsew")

        self.columns.pack(fill="both", expand=True)
        self.protocol("WM_DELETE_WINDOW", self.close)
        self.fit_window()
        dark_title_bar(self)
        self.after(100, self.poll)

    def header(self):
        """The Repatched wordmark, then the mod's name as its own badge."""
        head = tk.Frame(self, bg=BG)
        head.pack(fill="x", pady=(0, 14))
        families = tkfont.families(self)
        family = next((f for f in ("Bahnschrift", "Segoe UI Black", "Arial Black") if f in families), "Helvetica")
        font = tkfont.Font(self, family=family, size=28, weight="bold")
        tall = font.metrics("linespace")
        mark = tk.Canvas(head, bg=BG, height=tall, highlightthickness=0)
        mark.pack(anchor="w")
        mark.create_rectangle(0, 8, 7, tall - 8, fill=RED, width=0)
        x = 20
        for i, letter in enumerate("REPATCHED"):
            mark.create_text(x, tall / 2, text=letter, anchor="w", font=font, fill=RED_HOVER if i < 2 else FG)
            x += font.measure(letter) + 7
        mark.config(width=x)
        tk.Label(head, text="DARK SOULS REMASTERED  \u2022  COMPANION MOD", bg=RED_DARK, fg=FG,
                 font=("Segoe UI", 8, "bold"), padx=8, pady=2).pack(anchor="w", padx=(20, 0), pady=(2, 8))
        rule = tk.Frame(head, bg=LINE, height=1)
        rule.pack(fill="x")
        tk.Frame(rule, bg=RED, height=1, width=90).place(x=0, y=0)
        tk.Label(head, text="Offline play only. Close the game before patching.", bg=BG, fg=MUTED,
                 font=("Segoe UI", 9)).pack(anchor="w", pady=(8, 0))

    def fit_window(self):
        """Sets the starting and smallest size (one column), then watches for width changes."""
        self.arrange(False)
        self.update_idletasks()
        width, height = self.winfo_reqwidth(), self.winfo_reqheight()
        height = min(height, self.winfo_screenheight() - 80)  # small or scaled screens
        self.minsize(width, height)
        self.geometry(f"{width}x{min(height + 60, max(height, self.winfo_screenheight() - 80))}")
        self.bind("<Configure>", self.resized)

    def resized(self, event):
        if event.widget is self:
            self.arrange(event.width >= 1050)

    def arrange(self, wide):
        """Wide: settings on the left, log filling the right. Narrow: log underneath."""
        if wide == self.wide:
            return
        self.wide = wide
        grid = self.columns
        grid.columnconfigure(0, weight=1)
        grid.columnconfigure(1, weight=1 if wide else 0)
        grid.rowconfigure(0, weight=1 if wide else 0)
        grid.rowconfigure(1, weight=0 if wide else 1)
        self.left.grid(row=0, column=0, sticky="new", padx=(0, 10 if wide else 0))
        self.log_card.grid(row=0 if wide else 1, column=1 if wide else 0, sticky="nsew", pady=(0, 10))

    def card(self, title, parent, grow=False):
        outer = tk.Frame(parent, bg=CARD, highlightthickness=1, highlightbackground=LINE, padx=14, pady=10)
        if parent is self.left:
            outer.pack(fill="x", pady=(0, 10))
        ttk.Label(outer, text=title, style="Card.TLabel").pack(anchor="w", pady=(0, 6))
        body = tk.Frame(outer, bg=CARD)
        body.pack(fill="both", expand=grow)
        return body

    def style_widgets(self):
        s = ttk.Style(self)
        s.theme_use("clam")
        s.configure(".", background=CARD, foreground=FG, fieldbackground=FIELD, bordercolor=LINE,
                    lightcolor=FIELD, darkcolor=FIELD, troughcolor=FIELD, insertcolor=FG,
                    selectbackground=RED_DARK, selectforeground=FG, font=("Segoe UI", 10),
                    arrowcolor=FG, focuscolor=RED)
        s.configure("Card.TLabel", font=("Segoe UI Semibold", 11))
        s.configure("Muted.TLabel", foreground=MUTED, font=("Segoe UI", 9))
        for name in ("TEntry", "TCombobox", "TSpinbox"):
            s.configure(name, padding=4)
            s.map(name, bordercolor=[("focus", RED), ("hover", MUTED)], lightcolor=[("focus", RED)],
                  fieldbackground=[("disabled", CARD), ("readonly", FIELD)],
                  foreground=[("disabled", MUTED), ("readonly", FG)], arrowcolor=[("hover", RED_HOVER)])
        s.configure("TButton", background=FIELD, padding=(14, 6))
        s.map("TButton", background=[("pressed", BG), ("active", LINE)],
              bordercolor=[("focus", RED), ("active", MUTED)])
        s.configure("Link.TButton", background=BG, foreground=MUTED, bordercolor=BG,
                    lightcolor=BG, darkcolor=BG, padding=(8, 6))
        s.map("Link.TButton", background=[("active", CARD)], foreground=[("active", FG)],
              bordercolor=[("focus", RED)])
        s.configure("Accent.TButton", background=RED, foreground="#ffffff", bordercolor=RED,
                    lightcolor=RED, darkcolor=RED, padding=(34, 7), font=("Segoe UI", 10, "bold"))
        s.map("Accent.TButton", background=[("disabled", RED_DARK), ("pressed", "#9c1224"), ("active", RED_HOVER)],
              bordercolor=[("focus", "#ffffff"), ("active", RED_HOVER)],
              lightcolor=[("active", RED_HOVER)], darkcolor=[("active", RED_HOVER)])
        s.configure("TCheckbutton", indicatorbackground=FIELD, indicatorforeground="#ffffff", padding=4)
        s.map("TCheckbutton", background=[("active", CARD)], foreground=[("active", "#ffffff")],
              indicatorbackground=[("selected", RED), ("active", LINE)])
        s.configure("Horizontal.TProgressbar", troughcolor=CARD, background=RED, bordercolor=BG,
                    lightcolor=RED, darkcolor=RED, thickness=5)
        self.option_add("*TCombobox*Listbox.background", FIELD)
        self.option_add("*TCombobox*Listbox.foreground", FG)
        self.option_add("*TCombobox*Listbox.selectBackground", RED)
        self.option_add("*TCombobox*Listbox.selectForeground", "#ffffff")

    def label(self, parent, row, text):
        ttk.Label(parent, text=text).grid(row=row, column=0, sticky="w", padx=(0, 16), pady=4)

    def combo(self, parent, row, variable, values):
        ttk.Combobox(parent, textvariable=variable, values=values, state="readonly").grid(
            row=row, column=1, sticky="ew", pady=4)

    def number(self, parent, row, text, variable, low, high, step, check_text, check):
        self.label(parent, row, text)
        box = ttk.Spinbox(parent, textvariable=variable, from_=low, to=high, increment=step, width=10)
        box.grid(row=row, column=1, sticky="w", pady=4)
        toggle = lambda: box.config(state="disabled" if check.get() else "normal")
        # Health stays editable with infinite health: it is still the size of the bar.
        ttk.Checkbutton(parent, text=check_text, variable=check,
                        command=toggle if text.startswith("Damage") else None).grid(row=row, column=2, sticky="e")

    def browse(self):
        path = filedialog.askopenfilename(title=f"Select {EXE_NAME}", filetypes=[("Dark Souls Remastered", EXE_NAME)])
        if path:
            self.game.set(path)

    def open_log(self):
        log = Path(self.game.get()).parent / "repatched_companion.log"
        if self.game.get() and log.is_file() and hasattr(os, "startfile"):
            os.startfile(log)
        else:
            messagebox.showinfo("Open Log", "No log yet. Play once after patching.")

    def patch(self):
        try:
            hp, damage = int(self.hp.get()), float(self.damage.get())
            if not (1 <= hp <= 999999 and 0.5 <= damage <= 10):
                raise ValueError
        except ValueError:
            return messagebox.showerror("Invalid value", "Health: 1 to 999999. Damage: 0.5 to 10.")
        options = dict(preset=self.preset.get(), ai=self.ai.get(), hp=hp, infinite_hp=self.infinite_hp.get(),
                       damage=damage, one_shot=self.one_shot.get())
        game = self.game.get()

        def job():
            patcher.configure(game, **options)
            remove_old_files(patcher.GAME)
            install_dll(patcher.GAME)  # first: fails fast if the game is running
            patcher.patch()
        self.run(job, "Patch complete. Start the game offline and press F5.")

    def restore(self):
        game = self.game.get()

        def job():
            patcher.configure(game)
            remove_old_files(patcher.GAME)
            remove_dll(patcher.GAME)
            patcher.restore()
        self.run(job, "Vanilla files restored.")

    def run(self, job, done):
        self.busy = True
        for button in (self.patch_button, self.restore_button):
            button.state(["disabled"])
        self.progress.start(12)

        def worker():
            old = sys.stdout
            sys.stdout = Writer(self.messages)
            try:
                job()
                print(done)
            except PermissionError as error:
                print(f"ERROR: access denied ({error.filename}). Close the game, or run as administrator.")
                save_error(traceback.format_exc())
            except SystemExit as error:  # the patcher's own "stop" messages
                print(f"ERROR: {error}")
            except Exception as error:
                print(f"ERROR: {error}")
                details = traceback.format_exc()
                print(details)
                save_error(details)
            finally:
                sys.stdout = old
                self.messages.put(None)
        threading.Thread(target=worker, daemon=True).start()

    def poll(self):
        while not self.messages.empty():
            text = self.messages.get()
            if text is None:
                self.busy = False
                self.progress.stop()
                for button in (self.patch_button, self.restore_button):
                    button.state(["!disabled"])
                continue
            self.log.config(state="normal")
            self.log.insert("end", text)
            self.log.see("end")
            self.log.config(state="disabled")
        self.after(100, self.poll)

    def close(self):
        if self.busy:
            messagebox.showwarning("Still working", "Wait for the current step to finish.")
        else:
            self.destroy()


if __name__ == "__main__":
    App().mainloop()
