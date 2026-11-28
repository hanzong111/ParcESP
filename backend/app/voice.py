"""Stage 2 voice guidance via the Agora Conversational AI agent (managed LLM/ASR/TTS).

One long-lived agent per station. The backend loads the order into the agent's
instructions, makes it speak each item, and exposes three tools the agent can call
(next_item, repeat_item, order_status) through PUBLIC_BASE_URL.

Voice is OFF the critical path: every call here logs and swallows errors.
Request bodies follow docs.agora.io (Conversational AI REST v2, 2026-11); fields marked
VERIFY were not confirmed against a live account yet.
"""
from __future__ import annotations

import logging
import threading
import zlib
from dataclasses import dataclass, field
from typing import Protocol

import httpx

from .config import Settings

log = logging.getLogger("parc.voice")

AGORA_API = "https://api.agora.io/api/conversational-ai-agent/v2/projects/{app_id}"
AGENT_UID = 9000
SPEAK_MAX_BYTES = 512
BASE_INSTRUCTIONS = (
    "You are a packing assistant at a warehouse packing station. Speak short, clear "
    "sentences. Guide the worker one item at a time. When the worker says next, done or "
    "packed, call next_item. When they ask to repeat, call repeat_item. When they ask what "
    "is left or how many, call order_status. Never invent items or quantities."
)


def device_uid(station_id: str) -> int:
    """Stable RTC uid for a station's device (1..899999)."""
    return zlib.crc32(station_id.encode()) % 899_999 + 1


def channel_name(station_id: str) -> str:
    return f"parc-{station_id}"[:63]


def clip(text: str) -> str:
    data = text.encode()
    return text if len(data) <= SPEAK_MAX_BYTES else data[:SPEAK_MAX_BYTES].decode(errors="ignore")


@dataclass
class JoinParams:
    app_id: str
    channel: str
    token: str
    uid: int


class VoiceAgent(Protocol):
    def join_params(self, station_id: str) -> JoinParams: ...
    def load_order(self, station_id: str, order_summary: str) -> None: ...
    def say(self, station_id: str, text: str) -> None: ...
    def stop(self, station_id: str) -> None: ...


@dataclass
class MockVoice:
    """Records what the agent would say; handy in tests and for UI work without Agora."""
    spoken: dict[str, list[str]] = field(default_factory=dict)
    instructions: dict[str, str] = field(default_factory=dict)

    def join_params(self, station_id: str) -> JoinParams:
        return JoinParams("mock-app-id", channel_name(station_id), "mock-token", device_uid(station_id))

    def load_order(self, station_id: str, order_summary: str) -> None:
        self.instructions[station_id] = order_summary

    def say(self, station_id: str, text: str) -> None:
        self.spoken.setdefault(station_id, []).append(clip(text))
        log.info("[voice %s] %s", station_id, text)

    def stop(self, station_id: str) -> None:
        self.instructions.pop(station_id, None)


