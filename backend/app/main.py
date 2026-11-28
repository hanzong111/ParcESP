"""ParcESP backend. HTTP contract: docs/parc/interfaces.md#http-api-backend.

Run:  uvicorn app.main:app --host 0.0.0.0 --port 8000   (from backend/)
Docs: http://localhost:8000/docs
"""
from __future__ import annotations

from fastapi import FastAPI, HTTPException
from pydantic import BaseModel, Field

from .config import Settings
from .providers import SessionProvider, make_provider


class StartSessionRequest(BaseModel):
    device_id: str = Field(min_length=1, max_length=63)


class SessionResponse(BaseModel):
    session_id: str
    app_id: str
    channel: str
    token: str
    uid: int


def create_app(provider: SessionProvider | None = None) -> FastAPI:
    settings = Settings()
    provider = provider or make_provider(settings)
    app = FastAPI(title="ParcESP backend", version="0.1.0")

    @app.get("/health")
    def health() -> dict[str, str]:
        return {"status": "ok", "mode": settings.parc_mode}

    @app.post("/api/v1/sessions", response_model=SessionResponse, status_code=201)
    def start_session(body: StartSessionRequest) -> SessionResponse:
        info = provider.start(body.device_id)
        return SessionResponse(**info.__dict__)

    @app.delete("/api/v1/sessions/{session_id}", status_code=204)
    def stop_session(session_id: str) -> None:
        if not provider.stop(session_id):
            raise HTTPException(status_code=404, detail="unknown session")

    return app


app = create_app()
