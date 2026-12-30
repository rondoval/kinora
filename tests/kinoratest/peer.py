# SPDX-License-Identifier: MPL-2.0
"""
peer.py - the PC side of the network tests: netserver.py in Windows Python, serving the test
material (build/test-material) over HTTP and HTTPS.

It runs on Windows, not in WSL: WSL's own address is NAT'd, out of the Amiga's reach. The suite
starts it when nothing listens on its port, stops at the end what it started, and gives the tests
its addresses as the Amiga reaches it: the PC's address on the Amiga's network.
"""
from __future__ import annotations

import ipaddress
import subprocess
import time
import uuid
from pathlib import Path

from kinoratest import netserver

HERE = Path(__file__).resolve().parent
START_WAIT_S = 30
CERTIFICATE_DAYS = 3650


def powershell(command: str, timeout: float = 30) -> str:
    """@command run by Windows PowerShell; its output."""
    return subprocess.run(["powershell.exe", "-NoProfile", "-NonInteractive", "-Command", command],
                          capture_output=True, text=True, timeout=timeout).stdout


def windows_path(path: Path) -> str:
    """@path as Windows names it (\\\\wsl.localhost\\...)."""
    return subprocess.run(["wslpath", "-w", str(path)], capture_output=True, text=True, check=True).stdout.strip()


def listener(port: int) -> int | None:
    """The Windows process listening on TCP @port; None when nothing does."""
    out = powershell(f"(Get-NetTCPConnection -State Listen -LocalPort {port} -ErrorAction SilentlyContinue)"
                     ".OwningProcess | Select-Object -First 1").strip()
    return int(out) if out.isdigit() else None


def address_near(amiga: str) -> str:
    """The PC's IPv4 address on the Amiga's network (the same /24 as @amiga)."""
    network = ipaddress.ip_network(f"{amiga}/24", strict=False)
    for line in powershell("(Get-NetIPAddress -AddressFamily IPv4).IPAddress").split():
        if ipaddress.ip_address(line) in network:
            return line
    raise RuntimeError(f"the PC has no address on {network}")


class NetServer:
    """netserver.py on the PC, for one session."""

    def __init__(self, material: Path, amiga: str):
        self.material = material
        self.keys = material / "netserver"
        self.host = address_near(amiga)
        self.started: int | None = None
        self.http = f"http://{self.host}:{netserver.HTTP_PORT}"
        self.https = f"https://{self.host}:{netserver.HTTPS_PORT}"

    def live(self, playlist: str) -> str:
        """The address of the recorded HLS @playlist as a live stream, one that starts with its first request."""
        return f"{self.http}/live/{uuid.uuid4().hex}/{playlist}"

    def certificate(self) -> tuple[Path, Path]:
        """The server's own certificate and key, made with openssl when missing: one no authority signed."""
        certificate, key = self.keys / "server.crt", self.keys / "server.key"
        if not certificate.is_file() or not key.is_file():
            self.keys.mkdir(parents=True, exist_ok=True)
            subprocess.run(["openssl", "req", "-x509", "-newkey", "rsa:2048", "-nodes", "-days", str(CERTIFICATE_DAYS),
                            "-subj", "/CN=kinora-test", "-keyout", str(key), "-out", str(certificate)],
                           check=True, capture_output=True)
        return certificate, key

    def ensure(self) -> str:
        """The server listening, started when it was not: what was done, in plain words."""
        left = listener(netserver.HTTP_PORT)
        if left is not None:    # an earlier run's, which may serve the other set of films (h264 or h265)
            powershell(f"Stop-Process -Id {left} -ErrorAction SilentlyContinue")
            time.sleep(2)
        certificate, key = self.certificate()
        arguments = [windows_path(HERE / "netserver.py"), windows_path(self.material), windows_path(certificate),
                     windows_path(key)]
        subprocess.Popen(["python.exe", "-u", *arguments], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        began = time.time()
        while time.time() - began < START_WAIT_S:
            pid = listener(netserver.HTTP_PORT)
            if pid is not None:
                self.started = pid
                return f"netserver: started on {self.host} (pid {pid})"
            time.sleep(1)
        raise TimeoutError(f"netserver did not listen on {netserver.HTTP_PORT} within {START_WAIT_S} s")

    def stop(self) -> None:
        """Stop what ensure() started."""
        if self.started is not None:
            powershell(f"Stop-Process -Id {self.started} -ErrorAction SilentlyContinue")
            self.started = None