class AgoraVoice:
    def __init__(self, settings: Settings) -> None:
        missing = [n for n in ("agora_app_id", "agora_customer_id", "agora_customer_secret",
                               "public_base_url") if not getattr(settings, n)]
        if missing:
            raise RuntimeError("VOICE_MODE=agora requires: " + ", ".join(n.upper() for n in missing))
        self._s = settings
        self._http = httpx.Client(
            base_url=AGORA_API.format(app_id=settings.agora_app_id),
            auth=(settings.agora_customer_id, settings.agora_customer_secret), timeout=15)
        self._agents: dict[str, str] = {}      # station_id -> agent_id
        self._lock = threading.Lock()

    # Tokens: with an App Certificate both the device and the agent need RTC tokens.
    def _token(self, channel: str, uid: int) -> str:
        if not self._s.agora_app_certificate:
            return ""  # testing-mode App ID (UNCONFIRMED for agents)
        raise NotImplementedError(
            "RTC token generation not implemented yet: add Agora's AccessToken2 builder, "
            "or use an App ID without certificate for the hackathon")

    def _tools(self, station_id: str) -> list[dict]:
        base = self._s.public_base_url.rstrip("/")
        def tool(name: str, description: str) -> dict:
            return {"type": "function",
                    "function": {"name": name, "description": description,
                                 "parameters": {"type": "object", "properties": {}}},
                    "server": {"method": "POST", "url": f"{base}/agent-tools/{station_id}/{name}"}}
        return [tool("next_item", "The worker finished the current item; move to the next one."),
                tool("repeat_item", "Repeat the current item."),
                tool("order_status", "Say which items are done and which are left.")]

    def _llm(self, station_id: str, instructions: str) -> dict:
        return {
            "credential_mode": "managed",
            "url": "https://api.openai.com/v1/chat/completions",   # VERIFY for managed mode
            "system_messages": [{"role": "system", "content": instructions}],
            "params": {"model": self._s.agora_llm_model},
            "tools": self._tools(station_id),
        }

    def _ensure_agent(self, station_id: str) -> str | None:
        with self._lock:
            if station_id in self._agents:
                return self._agents[station_id]
            channel = channel_name(station_id)
            body = {
                "name": f"parc-{station_id}",
                "properties": {
                    "channel": channel,
                    "token": self._token(channel, AGENT_UID),
                    "agent_rtc_uid": str(AGENT_UID),
                    "remote_rtc_uids": [str(device_uid(station_id))],
                    "llm": self._llm(station_id, BASE_INSTRUCTIONS + " No order is loaded yet."),
                    "asr": {"vendor": "ares"},
                    "tts": {"credential_mode": "managed"},          # VERIFY vendor field
                    "advanced_features": {"enable_tools": True},
                },
            }
            response = self._http.post("/join", json=body)
            response.raise_for_status()
            agent_id = response.json()["agent_id"]
            self._agents[station_id] = agent_id
            log.info("agent %s started for station %s", agent_id, station_id)
            return agent_id

    def join_params(self, station_id: str) -> JoinParams:
        try:
            self._ensure_agent(station_id)
        except Exception:  # noqa: BLE001
            log.exception("could not start agent for %s", station_id)
        channel = channel_name(station_id)
        uid = device_uid(station_id)
        return JoinParams(self._s.agora_app_id, channel, self._token(channel, uid), uid)

    def load_order(self, station_id: str, order_summary: str) -> None:
        try:
            agent_id = self._ensure_agent(station_id)
            self._http.post(f"/agents/{agent_id}/update", json={"properties": {
                "llm": {"system_messages": [{"role": "system",
                                             "content": BASE_INSTRUCTIONS + "\n" + order_summary}],
                        "params": {"model": self._s.agora_llm_model}}}}).raise_for_status()
        except Exception:  # noqa: BLE001
            log.exception("load_order failed for %s", station_id)

    def say(self, station_id: str, text: str) -> None:
        try:
            agent_id = self._ensure_agent(station_id)
            self._http.post(f"/agents/{agent_id}/speak", json={
                "text": clip(text), "priority": "INTERRUPT", "interruptable": True}).raise_for_status()
        except Exception:  # noqa: BLE001
            log.exception("say failed for %s", station_id)

    def stop(self, station_id: str) -> None:
        with self._lock:
            agent_id = self._agents.pop(station_id, None)
        if agent_id:
            try:
                self._http.post(f"/agents/{agent_id}/leave").raise_for_status()
            except Exception:  # noqa: BLE001
                log.exception("leave failed for %s", station_id)




class QueuedVoice:
    """Runs load_order/say/stop on one background thread, in order, so a slow Agora
    call never blocks the packing workflow. join_params stays synchronous."""

    def __init__(self, inner: VoiceAgent) -> None:
        import queue

        self.inner = inner
        self._queue: "queue.Queue" = queue.Queue()
        threading.Thread(target=self._run, name="parc-voice", daemon=True).start()

    def _run(self) -> None:
        while True:
            fn, args = self._queue.get()
            try:
                fn(*args)
            except Exception:  # noqa: BLE001
                log.exception("voice call failed")
            finally:
                self._queue.task_done()

    def flush(self) -> None:
        """Wait until queued calls ran (tests)."""
        self._queue.join()

    def join_params(self, station_id: str) -> JoinParams:
        return self.inner.join_params(station_id)

    def load_order(self, station_id: str, order_summary: str) -> None:
        self._queue.put((self.inner.load_order, (station_id, order_summary)))

    def say(self, station_id: str, text: str) -> None:
        self._queue.put((self.inner.say, (station_id, text)))

    def stop(self, station_id: str) -> None:
        self._queue.put((self.inner.stop, (station_id,)))


def make_voice(settings: Settings) -> QueuedVoice:
    return QueuedVoice(AgoraVoice(settings) if settings.voice_mode == "agora" else MockVoice())
