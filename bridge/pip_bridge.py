#!/usr/bin/env python3
"""Pip's transcription bridge: Whisper on your own machine, for Pip's voice notes.

It takes OpenAI's own transcription request, so Pip uses the same uploader for
the bridge and for OpenAI (docs/ARCHITECTURE_PLAN.md §4.1):

  POST /v1/audio/transcriptions  multipart/form-data: file (16 kHz 16-bit mono
                                 WAV), model (any; the bridge uses its own)
                                 Authorization: Bearer <token>  ->  {"text": ...}
  GET  /v1/models                Authorization: Bearer <token>: checks a token
  GET  /health                   {"ok": true} once the model is loaded

Audio is transcribed in memory and never written to disk. The logs carry no
audio, text, tokens or addresses. Tokens are stored only as salted hashes,
one per device, so a lost Pip can be cut off alone.

  pip_bridge.py serve
  pip_bridge.py token add NAME [--file PATH]   a new token, shown once
  pip_bridge.py token list
  pip_bridge.py token remove NAME

Settings (environment): PIP_BRIDGE_DATA (/data), PIP_BRIDGE_PORT (8178),
PIP_BRIDGE_MODEL (small.en), PIP_BRIDGE_THREADS (all cores),
PIP_BRIDGE_COMPUTE (int8).
"""
import argparse
import datetime
import hashlib
import hmac
import http.server
import io
import json
import logging
import os
import re
import secrets
import sys
import threading
import time
import wave

ALPHABET = "abcdefghjkmnpqrstuvwxyz23456789"  # Pip's own: no i, l, o, 0 or 1
TOKEN_CHARS = 16  # about 79 bits
MAX_BODY = 8 * 1024 * 1024  # Pip's 2-minute cap is 3.8 MB
RATE = 16000

log = logging.getLogger("pip-bridge")


class Refused(Exception):
    """A request the bridge turns down: an HTTP status and a sentence."""

    def __init__(self, status, kind, message):
        super().__init__(message)
        self.status = status
        self.kind = kind


# --- Tokens --------------------------------------------------------------------


def normalize(token):
    """What's compared: lower case, without the dashes and spaces people type."""
    return re.sub(r"[\s-]", "", token).lower()


def new_token():
    raw = "".join(secrets.choice(ALPHABET) for _ in range(TOKEN_CHARS))
    return "-".join(raw[i:i + 4] for i in range(0, TOKEN_CHARS, 4))


def token_hash(salt, token):
    return hashlib.sha256(bytes.fromhex(salt) + normalize(token).encode("utf-8")).hexdigest()


class Tokens:
    """Named tokens in tokens.json, as salted SHA-256 hashes. Read on every
    check, so `token add` and `token remove` apply without a restart."""

    def __init__(self, path):
        self.path = path

    def load(self):
        try:
            with open(self.path, encoding="utf-8") as stored:
                return json.load(stored).get("tokens", [])
        except FileNotFoundError:
            return []

    def save(self, tokens):
        temporary = self.path + ".tmp"
        handle = os.open(temporary, os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o600)
        with os.fdopen(handle, "w", encoding="utf-8") as stored:
            json.dump({"v": 1, "tokens": tokens}, stored, indent=1)
            stored.flush()
            os.fsync(stored.fileno())
        os.replace(temporary, self.path)

    def add(self, name):
        """A new token for `name`, replacing any it had. Returns (token, replaced)."""
        tokens = self.load()
        kept = [entry for entry in tokens if entry["name"] != name]
        token = new_token()
        salt = secrets.token_hex(16)
        kept.append({"name": name, "salt": salt, "hash": token_hash(salt, token),
                     "created": datetime.datetime.now(datetime.timezone.utc).strftime("%Y-%m-%d")})
        self.save(kept)
        return token, len(kept) == len(tokens)

    def remove(self, name):
        tokens = self.load()
        kept = [entry for entry in tokens if entry["name"] != name]
        if len(kept) == len(tokens):
            return False
        self.save(kept)
        return True

    def check(self, token):
        """The name the token belongs to, or None."""
        if not token or len(normalize(token)) != TOKEN_CHARS:
            return None
        found = None
        for entry in self.load():
            if hmac.compare_digest(token_hash(entry["salt"], token), entry["hash"]):
                found = entry["name"]
        return found


# --- The request ---------------------------------------------------------------


