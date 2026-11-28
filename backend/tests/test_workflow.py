"""End-to-end tests of the device-facing API in mock mode (real QR decoding, fake vision
verdicts, recorded voice). Keep in sync with docs/parc/interfaces.md."""
import io

import pytest
import segno
from fastapi.testclient import TestClient
from PIL import Image

from app.config import Settings
from app.db import Database
from app.main import create_app
from app.voice import MockVoice, QueuedVoice

S = "/api/v1/stations/st1"


def label(text: str) -> bytes:
    """A JPEG photo of a QR label, like the device camera would send."""
    png = io.BytesIO()
    segno.make(text, error="m").save(png, kind="png", scale=8, border=4)
    out = io.BytesIO()
    Image.open(io.BytesIO(png.getvalue())).convert("RGB").save(out, "JPEG", quality=90)
    return out.getvalue()


def blank() -> bytes:
    out = io.BytesIO()
    Image.new("RGB", (200, 200), "white").save(out, "JPEG")
    return out.getvalue()


@pytest.fixture
def env(tmp_path):
    def make(**overrides):
        settings = Settings(_env_file=None, data_dir=tmp_path, **overrides)
        voice = QueuedVoice(MockVoice())
        return TestClient(create_app(settings, voice=voice)), voice
    return make


def scan(client, image):
    return client.post(f"{S}/label", files={"photo": ("label.jpg", image, "image/jpeg")})


def inspect(client, n=1):
    files = [("photos", (f"p{i}.jpg", blank(), "image/jpeg")) for i in range(n)]
    return client.post(f"{S}/inspect", files=files)


def spoken(voice):
    voice.flush()
    return voice.inner.spoken.get("st1", [])


def test_happy_path_all_five_stages(env):
    client, voice = env()
    state = client.get(f"{S}/state").json()
    assert state["stage"] == "scan_label" and state["order"] is None

    # Stage 1: identify
    state = scan(client, label("ORD-1001")).json()
    assert state["stage"] == "packing"
    assert state["order"] == {"id": "ORD-1001", "status": "open"}
    assert [l["sku"] for l in state["lines"]] == ["MUG-BLU", "NB-A5"]
    assert state["packing"] == {"index": 0, "total": 2, "done": False}
    assert "Item 1 of 2: pack 2 Ceramic mug" in spoken(voice)[-1]

    # Stage 2: guided packing (screen taps)
    client.post(f"{S}/next")
    state = client.post(f"{S}/next").json()
    assert state["packing"]["done"] is True
    assert "All items packed" in spoken(voice)[-1]

    # Stage 3: inspection passes
    state = inspect(client, 2).json()
    assert state["stage"] == "final_scan"
    assert state["inspection"]["verdict"] == "pass"
    assert state["inspection"]["lines"] == [
        {"sku": "MUG-BLU", "expected": 2, "seen": 2}, {"sku": "NB-A5", "expected": 1, "seen": 1}]

    # Stage 4 + 5: label matches, parcel recorded
    state = scan(client, label("ORD-1001")).json()
    assert state["stage"] == "scan_label"
    assert state["last_result"]["order_id"] == "ORD-1001"
    assert state["last_result"]["status"] == "completed"

    report = client.get("/report").text
    assert "ORD-1001" in report and "completed" in report

    # Same order again -> duplicate
    state = scan(client, label("ORD-1001")).json()
    assert state["stage"] == "scan_label"
    assert state["alert"]["code"] == "duplicate"


@pytest.mark.parametrize("image,code", [
    (label("ORD-1003"), "cancelled"),
    (label("ORD-9999"), "unknown_order"),
    (blank(), "unreadable_label"),
])
def test_stage1_blocks(env, image, code):
    client, _ = env()
    state = scan(client, image).json()
    assert state["stage"] == "scan_label"
    assert state["alert"]["code"] == code


def test_failed_inspection_then_override(env):
    client, voice = env(mock_inspection="fail", supervisor_pin="4321")
    scan(client, label("ORD-1002"))
    state = inspect(client).json()
    assert state["stage"] == "inspection"
    assert state["inspection"]["verdict"] == "fail"
    assert state["alert"]["code"] == "inspection_failed"
    assert "missing 1 Ceramic mug" in spoken(voice)[-1]

    # retry still fails (attempt 2), wrong PIN rejected, right PIN overrides
    assert inspect(client).json()["inspection"]["attempt"] == 2
    assert client.post(f"{S}/override", json={"pin": "0000"}).json()["alert"]["code"] == "wrong_pin"
    state = client.post(f"{S}/override", json={"pin": "4321"}).json()
    assert state["stage"] == "final_scan" and state["inspection"]["overridden"] is True

    state = scan(client, label("ORD-1002")).json()
    assert state["last_result"]["overridden"] is True


