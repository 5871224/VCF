"""Enable shared VCF tables without changing popup or unrelated site policies."""
from __future__ import annotations

import ftplib
import io
import time
import urllib.request
from pathlib import Path

HEADER = "Document-Isolation-Policy"
VALUE = "isolate-and-credentialless"
BEGIN = b"# BEGIN VCF shared-table isolation"
END = b"# END VCF shared-table isolation"
BLOCK = BEGIN + b'''\n<IfModule mod_headers.c>
    <FilesMatch "^(index\\.html|vcf-bitboard-worker\\.js)$">
        Header always set Document-Isolation-Policy "isolate-and-credentialless"
    </FilesMatch>
</IfModule>\n''' + END + b"\n"


def merge_rules(previous: bytes) -> bytes:
    """Keep all unmanaged bytes unchanged; reject malformed managed blocks."""
    if BEGIN not in previous and END not in previous:
        separator = b"" if not previous or previous.endswith(b"\n") else b"\n"
        return previous + separator + BLOCK
    if previous.count(BEGIN) != 1 or previous.count(END) != 1:
        raise ValueError("BD1 isolation block is ambiguous; refusing to overwrite .htaccess")
    start, end = previous.index(BEGIN), previous.index(END)
    if end < start:
        raise ValueError("BD1 isolation block is malformed")
    end += len(END)
    if previous[end:end + 2] == b"\r\n":
        end += 2
    elif previous[end:end + 1] == b"\n":
        end += 1
    return previous[:start] + BLOCK + previous[end:]


def read_rules(ftp) -> bytes | None:
    buf = io.BytesIO()
    try:
        ftp.retrbinary("RETR .htaccess", buf.write)
    except ftplib.error_perm as err:
        text = str(err).lower()
        if text.startswith("550") and ("no such file" in text or "not found" in text) and not buf.tell():
            return None
        raise
    return buf.getvalue()


def publish_isolation(ftp, verify):
    """Write only the managed block, then verify; restore the exact prior rules on failure."""
    previous = read_rules(ftp)
    updated = merge_rules(previous or b"")
    changed = previous != updated
    try:
        if changed:
            ftp.storbinary("STOR .htaccess", io.BytesIO(updated))
        if read_rules(ftp) != updated:
            raise RuntimeError("BD1 .htaccess read-back mismatch")
        verify()
    except BaseException:
        if changed:
            if previous is not None:
                ftp.storbinary("STOR .htaccess", io.BytesIO(previous))
            elif read_rules(ftp) is not None:
                ftp.delete(".htaccess")
        raise


def verify_bd1_isolation(site: Path, revision: str):
    for url_path, local_path in (("", "index.html"), ("rapfi/vcf-bitboard-worker.js", "rapfi/vcf-bitboard-worker.js")):
        expected = (site / local_path).read_bytes()
        for attempt in range(3):
            req = urllib.request.Request(
                f"https://www.renju.org.tw/BD1/{url_path}?isolation={revision}-{attempt}",
                headers={"Cache-Control": "no-cache"},
            )
            try:
                with urllib.request.urlopen(req, timeout=20) as response:
                    if response.headers.get_all(HEADER) != [VALUE] or response.read() != expected:
                        raise RuntimeError(f"BD1 missing {HEADER} or mismatched content: {local_path}")
                print(f"Verified BD1 {HEADER} on {local_path}")
                break
            except Exception:
                if attempt == 2:
                    raise
                time.sleep(2)
