#!/usr/bin/env python3
"""Запуск автотеста BlueZ-бэкенда.

Поднимает частную шину D-Bus, выдаёт её тесту за системную (DBUS_SYSTEM_BUS_ADDRESS),
запускает на ней поддельный BlueZ (fake_bluez.py) и сам тест.

    python3 tests/run_bluez_test.py build/bluez_backend_test

Поддельному BlueZ нужны python3-dbus и python3-gi. Если они стоят у другого
интерпретатора, укажите его: PUGTOOTH_TEST_PYTHON=/usr/bin/python3.12.
"""

import os
import shutil
import subprocess
import sys
import tempfile


def stop(proc):
    if proc and proc.poll() is None:
        proc.terminate()
        try:
            proc.wait(timeout=5)
        except subprocess.TimeoutExpired:
            proc.kill()


def main():
    if len(sys.argv) != 2:
        print(__doc__)
        return 2
    test_bin = os.path.abspath(sys.argv[1])
    here = os.path.dirname(os.path.abspath(__file__))
    python = os.environ.get("PUGTOOTH_TEST_PYTHON", sys.executable)
    tmp = tempfile.mkdtemp(prefix="pugtooth-test-")
    daemon = fake = None
    try:
        daemon = subprocess.Popen(
            ["dbus-daemon", "--session", "--nofork", "--nopidfile", "--print-address=1",
             "--address=unix:path=" + os.path.join(tmp, "bus")],
            stdout=subprocess.PIPE, text=True)
        address = daemon.stdout.readline().strip()
        if not address:
            print("Не удалось запустить dbus-daemon")
            return 2
        env = dict(os.environ, DBUS_SYSTEM_BUS_ADDRESS=address)

        fake = subprocess.Popen([python, os.path.join(here, "fake_bluez.py")], env=env,
                                stdout=subprocess.PIPE, text=True)
        if "ready" not in (fake.stdout.readline() or ""):
            print("Поддельный BlueZ не запустился (нужны python3-dbus и python3-gi)")
            return 2

        return subprocess.run([test_bin], env=env, timeout=180).returncode
    finally:
        stop(fake)
        stop(daemon)
        shutil.rmtree(tmp, ignore_errors=True)


if __name__ == "__main__":
    sys.exit(main())
