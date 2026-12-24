#!/usr/bin/env python3

import json
import subprocess
import sys
import tempfile
from pathlib import Path


ROOT = Path(__file__).resolve().parents[1]


with tempfile.TemporaryDirectory() as raw_temp:
    temp = Path(raw_temp)
    site = temp / "site"
    site.mkdir()
    (site / "index.html").write_text("<!doctype html><body>VCF</body>", encoding="utf-8")

    subprocess.run(
        [
            sys.executable,
            str(ROOT / "tools" / "prepare-server-site.py"),
            "--site",
            str(site),
            "--api-url",
            "/Sched/api/index.php",
            "--revision",
            "abc123",
        ],
        check=True,
    )

    html = (site / "index.html").read_text(encoding="utf-8")
    for token in (
        'window.VCF_CLOUD_API_URL="/Sched/api/index.php"',
        'window.VCF_5DB_API_URL="/BD1/api/5db.php"',
        "rapfi/vcf-5db-cloud.js?v=abc123",
    ):
        if token not in html:
            raise AssertionError(f"server site missing {token}")
    if "accounts.google.com/gsi/client" in html:
        raise AssertionError("BD1 must use the existing Sched login page")

    deployment = json.loads((site / "deployment.json").read_text(encoding="utf-8"))
    if deployment["revision"] != "abc123" or deployment["target"] != "BD1":
        raise AssertionError("deployment metadata is incorrect")
    if not (site / "rapfi" / "vcf-5db-cloud.js").is_file():
        raise AssertionError("cloud UI was not copied")
    if not (site / "api" / "5db.php").is_file():
        raise AssertionError("5DB private cloud API was not copied")

    callback = site / "api" / "google-login.php"
    if callback.read_bytes() != (ROOT / "api" / callback.name).read_bytes():
        raise AssertionError("Google redirect callback missing or changed")
    cloud = (site / "rapfi" / "vcf-5db-cloud.js").read_text()
    for marker in ('get("googleTest") === "redirect"', 'callback: onGoogleCredential',
                   'https://www.renju.org.tw/BD1/api/google-login.php'):
        assert marker in cloud, marker

print("Server site preparation test passed")
