#!/usr/bin/env python3
"""Simple dark Tkinter GUI wrapper around tools/flash.py for Space Pi X4L."""

import queue
import subprocess
import sys
import threading
import tkinter as tk
from pathlib import Path
from tkinter import filedialog, messagebox, ttk

SCRIPT_DIR = Path(__file__).resolve().parent
FLASH_PY = SCRIPT_DIR / "flash.py"

BG = "#0d1117"
CARD = "#161b22"
SUB = "#1c2129"
BD = "#30363d"
TX = "#e6edf3"
MUT = "#8b949e"
ACC = "#3fb950"
INFO = "#58a6ff"
WARN = "#d29922"
ERR = "#f85149"


class FlasherGUI:
    def __init__(self, root: tk.Tk) -> None:
        self.root = root
        self.root.title("Space Pi X4L Flasher")
        self.root.geometry("760x580")
        self.root.minsize(660, 480)
        self.root.configure(bg=BG)

        self.log_queue: "queue.Queue[str]" = queue.Queue()
        self.running = False

        self.tag_var = tk.StringVar(value="")
        self.port_var = tk.StringVar(value="")
        self.dry_run_var = tk.BooleanVar(value=False)
        self.buttons = []

        self._build_ui()
        self.refresh_ports()
        self._poll_log()

    def _build_ui(self) -> None:
        header = tk.Frame(self.root, bg=BG, padx=16, pady=12)
        header.pack(fill="x")
        tk.Label(
            header, text="Space Pi X4L Flasher", bg=BG, fg=TX,
            font=("Segoe UI", 16, "bold"),
        ).pack(side="left")
        tk.Label(
            header, text="GD32F303CB + ESP32-C3", bg=CARD, fg=INFO,
            font=("Segoe UI", 9, "bold"), padx=10, pady=4,
            highlightthickness=1, highlightbackground=BD,
        ).pack(side="right")

        warn = tk.Frame(self.root, bg="#2b2109", padx=12, pady=8,
                        highlightthickness=1, highlightbackground=WARN)
        warn.pack(fill="x", padx=16, pady=(0, 10))
        tk.Label(
            warn,
            text="Safety: Unplug dryer from mains for ST-Link/GD32. For ESP32 USB flashing, disconnect dryer 5 V rail.",
            bg="#2b2109", fg="#f2cc60", font=("Segoe UI", 9),
        ).pack(anchor="w")

        opts = tk.Frame(self.root, bg=CARD, padx=14, pady=12,
                        highlightthickness=1, highlightbackground=BD)
        opts.pack(fill="x", padx=16, pady=(0, 10))

        tk.Label(opts, text="Release tag (empty = latest):", bg=CARD, fg=MUT,
                 font=("Segoe UI", 9)).grid(row=0, column=0, sticky="w")
        tk.Entry(opts, textvariable=self.tag_var, width=14, bg=SUB, fg=TX,
                 insertbackground=TX, relief="flat",
                 highlightthickness=1, highlightbackground=BD).grid(row=0, column=1, padx=(6, 18), sticky="w")

        tk.Label(opts, text="ESP32 Port:", bg=CARD, fg=MUT,
                 font=("Segoe UI", 9)).grid(row=0, column=2, sticky="w")
        self.port_combo = ttk.Combobox(opts, textvariable=self.port_var, width=12, state="normal")
        self.port_combo.grid(row=0, column=3, padx=(6, 6), sticky="w")
        tk.Button(opts, text="Refresh", command=self.refresh_ports, bg=SUB, fg=TX,
                  relief="flat", padx=8, pady=2, cursor="hand2").grid(row=0, column=4, padx=(0, 14))

        tk.Checkbutton(
            opts, text="Dry run (no write)", variable=self.dry_run_var,
            bg=CARD, fg=TX, selectcolor=SUB, activebackground=CARD, activeforeground=TX,
            font=("Segoe UI", 9),
        ).grid(row=0, column=5, sticky="w")

        acts = tk.Frame(self.root, bg=BG, padx=16)
        acts.pack(fill="x", pady=(0, 10))

        def mkbtn(col, row, text, cmd, color=SUB, fg=TX):
            btn = tk.Button(
                acts, text=text, command=cmd, bg=color, fg=fg,
                relief="flat", font=("Segoe UI", 10, "bold"),
                padx=12, pady=9, cursor="hand2",
                activebackground=INFO, activeforeground="#0d1117",
            )
            btn.grid(row=row, column=col, sticky="ew", padx=4, pady=4)
            acts.grid_columnconfigure(col, weight=1)
            self.buttons.append(btn)
            return btn

        mkbtn(0, 0, "1. Back up GD32", self.do_backup)
        mkbtn(1, 0, "2. Flash GD32 (SWD)", self.do_flash_gd32, color="#1f6feb", fg="#ffffff")
        mkbtn(2, 0, "3. Flash ESP32 (USB)", self.do_flash_esp32, color=ACC, fg="#0d1117")

        mkbtn(0, 1, "Check Setup (doctor)", self.do_doctor)
        mkbtn(1, 1, "Backup NV (0x0801F800)", self.do_backup_nv)
        mkbtn(2, 1, "Restore NV (.bin)", self.do_restore_nv)

        log_frame = tk.Frame(self.root, bg=CARD, padx=10, pady=10,
                             highlightthickness=1, highlightbackground=BD)
        log_frame.pack(fill="both", expand=True, padx=16, pady=(0, 14))

        self.log_text = tk.Text(
            log_frame, bg=BG, fg=TX, insertbackground=TX,
            font=("Consolas", 9), relief="flat", wrap="word", state="disabled",
        )
        sb = tk.Scrollbar(log_frame, command=self.log_text.yview)
        self.log_text.configure(yscrollcommand=sb.set)
        sb.pack(side="right", fill="y")
        self.log_text.pack(side="left", fill="both", expand=True)

    def _append_log(self, text: str) -> None:
        self.log_text.configure(state="normal")
        self.log_text.insert("end", text)
        self.log_text.see("end")
        self.log_text.configure(state="disabled")

    def _poll_log(self) -> None:
        try:
            while True:
                msg = self.log_queue.get_nowait()
                if msg == "__DONE__":
                    self.running = False
                    for b in self.buttons:
                        b.configure(state="normal")
                else:
                    self._append_log(msg)
        except queue.Empty:
            pass
        self.root.after(80, self._poll_log)

    def _flash_cmd(self, args: list) -> list:
        if getattr(sys, "frozen", False):
            # When frozen with PyInstaller, invoke flash.py module directly in-process via flag.
            return [sys.executable, "--cli"] + args
        return [sys.executable, str(FLASH_PY)] + args

    def refresh_ports(self) -> None:
        try:
            if getattr(sys, "frozen", False):
                import flash as flash_mod  # type: ignore
                ports = list(flash_mod.detect_serial_ports())
            else:
                sys.path.insert(0, str(SCRIPT_DIR))
                import flash as flash_mod  # type: ignore
                ports = list(flash_mod.detect_serial_ports())
        except Exception as exc:
            self._append_log(f"Port scan error: {exc}\n")
            ports = []
        self.port_combo["values"] = ports
        if ports and (not self.port_var.get() or self.port_var.get() not in ports):
            self.port_var.set(ports[0])

    def _run_task(self, label: str, args: list) -> None:
        if self.running:
            return
        self.running = True
        for b in self.buttons:
            b.configure(state="disabled")
        self._append_log(f"\n=== {label} ===\n")

        def worker() -> None:
            try:
                if getattr(sys, "frozen", False):
                    import io
                    import contextlib
                    import flash as flash_mod  # type: ignore

                    buf = io.StringIO()
                    with contextlib.redirect_stdout(buf), contextlib.redirect_stderr(buf):
                        rc = flash_mod.main(args)
                    self.log_queue.put(buf.getvalue())
                    self.log_queue.put(f"[Exit code {rc}]\n")
                else:
                    proc = subprocess.Popen(
                        [sys.executable, "-u", str(FLASH_PY)] + args,
                        stdout=subprocess.PIPE,
                        stderr=subprocess.STDOUT,
                        text=True,
                        bufsize=1,
                    )
                    assert proc.stdout is not None
                    for line in proc.stdout:
                        self.log_queue.put(line)
                    rc = proc.wait()
                    self.log_queue.put(f"[Exit code {rc}]\n")
            except Exception as exc:
                self.log_queue.put(f"Error: {exc}\n")
            finally:
                self.log_queue.put("__DONE__")

        threading.Thread(target=worker, daemon=True).start()

    def _confirm(self, title: str, msg: str) -> bool:
        if self.dry_run_var.get():
            return True
        return messagebox.askyesno(title, msg)

    def _common_tag(self) -> list:
        tag = self.tag_var.get().strip()
        return ["--tag", tag] if tag else []

    def do_doctor(self) -> None:
        self._run_task("Environment check (doctor)", ["doctor"])

    def do_backup(self) -> None:
        if not self._confirm("Back up GD32", "Is the dryer unplugged from mains and ST-Link connected?"):
            return
        args = ["backup", "--yes"]
        if self.dry_run_var.get():
            args.append("--dry-run")
        self._run_task("Back up GD32", args)

    def do_flash_gd32(self) -> None:
        if not self._confirm("Flash GD32", "Is the dryer unplugged from mains? Back up GD32 first before flashing!"):
            return
        args = ["gd32", "--yes"] + self._common_tag()
        if self.dry_run_var.get():
            args.append("--dry-run")
        self._run_task("Flash GD32", args)

    def do_flash_esp32(self) -> None:
        if not self._confirm("Flash ESP32-C3", "Is USB the ONLY power source for ESP32-C3 (dryer 5 V disconnected)?"):
            return
        args = ["esp32", "--yes"] + self._common_tag()
        port = self.port_var.get().strip()
        if port:
            args.extend(["--port", port])
        if self.dry_run_var.get():
            args.append("--dry-run")
        self._run_task("Flash ESP32-C3", args)

    def do_backup_nv(self) -> None:
        if not self._confirm("Backup NV", "Is the dryer unplugged from mains and ST-Link connected?"):
            return
        args = ["backup-nv", "--yes"]
        if self.dry_run_var.get():
            args.append("--dry-run")
        self._run_task("Backup GD32 NV (0x0801F800)", args)

    def do_restore_nv(self) -> None:
        path = filedialog.askopenfilename(
            title="Select GD32 NV backup (.bin)",
            filetypes=[("Binary files", "*.bin"), ("All files", "*.*")],
        )
        if not path:
            return
        if not self._confirm("Restore NV", f"Write {path} to GD32 NV page 0x0801F800?\nIs the dryer unplugged from mains?"):
            return
        args = ["restore-nv", "--file", path, "--yes"]
        if self.dry_run_var.get():
            args.append("--dry-run")
        self._run_task("Restore GD32 NV", args)


def main() -> int:
    root = tk.Tk()
    FlasherGUI(root)
    root.mainloop()
    return 0


if __name__ == "__main__":
    sys.exit(main())
