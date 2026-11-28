"""AgoraVoice request flow against a fake Agora REST API (no network)."""
import json
import re

import httpx

from app.config import Settings
from app.voice import AGENT_TOOLS, AgoraVoice, device_uid


def make(tmp_path):
    settings = Settings(_env_file=None, data_dir=tmp_path, voice_mode="agora",
                        agora_app_id="a" * 32, agora_customer_id="id",
                        agora_customer_secret="secret",
                        public_base_url="https://tunnel.example")
    voice = AgoraVoice(settings)
    calls, running, counter = [], [], [0]

    def handler(request: httpx.Request) -> httpx.Response:
        path = request.url.path.split("/projects/" + "a" * 32)[1]
        body = json.loads(request.content) if request.content else None
        calls.append((request.method, path, body))
        if path == "/agents":
            return httpx.Response(200, json={"data": {"count": len(running),
                                  "list": [{"agent_id": a} for a in running]}})
        if path == "/join":
            counter[0] += 1
            running[:] = [f"ag{counter[0]}"]
            return httpx.Response(200, json={"agent_id": running[0]})
        agent = path.split("/")[2]
        if agent not in running:
            return httpx.Response(404, json={"detail": "task not found"})
        if path.endswith("/leave"):
            running.remove(agent)
        return httpx.Response(200, json={})

    voice._http = httpx.Client(base_url=str(voice._http.base_url),
                               transport=httpx.MockTransport(handler))
    return voice, calls, running


def test_join_update_speak_and_restart(tmp_path):
    voice, calls, running = make(tmp_path)
    voice.say("st1", "nobody listens yet")             # no agent: nothing is started
    assert [c[1] for c in calls] == ["/agents"]

    join = voice.join_params("st1")
    assert join.token == "" and join.uid == device_uid("st1") and join.channel == "parc-st1"
    start = next(c[2] for c in calls if c[1] == "/join")["properties"]
    assert start["remote_rtc_uids"] == [str(device_uid("st1"))] and start["agent_rtc_uid"] == "9000"
    assert start["advanced_features"]["enable_tools"] is True
    tools = start["llm"]["tools"]
    assert len(tools) == len(AGENT_TOOLS)
    for tool in tools:
        assert re.fullmatch(r"[a-zA-Z][a-zA-Z0-9]{0,63}", tool["function"]["name"])
        assert tool["server"]["url"].startswith("https://tunnel.example/agent-tools/st1/")
    for part in ("llm", "tts"):
        assert start[part]["credential_mode"] == "managed"

    voice.update_context("st1", "Current step: packing")
    update = calls[-1]
    assert update[1] == "/agents/ag1/update"
    assert "Current step: packing" in update[2]["properties"]["llm"]["system_messages"][0]["content"]
    voice.update_context("st1", "Current step: packing")  # unchanged: no call
    assert calls[-1] is update

    running.clear()                                     # agent idled out
    voice.say("st1", "hello")
    paths = [c[1] for c in calls]
    assert paths[-4:] == ["/agents/ag1/speak", "/agents", "/join", "/agents/ag2/speak"]
    # the new agent starts with the latest context
    assert "Current step: packing" in calls[-2][2]["properties"]["llm"]["system_messages"][0]["content"]

    voice.join_params("st1")                            # device rejoins: reuse the agent
    assert [c[1] for c in calls].count("/join") == 2


def test_rtc_token_shape():
    import base64
    import zlib

    from app.agora_token import rtc_token
    token = rtc_token("a" * 32, "b" * 32, "parc-st1", 42)
    assert token.startswith("007")
    raw = zlib.decompress(base64.b64decode(token[3:]))
    assert b"a" * 32 in raw and b"parc-st1" in raw and b"42" in raw
