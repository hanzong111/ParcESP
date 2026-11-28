"""OpenAI vision wiring, tested against a fake OpenAI server (httpx.MockTransport):
the real SDK builds and sends the request, we check it and answer like the API would."""
import io
import json

import httpx
import pytest
from fastapi.testclient import TestClient
from PIL import Image

from app.config import Settings
from app.db import Database
from app.main import create_app
from app.vision import OpenAIVision
from app.voice import MockVoice, QueuedVoice

from .test_workflow import blank, label

S = "/api/v1/stations/st1"


class FakeOpenAI:
    """Records chat.completions requests and replies with queued JSON answers."""

    def __init__(self) -> None:
        self.requests: list[dict] = []
        self.answers: list[dict | int] = []

    def handler(self, request: httpx.Request) -> httpx.Response:
        assert request.url.path.endswith("/chat/completions")
        assert request.headers["authorization"] == "Bearer sk-test"
        body = json.loads(request.content)
        self.requests.append(body)
        answer = self.answers.pop(0)
        if isinstance(answer, int):
            return httpx.Response(answer, json={"error": {"message": "boom", "type": "server_error"}})
        return httpx.Response(200, json={
            "id": "chatcmpl-test", "object": "chat.completion", "created": 0,
            "model": body["model"],
            "choices": [{"index": 0, "finish_reason": "stop",
                         "message": {"role": "assistant", "content": json.dumps(answer)}}],
        })

    def vision(self, settings: Settings) -> OpenAIVision:
        return OpenAIVision(settings, http_client=httpx.Client(transport=httpx.MockTransport(self.handler)))


@pytest.fixture
def fake():
    return FakeOpenAI()


def settings(tmp_path, **overrides) -> Settings:
    return Settings(_env_file=None, data_dir=tmp_path, vision_mode="openai",
                    openai_api_key="sk-test", vision_model="gpt-luna", **overrides)


def images_in(request: dict) -> list[dict]:
    return [part for part in request["messages"][0]["content"] if part["type"] == "image_url"]


def test_inspection_request_and_verdict(tmp_path, fake):
    s = settings(tmp_path)
    db = Database(s.data_dir)
    db.load_seed(s.seed_file)
    order = db.order("ORD-1001")          # 2x MUG-BLU, 1x NB-A5
    vision = fake.vision(s)

    fake.answers.append({"lines": [{"sku": "MUG-BLU", "seen": 2}, {"sku": "NB-A5", "seen": 1}],
                         "unexpected": [], "confidence": 0.93, "notes": "all visible"})
    result = vision.inspect([blank(), blank()], order)
    assert result.verdict == "pass" and result.confidence == pytest.approx(0.93)

    request = fake.requests[-1]
    assert request["model"] == "gpt-luna"
    assert request["response_format"]["type"] == "json_schema"
    assert request["response_format"]["json_schema"]["name"] == "inspection"
    assert request["response_format"]["json_schema"]["strict"] is True
    prompt = request["messages"][0]["content"][0]["text"]
    assert "sku MUG-BLU: Ceramic mug (Blue, 350 ml) x2" in prompt
    photos = images_in(request)
    assert len(photos) == 2                       # no reference images uploaded yet
    assert photos[0]["image_url"]["url"].startswith("data:image/jpeg;base64,")
    assert photos[0]["image_url"]["detail"] == "high"

    # Our rule decides, not the model: a wrong count fails even with high confidence...
    fake.answers.append({"lines": [{"sku": "MUG-BLU", "seen": 1}, {"sku": "NB-A5", "seen": 1}],
                         "unexpected": [], "confidence": 0.99, "notes": ""})
    assert vision.inspect([blank()], order).verdict == "fail"
    # ...and right counts fail when the model is unsure.
    fake.answers.append({"lines": [{"sku": "MUG-BLU", "seen": 2}, {"sku": "NB-A5", "seen": 1}],
                         "unexpected": [], "confidence": 0.3, "notes": "blurry"})
    assert vision.inspect([blank()], order).verdict == "fail"
    # Extra items fail.
    fake.answers.append({"lines": [{"sku": "MUG-BLU", "seen": 2}, {"sku": "NB-A5", "seen": 1}],
                         "unexpected": ["red cup"], "confidence": 0.9, "notes": ""})
    result = vision.inspect([blank()], order)
    assert result.verdict == "fail" and result.unexpected == ["red cup"]


