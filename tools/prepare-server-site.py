#!/usr/bin/env python3
"""Add shared Sched member login and private 5DB storage to the VCF site."""

from __future__ import annotations

import argparse
import json
import re
import shutil
from datetime import datetime, timezone
from pathlib import Path


ROOT = Path(__file__).resolve().parents[1]
MARKER = "<!-- vcf-server-cloud -->"


def copy_file(source: Path, destination: Path) -> None:
    if not source.is_file():
        raise FileNotFoundError(source)
    destination.parent.mkdir(parents=True, exist_ok=True)
    shutil.copy2(source, destination)


def compact_workbench(html: str) -> str:
    """Build the existing /5db/ view from the single deployed workbench source."""
    def replace_once(source: str, old: str, new: str) -> str:
        if source.count(old) != 1:
            raise ValueError(f"compact workbench marker missing or duplicated: {old}")
        return source.replace(old, new, 1)

    html = replace_once(html, '<html lang="zh-Hant">', '<html lang="zh-Hant" data-vcf-compact="1">')
    html = replace_once(html, "<head>", '<head>\n<base href="/BD1/">')
    # Keep the local file controls in the DOM for the shared handlers, but
    # preserve the existing 5db site's cloud-only header.
    start = '    <a class="bb-lab-link" href="rapfi/lab.html">'
    html = replace_once(html, start, '    <div hidden>\n' + start)
    end = '    <button id="bb-hard-refresh" type="button">'
    pattern = re.escape(end) + r"[^<]*</button>"
    html, count = re.subn(pattern, lambda m: m.group() + "\n    </div>", html)
    if count != 1:
        raise ValueError("compact workbench local controls marker is missing")
    for tab in ("generator", "benchmark"):
        html, count = re.subn(r'^[ \t]*<button id="vcf-tab-' + tab + r'"[^\n]*</button>\n', "", html, flags=re.M)
        if count != 1:
            raise ValueError(f"compact workbench tab marker is missing: {tab}")
    return re.sub(r'^<script src="[^"]+" data-bd1-only></script>\n', "", html, flags=re.M)


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("--site", type=Path, required=True)
    parser.add_argument("--compact-site", type=Path, help="artifact directory for the existing /5db/ entry")
    parser.add_argument("--api-url", required=True)
    parser.add_argument("--revision", required=True)
    args = parser.parse_args()

    site = args.site.resolve()
    index = site / "index.html"
    if not index.is_file():
        raise FileNotFoundError(index)
    if not args.api_url.startswith(("/", "https://")):
        raise ValueError("api-url must be an absolute path or HTTPS URL")
    revision = args.revision.strip()
    if not revision or not all(char.isalnum() or char in "._-" for char in revision):
        raise ValueError("revision contains unsupported characters")

    copy_file(ROOT / "rapfi" / "vcf-5db-cloud.js", site / "rapfi" / "vcf-5db-cloud.js")
    copy_file(ROOT / "api" / "5db.php", site / "api" / "5db.php")
    copy_file(ROOT / "api" / "google-login.php", site / "api" / "google-login.php")

    html = index.read_text(encoding="utf-8")
    if MARKER in html or "</body>" not in html:
        raise RuntimeError("server feature injection point is missing or duplicated")
    version = revision[:12]
    block = f"""{MARKER}
<script>window.VCF_CLOUD_API_URL={json.dumps(args.api_url, ensure_ascii=False)};window.VCF_5DB_API_URL="/BD1/api/5db.php";</script>
<script src="rapfi/vcf-5db-cloud.js?v={version}"></script>
"""
    server_html = html.replace("</body>", block + "\n</body>", 1)
    index.write_text(server_html, encoding="utf-8", newline="\n")
    if args.compact_site:
        compact = args.compact_site.resolve()
        if compact == site or site in compact.parents or ROOT == compact:
            raise ValueError("compact artifact must not be inside the BD1 or source root")
        compact.mkdir(parents=True, exist_ok=True)
        (compact / "index.html").write_text(compact_workbench(server_html), encoding="utf-8", newline="\n")

    deployment = {
        "source": "5871224/VCF",
        "revision": revision,
        "target": "BD1",
        "generated_at": datetime.now(timezone.utc).isoformat(),
    }
    (site / "deployment.json").write_text(
        json.dumps(deployment, ensure_ascii=False, indent=2) + "\n",
        encoding="utf-8",
        newline="\n",
    )
    print(f"Prepared server site for {deployment['source']}@{revision}")


if __name__ == "__main__":
    main()
