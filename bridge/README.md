# Blip's transcription bridge

Blip records voice notes on its SD card. The bridge turns them into text with
[faster-whisper](https://github.com/SYSTRAN/faster-whisper) (MIT) on a computer
you keep running at home. It needs no account and costs nothing, and the audio
never leaves your network.

It answers OpenAI's own transcription request (`POST /v1/audio/transcriptions`),
so Blip sends notes the same way to the bridge or to OpenAI. Each Blip gets its
own token, kept by the bridge only as a salted hash. Audio is transcribed in
memory and never written to disk. The logs hold no audio, text, tokens or
addresses.

| File | What it is |
| --- | --- |
| `pip_bridge.py` | The service and its `token` command (Python 3.10+, faster-whisper) |
| `test_pip_bridge.py` | Its tests, with a stand-in for Whisper |
| `Dockerfile`, `compose.yaml` | The container |
| `bench.py` | Times Whisper models on your own notes, to pick one |

## Which model

`small.en` is the default. On an AMD Ryzen 3 4300U (4 cores) it took 2.4 s per
short note with no mistakes and peaked at 833 MB. `base.en` was faster but got
words wrong, and `medium.en` was three times slower and no better
(`docs/PHASE3_LOG.md`, increment 10). Run `bench.py` on your own machine to check.

## Setting it up with Docker Compose

```bash
mkdir -p /opt/docker/pip-bridge/data     # or anywhere you keep Compose projects
cp pip_bridge.py Dockerfile compose.yaml .dockerignore /opt/docker/pip-bridge/
cd /opt/docker/pip-bridge
echo "PIP_BRIDGE_BIND=192.168.1.10" > .env   # this machine's LAN address
docker compose config --quiet && docker compose up -d --build
```

- **First start:** it downloads the model, about 480 MB, into `data/hf`. Wait until
  `docker compose ps` shows it healthy.
- **Data folder ownership:** the container runs as user 1000:1000. If your user has
  another ID, set `PIP_BRIDGE_UID` and `PIP_BRIDGE_GID` in `.env`, and make sure that
  user owns `data/`.

## Pairing Blip

1. Make a token for your Blip. The bridge shows it once:

   ```bash
   docker compose exec pip-bridge python pip_bridge.py token add pip
   ```

2. On Blip, open Settings and choose *Add Wi-Fi* to start the setup hotspot.
3. Join the hotspot with your phone and open the setup page.
4. Under *Voice notes*, fill in:
   - the bridge's address, for example `http://192.168.1.10:8178`;
   - the token.

   You can leave the Wi-Fi fields empty to keep the networks Blip already knows.
5. Blip checks the token with the bridge before saving it.

`token list` shows the names that have tokens. `token remove pip` cuts a lost
Blip off. `token add pip` again replaces its token.

## Keep it on your network

The bridge speaks plain HTTP, and anyone with a token can use your CPU. Bind
it to your LAN address, never forward its port from your router, and don't
expose it to the internet.
