"""Bootstrap backend GD Composer.

Giải nén ``backend.zip`` (chứa server.py + kinetic_sdk/package) vào thư mục
runtime, rồi chạy uvicorn ``server:app`` trên 127.0.0.1:8000.

Mod root spawn script này bằng ``CreateProcess(..., CREATE_NO_WINDOW)``:
    pythonw _bootstrap.py <resourcesDir> <runtimeDir>
"""
from __future__ import annotations

import json
import os
import sys
import urllib.request
import zipfile


def backend_running(base: str = "http://127.0.0.1:8000") -> bool:
    try:
        with urllib.request.urlopen(base + "/providers", timeout=1) as r:
            return r.status == 200
    except Exception:  # noqa: BLE001
        return False


def main() -> int:
    if len(sys.argv) < 3:
        return 1
    res_dir, run_dir = sys.argv[1], sys.argv[2]
    os.makedirs(run_dir, exist_ok=True)
    os.chdir(run_dir)

    zpath = os.path.join(res_dir, "backend.zip")
    if not os.path.exists(os.path.join(run_dir, "server.py")) and os.path.exists(zpath):
        with zipfile.ZipFile(zpath) as z:
            z.extractall(run_dir)

    if zpath and not backend_running():
        # đảm bảo app-dir nhìn thấy server.py + kinetic_sdk
        sys.path.insert(0, run_dir)
        import uvicorn  # noqa: PLC0415

        uvicorn.run("server:app", host="127.0.0.1", port=8000, app_dir=run_dir)
    return 0


if __name__ == "__main__":
    sys.exit(main())