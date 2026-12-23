#!/usr/bin/env python3
"""Tests for pip_bridge.py, without Whisper: a stand-in transcribes.

Needs numpy (any faster-whisper venv has it):
  ~/pip-bridge-venv/bin/python -m unittest test_pip_bridge
"""
import http.client
import io
import json
import os
import struct
import tempfile
import threading
import unittest
import wave
from unittest import mock

import pip_bridge


def pip_wav(samples, rate=16000):
    """A WAV laid out as Pip writes it: fmt, a JUNK chunk padding the header
    to 512 bytes, then the data."""
    data = struct.pack(f"<{len(samples)}h", *samples)
    fmt = struct.pack("<HHIIHH", 1, 1, rate, rate * 2, 2, 16)
    junk = 512 - 12 - (8 + len(fmt)) - 8 - 8
    header = (b"RIFF" + struct.pack("<I", 4 + 8 + len(fmt) + 8 + junk + 8 + len(data)) + b"WAVE" +
              b"fmt " + struct.pack("<I", len(fmt)) + fmt + b"JUNK" + struct.pack("<I", junk) + bytes(junk) +
              b"data" + struct.pack("<I", len(data)))
    assert len(header) == 512
    return header + data


def plain_wav(rate, channels=1):
    out = io.BytesIO()
    with wave.open(out, "wb") as note:
        note.setnchannels(channels)
        note.setsampwidth(2)
        note.setframerate(rate)
        note.writeframes(bytes(rate // 10 * 2 * channels))
    return out.getvalue()


def form(fields, boundary="----pipboundary7d2c"):
    body = b""
    for name, (filename, content) in fields.items():
        disposition = f'form-data; name="{name}"' + (f'; filename="{filename}"' if filename else "")
        body += f"--{boundary}\r\nContent-Disposition: {disposition}\r\n".encode()
        if filename:
            body += b"Content-Type: audio/wav\r\n"
        body += b"\r\n" + content + b"\r\n"
    body += f"--{boundary}--\r\n".encode()
    return f"multipart/form-data; boundary={boundary}", body


class TokensTest(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.TemporaryDirectory()
        self.tokens = pip_bridge.Tokens(os.path.join(self.dir.name, "tokens.json"))

    def tearDown(self):
        self.dir.cleanup()

    def test_add_check_remove(self):
        issued, replaced = self.tokens.add("pip")
        self.assertFalse(replaced)
        self.assertRegex(issued, r"^[a-z2-9]{4}(-[a-z2-9]{4}){3}$")
        self.assertEqual(self.tokens.check(issued), "pip")
        # As people type it: capitals, spaces, no dashes.
        self.assertEqual(self.tokens.check(" " + issued.upper().replace("-", " ") + " "), "pip")
        self.assertIsNone(self.tokens.check(issued[:-1] + ("a" if issued[-1] != "a" else "b")))
        self.assertIsNone(self.tokens.check(""))
        self.assertIsNone(self.tokens.check(issued + "a"))
        self.assertTrue(self.tokens.remove("pip"))
        self.assertIsNone(self.tokens.check(issued))
        self.assertFalse(self.tokens.remove("pip"))

    def test_replacing_cuts_off_the_old_one(self):
        first, _ = self.tokens.add("pip")
        other, _ = self.tokens.add("kitchen")
        second, replaced = self.tokens.add("pip")
        self.assertTrue(replaced)
        self.assertIsNone(self.tokens.check(first))
        self.assertEqual(self.tokens.check(second), "pip")
        self.assertEqual(self.tokens.check(other), "kitchen")

    def test_only_hashes_are_stored(self):
        issued, _ = self.tokens.add("pip")
        with open(self.tokens.path, encoding="utf-8") as stored:
            text = stored.read()
        self.assertNotIn(pip_bridge.normalize(issued), text)
        self.assertEqual(os.stat(self.tokens.path).st_mode & 0o777, 0o600)


class FormTest(unittest.TestCase):
    def test_binary_survives(self):
        audio = bytes(range(256)) * 4 + b"\r\n--not-the-boundary\r\n\r\n" + b"\r" + b"\n"
        content_type, body = form({"model": (None, b"whisper-1"), "file": ("v1.wav", audio)})
        fields = pip_bridge.parse_form(content_type, body)
        self.assertEqual(fields["file"], audio)
        self.assertEqual(fields["model"], b"whisper-1")

    def test_refusals(self):
        for content_type, body in [("application/json", b"{}"),
                                   ("multipart/form-data; boundary=x", b"--x\r\nno end"),
                                   ("multipart/form-data; boundary=x", b"--x\r\nheaders only\r\n--x--\r\n")]:
            with self.assertRaises(pip_bridge.Refused):
                pip_bridge.parse_form(content_type, body)

    def test_wav(self):
        samples = pip_bridge.read_wav(pip_wav([0, 16384, -32768, 32767]))
        self.assertEqual(list(samples), [0.0, 0.5, -1.0, 32767 / 32768])
        for bad in [plain_wav(8000), plain_wav(16000, channels=2), b"RIFF nonsense"]:
            with self.assertRaises(pip_bridge.Refused):
                pip_bridge.read_wav(bad)


class ServerTest(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.TemporaryDirectory()
        tokens = pip_bridge.Tokens(os.path.join(self.dir.name, "tokens.json"))
        self.issued, _ = tokens.add("pip")
        self.heard = []

        def transcribe(samples):
            self.heard.append(len(samples))
            return f"{len(samples)} samples"

        self.server = pip_bridge.Server(("127.0.0.1", 0), tokens, transcribe, "small.en")
        threading.Thread(target=self.server.serve_forever, daemon=True).start()
        sleep = mock.patch("pip_bridge.time.sleep")
        sleep.start()
        self.addCleanup(sleep.stop)

    def tearDown(self):
        self.server.shutdown()
        self.server.server_close()
        self.dir.cleanup()

    def connect(self):
        connection = http.client.HTTPConnection("127.0.0.1", self.server.server_address[1], timeout=10)
        self.addCleanup(connection.close)
        return connection

    def request(self, method, path, body=None, headers=None, bearer=None, connection=None):
        connection = connection or self.connect()
        headers = dict(headers or {})
        if bearer is not None:
            headers["Authorization"] = "Bearer " + bearer
        connection.request(method, path, body=body, headers=headers)
        response = connection.getresponse()
        return response.status, response.getheader("Content-Type"), response.read()

    def upload(self, audio, bearer, extra=None, connection=None):
        fields = {"model": (None, b"whisper-1"), "file": ("v1.wav", audio)}
        fields.update(extra or {})
        content_type, body = form(fields)
        return self.request("POST", "/v1/audio/transcriptions", body, {"Content-Type": content_type}, bearer,
                            connection)

    def test_health_needs_no_token(self):
        status, _, body = self.request("GET", "/health")
        self.assertEqual((status, json.loads(body)["ok"]), (200, True))

    def test_models_checks_the_token(self):
        self.assertEqual(self.request("GET", "/v1/models")[0], 401)
        self.assertEqual(self.request("GET", "/v1/models", bearer="aaaa-bbbb-cccc-dddd")[0], 401)
        status, _, body = self.request("GET", "/v1/models", bearer=self.issued)
        self.assertEqual((status, json.loads(body)["data"][0]["id"]), (200, "small.en"))

    def test_transcribes_pips_wav(self):
        status, content_type, body = self.upload(pip_wav([1] * 1600), self.issued)
        self.assertEqual((status, content_type), (200, "application/json"))
        self.assertEqual(json.loads(body), {"text": "1600 samples"})

    def test_text_format(self):
        status, content_type, body = self.upload(pip_wav([1] * 80), self.issued,
                                                 {"response_format": (None, b"text")})
        self.assertEqual((status, content_type, body), (200, "text/plain; charset=utf-8", b"80 samples"))

    def test_logs_hold_no_token_text_or_address(self):
        wrong = self.issued[:-1] + ("2" if self.issued[-1] != "2" else "3")
        with self.assertLogs("pip-bridge") as logs:
            self.upload(pip_wav([1] * 80), wrong)
            self.upload(pip_wav([1] * 80), self.issued)
        text = "\n".join(logs.output)
        self.assertIn("refused a request without a valid token", text)
        self.assertIn("transcribed a 0.0 s note for pip", text)
        for private in (wrong, pip_bridge.normalize(wrong), self.issued, "80 samples", "127.0.0.1"):
            self.assertNotIn(private, text)

    def test_refusals_never_reach_whisper(self):
        self.assertEqual(self.upload(pip_wav([1] * 80), None)[0], 401)
        wrong = self.issued[:-1] + ("2" if self.issued[-1] != "2" else "3")
        self.assertEqual(self.upload(pip_wav([1] * 80), wrong)[0], 401)
        status, _, body = self.upload(plain_wav(8000), self.issued)
        self.assertEqual(status, 400)
        self.assertIn("16 kHz", json.loads(body)["error"]["message"])
        self.assertEqual(self.request("POST", "/v1/audio/transcriptions", b"{}",
                                      {"Content-Type": "application/json"}, self.issued)[0], 400)
        self.assertEqual(self.request("POST", "/elsewhere", b"", {}, self.issued)[0], 404)
        self.assertEqual(self.heard, [])

    def test_too_long_is_refused_before_reading(self):
        connection = self.connect()
        connection.putrequest("POST", "/v1/audio/transcriptions")
        connection.putheader("Authorization", "Bearer " + self.issued)
        connection.putheader("Content-Type", "multipart/form-data; boundary=x")
        connection.putheader("Content-Length", str(pip_bridge.MAX_BODY + 1))
        connection.endheaders()
        self.assertEqual(connection.getresponse().status, 413)

    def test_a_negative_length_is_refused_before_reading(self):
        connection = self.connect()
        connection.putrequest("POST", "/v1/audio/transcriptions")
        connection.putheader("Authorization", "Bearer " + self.issued)
        connection.putheader("Content-Type", "multipart/form-data; boundary=x")
        connection.putheader("Content-Length", "-1")
        connection.endheaders()
        self.assertEqual(connection.getresponse().status, 400)
        self.assertEqual(self.heard, [])

    def test_one_connection_many_notes(self):
        connection = self.connect()
        for count in (160, 320):
            status, _, body = self.upload(pip_wav([2] * count), self.issued, connection=connection)
            self.assertEqual((status, json.loads(body)["text"]), (200, f"{count} samples"))


if __name__ == "__main__":
    unittest.main()
