# SPDX-License-Identifier: MPL-2.0
"""
netserver.py - the network tests' server (architecture 13): the test material over HTTP and HTTPS, in
the ways servers send it. It runs in Windows Python on the PC, started by the suite
(kinoratest/peer.py): WSL's own address is NAT'd, out of the Amiga's reach.

    py -u netserver.py <material drawer> <certificate> <key> [--http 8790] [--https 8791]

Paths, on both ports:

    /f/<name>               the file, range requests answered (206)
    /whole/<name>           the file whole, range requests ignored (200)
    /chunked/<name>         the file in chunks: no length, no ranges
    /break/<bytes>/<name>   as /f/, every answer's connection cut after <bytes> of its body
    /drop/<bytes>/<name>    as /break/, and the first request for the rest after each cut closed without an answer
    /paced/<rate>/<name>    as /f/, at <rate> bytes a second: a server slower than the film
    /redirect/<n>/<path>    a 302 to /redirect/<n-1>/<path>, at 1 to /<path>: addresses without the host
    /status/<code>          that status, no body
    /auth/<name>            as /f/, behind Basic authentication (USER, PASSWORD)
    /radio/<name>?...       a radio: the file over and over, without end, the ICY way (below)
    /list/<kind>/<path>     a playlist of one entry, this server's /<path>: kind pls, m3u or bare (an address alone);
                            /list/pls/missing/<path> lists a missing film first
    /live/<id>/<drawer>/index.m3u8
                            an HLS media playlist made live from <drawer>/index.m3u8: a window of LIVE_WINDOW segments
                            that moves on a segment each target duration from the first request for <id>, the end
                            named once it reached the recorded one's; its segments as /f/ gives them. ?away=<n>:
                            the first request for it is answered, the next <n> with a 503
    /stream/<drawer>/       <drawer>/index.m3u8 under an address without its name, known by its type alone; the
                            drawer's files under it

Names may lie in drawers of the material (hls_ts/seg00.ts); a file goes with its type by its name (HLS's playlists
application/vnd.apple.mpegurl).

A radio's query: style=icecast (HTTP/1.0 200 with icy- headers, the default) or shoutcast ("ICY 200 OK", its headers
in the body); metaint=<bytes> (8192; 0 for none) between ICY blocks, when the request asks with Icy-MetaData: 1;
every=<blocks> (16) a new title, "Track <n> - Don't stop caf\u00e9", sent in ISO-8859-1 for an odd n and UTF-8 for
an even one; rate=<bytes of sound a second> (none: as fast as the client reads), after a first burst of BURST bytes,
as Icecast sends; cut=<bytes> (none) of the body, after which the connection is cut. The sound and the titles start
from the beginning again on each connection.
"""
from __future__ import annotations

import argparse
import base64
import os
import re
import ssl
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from urllib.parse import parse_qs, urlsplit

HTTP_PORT = 8790
HTTPS_PORT = 8791
USER = "kinora"
PASSWORD = "film"
CHUNK = 64 * 1024
PACED_CHUNK = 8 * 1024
RANGE = re.compile(r"bytes=(\d+)-(\d*)$")
STATION = "Kinora Test Radio"
METAINT = 8192
TITLE_EVERY = 16
BURST = 64 * 1024                   # a paced radio's first bytes, sent at once: Icecast's burst-size
ICY_UNIT = 16                       # an ICY block's length byte counts these
RADIO_TYPES = {".mp3": "audio/mpeg", ".aac": "audio/aac", ".ogg": "application/ogg", ".opus": "audio/ogg",
               ".flac": "audio/flac"}
LISTS = {"pls": "audio/x-scpls", "m3u": "audio/x-mpegurl", "bare": "text/plain"}
HLS_TYPE = "application/vnd.apple.mpegurl"
FILE_TYPES = {".m3u8": HLS_TYPE, ".ts": "video/mp2t", ".m4s": "video/iso.segment", ".mp4": "video/mp4"}
LIVE_WINDOW = 3                     # segments a live playlist lists
LIVE_STARTS: dict[str, float] = {}  # a live stream's first request, by its id
LIVE_AWAY: dict[str, int] = {}      # the 503s a live stream with ?away= still has to answer, by its id
LIVE_LOCK = threading.Lock()
CUTS: set[tuple[str, int]] = set()  # /drop/: the files and offsets where a connection was cut, the next request to drop
CUTS_LOCK = threading.Lock()
SEGMENT = re.compile(r"#EXTINF:([0-9.]+),[^\n]*\n([^#\n][^\n]*)\n")