def test_reference_images_are_sent(tmp_path, fake):
    s = settings(tmp_path)
    db = Database(s.data_dir)
    db.load_seed(s.seed_file)
    (s.data_dir / "products" / "MUG-BLU.jpg").write_bytes(blank())
    db.set_product_image("MUG-BLU", "products/MUG-BLU.jpg")
    fake.answers.append({"lines": [], "unexpected": [], "confidence": 0.9, "notes": ""})
    fake.vision(s).inspect([blank()], db.order("ORD-1001"))
    content = fake.requests[-1]["messages"][0]["content"]
    texts = [p["text"] for p in content if p["type"] == "text"]
    assert "Reference for sku MUG-BLU:" in texts
    assert len(images_in(fake.requests[-1])) == 2   # 1 reference + 1 parcel photo


def test_label_uses_qr_first_then_model(tmp_path, fake):
    vision = fake.vision(settings(tmp_path))
    assert vision.read_label(label("ORD-1002")) == "ORD-1002"
    assert fake.requests == []                       # QR decoded locally, no API call

    fake.answers.append({"order_id": "ord-1004"})    # model reads printed text
    assert vision.read_label(blank()) == "ORD-1004"
    assert fake.requests[-1]["response_format"]["json_schema"]["name"] == "label"

    fake.answers.append({"order_id": None})
    assert vision.read_label(blank()) is None
    fake.answers.append({"order_id": "HELLO"})       # not an order ID -> rejected
    assert vision.read_label(blank()) is None


def test_full_flow_through_openai_vision(tmp_path, fake):
    s = settings(tmp_path)
    client = TestClient(create_app(s, vision=fake.vision(s), voice=QueuedVoice(MockVoice())))
    files = lambda img: {"photo": ("l.jpg", img, "image/jpeg")}

    assert client.post(f"{S}/label", files=files(label("ORD-1004"))).json()["stage"] == "packing"
    fake.answers.append({"lines": [{"sku": "MUG-BLU", "seen": 0}], "unexpected": ["notebook"],
                         "confidence": 0.9, "notes": ""})
    state = client.post(f"{S}/inspect", files=[("photos", ("p.jpg", blank(), "image/jpeg"))]).json()
    assert state["stage"] == "inspection" and state["alert"]["code"] == "inspection_failed"
    assert "missing 1 Ceramic mug" in state["alert"]["message"]

    fake.answers.append({"lines": [{"sku": "MUG-BLU", "seen": 1}], "unexpected": [],
                         "confidence": 0.9, "notes": ""})
    state = client.post(f"{S}/inspect", files=[("photos", ("p.jpg", blank(), "image/jpeg"))]).json()
    assert state["stage"] == "final_scan" and state["inspection"]["attempt"] == 2

    assert client.post(f"{S}/label", files=files(label("ORD-1004"))).json()["last_result"]["order_id"] == "ORD-1004"


def test_api_error_becomes_vision_error_alert(tmp_path, fake):
    s = settings(tmp_path)
    client = TestClient(create_app(s, vision=fake.vision(s), voice=QueuedVoice(MockVoice())))
    client.post(f"{S}/label", files={"photo": ("l.jpg", label("ORD-1001"), "image/jpeg")})
    fake.answers += [500, 500]                       # first try + one retry
    state = client.post(f"{S}/inspect", files=[("photos", ("p.jpg", blank(), "image/jpeg"))]).json()
    assert state["alert"]["code"] == "vision_error"
    assert state["stage"] == "inspection" and state["busy"] is False


def test_missing_key_is_a_clear_error(tmp_path):
    with pytest.raises(RuntimeError, match="OPENAI_API_KEY"):
        OpenAIVision(Settings(_env_file=None, data_dir=tmp_path, vision_mode="openai"))