def parse_form(content_type, body):
    """multipart/form-data into {name: bytes}. Pip's notes are binary, so this
    splits on the boundary itself rather than going through a text parser."""
    match = re.match(r'\s*multipart/form-data\s*;.*?boundary="?([^";]+)"?', content_type or "", re.I)
    if not match:
        raise Refused(400, "invalid_request_error", "Send the note as multipart/form-data.")
    delimiter = b"\r\n--" + match.group(1).encode("latin-1")
    pieces = (b"\r\n" + body).split(delimiter)
    if len(pieces) < 3 or not pieces[-1].startswith(b"--"):
        raise Refused(400, "invalid_request_error", "The form didn't arrive in one piece.")
    fields = {}
    for piece in pieces[1:-1]:
        head, separator, content = piece.partition(b"\r\n\r\n")
        if not separator:
            raise Refused(400, "invalid_request_error", "A form part has no headers.")
        name = re.search(rb'content-disposition:[^\r\n]*?\bname="([^"]*)"', head, re.I)
        if name:
            fields[name.group(1).decode("utf-8", "replace")] = content
    return fields


def read_wav(data):
    """Pip's 16 kHz, 16-bit mono WAV as float samples for Whisper."""
    import numpy

    try:
        with wave.open(io.BytesIO(data), "rb") as note:
            shape = (note.getframerate(), note.getnchannels(), note.getsampwidth())
            pcm = note.readframes(note.getnframes())
    except (wave.Error, EOFError) as error:
        raise Refused(400, "invalid_request_error", f"That isn't a WAV file ({error}).")
    if shape != (RATE, 1, 2):
        raise Refused(400, "invalid_request_error", "The bridge takes 16 kHz, 16-bit mono WAV, as Blip records.")
    return numpy.frombuffer(pcm, dtype="<i2").astype(numpy.float32) / 32768.0


class Whisper:
    """The model, loaded once and used by one request at a time."""

    def __init__(self, name, threads, compute):
        from faster_whisper import WhisperModel

        self.name = name
        self.english = name.endswith(".en")
        self.lock = threading.Lock()
        try:  # once downloaded, start without asking Hugging Face for updates
            self.model = WhisperModel(name, device="cpu", compute_type=compute, cpu_threads=threads,
                                      local_files_only=True)
        except Exception:
            log.info("downloading %s (once)", name)
            self.model = WhisperModel(name, device="cpu", compute_type=compute, cpu_threads=threads)

    def __call__(self, samples):
        with self.lock:
            segments, _ = self.model.transcribe(samples, language="en" if self.english else None, beam_size=5)
            # The segments are a generator: the work happens while reading them.
            return " ".join(segment.text.strip() for segment in segments).strip()


# --- The server ----------------------------------------------------------------


class Handler(http.server.BaseHTTPRequestHandler):
    server_version = "pip-bridge"
    sys_version = ""
    protocol_version = "HTTP/1.1"
    timeout = 60  # a stalled client can't hold a thread for long

    def log_message(self, format, *args):
        pass  # the default line holds the client's address

    def do_GET(self):
        try:
            if self.path == "/health":
                self.send_json(200, {"ok": True, "model": self.server.model_name})
            elif self.path == "/v1/models":
                self.authorize()
                self.send_json(200, {"object": "list", "data": [
                    {"id": self.server.model_name, "object": "model", "owned_by": "pip-bridge"}]})
            else:
                raise Refused(404, "invalid_request_error", "No such path.")
        except Refused as refused:
            self.send_refusal(refused)

    def do_POST(self):
        try:
            if self.path != "/v1/audio/transcriptions":
                raise Refused(404, "invalid_request_error", "No such path.")
            name = self.authorize()
            try:
                length = int(self.headers.get("Content-Length", ""))
            except ValueError:
                raise Refused(411, "invalid_request_error", "Send a Content-Length.")
            if length < 0:  # read(-1) would read until the client stops
                raise Refused(400, "invalid_request_error", "That Content-Length can't be right.")
            if length > MAX_BODY:
                raise Refused(413, "invalid_request_error", "That note is too long for the bridge.")
            body = self.rfile.read(length)
            if len(body) != length:
                raise Refused(400, "invalid_request_error", "The note didn't arrive in one piece.")
            fields = parse_form(self.headers.get("Content-Type"), body)
            if "file" not in fields:
                raise Refused(400, "invalid_request_error", "The form has no file.")
            samples = read_wav(fields["file"])
            started = time.monotonic()
            try:
                text = self.server.transcribe(samples)
            except Exception:
                log.exception("transcription failed")
                raise Refused(500, "server_error", "Whisper failed on that note.")
            log.info("transcribed a %.1f s note for %s in %.1f s", len(samples) / RATE, name,
                     time.monotonic() - started)
            response_format = fields.get("response_format", b"json").decode("ascii", "replace").strip()
            if response_format == "text":
                self.send_body(200, "text/plain; charset=utf-8", text.encode("utf-8"))
            else:
                self.send_json(200, {"text": text})
        except Refused as refused:
            self.send_refusal(refused)

    def authorize(self):
        header = self.headers.get("Authorization", "")
        scheme, _, token = header.partition(" ")
        name = self.server.tokens.check(token.strip()) if scheme.lower() == "bearer" else None
        if name is None:
            log.warning("refused a request without a valid token")
            time.sleep(1)  # slows guessing
            raise Refused(401, "invalid_request_error", "The bridge doesn't know that token.")
        return name

    def send_refusal(self, refused):
        self.close_connection = True  # any unread body would spoil the next request
        self.send_json(refused.status, {"error": {"message": str(refused), "type": refused.kind}})

    def send_json(self, status, value):
        self.send_body(status, "application/json", json.dumps(value).encode("utf-8"))

    def send_body(self, status, content_type, body):
        self.send_response(status)
        self.send_header("Content-Type", content_type)
        self.send_header("Content-Length", str(len(body)))
        if self.close_connection:
            self.send_header("Connection", "close")
        self.end_headers()
        self.wfile.write(body)


