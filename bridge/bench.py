#!/usr/bin/env python3
"""Time Whisper on this machine with Pip's own voice notes.

Runs faster-whisper (CTranslate2, int8 on the CPU) over each WAV with each
model and prints how long a note takes, how fast that is against the audio's
length, the memory used and the text, so a model can be picked for the bridge
(docs/PHASE3_LOG.md, increment 10).

Nothing leaves the machine except the first download of each model from
Hugging Face (Systran's conversions of OpenAI's Whisper weights, MIT). The text
is printed only; nothing is written.

Setup, once:
  python3 -m venv ~/pip-bridge-venv
  ~/pip-bridge-venv/bin/pip install faster-whisper

Usage: ~/pip-bridge-venv/bin/python bench.py [--models base.en,small.en]
                                             [--threads N] NOTE.wav [...]
"""
import argparse
import os
import platform
import resource
import sys
import time
import wave

os.environ.setdefault("HF_HUB_DISABLE_TELEMETRY", "1")

DEFAULT_MODELS = "base.en,small.en,medium.en"


def cpu_name():
    try:
        with open("/proc/cpuinfo", encoding="utf-8") as info:
            for line in info:
                if line.startswith("model name"):
                    return line.split(":", 1)[1].strip()
    except OSError:
        pass
    return platform.processor() or "unknown CPU"


def read_note(path):
    """Pip's notes are 16 kHz, 16-bit mono WAV, which is what Whisper wants, so
    they're read here rather than through PyAV (whose 19.x release broke
    faster-whisper 1.2.1's decoder)."""
    import numpy

    with wave.open(path, "rb") as note:
        if (note.getframerate(), note.getnchannels(), note.getsampwidth()) != (16000, 1, 2):
            raise ValueError("not 16 kHz 16-bit mono; convert it with "
                             "ffmpeg -i IN -ar 16000 -ac 1 -sample_fmt s16 OUT.wav")
        pcm = note.readframes(note.getnframes())
    return numpy.frombuffer(pcm, dtype="<i2").astype(numpy.float32) / 32768.0


def reset_peak_memory():
    # Linux: "5" resets VmHWM, so each model's peak is its own.
    try:
        with open("/proc/self/clear_refs", "w", encoding="ascii") as refs:
            refs.write("5")
    except OSError:
        pass


def peak_memory_mb():
    try:
        with open("/proc/self/status", encoding="ascii") as status:
            for line in status:
                if line.startswith("VmHWM:"):
                    return int(line.split()[1]) / 1024
    except OSError:
        pass
    # Elsewhere: the peak for the whole run (KiB on Linux, bytes on macOS).
    peak = resource.getrusage(resource.RUSAGE_SELF).ru_maxrss
    return peak / (1024 * 1024 if sys.platform == "darwin" else 1024)


def transcribe(model, samples, english):
    segments, _ = model.transcribe(samples, language="en" if english else None, beam_size=5)
    # The segments are a generator: the work happens while reading them.
    return " ".join(segment.text.strip() for segment in segments)


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n", 1)[0])
    parser.add_argument("notes", nargs="+", help="WAV files saved from Pip's phone page")
    parser.add_argument("--models", default=DEFAULT_MODELS,
                        help=f"comma-separated faster-whisper model names (default {DEFAULT_MODELS})")
    parser.add_argument("--threads", type=int, default=os.cpu_count() or 4)
    parser.add_argument("--compute", default="int8", help="CTranslate2 compute type (default int8)")
    args = parser.parse_args()

    try:
        import faster_whisper
        from faster_whisper import WhisperModel
    except ImportError:
        sys.exit("faster-whisper isn't installed here; see the setup lines at the top of this file")

    notes = []
    for path in args.notes:
        try:
            samples = read_note(path)
            notes.append((path, samples, len(samples) / 16000))
        except (OSError, EOFError, ValueError, wave.Error) as error:
            sys.exit(f"{path}: not a readable WAV ({error})")

    print(f"{cpu_name()}, {os.cpu_count()} threads; using {args.threads}, {args.compute}")
    print(f"faster-whisper {faster_whisper.__version__}, Python {platform.python_version()}")
    print()
    summary = []
    for name in [m.strip() for m in args.models.split(",") if m.strip()]:
        reset_peak_memory()
        started = time.monotonic()
        faster_whisper.download_model(name)  # first time only; not counted as loading
        fetched = time.monotonic()
        model = WhisperModel(name, device="cpu", compute_type=args.compute, cpu_threads=args.threads)
        loaded = time.monotonic()
        english = name.endswith(".en")
        # One untimed pass so one-time setup isn't counted against the first note:
        # the bridge keeps its model loaded between notes.
        transcribe(model, notes[0][1], english)
        print(f"== {name}: fetched in {fetched - started:.1f} s, loaded in {loaded - fetched:.1f} s")
        total_audio = 0.0
        total_wall = 0.0
        for path, samples, audio in notes:
            begin = time.monotonic()
            text = transcribe(model, samples, english)
            wall = time.monotonic() - begin
            total_audio += audio
            total_wall += wall
            print(f"  {os.path.basename(path)}: {audio:.1f} s of audio in {wall:.1f} s "
                  f"({audio / wall:.1f}x real time)")
            print(f"    {text or '(no words)'}")
        memory = peak_memory_mb()
        print(f"  peak memory {memory:.0f} MB")
        print()
        summary.append((name, total_wall / len(notes), total_audio / total_wall, memory))
        del model

    print("model          per note   speed     peak memory")
    for name, per_note, speed, memory in summary:
        print(f"{name:<14} {per_note:6.1f} s  {speed:5.1f}x   {memory:6.0f} MB")


if __name__ == "__main__":
    main()
