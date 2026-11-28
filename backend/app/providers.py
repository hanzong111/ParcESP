"""Session providers: how a device session is turned into an Agora channel + AI agent.

MockProvider   - no network, deterministic values; matches the device stub (app_backend.c).
AgoraProvider  - TODO(backend): real token generation + Agora Conversational AI agent.
"""
from __future__ import annotations

import itertools
from dataclasses import dataclass
from typing import Protocol

from .config import Settings

DEVICE_UID = 1001  # RTC uid used by the device; the agent gets its own uid.


@dataclass(frozen=True)
class SessionInfo:
    session_id: str
    app_id: str
    channel: str
    token: str
    uid: int


class SessionProvider(Protocol):
    def start(self, device_id: str) -> SessionInfo: ...
    def stop(self, session_id: str) -> bool: ...


class MockProvider:
    def __init__(self) -> None:
        self._counter = itertools.count(1)
        self._active: set[str] = set()

    def start(self, device_id: str) -> SessionInfo:
        n = next(self._counter)
        info = SessionInfo(
            session_id=f"mock-{n}",
            app_id="mock-app-id",
            channel=f"mock-channel-{n}",
            token="mock-token",
            uid=DEVICE_UID,
        )
        self._active.add(info.session_id)
        return info

    def stop(self, session_id: str) -> bool:
        if session_id not in self._active:
            return False
        self._active.remove(session_id)
        return True


class AgoraProvider:
    """TODO(backend): implement with the Agora docs (see docs/parc/backend.md):
    1. Build an RTC token for (channel, DEVICE_UID) from app ID + app certificate.
    2. Start a Conversational AI agent in that channel (REST, customer ID/secret auth),
       configured with the LLM/TTS/ASR settings; remember agent_id per session.
    3. stop(): tell Agora the agent should leave; forget the session.
    """

    def __init__(self, settings: Settings) -> None:
        missing = [name for name in ("agora_app_id", "agora_app_certificate")
                   if not getattr(settings, name)]
        if missing:
            raise RuntimeError(f"PARC_MODE=agora requires: {', '.join(missing)}")
        self._settings = settings

    def start(self, device_id: str) -> SessionInfo:
        raise NotImplementedError("AgoraProvider.start is not implemented yet")

    def stop(self, session_id: str) -> bool:
        raise NotImplementedError("AgoraProvider.stop is not implemented yet")


def make_provider(settings: Settings) -> SessionProvider:
    if settings.parc_mode == "agora":
        return AgoraProvider(settings)
    return MockProvider()
