# Pip's transcription bridge (pip_bridge.py): faster-whisper on the CPU.
FROM python:3.12-slim

RUN pip install --no-cache-dir faster-whisper==1.2.1 ctranslate2==4.8.5

WORKDIR /app
COPY pip_bridge.py .

# The model is cached in the data volume (HF_HOME), so it downloads only once.
ENV PIP_BRIDGE_DATA=/data \
    HF_HOME=/data/hf \
    HF_HUB_DISABLE_TELEMETRY=1 \
    PYTHONUNBUFFERED=1

EXPOSE 8178
# The first start downloads the model (small.en, about 480 MB): allow for it.
HEALTHCHECK --interval=30s --timeout=5s --start-period=300s \
    CMD ["python", "-c", "import urllib.request; urllib.request.urlopen('http://127.0.0.1:8178/health', timeout=4)"]
CMD ["python", "pip_bridge.py", "serve"]
