"""Contract tests for the device-facing API (mock mode). Keep in sync with interfaces.md."""
from fastapi.testclient import TestClient

from app.main import create_app
from app.providers import MockProvider


def client() -> TestClient:
    return TestClient(create_app(MockProvider()))


def test_health():
    response = client().get("/health")
    assert response.status_code == 200
    assert response.json()["status"] == "ok"


def test_start_and_stop_session():
    c = client()
    response = c.post("/api/v1/sessions", json={"device_id": "parc-dev-1"})
    assert response.status_code == 201
    body = response.json()
    assert set(body) == {"session_id", "app_id", "channel", "token", "uid"}
    # Field limits must fit the device structs in app_agora.h / app_backend.h.
    assert len(body["session_id"]) < 64
    assert len(body["app_id"]) < 64
    assert len(body["channel"]) < 64
    assert len(body["token"]) < 512
    assert 0 < body["uid"] < 2**32

    assert c.delete(f"/api/v1/sessions/{body['session_id']}").status_code == 204
    assert c.delete(f"/api/v1/sessions/{body['session_id']}").status_code == 404


def test_rejects_missing_device_id():
    assert client().post("/api/v1/sessions", json={}).status_code == 422
