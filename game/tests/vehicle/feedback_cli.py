#!/usr/bin/env python3
"""Verify the headless wheel signal is passive, opt-in and absent from journals."""

from pathlib import Path
import re
import subprocess
import sys
import tempfile


def main(host, game):
    def run(*flags, reject=False):
        result = subprocess.run([host, "--game-dir", game, "--headless", *flags],
                                text=True, encoding="utf-8", errors="replace",
                                stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=60)
        if reject:
            if result.returncode == 0 or "--wheel-" not in result.stdout:
                raise AssertionError((flags, result.returncode, result.stdout[-700:]))
            return None
        if result.returncode or "wheel_feedback_id=" in result.stdout or "Wheel feedback disabled" in result.stdout:
            raise AssertionError((flags, result.returncode, result.stdout[-700:]))
        signal = [line for line in result.stdout.splitlines() if line.startswith("wheel_signal_port=")]
        if len(signal) != int("--wheel-feedback" in flags):
            raise AssertionError((flags, signal))
        return {key: float(value) for key, value in re.findall(r"([a-z_]+)=([^ ]+)", " ".join(signal))}

    for args in (("--wheel-gain", ".2"), ("--wheel-vibration", "0"), ("--wheel-feedback", "-1"),
                 ("--wheel-feedback", "256"), ("--wheel-feedback", "0", "--wheel-gain", "1.2"),
                 ("--wheel-feedback", "0", "--wheel-vibration", "nan")):
        run(*args, "--frames", "1", reject=True)
    parked = run("--frames", "5", "--wheel-feedback", "0")
    if not (parked["wheel_signal_port"] == 0 and parked["spring"] == 0 and parked["friction"] == .1328):
        raise AssertionError(parked)
    with tempfile.TemporaryDirectory(prefix="omsi-feedback-") as folder:
        base = Path(folder)

        def drive(name, *flags):
            signal = run("--autodrive", "--no-traffic", "--frames", "160", "--trace", base / f"{name}.csv",
                         "--save", base / f"{name}.save", *flags)
            return signal

        drive("baseline")
        active = drive("active", "--wheel-feedback", "255", "--wheel-gain", "1", "--wheel-vibration", "1")
        muted = drive("muted", "--wheel-feedback", "0", "--wheel-gain", "0", "--wheel-vibration", "0")
        if not (active["wheel_signal_port"] == 255 and active["spring"] == active["saturation"] > 0):
            raise AssertionError(active)
        if not all(value == 0 for value in muted.values()):
            raise AssertionError(muted)
        for extension in ("save", "csv"):
            original, observed, silent = [(base / f"{name}.{extension}").read_bytes()
                                          for name in ("baseline", "active", "muted")]
            if not (observed == original == silent and original):
                raise AssertionError(extension)
        run("--resume", base / "active.save", "--frames", "1")
        run("--resume", base / "baseline.save", "--frames", "1", "--wheel-feedback", "1")
    print("Wheel signal and journal checks passed")


if __name__ == "__main__":
    main(*sys.argv[1:])
