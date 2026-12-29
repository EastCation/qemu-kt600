#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Wire-level PPPoE ISP checks; run with a libslirp-enabled QEMU executable.

    python tests/functional/pppoe-isp.py build/qemu-system-x86_64.exe

Uses a socket network peer and a local UDP echo server; no guest image or
Internet access is required.
"""

import json
import os
from pathlib import Path
import socket
import struct
import subprocess
import sys
import tempfile
import unittest


QEMU = os.path.abspath(sys.argv.pop(1))
PEER = bytes.fromhex("525400123456")
ISP = bytes.fromhex("52550a000202")


def checksum(data):
    data += b"\0" * (len(data) % 2)
    total = sum(struct.unpack(f"!{len(data) // 2}H", data))
    while total >> 16:
        total = (total & 0xffff) + (total >> 16)
    return (~total) & 0xffff


def tcp_packet(srcport, dstport, seq, ack, flags, data=b""):
    packet = struct.pack("!HHIIBBHHH", srcport, dstport, seq, ack,
                         0x50, flags, 65535, 0, 0) + data
    pseudo = socket.inet_aton("10.0.2.15") + socket.inet_aton("10.0.2.2")
    pseudo += struct.pack("!BBH", 0, 6, len(packet))
    return (packet[:16] + struct.pack("!H", checksum(pseudo + packet))
            + packet[18:])


class Wire:
    def __init__(self, options="", modern=False):
        listener = socket.socket()
        listener.bind(("127.0.0.1", 0))
        listener.listen(1)
        listener.settimeout(15)
        port = listener.getsockname()[1]
        if modern:
            network = ["-netdev", "pppoe,id=isp" + options,
                       "-netdev", f"socket,id=wire,connect=127.0.0.1:{port}",
                       "-netdev", "hubport,id=isp-port,hubid=0,netdev=isp",
                       "-netdev", "hubport,id=wire-port,hubid=0,netdev=wire"]
        else:
            network = ["-net", "pppoe" + options,
                       "-net", f"socket,connect=127.0.0.1:{port}"]
        self.process = subprocess.Popen(
            [QEMU, "-machine", "none", "-nodefaults", "-display", "none",
             "-S", "-monitor", "none", "-serial", "none", "-qmp", "stdio"]
            + network,
            stdin=subprocess.PIPE, stdout=subprocess.PIPE,
            stderr=subprocess.PIPE)
        try:
            self.sock, _ = listener.accept()
            self.sock.settimeout(5)
            self.qmp_greeting = json.loads(self.process.stdout.readline())
            self.qmp("qmp_capabilities")
            response = self.qmp("cont")
            if "error" in response:
                raise RuntimeError(response)
        except BaseException as exc:
            if self.process.poll() is None:
                self.process.kill()
            _, stderr = self.process.communicate()
            raise RuntimeError(stderr.decode(errors="replace")) from exc
        finally:
            listener.close()
        self.session = 0

    def qmp(self, command, arguments=None):
        request = {"execute": command}
        if arguments is not None:
            request["arguments"] = arguments
        self.process.stdin.write(json.dumps(request).encode() + b"\n")
        self.process.stdin.flush()
        while True:
            line = self.process.stdout.readline()
            if not line:
                raise RuntimeError("QEMU exited while waiting for QMP")
            response = json.loads(line)
            if "event" not in response:
                return response

    def close(self):
        try:
            self.qmp("quit")
            self.process.wait(timeout=5)
        finally:
            if self.process.poll() is None:
                self.process.kill()
            self.sock.close()
            self.process.communicate()

    def send(self, ethertype, code, data, session=None):
        if session is None:
            session = self.session
        dest = b"\xff" * 6 if code == 9 else ISP
        packet = dest + PEER + struct.pack("!HBBHH", ethertype, 0x11,
                                          code, session, len(data)) + data
        self.sock.sendall(struct.pack("!I", len(packet)) + packet)

    def read_exact(self, count):
        result = b""
        while len(result) < count:
            part = self.sock.recv(count - len(result))
            if not part:
                raise RuntimeError("network socket closed")
            result += part
        return result

    def receive(self):
        size, = struct.unpack("!I", self.read_exact(4))
        packet = self.read_exact(size)
        assert packet[:6] == PEER
        assert packet[6:12] == ISP
        length, = struct.unpack("!H", packet[18:20])
        assert len(packet) >= length + 20
        return packet[:length + 20]

    def cp(self, protocol, code, ident, data=b""):
        self.send(0x8864, 0, struct.pack("!HBBH", protocol, code, ident,
                                       len(data) + 4) + data)

    def send_ipv4(self, protocol, payload):
        ip = struct.pack("!BBHHHBBH4s4s", 0x45, 0, 20 + len(payload),
                         1, 0, 64, protocol, 0,
                         socket.inet_aton("10.0.2.15"),
                         socket.inet_aton("10.0.2.2"))
        ip = ip[:10] + struct.pack("!H", checksum(ip)) + ip[12:]
        self.send(0x8864, 0, b"\x00\x21" + ip + payload)

    def receive_ipv4(self, protocol):
        reply = self.receive()
        assert reply[20:22] == b"\x00\x21"
        ip = reply[22:]
        assert ip[9] == protocol
        assert checksum(ip[:(ip[0] & 15) * 4]) == 0
        return ip[(ip[0] & 15) * 4:]

    def discovery(self, service=b""):
        tags = struct.pack("!HH", 0x101, len(service)) + service
        tags += b"\x01\x03\x00\x04test"
        self.send(0x8863, 9, tags, 0)
        offer = self.receive()
        assert offer[15] == 7
        assert b"\x01\x03\x00\x04test" in offer[20:]
        self.send(0x8863, 0x19, tags, 0)
        pads = self.receive()
        assert pads[15] == 0x65
        self.session, = struct.unpack("!H", pads[16:18])
        assert self.session
        request = self.receive()
        assert request[20:23] == b"\xc0\x21\x01"
        # A retransmitted PADR must retain the same session.
        self.send(0x8863, 0x19, tags, 0)
        assert self.receive() == pads
        return request

    def lcp(self, service=b""):
        request = self.discovery(service)
        self.cp(0xc021, 2, request[23], request[26:])
        options = bytes.fromhex("010405d4050612345678")
        self.cp(0xc021, 1, 31, options)
        ack = self.receive()
        assert ack[20:] == struct.pack("!HBBH", 0xc021, 2, 31,
                                       len(options) + 4) + options

    def pap(self, user=b"anything", password=b"anything"):
        data = bytes([len(user)]) + user + bytes([len(password)]) + password
        self.cp(0xc023, 1, 32, data)
        return self.receive()

    def connect(self, user=b"anything", password=b"anything", service=b""):
        self.lcp(service)
        ack = self.pap(user, password)
        assert ack[20:23] == b"\xc0\x23\x02"
        request = self.receive()
        assert request[20:23] == b"\x80\x21\x01"
        self.cp(0x8021, 2, request[23], request[26:])
        options = bytes.fromhex("030600000000810600000000830600000000")
        self.cp(0x8021, 1, 33, options)
        nak = self.receive()
        assert nak[20:23] == b"\x80\x21\x03"
        assert nak[26:] == bytes.fromhex(
            "03060a00020f81060a00020383060a000203")
        self.cp(0x8021, 1, 34, nak[26:])
        ack = self.receive()
        assert ack[20:23] == b"\x80\x21\x02"


class PppoeTests(unittest.TestCase):
    def wire(self, options="", modern=False):
        wire = Wire(options, modern)
        self.addCleanup(wire.close)
        return wire

    def test_any_credentials_and_redial(self):
        wire = self.wire()
        wire.connect()
        old = wire.session
        wire.send(0x8863, 0xa7, b"")
        wire.connect(b"different", b"password")
        self.assertNotEqual(wire.session, old)
        wire.cp(0xc021, 9, 35, b"\x12\x34\x56\x78ping")
        echo = wire.receive()
        self.assertEqual(echo[20:23], b"\xc0\x21\x0a")
        self.assertEqual(echo[30:], b"ping")

    def test_config_file_and_override(self):
        with tempfile.TemporaryDirectory(prefix="qemu-pppoe-") as directory:
            config = Path(directory) / "isp.ini"
            config.write_text("[pppoe]\nusername=test\npassword=file-secret\n"
                              "ac-name=Test ISP\n", encoding="utf-8")
            wire = self.wire(f",config={config},password=override")
            wire.connect(b"test", b"override")

    def test_netdev_and_service_name(self):
        wire = self.wire(",service-name=lab,ac-name=Test ISP", modern=True)
        wire.connect(service=b"lab")

    def test_redial_without_padt(self):
        wire = self.wire()
        wire.connect()
        old = wire.session
        wire.connect()
        self.assertNotEqual(wire.session, old)

    def test_wrong_password_and_retry(self):
        wire = self.wire(",username=test,password=secret")
        wire.lcp()
        nak = wire.pap(b"test", b"wrong")
        self.assertEqual(nak[20:23], b"\xc0\x23\x03")
        self.assertEqual(wire.receive()[15], 0xa7)
        wire.connect(b"test", b"secret")

    def test_ipv4_udp_via_slirp(self):
        wire = self.wire()
        wire.connect()
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as server:
            server.bind(("127.0.0.1", 0))
            server.settimeout(5)
            for payload in (b"QEMU PPPoE ISP integration test", b"x" * 1464):
                with self.subTest(length=len(payload)):
                    udp = struct.pack("!HHHH", 23456, server.getsockname()[1],
                                      len(payload) + 8, 0) + payload
                    wire.send_ipv4(17, udp)
                    data, addr = server.recvfrom(2048)
                    self.assertEqual(data, payload)
                    server.sendto(data, addr)
                    self.assertEqual(wire.receive_ipv4(17)[8:], payload)

    def test_ipv4_tcp_via_slirp(self):
        wire = self.wire()
        wire.connect()
        with socket.socket() as server:
            server.bind(("127.0.0.1", 0))
            server.listen(1)
            server.settimeout(5)
            port = server.getsockname()[1]
            wire.send_ipv4(6, tcp_packet(23456, port, 1000, 0, 2))
            synack = wire.receive_ipv4(6)
            self.assertEqual(synack[13] & 0x12, 0x12)
            seq, ack = struct.unpack("!II", synack[4:12])
            self.assertEqual(ack, 1001)
            remote_seq = (seq + 1) & 0xffffffff
            wire.send_ipv4(6, tcp_packet(23456, port, 1001, remote_seq, 0x10))
            conn, _ = server.accept()
            with conn:
                conn.settimeout(5)
                payload = b"PPPoE TCP forwarding"
                wire.send_ipv4(6, tcp_packet(23456, port, 1001, remote_seq,
                                            0x18, payload))
                received = b""
                while len(received) < len(payload):
                    chunk = conn.recv(1024)
                    self.assertTrue(chunk)
                    received += chunk
                self.assertEqual(received, payload)
                conn.sendall(received)
                echoed = b""
                for _ in range(10):
                    tcp = wire.receive_ipv4(6)
                    echoed += tcp[(tcp[12] >> 4) * 4:]
                    if len(echoed) >= len(payload):
                        break
                self.assertEqual(echoed, payload)
                wire.send_ipv4(6, tcp_packet(23456, port, 1001 + len(payload),
                                            (remote_seq + len(payload))
                                            & 0xffffffff, 0x10))

    def test_migration_blocked(self):
        wire = self.wire()
        response = wire.qmp("migrate", {"uri": "tcp:127.0.0.1:1"})
        self.assertIn("error", response)
        self.assertIn("PPPoE", response["error"]["desc"])

    def test_lcp_retransmission(self):
        wire = self.wire()
        request = wire.discovery()
        self.assertEqual(wire.receive(), request)

    def test_invalid_config(self):
        with tempfile.TemporaryDirectory(prefix="qemu-pppoe-") as directory:
            config = Path(directory) / "isp.ini"
            cases = [("[pppoe]\nusername=test\n", "specified together"),
                     ("[pppoe]\nusernme=test\n", "Unknown PPPoE config key"),
                     ("[other]\n", "requires a [pppoe] section")]
            for contents, expected in cases:
                with self.subTest(contents=contents):
                    config.write_text(contents, encoding="utf-8")
                    result = subprocess.run(
                        [QEMU, "-machine", "none", "-nodefaults", "-display",
                         "none", "-net", f"pppoe,config={config}"],
                        capture_output=True, timeout=10)
                    self.assertNotEqual(result.returncode, 0)
                    self.assertIn(expected, result.stderr.decode())


if __name__ == "__main__":
    unittest.main()
