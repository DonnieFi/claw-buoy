#!/usr/bin/env python3
"""Claw Buoy: Harbour Shift. Foreground only; never starts a model or schedules work."""
from __future__ import annotations

import argparse
import base64
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import threading
import time
import unicodedata
import uuid

TOOLS = Path(__file__).resolve().parent
MAIN = TOOLS.parent / "firmware/esp-openclaw-node/examples/esp32-node/main"
PREVIEW = TOOLS / "harbour"
POLL = 12
ROWS = 6
LIMIT = 200
PAGE_MS = 6000 * ROWS
REQUEST = {
    "activeOnly": True, "limit": LIMIT, "rowMode": "compact",
    "includeLastMessage": False, "includeDerivedTitles": False,
}


class FeedError(Exception):
    """Safe to display. Never include raw Gateway output here."""


class LinkError(FeedError):
    """Temporary transport failure. Discard the sample, not the publisher."""


def link_interrupted(exc: subprocess.CalledProcessError) -> bool:
    # Prefer structured --json errors. Never log diagnostics, titles or argv.
    if exc.returncode != 1:
        return False
    try:
        failure = json.loads(exc.stdout or b"{}")
    except ValueError:
        failure = {}
    error = failure.get("error") if isinstance(failure, dict) else None
    if isinstance(error, dict) and error.get("type"):
        if error["type"] == "gateway_transport_error":
            return error.get("kind") == "timeout" or (
                error.get("kind") == "closed" and error.get("code") in (1001, 1006, 1012, 1013))
        if error["type"] != "gateway_request_error" or error.get("code") != "UNAVAILABLE":
            return False
        details = error.get("details")
        if isinstance(details, dict):
            cause = details.get("nodeError")
            code = cause.get("code") if isinstance(cause, dict) else details.get("code")
            if code:
                return code in ("NOT_CONNECTED", "DISCONNECTED", "TIMEOUT", "ROUTE_CHANGED")
    # Older CLIs may only send text.
    diagnostic = b"\n".join(part for part in (exc.stderr, exc.stdout) if part).lower()
    if re.search(
            rb"denied|forbidden|unauthorized|permission|approval|pairing required|missing scope|auth failed",
            diagnostic):
        return False
    return bool(re.search(
        rb"\b(node not connected|node disconnected|node invoke timed out|"
        rb"node connection changed before dispatch|gateway timeout after|"
        rb"gateway not reachable|gateway closed \((?:1001|1006|1012|1013)|"
        rb"econnreset|econnrefused|etimedout)\b", diagnostic))


def gateway(method: str, params: dict) -> dict:
    """Use the operator's existing CLI identity. No tokens or config on the node."""
    try:
        result = subprocess.run(
            ["openclaw", "gateway", "call", method, "--json", "--timeout", "8000",
             "--params", json.dumps(params, separators=(",", ":"))],
            check=True, timeout=11, capture_output=True,
        )
        response = json.loads(result.stdout)
    except subprocess.TimeoutExpired as exc:
        raise LinkError(f"{method} timed out.") from exc
    except subprocess.CalledProcessError as exc:
        if link_interrupted(exc):
            raise LinkError(f"{method} connection interrupted.") from exc
        raise FeedError(f"{method} failed; check the OpenClaw CLI and its access.") from exc
    except (OSError, subprocess.SubprocessError, ValueError) as exc:
        raise FeedError(f"{method} failed; check the OpenClaw CLI and its access.") from exc
    if not isinstance(response, dict):
        raise FeedError(f"{method} returned an unexpected response.")
    return response


def clean(value: object, width: int) -> str:
    if not isinstance(value, str):
        return ""
    plain = unicodedata.normalize("NFKD", value).encode("ascii", "ignore").decode()
    return re.sub(r"[^A-Z0-9.+:/-]+", " ", plain.upper()).strip()[:width].rstrip()


def metric(value: object) -> str:
    return str(value) if type(value) is int and 0 <= value < 1_000_000_000 else "-"