class Server(http.server.ThreadingHTTPServer):
    daemon_threads = True

    def __init__(self, address, tokens, transcribe, model_name):
        super().__init__(address, Handler)
        self.tokens = tokens
        self.transcribe = transcribe
        self.model_name = model_name


# --- Commands ------------------------------------------------------------------


def tokens_path():
    data = os.environ.get("PIP_BRIDGE_DATA", "/data")
    os.makedirs(data, exist_ok=True)
    return os.path.join(data, "tokens.json")


def serve():
    name = os.environ.get("PIP_BRIDGE_MODEL", "small.en")
    threads = int(os.environ.get("PIP_BRIDGE_THREADS", os.cpu_count() or 4))
    compute = os.environ.get("PIP_BRIDGE_COMPUTE", "int8")
    port = int(os.environ.get("PIP_BRIDGE_PORT", "8178"))
    tokens = Tokens(tokens_path())
    log.info("loading %s (%s, %d threads)", name, compute, threads)
    whisper = Whisper(name, threads, compute)
    server = Server(("0.0.0.0", port), tokens, whisper, name)
    log.info("ready on port %d with %d token%s", port, len(tokens.load()), "" if len(tokens.load()) == 1 else "s")
    if not tokens.load():
        log.warning("no tokens yet: add one with `pip_bridge.py token add NAME`")
    server.serve_forever()


def token_command(args):
    tokens = Tokens(tokens_path())
    if args.action == "add":
        if not re.fullmatch(r"[A-Za-z0-9_.-]{1,32}", args.name):
            sys.exit("Name it with letters, digits, dots, dashes or underscores (up to 32).")
        token, replaced = tokens.add(args.name)
        if args.file:
            handle = os.open(args.file, os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o600)
            with os.fdopen(handle, "w", encoding="ascii") as out:
                out.write(token + "\n")
            print(f"{'Replaced' if replaced else 'Added'} the token for {args.name}; it's in {args.file}.")
        else:
            print(f"{'New token' if not replaced else 'Replacement token'} for {args.name}, shown only now.")
            print("Enter it on Blip's setup page, under Voice notes:\n")
            print(f"    {token}\n")
    elif args.action == "list":
        for entry in tokens.load():
            print(f"{entry['name']}  (added {entry.get('created', '?')})")
    elif args.action == "remove":
        print(f"Removed {args.name}." if tokens.remove(args.name) else f"No token named {args.name}.")


def main():
    logging.basicConfig(level=logging.INFO, format="%(asctime)s %(message)s", stream=sys.stdout)
    logging.getLogger("httpx").setLevel(logging.WARNING)  # the model download's requests
    os.environ.setdefault("HF_HUB_DISABLE_TELEMETRY", "1")
    parser = argparse.ArgumentParser(description=__doc__.split("\n", 1)[0])
    commands = parser.add_subparsers(dest="command", required=True)
    commands.add_parser("serve", help="load the model and answer Blip")
    token = commands.add_parser("token", help="add, list or remove a device's token")
    token.add_argument("action", choices=["add", "list", "remove"])
    token.add_argument("name", nargs="?", default="")
    token.add_argument("--file", help="with add: write the token to this file instead of showing it")
    args = parser.parse_args()
    if args.command == "serve":
        serve()
    else:
        if args.action != "list" and not args.name:
            parser.error("token add and token remove need a NAME")
        token_command(args)


if __name__ == "__main__":
    main()
