#!/usr/bin/env python3
"""Host-side ICE checks: STUN bytes vs our C++ builder, then real sockets."""

from __future__ import annotations

import hmac
import hashlib
import socket
import struct
import subprocess
import sys
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
DUMP = Path("/tmp/fluxds_stun_dump")
LOCAL_UFRAG = "lu"
REMOTE_UFRAG = "ru"
REMOTE_PWD = "passwordpasswordpassword"
TXID = bytes([7] * 12)
COOKIE = 0x2112A442


def put_u16(v: int) -> bytes:
    return struct.pack("!H", v)


def put_u32(v: int) -> bytes:
    return struct.pack("!I", v)


def pad4(msg: bytearray) -> None:
    while len(msg) % 4:
        msg.append(0)


def append_integrity_and_fingerprint(msg: bytearray, pwd: str) -> None:
    mi_off = len(msg)
    msg += put_u16(0x0008) + put_u16(20) + b"\x00" * 20
    len_with_mi = len(msg) - 20
    msg[2:4] = put_u16(len_with_mi)
    digest = hmac.new(pwd.encode(), bytes(msg[:mi_off]), hashlib.sha1).digest()
    msg[mi_off + 4 : mi_off + 24] = digest

    fp_off = len(msg)
    msg += put_u16(0x8028) + put_u16(4) + put_u32(0)
    len_with_fp = len(msg) - 20
    msg[2:4] = put_u16(len_with_fp)
    fp = (zlib.crc32(bytes(msg[:fp_off])) & 0xFFFFFFFF) ^ 0x5354554E
    msg[fp_off + 4 : fp_off + 8] = put_u32(fp)


def build_stun_binding_request() -> bytes:
    user = f"{REMOTE_UFRAG}:{LOCAL_UFRAG}".encode()
    msg = bytearray()
    msg += put_u16(0x0001) + put_u16(0) + put_u32(COOKIE) + TXID
    msg += put_u16(0x0006) + put_u16(len(user)) + user
    pad4(msg)
    msg += put_u16(0x0024) + put_u16(4) + put_u32(2130706431)
    msg += put_u16(0x8029) + put_u16(8) + put_u32(0) + put_u32(1)
    msg += put_u16(0x0025) + put_u16(0)
    append_integrity_and_fingerprint(msg, REMOTE_PWD)
    return bytes(msg)


def build_public_stun() -> bytes:
    msg = bytearray()
    msg += put_u16(0x0001) + put_u16(0) + put_u32(COOKIE) + TXID
    append_integrity_and_fingerprint(msg, "")
    # Google STUN accepts Binding with only FINGERPRINT; empty MI pwd is wrong.
    # Send header-only Binding instead.
    bare = bytearray()
    bare += put_u16(0x0001) + put_u16(0) + put_u32(COOKIE) + TXID
    return bytes(bare)


def compile_dump() -> None:
    cmd = [
        "clang++",
        "-std=c++17",
        f"-I{ROOT}/include",
        str(ROOT / "source/fluxer/webrtc_ice.cpp"),
        str(ROOT / "tests/stun_dump.cpp"),
        "-o",
        str(DUMP),
    ]
    subprocess.check_call(cmd)


def cpp_hex() -> str:
    compile_dump()
    return subprocess.check_output([str(DUMP)], text=True).strip()


def recv_udp(host: str, port: int, payload: bytes, timeout: float = 2.0) -> str:
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    sock.settimeout(timeout)
    try:
        sock.sendto(payload, (host, port))
        data, src = sock.recvfrom(512)
        return f"udp {host}:{port} <- {src[0]}:{src[1]} {len(data)}B {data[:4].hex()}"
    except socket.timeout:
        return f"udp {host}:{port} timeout"
    except OSError as exc:
        return f"udp {host}:{port} error {exc}"
    finally:
        sock.close()


def try_tcp(host: str, port: int, payload: bytes, timeout: float = 3.0) -> str:
    sock = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    sock.settimeout(timeout)
    try:
        sock.connect((host, port))
        sock.sendall(payload)
        data = sock.recv(512)
        if not data:
            return f"tcp {host}:{port} connected, peer closed"
        return f"tcp {host}:{port} {len(data)}B {data[:6].hex()}"
    except OSError as exc:
        return f"tcp {host}:{port} error {exc}"
    finally:
        sock.close()


def main() -> int:
    py = build_stun_binding_request()
    cxx = cpp_hex()
    py_hex = py.hex()
    print(f"stun py  {py_hex}")
    print(f"stun cxx {cxx}")
    if py_hex != cxx:
        print("STUN MISMATCH")
        return 1
    print(f"stun match {len(py)} bytes")

    google = recv_udp("stun.l.google.com", 19302, build_public_stun())
    print(google)

    media = "95.179.255.221"
    print(recv_udp(media, 7881, py))
    print(recv_udp(media, 7881, build_public_stun()))
    print(try_tcp(media, 7881, struct.pack("!H", len(py)) + py))
    print(try_tcp(media, 7881, py))
    return 0


if __name__ == "__main__":
    sys.exit(main())
