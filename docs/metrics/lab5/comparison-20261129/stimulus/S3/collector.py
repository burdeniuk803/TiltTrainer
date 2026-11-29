"""Advance the ordinary TiltTrainer S3 plan on its MCU clock."""
from __future__ import annotations

import argparse
from dataclasses import dataclass, field
import hashlib
import json
from pathlib import Path
import re
import time

import os
BUILD = os.environ["TT_EXPECTED_BUILD"]
TARGET_MS = 250_000
HOST_GUARD_S = 420
PROGRESS_GUARD_S = 45
MAX_GAP_MS = 1_000


@dataclass
class S3:
    boot_count: int = 0
    stamps: list = field(default_factory=list)
    loaded_start: int | None = None
    loaded_stop: int | None = None
    work_requested: bool = False
    work_confirmed: bool = False
    store_errors: int = 0
    issues: list = field(default_factory=list)

    def observe(self, line):
        if line.startswith("STORE ") and " result=ERROR" in line:
            self.store_errors += 1
        if line.startswith("BOOT "):
            self.boot_count += 1
            if self.boot_count != 1:
                self.issues.append("repeated_boot")
            if f" build={BUILD} " not in line:
                self.issues.append("build_mismatch")
        if "FATAL " in line:
            self.issues.append("firmware_fatal")
        if self.issues or self.loaded_stop is not None:
            return ()
        if line == "WORK requested_us=20000 resolution_us=1000" and self.work_requested:
            self.work_confirmed = True
        if line.startswith("STATS_END ") and self.work_confirmed:
            return ("STATS",)
        match = re.match(r"^DATA t_ms=(\d+) ", line)
        if not match:
            return ()
        stamp = int(match[1])
        if self.boot_count != 1:
            self.issues.append("data_without_matching_boot")
        if self.stamps and not 0 < stamp - self.stamps[-1] <= MAX_GAP_MS:
            self.issues.append("mcu_clock_discontinuity")
        self.stamps.append(stamp)
        if self.issues:
            return ()
        if self.work_confirmed:
            if self.loaded_start is None:
                self.loaded_start = stamp
            if stamp - self.loaded_start >= TARGET_MS:
                self.loaded_stop = stamp
                return ("WORK 0", "STATS", "TASKS", "FLASH")
        elif not self.work_requested and stamp >= 5_000:
            self.work_requested = True
            return ("WORK 20000", "STATS")
        return ()

    def result(self):
        stamps = self.stamps
        whole = stamps[-1] - stamps[0] if stamps else 0
        loaded_end = self.loaded_stop if self.loaded_stop is not None else (stamps[-1] if stamps else None)
        loaded_span = loaded_end - self.loaded_start if self.loaded_start is not None else 0
        issues = list(self.issues)
        if self.loaded_stop is None:
            issues.append("insufficient_loaded_MCU_interval")
        return {
            "valid_interval": not issues, "target_mcu_ms": TARGET_MS, "mcu_interval_ms": whole,
            "loaded_interval_ms": loaded_span, "loaded_start_mcu_ms": self.loaded_start,
            "target_reached_mcu_ms": self.loaded_stop, "work_confirmed": self.work_confirmed,
            "first_mcu_ms": stamps[0] if stamps else None, "last_mcu_ms": stamps[-1] if stamps else None,
            "max_data_gap_ms": max((b-a for a,b in zip(stamps,stamps[1:])), default=None),
            "data_count_through_stop": len(stamps), "boot_count": self.boot_count,
            "store_errors": self.store_errors, "issues": issues,
        }


def save(path, data):
    temporary = path.with_suffix(path.suffix + ".tmp")
    temporary.write_text(json.dumps(data, ensure_ascii=False, indent=2) + "\n")
    temporary.replace(path)


def replay(path):
    model = S3()
    for line in path.read_bytes().splitlines():
        model.observe(line.decode("ascii", errors="replace"))
    return model.result()


def collect(args):
    import serial

    args.out.mkdir()
    began = time.monotonic()
    deadline = began + HOST_GUARD_S
    files = {f.name: hashlib.sha256(f.read_bytes()).hexdigest()
             for f in args.stand.iterdir() if f.is_file()}
    save(args.out / "inputs.json", {"stand": str(args.stand), "hashes": files, "port": args.port,
                                    "mcu_target_ms": TARGET_MS, "host_guard_seconds": HOST_GUARD_S})
    model = S3()
    link = None
    finish_reason = "host_guard"
    connection_deadline = began + 35
    while time.monotonic() < connection_deadline:
        try:
            link = serial.serial_for_url(f"rfc2217://127.0.0.1:{args.port}",
                                         baudrate=115200, timeout=.1)
            break
        except (OSError, serial.SerialException):
            time.sleep(.15)
    if link is None:
        finish_reason = "connection_failed"
        model.issues.append(finish_reason)
    else:
        last_progress = time.monotonic()
        tail_deadline = None
        pending = b""
        with (args.out / "uart.raw").open("wb") as raw, (args.out / "events.jsonl").open("w") as events:
            try:
                while time.monotonic() < (tail_deadline if tail_deadline is not None else deadline):
                    now = time.monotonic()
                    if tail_deadline is None and now - last_progress > PROGRESS_GUARD_S:
                        finish_reason = "no_MCU_DATA_progress"
                        model.issues.append(finish_reason)
                        break
                    if model.issues:
                        finish_reason = model.issues[0]
                        break
                    data = link.read(65536)
                    if not data:
                        continue
                    raw.write(data)
                    raw.flush()
                    lines = (pending + data).split(b"\n")
                    pending = lines.pop()
                    for line in lines:
                        before = len(model.stamps)
                        for command in model.observe(line.rstrip(b"\r").decode("ascii", errors="replace")):
                            link.write((command + "\n").encode("ascii"))
                            events.write(json.dumps({"command": command, "host_monotonic": time.monotonic(),
                                                      "mcu_ms": model.stamps[-1]}) + "\n")
                            events.flush()
                        if len(model.stamps) != before:
                            last_progress = time.monotonic()
                        if model.loaded_stop is not None and tail_deadline is None:
                            finish_reason = "MCU_target_reached"
                            tail_deadline = time.monotonic() + 3
            except (OSError, serial.SerialException) as error:
                finish_reason = "serial_transport_error"
                model.issues.append(finish_reason)
                events.write(json.dumps({"error_type": type(error).__name__}) + "\n")
            finally:
                link.close()
    result = model.result()
    raw = args.out / "uart.raw"
    result.update(finish_reason=finish_reason, host_elapsed_s=time.monotonic()-began,
                  host_guard_s=HOST_GUARD_S, host_time_is_not_MCU_time=True,
                  uart_sha256=hashlib.sha256(raw.read_bytes()).hexdigest() if raw.exists() else None)
    save(args.out / "result.json", result)
    return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest="action", required=True)
    replay_parser = sub.add_parser("replay")
    replay_parser.add_argument("raw", type=Path)
    run = sub.add_parser("collect")
    run.add_argument("--stand", required=True, type=Path)
    run.add_argument("--out", required=True, type=Path)
    run.add_argument("--port", required=True, type=int, choices=[48763])
    args = parser.parse_args()
    print(json.dumps(replay(args.raw) if args.action == "replay" else collect(args),
                     indent=2, ensure_ascii=False))
