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
    compact = temp / "compact"
    (site / "index.html").write_bytes((ROOT / "index.html").read_bytes())

    subprocess.run(
        [
            sys.executable,
            str(ROOT / "tools" / "prepare-server-site.py"),
            "--site",
            str(site),
            "--compact-site",
            str(compact),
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

    compact_html = (compact / "index.html").read_text(encoding="utf-8")
    assert 'data-vcf-compact="1"' in compact_html
    assert 'data-vcf-compact="1"' not in html
    assert 'vcf_workspace_tab_5db' in compact_html
    assert '<base href="/BD1/">' in compact_html
    assert '<base href="/BD1/">' not in html
    for tab in ("calculation", "import"):
        assert f'id="vcf-tab-{tab}"' in compact_html
    for tab in ("generator", "benchmark"):
        assert f'id="vcf-tab-{tab}"' in html and f'id="vcf-tab-{tab}"' not in compact_html
    assert '<div hidden>\n    <a class="bb-lab-link" href="rapfi/lab.html">' in compact_html
    assert 'id="bb-export-file"' in compact_html and 'id="bb-import-record"' in compact_html
    for token in ('id="btn-record-photo"', 'id="vcf-record-settings-panel"', 'rapfi/vcf-5db-cloud.js?v=abc123'):
        assert token in compact_html and token in html

    assert "data-bd1-only" not in compact_html
    for script in ("makevcf-generator-core.js", "makevcf-generator-integrated.js", "vcf-batch-benchmark.js"):
        assert script in html and script not in compact_html
    for script in ("open-four-stop", "settings-persistence", "image-import-fix", "optimized-search-v2"):
        assert script + ".js" in compact_html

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
    cloud = (site / "rapfi" / "vcf-5db-cloud.js").read_text(encoding="utf-8")
    for marker in ('ux_mode: "redirect"', 'click_listener: rememberGooglePage',
                   'https://www.renju.org.tw/BD1/api/google-login.php'):
        assert marker in cloud, marker

print("Server site preparation test passed")