def test_stage4_mismatch_blocks(env):
    client, _ = env()
    scan(client, label("ORD-1001"))
    inspect(client)
    state = scan(client, label("ORD-1002")).json()
    assert state["stage"] == "final_scan"
    assert state["alert"]["code"] == "mismatch"


def test_wrong_stage_and_voice_tools(env):
    client, voice = env()
    response = client.post(f"{S}/next")
    assert response.status_code == 409 and response.json()["code"] == "wrong_stage"
    assert "No order is loaded" in client.post("/agent-tools/st1/station_status").json()["result"]

    scan(client, label("ORD-1001"))
    voice.flush()
    before = len(spoken(voice))
    result = client.post("/agent-tools/st1/next_step").json()["result"]
    assert result.startswith("Item 2 of 2")
    # the voice tool moved the same state the screen shows ...
    assert client.get(f"{S}/state").json()["packing"]["index"] == 1
    # ... and the agent speaks the result itself: no duplicate push
    assert len(spoken(voice)) == before
    assert "Item 2 of 2" in client.post("/agent-tools/st1/repeat_step").json()["result"]
    assert "finish packing" in client.post("/agent-tools/st1/take_photo").json()["result"]
    # the agent always knows the current step
    assert "CURRENT" in voice.inner.context["st1"] and "step 2 of 5" in voice.inner.context["st1"]


def test_voice_next_requests_photos(env):
    client, voice = env()
    assert client.get(f"{S}/state").json()["capture"] is None
    assert "label photo" in client.post("/agent-tools/st1/next_step").json()["result"]
    capture = client.get(f"{S}/state").json()["capture"]
    assert capture["kind"] == "label"
    scan(client, label("ORD-1001"))                      # the device serves the request
    assert client.get(f"{S}/state").json()["capture"] is None

    client.post("/agent-tools/st1/next_step")
    client.post("/agent-tools/st1/next_step")           # all packed
    assert "open box" in client.post("/agent-tools/st1/next_step").json()["result"]
    second = client.get(f"{S}/state").json()["capture"]
    assert second["kind"] == "parcel" and second["seq"] > capture["seq"]
    state = inspect(client).json()
    assert state["stage"] == "final_scan" and state["capture"] is None
    assert "Checking the box now." in spoken(voice)
    assert client.post("/agent-tools/st1/next_step").json()["result"].startswith("Taking the label")
    assert client.get(f"{S}/state").json()["capture"]["kind"] == "label"


def test_abort_and_voice_join_params(env):
    client, _ = env()
    scan(client, label("ORD-1001"))
    assert client.post(f"{S}/abort").json()["stage"] == "scan_label"
    join = client.get(f"{S}/voice").json()
    assert set(join) == {"app_id", "channel", "token", "uid"} and join["channel"] == "parc-st1"
    # aborted parcels are not duplicates
    assert scan(client, label("ORD-1001")).json()["stage"] == "packing"


def test_product_image_and_label_helpers(env):
    client, _ = env()
    assert client.get("/api/v1/products/MUG-BLU/image").status_code == 404
    client.put("/api/v1/admin/products/MUG-BLU/image",
               files={"photo": ("mug.jpg", blank(), "image/jpeg")})
    image = client.get("/api/v1/products/MUG-BLU/image?size=120")
    assert image.headers["content-type"] == "image/jpeg"
    assert Image.open(io.BytesIO(image.content)).size == (120, 120)

    scan(client, label("ORD-1001"))
    assert client.get(f"{S}/state").json()["lines"][0]["image_url"] == "/api/v1/products/MUG-BLU/image"
    assert client.get("/api/v1/orders/ORD-1001/label.png").headers["content-type"] == "image/png"


def test_station_id_validated(env):
    client, _ = env()
    assert client.get("/api/v1/stations/..%2Fetc/state").status_code in (404, 422)


# ---------------- web station API (camelCase) ----------------
W = "/api/v1/web"