def thread_title(row: dict, width: int = 20) -> str:
    """Saved thread names, not channel contacts, transcript excerpts or keys."""
    value = row.get("label")
    if not isinstance(value, str) or not value.strip():
        # OpenClaw also stores generated Control UI titles in displayName.
        # On messaging channels that same field can be a sender or group name.
        if (not re.match(r"^agent:[^:]+:dashboard:", row["key"]) or
                row.get("kind") != "direct" or row.get("titlePending") or row.get("channel")):
            return ""
        value = row.get("displayName")
    if not isinstance(value, str):
        return ""
    value = value.strip()
    if (not value or value in (row["key"], row.get("sessionId")) or
            re.search(r"@|://|(?:^|\s)agent:|\b[0-9a-f]{8}-[0-9a-f-]{27,}\b|(?:\d[ ().-]*){7}", value, re.I)):
        return ""
    title = clean(value, 256)
    if len(title) <= width:
        return title
    # Do not leave half a word on the LCD, except for a single oversized word.
    stop = title.rfind(" ", 0, width - 2)
    return title[:stop if stop > 0 else width - 3] + "..."


class Roster:
    """Stable short numbers for concurrent threads; session keys stay on this host."""
    def __init__(self, aliases: dict[str, str] | None = None, labels: bool = False,
                 *, titles: bool = False):
        self.aliases = aliases or {}
        self.labels = labels
        self.titles = titles
        self.ids: dict[str, int] = {}
        self.page = 0
        self.next_page = 0

    def project(self, data: dict) -> str:
        rows = data.get("sessions")
        ts = data.get("ts")
        if (not isinstance(rows, (list, tuple)) or type(ts) is not int or
                not 1_700_000_000_000 <= ts <= 4_102_444_800_000 or
                type(data.get("count")) is not int or type(data.get("totalCount")) is not int or
                len(rows) > LIMIT or data.get("count") != len(rows) or
                data.get("totalCount") != len(rows) or data.get("hasMore") or
                data.get("nextOffset") is not None or data.get("truncationReason")):
            raise FeedError("Incomplete session list. Not reporting the crew as idle.")
        keys = set()
        for row in rows:
            if (not isinstance(row, dict) or not isinstance(row.get("key"), str) or
                    not row["key"] or row["key"] in keys or
                    row.get("hasActiveRun") is not True or
                    row.get("status") not in ("queued", "running")):
                raise FeedError("Unverified session activity; check activeOnly support.")
            keys.add(row["key"])

        ids = {key: n for key, n in self.ids.items() if key in keys}
        unused = iter(sorted(set(range(1, LIMIT + 1)) - set(ids.values())))
        for row in rows:
            if row["key"] not in ids:
                ids[row["key"]] = next(unused)
        self.ids = ids
        rows = sorted(rows, key=lambda r: (r["status"] == "queued", ids[r["key"]]))
        running = sum(r["status"] == "running" for r in rows)
        pages = max(1, (len(rows) + ROWS - 1) // ROWS)
        if self.page >= pages or not self.next_page:
            self.page = 0
            self.next_page = ts + PAGE_MS
        elif ts >= self.next_page:
            self.page = (self.page + 1) % pages
            self.next_page = ts + PAGE_MS
        offset = self.page * ROWS
        parts = [f"HS1|{ts}|{running}|{len(rows)-running}|{offset}"]
        for row in rows[offset:offset+ROWS]:
            raw = row.get("agentId")
            actor = raw if isinstance(raw, str) else ""
            name = self.aliases.get(actor)
            if not name and re.fullmatch(r"[A-Za-z][A-Za-z0-9_-]{0,31}", actor):
                name = actor
            name = clean(name, 10) or "AGENT"
            title = clean(row.get("label"), 20) if self.labels else ""
            if self.titles:
                title = thread_title(row)
            tokens = metric(row.get("totalTokens")) if row.get("totalTokensFresh") is True else "-"
            window = metric(row.get("contextTokens") or None)
            start = row.get("startedAt")
            age = "-"
            if (row["status"] == "running" and type(start) is int and
                    1_700_000_000_000 <= start <= ts):
                age = metric((ts - start) // 1000)
            parts.append(f"{ids[row['key']]}|{name}|{title}|{tokens}|{window}|{age}")
        wire = ";".join(parts)
        if len(wire) > 512:
            raise FeedError("Snapshot exceeds the device limit.")
        return wire

    def read(self) -> str:
        data = gateway("sessions.list", REQUEST)
        now = time.time_ns() // 1_000_000
        if type(data.get("ts")) is not int or not -5000 <= now - data["ts"] < 45000:
            raise FeedError("Stale Gateway timestamp; check clock sync.")
        return self.project(data)


def invoke(node: str, command: str, params: dict) -> dict:
    result = gateway("node.invoke", {
        "nodeId": node, "command": command, "params": params,
        "timeoutMs": 5000, "idempotencyKey": str(uuid.uuid4()),
    })
    if result.get("ok") is not True or result.get("nodeId") != node or result.get("command") != command:
        raise FeedError("Missing or mismatched node acknowledgement.")
    payload = result.get("payload")
    if not isinstance(payload, dict) and isinstance(result.get("payloadJSON"), str):
        try:
            payload = json.loads(result["payloadJSON"])
        except ValueError as exc:
            raise FeedError("Invalid node response.") from exc
    if not isinstance(payload, dict):
        raise FeedError("Missing node response.")
    return payload


def verify_node(node: str) -> None:
    state = invoke(node, "display.state", {"harbour": True})
    if state.get("harbourVersion") != 1 or state.get("firmwareRelease") != "claw-buoy-harbour-shift-v1":
        raise FeedError("This is not a Harbour Shift node. No update sent.")


def send(node: str, wire: str) -> None:
    ack = invoke(node, "display.update", {"harbour": wire})
    if (ack.get("updated") is not True or ack.get("harbourVersion") != 1 or
            ack.get("stampMs") != int(wire.split("|")[1])):
        raise FeedError("Node did not confirm this specific Harbour Shift sample.")


def publish(node: str, roster: Roster) -> None:
    verified = False
    reported = False
    delay = 0
    while True:
        try:
            if not verified:
                verify_node(node)
                verified = True
                if not delay:
                    print("Harbour Shift node verified. Ctrl+C to stop.", flush=True)
            start = time.monotonic()
            # An update may have arrived even if its acknowledgement was lost.
            # Never retry the old payload, or send an empty roster on error.
            wire = roster.read()
            send(node, wire)
        except LinkError as exc:
            verified = False
            if not delay:
                print(f"{exc} Waiting for Harbour Shift to reconnect.", file=sys.stderr, flush=True)
            delay = min(30, delay * 2 if delay else 3)
            time.sleep(delay)
            continue
        if delay:
            print("Harbour Shift reconnected. Fresh sample confirmed.", flush=True)
            delay = 0
        if roster.titles and not reported and ";" in wire:
            header, *rows = wire.split(";")
            named = sum(bool(row.split("|")[2]) for row in rows)
            print(f"Sample {header.split('|')[1]} confirmed: {named}/{len(rows)} titled rows.", flush=True)
            reported = True
        time.sleep(max(0.5, POLL - (time.monotonic() - start)))


def preview(live: bool) -> bytes:
    """Inline a small, import-free WebAssembly build of the actual LCD renderer."""
    with tempfile.TemporaryDirectory(prefix="harbour-") as tmp:
        wasm = Path(tmp) / "harbour.wasm"
        try:
            subprocess.run([
                "zig", "cc", "-target", "wasm32-freestanding", "-nostdlib", "-std=c11",
                "-Os", "-Wall", "-Wextra", "-Werror", "-Wl,--no-entry", "-Wl,--export-memory",
                "-I", str(MAIN), str(MAIN / "harbour.c"), str(MAIN / "harbour_scene.c"),
                str(PREVIEW / "simulator.c"), "-o", str(wasm),
            ], check=True, timeout=90)
        except (OSError, subprocess.SubprocessError) as exc:
            raise FeedError("Preview build failed; the preview needs Zig with wasm32 support.") from exc
        encoded = base64.b64encode(wasm.read_bytes()).decode()
    template = (PREVIEW / "preview.html").read_text(encoding="utf-8")
    return (template.replace("@@WASM@@", encoded)
            .replace("@@LIVE@@", json.dumps(live)).encode("utf-8"))


def serve(roster: Roster, port: int) -> None:
    page = preview(True)
    lock = threading.Lock()
    cache = b""
    due = 0.0

    class Handler(BaseHTTPRequestHandler):
        def log_message(self, *args):
            pass

        def reply(self, code, mime, content):
            self.send_response(code)
            self.send_header("Content-Type", mime)
            self.send_header("Content-Length", str(len(content)))
            self.send_header("Cache-Control", "no-store")
            self.send_header("X-Content-Type-Options", "nosniff")
            self.send_header("X-Frame-Options", "DENY")
            self.send_header("Cross-Origin-Resource-Policy", "same-origin")
            self.send_header("Content-Security-Policy", "default-src 'none'; connect-src 'self'; "
                             "style-src 'unsafe-inline'; script-src 'unsafe-inline' 'wasm-unsafe-eval'; "
                             "frame-ancestors 'none'; base-uri 'none'")
            self.end_headers()
            self.wfile.write(content)

        def do_GET(self):
            nonlocal cache, due
            if self.headers.get("Host") != f"127.0.0.1:{self.server.server_port}":
                self.reply(403, "text/plain", b"Local access only")
            elif self.path == "/":
                self.reply(200, "text/html; charset=utf-8", page)
            elif self.path == "/snapshot" and self.headers.get("X-Harbour-Shift") == "1":
                with lock:
                    if time.monotonic() >= due:
                        due = time.monotonic() + POLL
                        try:
                            cache = roster.read().encode("ascii")
                        except FeedError as exc:
                            print(exc, file=sys.stderr)
                            cache = b""
                    content = cache
                self.reply(200 if content else 503, "text/plain", content)
            else:
                self.reply(404, "text/plain", b"Not found")

    with ThreadingHTTPServer(("127.0.0.1", port), Handler) as server:
        print(f"Harbour Shift · http://127.0.0.1:{server.server_port}/  (Ctrl+C to stop)", flush=True)
        server.serve_forever()


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument("--once", action="store_true", help="Print one sanitized live sample; no device I/O")
    mode.add_argument("--serve", action="store_true", help="Live desk display on this computer (loopback only)")
    mode.add_argument("--export", type=Path, metavar="FILE.html", help="Build a standalone offline demo; no Gateway")
    mode.add_argument("--node", metavar="NODE_ID", help="Feed this exact paired Harbour Shift device until stopped")
    parser.add_argument("--port", type=int, default=8741, help="Loopback preview port (default: 8741)")
    parser.add_argument("--alias", action="append", default=[], metavar="ID=NAME", help="e.g. main=Auggie")
    names = parser.add_mutually_exclusive_group()
    names.add_argument("--labels", action="store_true", help="Opt in to showing explicit session labels")
    names.add_argument("--titles", action="store_true", help="Show saved labels and Control UI thread titles")
    args = parser.parse_args()
    aliases = {}
    for spec in args.alias:
        key, sep, name = spec.partition("=")
        if not sep or not key or not clean(name, 10):
            parser.error("--alias expects ID=NAME")
        aliases[key] = name
    roster = Roster(aliases, args.labels, titles=args.titles)
    try:
        if args.export:
            if args.export.suffix.lower() != ".html":
                parser.error("--export expects a .html file")
            args.export.write_bytes(preview(False))
        elif args.once:
            print(json.dumps({"harbour": roster.read()}))
        elif args.serve:
            if not 0 <= args.port <= 65535:
                parser.error("Port out of range")
            serve(roster, args.port)
        else:
            if not re.fullmatch(r"[A-Za-z0-9_.:-]{6,128}", args.node):
                parser.error("Use the exact paired node ID, not a display name")
            publish(args.node, roster)
    except KeyboardInterrupt:
        return 0
    except (FeedError, OSError) as exc:
        print(exc, file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