def sleep_until(due: float) -> None:
    """Sleep until time.monotonic() says @due; not at all when it has passed."""
    time.sleep(max(0.0, due - time.monotonic()))


def radio_title(number: int) -> bytes:
    """Title @number as the radio sends it: ISO-8859-1 for an odd one, UTF-8 for an even one."""
    return f"Track {number} - Don't stop caf\u00e9".encode("latin-1" if number % 2 else "utf-8")


def icy_block(title: bytes | None) -> bytes:
    """An ICY block: StreamTitle='@title'; padded to whole units, or a lone zero when the title did not change."""
    if title is None:
        return b"\0"
    text = b"StreamTitle='" + title + b"';StreamUrl='';"
    units = -(-len(text) // ICY_UNIT)
    return bytes([units]) + text.ljust(units * ICY_UNIT, b"\0")


class Handler(BaseHTTPRequestHandler):
    """One request."""

    protocol_version = "HTTP/1.1"
    material: Path

    def do_GET(self) -> None:
        address = urlsplit(self.path)
        self.query = {key: values[-1] for key, values in parse_qs(address.query).items()}
        parts = address.path.lstrip("/").split("/")
        route = ROUTES.get(parts[0])
        if route is None:
            self.send_error(404)
            return
        try:
            route(self, parts[1:])
        except (BrokenPipeError, ConnectionResetError, ConnectionAbortedError):
            self.close_connection = True

    def log_message(self, format: str, *args) -> None:
        print(f"{self.client_address[0]} {self.requestline} {args[1] if len(args) > 1 else ''}", flush=True)

    def file_of(self, name: str) -> Path | None:
        """The material's file @name, in its drawers too; None (404 sent) when there is none."""
        path = (self.material / name).resolve()
        if not path.is_relative_to(self.material.resolve()) or not path.is_file():
            self.send_error(404)
            return None
        return path

    def send_empty(self, status: int, header: str = "", value: str = "") -> None:
        """An answer of @status without a body, with one header more if @header names it."""
        self.send_response(status)
        if header:
            self.send_header(header, value)
        self.send_header("Content-Length", "0")
        self.end_headers()

    def send_text(self, text: str, kind: str) -> None:
        """A text, whole, of type @kind."""
        body = text.encode()
        self.send_response(200)
        self.send_header("Content-Type", kind)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def cut_connection(self) -> None:
        """Close the connection where the answer stands: the client sees it break."""
        self.close_connection = True
        self.connection.shutdown(2)

    def send_file(self, name: str, ranges: bool = True, cut: int | None = None, rate: int | None = None) -> None:
        """@name, from where a range request asks when @ranges; the connection cut after @cut body bytes; @rate bytes a
        second at most."""
        path = self.file_of(name)
        if path is None:
            return
        size = path.stat().st_size
        asked = RANGE.match(self.headers.get("Range", "")) if ranges else None
        start = int(asked.group(1)) if asked else 0
        end = int(asked.group(2)) + 1 if asked and asked.group(2) else size
        if start > size or end > size or start > end:
            self.send_empty(416, "Content-Range", f"bytes */{size}")
            return
        self.send_response(206 if asked else 200)
        if asked:
            self.send_header("Content-Range", f"bytes {start}-{end - 1}/{size}")
        if ranges:
            self.send_header("Accept-Ranges", "bytes")
        self.send_header("Content-Type", FILE_TYPES.get(path.suffix, "application/octet-stream"))
        self.send_header("Content-Length", str(end - start))
        self.end_headers()
        self.body(path, start, end, cut, rate)

    def body(self, path: Path, start: int, end: int, cut: int | None, rate: int | None = None) -> None:
        """Bytes @start to @end of @path; after @cut of them the connection is closed; @rate bytes a second at most."""
        began = time.monotonic()
        with path.open("rb") as file:
            file.seek(start)
            sent = 0
            while start + sent < end:
                if rate:
                    sleep_until(began + sent / rate)
                want = min(PACED_CHUNK if rate else CHUNK, end - start - sent)
                if cut is not None:
                    want = min(want, cut - sent)
                if want <= 0:
                    self.cut_connection()
                    return
                data = file.read(want)
                self.wfile.write(data)
                sent += len(data)

    def route_file(self, parts: list[str]) -> None:
        self.send_file("/".join(parts))

    def route_whole(self, parts: list[str]) -> None:
        self.send_file("/".join(parts), ranges=False)

    def route_chunked(self, parts: list[str]) -> None:
        path = self.file_of("/".join(parts))
        if path is None:
            return
        self.send_response(200)
        self.send_header("Content-Type", "application/octet-stream")
        self.send_header("Transfer-Encoding", "chunked")
        self.end_headers()
        with path.open("rb") as file:
            while data := file.read(CHUNK):
                self.wfile.write(f"{len(data):x}\r\n".encode() + data + b"\r\n")
        self.wfile.write(b"0\r\n\r\n")

    def route_break(self, parts: list[str]) -> None:
        self.send_file("/".join(parts[1:]), cut=int(parts[0]))

    def route_drop(self, parts: list[str]) -> None:
        cut, name = int(parts[0]), "/".join(parts[1:])
        asked = RANGE.match(self.headers.get("Range", ""))
        start = int(asked.group(1)) if asked else 0
        with CUTS_LOCK:
            dropped = (name, start) in CUTS
            if dropped:
                CUTS.remove((name, start))
            else:
                CUTS.add((name, start + cut))
        if dropped:
            self.cut_connection()
            return
        self.send_file(name, cut=cut)

    def route_paced(self, parts: list[str]) -> None:
        self.send_file("/".join(parts[1:]), rate=int(parts[0]))

    def route_redirect(self, parts: list[str]) -> None:
        count = int(parts[0])
        rest = "/".join(parts[1:])
        target = f"/redirect/{count - 1}/{rest}" if count > 1 else f"/{rest}"
        self.send_empty(302, "Location", target)

    def route_status(self, parts: list[str]) -> None:
        self.send_empty(int(parts[0]))

    def route_auth(self, parts: list[str]) -> None:
        expected = "Basic " + base64.b64encode(f"{USER}:{PASSWORD}".encode()).decode()
        if self.headers.get("Authorization") != expected:
            self.send_empty(401, "WWW-Authenticate", 'Basic realm="kinora"')
            return
        self.send_file("/".join(parts))

    def route_radio(self, parts: list[str]) -> None:
        path = self.file_of("/".join(parts))
        if path is None:
            return
        asked = self.headers.get("Icy-MetaData") == "1"
        metaint = int(self.query.get("metaint", METAINT)) if asked else 0
        head = [("Content-Type", RADIO_TYPES.get(path.suffix, "audio/mpeg")), ("icy-name", STATION)]
        if metaint:
            head.append(("icy-metaint", str(metaint)))
        self.close_connection = True
        if self.query.get("style", "icecast") == "shoutcast":
            self.log_request(200)
            lines = ["ICY 200 OK"] + [f"{key}:{value}" for key, value in head]
            self.wfile.write(("\r\n".join(lines) + "\r\n\r\n").encode())
        else:
            self.protocol_version = "HTTP/1.0"
            self.send_response(200)
            for key, value in head:
                self.send_header(key, value)
            self.end_headers()
        self.radio_body(path.read_bytes(), metaint, int(self.query.get("every", TITLE_EVERY)),
                        int(self.query.get("rate", 0)), int(self.query.get("cut", 0)))

    def radio_body(self, sound: bytes, metaint: int, every: int, rate: int, cut: int) -> None:
        """@sound over and over, an ICY block after every @metaint bytes of it, a new title every @every blocks; after
        the first BURST bytes, @rate bytes of sound a second at most; the connection cut after @cut bytes."""
        began = time.monotonic()
        sent = played = blocks = 0
        while not cut or sent < cut:
            want = PACED_CHUNK
            if metaint:
                want = min(want, metaint - played % metaint)
            at = played % len(sound)
            data = sound[at:at + want]
            played += len(data)
            if metaint and played % metaint == 0:
                data += icy_block(radio_title(blocks // every + 1) if blocks % every == 0 else None)
                blocks += 1
            if cut:
                data = data[:cut - sent]
            if rate:
                sleep_until(began + max(0, played - BURST) / rate)
            self.wfile.write(data)
            sent += len(data)
        self.cut_connection()

    def route_list(self, parts: list[str]) -> None:
        kind, rest = parts[0], parts[1:]
        missing = rest[:1] == ["missing"]
        scheme = "https" if isinstance(self.connection, ssl.SSLSocket) else "http"
        query = urlsplit(self.path).query
        entry = f"{scheme}://{self.headers['Host']}/{'/'.join(rest[missing:])}" + (f"?{query}" if query else "")
        entries = [f"{scheme}://{self.headers['Host']}/f/no-such-film.mp3"] * missing + [entry]
        if kind == "pls":
            lines = ["[playlist]"]
            for number, address in enumerate(entries, 1):
                lines += [f"File{number}={address}", f"Title{number}=Entry {number}"]
            lines += [f"NumberOfEntries={len(entries)}", "Version=2"]
        elif kind == "m3u":
            lines = ["#EXTM3U"]
            for number, address in enumerate(entries, 1):
                lines += [f"#EXTINF:-1,Entry {number}", address]
        else:
            lines = entries
        self.send_text("".join(line + "\r\n" for line in lines), LISTS.get(kind, "text/plain"))

    def route_live(self, parts: list[str]) -> None:
        stream, drawer, name = parts[0], "/".join(parts[1:-1]), parts[-1]
        if name != "index.m3u8":
            self.send_file(f"{drawer}/{name}")
            return
        path = self.file_of(f"{drawer}/index.m3u8")
        if path is None:
            return
        segments = SEGMENT.findall(path.read_text())
        target = max(float(length) for length, _ in segments)
        with LIVE_LOCK:
            answers = stream not in LIVE_STARTS or LIVE_AWAY[stream] == 0
            if not answers:
                LIVE_AWAY[stream] -= 1
            began = LIVE_STARTS.setdefault(stream, time.monotonic())
            LIVE_AWAY.setdefault(stream, int(self.query.get("away", 0)))
        if not answers:
            self.send_error(503)
            return
        first = min(int((time.monotonic() - began) / target), len(segments) - LIVE_WINDOW)
        lines = ["#EXTM3U", "#EXT-X-VERSION:3", f"#EXT-X-TARGETDURATION:{round(target)}", f"#EXT-X-MEDIA-SEQUENCE:{first}"]
        for length, uri in segments[first:first + LIVE_WINDOW]:
            lines += [f"#EXTINF:{length},", uri]
        if first + LIVE_WINDOW >= len(segments):
            lines.append("#EXT-X-ENDLIST")
        self.send_text("\n".join(lines) + "\n", HLS_TYPE)

    def route_stream(self, parts: list[str]) -> None:
        if parts[-1] == "":
            path = self.file_of("/".join(parts[:-1] + ["index.m3u8"]))
            if path is not None:
                self.send_text(path.read_text(), HLS_TYPE)
            return
        self.send_file("/".join(parts))


ROUTES = {
    "f": Handler.route_file,
    "whole": Handler.route_whole,
    "chunked": Handler.route_chunked,
    "break": Handler.route_break,
    "drop": Handler.route_drop,
    "paced": Handler.route_paced,
    "redirect": Handler.route_redirect,
    "status": Handler.route_status,
    "auth": Handler.route_auth,
    "radio": Handler.route_radio,
    "list": Handler.route_list,
    "live": Handler.route_live,
    "stream": Handler.route_stream,
}


def serve(port: int, context: ssl.SSLContext | None) -> None:
    """Serve one port until the process ends."""
    server = ThreadingHTTPServer(("0.0.0.0", port), Handler)
    server.daemon_threads = True
    if context is not None:
        server.socket = context.wrap_socket(server.socket, server_side=True)
    print(f"listening on {port} {'https' if context else 'http'}", flush=True)
    server.serve_forever()


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("material", type=Path)
    parser.add_argument("certificate", type=Path)
    parser.add_argument("key", type=Path)
    parser.add_argument("--http", type=int, default=HTTP_PORT)
    parser.add_argument("--https", type=int, default=HTTPS_PORT)
    arguments = parser.parse_args()
    Handler.material = arguments.material
    context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    context.load_cert_chain(arguments.certificate, arguments.key)
    context.options |= getattr(ssl, "OP_IGNORE_UNEXPECTED_EOF", 0)
    threading.Thread(target=serve, args=(arguments.https, context), daemon=True).start()
    serve(arguments.http, None)


if __name__ == "__main__":
    os.environ.setdefault("PYTHONUNBUFFERED", "1")
    main()
