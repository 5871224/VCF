#!/usr/bin/env python3

import json
import ftplib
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

print("Server site preparation test passed")

# Shared-memory policy must be scoped, idempotent and safe to roll back.
sys.path.insert(0, str(ROOT))
from tools.deploy_isolation import BLOCK, BEGIN, END, merge_rules, publish_isolation

class FakeFTP:
    def __init__(self, data): self.data = data
    def retrbinary(self, command, callback):
        if self.data is None: raise ftplib.error_perm("550 No such file or directory")
        callback(self.data)
    def storbinary(self, command, file): self.data = file.read()
    def delete(self, name): self.data = None

original = b"# Existing FTP-managed settings\r\nAddType application/wasm .wasm\r\n"
assert merge_rules(original) == original + BLOCK
assert merge_rules(merge_rules(original)) == merge_rules(original)
assert b'Document-Isolation-Policy "isolate-and-credentialless"' in BLOCK
assert b'vcf-bitboard-worker' in BLOCK
assert b'Cross-Origin-Opener-Policy' not in BLOCK
for malformed in (BEGIN, END, END + BEGIN, BEGIN + BEGIN + END):
    try: merge_rules(malformed)
    except ValueError: pass
    else: raise AssertionError("Malformed isolation block must be rejected")
for data in (None, original):
    ftp = FakeFTP(data)
    def fail(): raise RuntimeError("Header missing")
    try: publish_isolation(ftp, fail)
    except RuntimeError: pass
    else: raise AssertionError("Header verification failure must be propagated")
    assert ftp.data == data
    publish_isolation(ftp, lambda: None)
    assert ftp.data == merge_rules(data or b"")
print("BD1 isolation policy preservation and rollback tests passed")