def test_web_state_actions_history_dashboard(env):
    client, _ = env()
    assert client.post(f"{W}/stations/st1/packer", json={"name": "Alex"}).json()["packer"] == "Alex"

    # device scans; the web sees the same state, camelCase
    scan(client, label("ORD-1001"))
    state = client.get(f"{W}/stations/st1/state").json()
    assert state["stage"] == "packing" and state["stationId"] == "st1"
    assert state["lines"][0]["imageUrl"] is None and state["packing"]["total"] == 2

    # web buttons drive the same workflow
    assert client.post(f"{W}/stations/st1/next").json()["packing"]["index"] == 1
    inspect(client)
    done = scan(client, label("ORD-1001")).json()
    assert done["last_result"]["order_id"] == "ORD-1001"
    web = client.get(f"{W}/stations/st1/state").json()
    assert web["lastResult"]["orderId"] == "ORD-1001" and web["lastResult"]["at"].endswith("Z")

    scan(client, label("ORD-1003"))          # cancelled -> exception recorded

    history = client.get(f"{W}/history").json()
    assert len(history) == 1
    record = history[0]
    assert record["orderId"] == "ORD-1001" and record["packer"] == "Alex"
    assert record["status"] == "completed" and record["firstPass"] is True
    assert record["durationSeconds"] >= 0 and record["photos"][0]["url"].startswith("/photos/")
    assert client.get(f"{W}/history", params={"search": "nobody"}).json() == []
    assert client.get(f"{W}/history", params={"from": "2999-01-01T00:00:00Z"}).json() == []

    dash = client.get(f"{W}/dashboard").json()
    assert dash["totals"]["completed"] == 1 and dash["firstPassRate"] == 1.0
    assert dash["perPacker"][0]["packer"] == "Alex"
    assert dash["exceptions"] == {"cancelled": 1}
    assert dash["recentExceptions"][0]["orderId"] == "ORD-1003"

    assert client.get(f"{W}/orders/ord-1002").json()["lines"][1]["qty"] == 3
    assert len(client.get(f"{W}/products").json()) == 4


def test_web_events_push_state(env):
    client, _ = env()
    with client.websocket_connect(f"{W}/stations/st1/events") as ws:
        first = ws.receive_json()
        assert first["type"] == "state" and first["state"]["stage"] == "scan_label"
        scan(client, label("ORD-1001"))
        pushed = ws.receive_json()
        assert pushed["state"]["stage"] == "packing"
        assert pushed["state"]["order"]["id"] == "ORD-1001"


def test_create_order_then_pack_it(env):
    client, _ = env()
    body = {"id": "ord-2000", "lines": [{"sku": "MUG-RED", "qty": 1}, {"sku": "NB-A5", "qty": 2}]}
    created = client.post("/api/v1/admin/orders", json=body)
    assert created.status_code == 201 and created.json()["id"] == "ORD-2000"
    assert client.post("/api/v1/admin/orders", json=body).status_code == 409          # duplicate
    assert client.post("/api/v1/admin/orders", json={"id": "ORDR-2000", "lines": body["lines"]}).status_code == 422
    assert client.post("/api/v1/admin/orders",
                       json={"id": "ORD-2001", "lines": [{"sku": "NOPE", "qty": 1}]}).status_code == 409
    state = scan(client, label("ORD-2000")).json()
    assert state["order"]["id"] == "ORD-2000" and state["packing"]["total"] == 2
    page = client.get("/dashboard?station=st1").text
    assert 'const STATION = "st1"' in page and "/api/v1/web/stations/" in page


def test_restart_keeps_worker_and_parcel(tmp_path):
    def start():
        settings = Settings(_env_file=None, data_dir=tmp_path, mock_inspection="fail")
        return TestClient(create_app(settings, voice=QueuedVoice(MockVoice())))

    client = start()
    client.post(f"{S}/packer", json={"name": "Hanz"})
    scan(client, label("ORD-1001"))
    client.post(f"{S}/next")
    inspect(client)                                   # fails (mock) -> stage inspection

    client = start()                                  # backend restarted
    state = client.get(f"{S}/state").json()
    assert state["packer"] == "Hanz"
    assert state["stage"] == "inspection" and state["order"]["id"] == "ORD-1001"
    assert state["packing"]["index"] == 1
    assert state["inspection"]["verdict"] == "fail" and state["inspection"]["attempt"] == 1

    # changing the worker re-assigns the open parcel
    client.post(f"{S}/packer", json={"name": "Aina"})
    assert client.get("/api/v1/web/history").json()[0]["packer"] == "Aina"
    # override still works on the restored inspection
    assert client.post(f"{S}/override", json={"pin": "0000"}).json()["stage"] == "final_scan"


