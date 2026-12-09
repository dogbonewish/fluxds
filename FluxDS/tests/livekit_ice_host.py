#!/usr/bin/env python3
"""Join a local LiveKit with our publisher SDP + STUN and prove ICE on Linux."""

from __future__ import annotations

import base64
import hashlib
import hmac
import json
import os
import socket
import ssl
import struct
import subprocess
import sys
import time
from pathlib import Path
from urllib.parse import quote, urlparse

ROOT = Path(__file__).resolve().parents[1]
DUMP = Path("/tmp/fluxds_stun_dump")


def b64url(data: bytes) -> str:
    return base64.urlsafe_b64encode(data).decode().rstrip("=")


def jwt_hs256(payload: dict, secret: str) -> str:
    header = b64url(json.dumps({"alg": "HS256", "typ": "JWT"}, separators=(",", ":")).encode())
    body = b64url(json.dumps(payload, separators=(",", ":")).encode())
    sig = hmac.new(secret.encode(), f"{header}.{body}".encode(), hashlib.sha256).digest()
    return f"{header}.{body}.{b64url(sig)}"


def proto_varint(v: int) -> bytes:
    out = bytearray()
    while v >= 0x80:
        out.append((v & 0x7F) | 0x80)
        v >>= 7
    out.append(v)
    return bytes(out)


def proto_bytes(field: int, data: bytes) -> bytes:
    return proto_varint((field << 3) | 2) + proto_varint(len(data)) + data


def proto_str(field: int, s: str) -> bytes:
    return proto_bytes(field, s.encode())


def proto_uint(field: int, v: int) -> bytes:
    return proto_varint(field << 3) + proto_varint(v)


def publisher_sdp(ufrag: str, pwd: str) -> str:
    return (
        "v=0\r\n"
        "o=- 1 2 IN IP4 0.0.0.0\r\n"
        "s=-\r\n"
        "t=0 0\r\n"
        "a=group:BUNDLE 0 1\r\n"
        "a=fingerprint:sha-256 "
        "AA:BB:CC:DD:EE:FF:00:11:22:33:44:55:66:77:88:99:"
        "AA:BB:CC:DD:EE:FF:00:11:22:33:44:55:66:77:88:99\r\n"
        "a=ice-options:trickle\r\n"
        f"a=ice-ufrag:{ufrag}\r\n"
        f"a=ice-pwd:{pwd}\r\n"
        "a=setup:actpass\r\n"
        "m=audio 9 UDP/TLS/RTP/SAVPF 111\r\n"
        "c=IN IP4 0.0.0.0\r\n"
        "a=rtcp-mux\r\n"
        "a=mid:0\r\n"
        "a=recvonly\r\n"
        "a=rtpmap:111 opus/48000/2\r\n"
        "a=fmtp:111 minptime=10;useinbandfec=1\r\n"
        "m=application 9 UDP/DTLS/SCTP webrtc-datachannel\r\n"
        "c=IN IP4 0.0.0.0\r\n"
        "a=mid:1\r\n"
        "a=sctp-port:5000\r\n"
    )


def join_request(sdp: str) -> str:
    client = (
        proto_uint(1, 1)
        + proto_str(2, "2.22.3")
        + proto_uint(3, 17)
        + proto_str(4, "Nintendo 3DS")
        + proto_str(5, "3DS")
        + proto_str(6, "3DS")
        + proto_uint(12, 2)
    )
    settings = proto_uint(1, 1)
    offer = proto_str(1, "offer") + proto_str(2, sdp) + proto_uint(3, 1)
    join = proto_bytes(1, client) + proto_bytes(2, settings) + proto_bytes(6, offer)
    wrapped = proto_bytes(2, join)
    raw = base64.urlsafe_b64encode(wrapped).decode()
    return raw + ("=" * ((4 - len(raw) % 4) % 4))


def proto_walk(buf: bytes):
    i = 0
    while i < len(buf):
        key, i2 = _read_varint(buf, i)
        wire = key & 7
        field = key >> 3
        if wire == 0:
            v, i = _read_varint(buf, i2)
            yield field, wire, v
        elif wire == 2:
            n, i3 = _read_varint(buf, i2)
            yield field, wire, buf[i3 : i3 + n]
            i = i3 + n
        elif wire == 1:
            yield field, wire, buf[i2 : i2 + 8]
            i = i2 + 8
        elif wire == 5:
            yield field, wire, buf[i2 : i2 + 4]
            i = i2 + 4
        else:
            return


def _read_varint(buf: bytes, i: int):
    v = 0
    shift = 0
    while i < len(buf):
        b = buf[i]
        i += 1
        v |= (b & 0x7F) << shift
        if b < 0x80:
            return v, i
        shift += 7
    raise ValueError("truncated varint")


def extract_answer_sdp(frame: bytes) -> str:
    for field, wire, val in proto_walk(frame):
        if field == 2 and wire == 2 and isinstance(val, (bytes, bytearray)):
            typ = sdp = ""
            for f, w, v in proto_walk(val):
                if f == 1 and w == 2:
                    typ = v.decode()
                elif f == 2 and w == 2:
                    sdp = v.decode()
            if typ == "answer" and sdp:
                return sdp
        if field == 3 and wire == 2 and isinstance(val, (bytes, bytearray)):
            for f, w, v in proto_walk(val):
                if f == 2 and w == 2:
                    return v.decode()
    return ""


def extract_trickle_candidates(frame: bytes) -> list[tuple[str, int, str]]:
    out = []
    for field, wire, val in proto_walk(frame):
        if field != 4 or wire != 2 or not isinstance(val, (bytes, bytearray)):
            continue
        raw = ""
        for f, w, v in proto_walk(val):
            if f == 1 and w == 2:
                raw = v.decode(errors="replace")
        if not raw:
            continue
        try:
            obj = json.loads(raw)
            raw = obj.get("candidate", raw)
        except json.JSONDecodeError:
            pass
        out.extend(extract_candidates("a=" + raw if not raw.startswith("a=") else raw))
    return out


def extract_candidates(sdp: str) -> list[tuple[str, int, str]]:
    out = []
    for line in sdp.splitlines():
        line = line.strip()
        if not line.startswith("a=candidate:") and not line.startswith("candidate:"):
            continue
        parts = line.split()
        if len(parts) < 6:
            continue
        if parts[0].startswith("a=candidate:"):
            parts[0] = parts[0][len("a=candidate:") :]
        elif parts[0].startswith("candidate:"):
            parts[0] = parts[0][len("candidate:") :]
        transport = parts[2].lower()
        ip = parts[4]
        port = int(parts[5])
        out.append((ip, port, transport))
    return out


def sdp_attr(sdp: str, key: str) -> str:
    prefix = f"a={key}:"
    for line in sdp.splitlines():
        if line.startswith(prefix):
            return line[len(prefix) :].strip()
    return ""


class RawWs:
    def __init__(self, url: str):
        parsed = urlparse(url)
        host = parsed.hostname or "127.0.0.1"
        port = parsed.port or (443 if parsed.scheme == "wss" else 80)
        path = parsed.path or "/"
        if parsed.query:
            path += "?" + parsed.query
        self.sock = socket.create_connection((host, port), timeout=8)
        if parsed.scheme == "wss":
            self.sock = ssl.create_default_context().wrap_socket(self.sock, server_hostname=host)
        key = b64url(os.urandom(16))
        req = (
            f"GET {path} HTTP/1.1\r\n"
            f"Host: {host}:{port}\r\n"
            "Upgrade: websocket\r\n"
            "Connection: Upgrade\r\n"
            f"Sec-WebSocket-Key: {key}==\r\n"
            "Sec-WebSocket-Version: 13\r\n"
            "\r\n"
        )
        self.sock.sendall(req.encode())
        hdr = b""
        while b"\r\n\r\n" not in hdr:
            chunk = self.sock.recv(4096)
            if not chunk:
                raise RuntimeError("ws closed during handshake")
            hdr += chunk
        if b" 101 " not in hdr.split(b"\r\n", 1)[0]:
            raise RuntimeError(hdr.split(b"\r\n", 1)[0].decode(errors="replace"))
        leftover = hdr.split(b"\r\n\r\n", 1)[1]
        self.buf = leftover

    def recv(self, timeout: float = 5.0) -> bytes:
        self.sock.settimeout(timeout)
        while True:
            if len(self.buf) >= 2:
                b0, b1 = self.buf[0], self.buf[1]
                ln = b1 & 0x7F
                off = 2
                if ln == 126:
                    if len(self.buf) < 4:
                        self.buf += self.sock.recv(4096)
                        continue
                    ln = struct.unpack("!H", self.buf[2:4])[0]
                    off = 4
                elif ln == 127:
                    if len(self.buf) < 10:
                        self.buf += self.sock.recv(4096)
                        continue
                    ln = struct.unpack("!Q", self.buf[2:10])[0]
                    off = 10
                if len(self.buf) >= off + ln:
                    payload = self.buf[off : off + ln]
                    self.buf = self.buf[off + ln :]
                    opcode = b0 & 0x0F
                    if opcode in (1, 2):
                        return payload
                    continue
            chunk = self.sock.recv(4096)
            if not chunk:
                raise RuntimeError("ws closed")
            self.buf += chunk

    def close(self) -> None:
        try:
            self.sock.close()
        except OSError:
            pass