def test_restart_closes_older_open_parcels(tmp_path):
    settings = Settings(_env_file=None, data_dir=tmp_path)
    db = Database(settings.data_dir)
    db.load_seed(settings.seed_file)
    old = db.start_session("st1", "ORD-1001", "packing", "x")
    new = db.start_session("st1", "ORD-1002", "packing", "x")
    client = TestClient(create_app(settings, voice=QueuedVoice(MockVoice())))
    assert client.get(f"{S}/state").json()["order"]["id"] == "ORD-1002"
    statuses = {r["sessionId"]: r["status"] for r in client.get("/api/v1/web/history").json()}
    assert statuses == {old: "aborted", new: "in_progress"}


def test_demo_reset(env):
    client, _ = env()
    scan(client, label("ORD-1001"))                       # something in progress before
    result = client.post("/api/v1/admin/demo-reset").json()
    assert result["demo_order"] == "ORD-2000" and result["packer"] == "Hanz"

    for station in ("st1", "sim1"):
        state = client.get(f"/api/v1/stations/{station}/state").json()
        assert state["packer"] == "Hanz" and state["stage"] == "scan_label" and state["order"] is None

    history = client.get("/api/v1/web/history").json()
    assert {r["packer"] for r in history} == {"Aina", "Ben", "Chen"}     # Hanz has nothing yet
    assert all(r["status"] in ("completed", "aborted") for r in history)
    assert any(r["overridden"] for r in history)
    dash = client.get("/api/v1/web/dashboard").json()
    assert dash["totals"]["completed"] == 9 and dash["totals"]["aborted"] == 1
    assert dash["totals"]["inProgress"] == 0
    assert set(dash["exceptions"]) >= {"cancelled", "duplicate", "unknown_order", "mismatch",
                                       "inspection_failed"}
    times = sorted(r["startedAt"] for r in history)
    assert times[0] < times[-1]                             # spread over the day

    open_orders = [o["id"] for o in client.get("/api/v1/web/orders").json() if o["status"] == "open"]
    assert max(open_orders) == "ORD-2000"                   # the sim's "valid label" picks it
    state = scan_at(client, "sim1", label("ORD-2000")).json()
    assert state["order"]["id"] == "ORD-2000" and state["packer"] == "Hanz"
    assert client.get("/api/v1/web/history").json()[0]["packer"] == "Hanz"


def scan_at(client, station, image):
    return client.post(f"/api/v1/stations/{station}/label",
                       files={"photo": ("label.jpg", image, "image/jpeg")})


def test_every_accepted_tap_changes_version(env):
    client, _ = env()
    scan(client, label("ORD-1004"))                       # one line
    v = client.get(f"{S}/state").json()["version"]
    v_repeat = client.post(f"{S}/repeat").json()["version"]
    v_next = client.post(f"{S}/next").json()["version"]   # last item -> done
    v_noop = client.post(f"{S}/next").json()["version"]   # already done, still acknowledged
    assert v < v_repeat < v_next < v_noop
    open_orders = [o["id"] for o in client.get("/api/v1/web/orders").json() if o["status"] == "open"]
    assert "ORD-1004" in open_orders


def test_demo_label_rolls_over_to_new_orders(env):
    client, _ = env()
    client.post("/api/v1/admin/demo-reset")
    open_orders = [o["id"] for o in client.get("/api/v1/web/orders").json() if o["status"] == "open"]
    assert open_orders == ["ORD-2000"]                     # nothing else to pick by accident

    def run_demo(expected):
        state = scan_at(client, "sim1", label("ORD-2000")).json()
        assert state["order"]["id"] == expected and state["packer"] == "Hanz"
        for _ in state["lines"]:
            client.post("/api/v1/stations/sim1/next")
        client.post("/api/v1/stations/sim1/inspect", files=[("photos", ("p.jpg", blank(), "image/jpeg"))])
        done = scan_at(client, "sim1", label("ORD-2000")).json()   # same label at stage 4
        assert done["last_result"]["order_id"] == expected

    run_demo("ORD-2000")
    run_demo("ORD-2001")
    run_demo("ORD-2002")
    hanz = [r["orderId"] for r in client.get("/api/v1/web/history").json() if r["packer"] == "Hanz"]
    assert hanz == ["ORD-2002", "ORD-2001", "ORD-2000"]

    # a real (non-demo) order still has to match its own label
    client.post("/api/v1/admin/orders", json={"id": "ORD-3000", "lines": [{"sku": "NB-A5", "qty": 1}]})
    scan_at(client, "sim1", label("ORD-3000"))
    client.post("/api/v1/stations/sim1/next")
    client.post("/api/v1/stations/sim1/inspect", files=[("photos", ("p.jpg", blank(), "image/jpeg"))])
    assert scan_at(client, "sim1", label("ORD-2000")).json()["alert"]["code"] == "mismatch"