def cpp_stun(local_ufrag: str, remote_ufrag: str, remote_pwd: str) -> bytes:
    if not DUMP.exists():
        subprocess.check_call(
            [
                "clang++",
                "-std=c++17",
                f"-I{ROOT}/include",
                str(ROOT / "source/fluxer/webrtc_ice.cpp"),
                str(ROOT / "tests/stun_dump.cpp"),
                "-o",
                str(DUMP),
            ]
        )
    hexed = subprocess.check_output([str(DUMP), local_ufrag, remote_ufrag, remote_pwd], text=True).strip()
    return bytes.fromhex(hexed)


def stun_udp(ip: str, port: int, pkt: bytes, timeout: float = 2.0) -> str:
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    sock.settimeout(timeout)
    try:
        sock.sendto(pkt, (ip, port))
        data, src = sock.recvfrom(512)
        return f"udp {ip}:{port} <- {src[0]}:{src[1]} {data[:4].hex()} {len(data)}B"
    except Exception as exc:
        return f"udp {ip}:{port} {exc}"
    finally:
        sock.close()


def stun_tcp(ip: str, port: int, pkt: bytes, timeout: float = 3.0) -> str:
    sock = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    sock.settimeout(timeout)
    try:
        sock.connect((ip, port))
        sock.sendall(struct.pack("!H", len(pkt)) + pkt)
        data = sock.recv(512)
        if not data:
            return f"tcp {ip}:{port} connected, peer closed"
        return f"tcp {ip}:{port} {data[:6].hex()} {len(data)}B"
    except Exception as exc:
        return f"tcp {ip}:{port} {exc}"
    finally:
        sock.close()


def main() -> int:
    host = os.environ.get("LK_HOST", "127.0.0.1")
    http_port = int(os.environ.get("LK_PORT", "7880"))
    now = int(time.time())
    token = jwt_hs256(
        {
            "iss": "devkey",
            "sub": "icehost",
            "nbf": now - 10,
            "exp": now + 3600,
            "video": {
                "roomJoin": True,
                "room": "icehost",
                "canPublish": True,
                "canSubscribe": True,
            },
        },
        "secret",
    )
    local_ufrag = "LUfrag12"
    local_pwd = "localpasswordlocalpassword"
    sdp = publisher_sdp(local_ufrag, local_pwd)
    jr = join_request(sdp)
    url = f"ws://{host}:{http_port}/rtc/v1?access_token={quote(token)}&join_request={quote(jr)}"
    print("ws", url.split("?", 1)[0])
    ws = RawWs(url)
    answer = ""
    cands: list[tuple[str, int, str]] = []
    for _ in range(16):
        try:
            frame = ws.recv(3.0)
        except Exception as exc:
            print("ws recv", exc)
            break
        print(f"signal {frame[:2].hex()} {len(frame)}B")
        if not answer:
            answer = extract_answer_sdp(frame)
            if answer:
                cands.extend(extract_candidates(answer))
        cands.extend(extract_trickle_candidates(frame))
        if answer and any(c[2] == "tcp" for c in cands) and any(c[2] == "udp" for c in cands):
            break
    if not answer:
        print("no answer sdp")
        ws.close()
        return 1
    remote_ufrag = sdp_attr(answer, "ice-ufrag")
    remote_pwd = sdp_attr(answer, "ice-pwd")
    # unique
    seen = set()
    uniq = []
    for c in cands:
        if c in seen:
            continue
        seen.add(c)
        uniq.append(c)
    cands = uniq
    print("answer ufrag", remote_ufrag, "pwd", len(remote_pwd), "cands", cands)
    pkt = cpp_stun(local_ufrag, remote_ufrag, remote_pwd)
    print("stun", len(pkt), "bytes from C++")
    dests = list(cands)
    dests.append((host, 7882, "udp"))
    dests.append((host, 7881, "tcp"))
    seen_dest = set()
    for ip, port, transport in dests:
        key = (ip, port, transport)
        if key in seen_dest or ":" in ip:
            continue
        seen_dest.add(key)
        if transport == "udp":
            print(stun_udp(ip, port, pkt))
        elif transport == "tcp":
            print(stun_tcp(ip, port, pkt))
    ws.close()
    return 0


if __name__ == "__main__":
    sys.exit(main())
