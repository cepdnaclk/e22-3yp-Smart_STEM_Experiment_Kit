"""FastAPI app for the STEM kit: routes and WebSocket.

Run from the stem_kit folder:
    python -m uvicorn app.main:app --host 0.0.0.0 --port 8000
"""

import csv
import io
import time
from contextlib import asynccontextmanager
from pathlib import Path
from typing import Optional

from fastapi import Depends, FastAPI, Header, HTTPException, Query, WebSocket, WebSocketDisconnect
from fastapi.responses import FileResponse, Response
from fastapi.staticfiles import StaticFiles
from pydantic import BaseModel, Field

from app import ai, db, kit

STATIC_DIR = Path(__file__).resolve().parent.parent / "static"
STATIC_DIR.mkdir(exist_ok=True)


# ------------------------------------------------------------------ models
# These shapes match the API the ESP32-S3 will use.


class ReadingIn(BaseModel):
    kit_id: str = Field(min_length=1, max_length=32)
    group: str = Field(default="", max_length=32)
    experiment: str = Field(min_length=1, max_length=32)
    sensor: str = Field(min_length=1, max_length=32)
    value: float
    unit: str = Field(default="", max_length=16)
    ts: Optional[float] = None  # seconds since 1970. If missing, the laptop time is used.


class RunIn(BaseModel):
    kit_id: str = Field(min_length=1, max_length=32)
    experiment: str = Field(min_length=1, max_length=32)
    started_at: Optional[float] = None
    ended_at: Optional[float] = None
    notes: str = Field(default="", max_length=20000)


class BatchReading(BaseModel):
    sensor: str = Field(min_length=1, max_length=32)
    value: float
    unit: str = Field(default="", max_length=16)
    t_ms: int  # milliseconds since the kit started


class BatchIn(BaseModel):
    kit_id: str = Field(min_length=1, max_length=32)
    group: str = Field(default="", max_length=32)
    experiment: str = Field(min_length=1, max_length=32)
    readings: list[BatchReading] = Field(max_length=500)


class HelloIn(BaseModel):
    group: str = Field(default="", max_length=32)
    fw: str = Field(default="", max_length=32)
    sensors: list[str] = []


class HeartbeatIn(BaseModel):
    sensors: dict[str, str] = {}   # sensor id -> "ok" | "missing" | "error"
    battery: Optional[float] = None


class CommandIn(BaseModel):
    cmd: str
    args: dict = {}


class SessionStartIn(BaseModel):
    name: str = Field(default="", max_length=80)


class KitIn(BaseModel):
    kit_id: str = Field(min_length=1, max_length=32)
    group: str = Field(min_length=1, max_length=32)


# --------------------------------------------------------------- WebSocket


class Hub:
    """Keeps the open browser connections and sends messages to all of them."""

    def __init__(self) -> None:
        self.clients: set[WebSocket] = set()

    async def connect(self, ws: WebSocket) -> None:
        await ws.accept()
        self.clients.add(ws)

    def disconnect(self, ws: WebSocket) -> None:
        self.clients.discard(ws)

    async def send_all(self, message: dict) -> None:
        dead = []
        for ws in list(self.clients):
            try:
                await ws.send_json(message)
            except Exception:
                dead.append(ws)
        for ws in dead:
            self.disconnect(ws)


hub = Hub()


async def publish_alert(alert: dict) -> None:
    """Called by the AI when it has saved a new alert."""
    await hub.send_all({"type": "alert", "data": alert})


# The local AI. It checks every new reading and creates alerts.
engine = ai.Engine(publish_alert)


# ---------------------------------------------------------------- security
# If STEM_KIT_TOKEN or STEM_TEACHER_KEY is empty, that check is off (demo only).


def kit_auth(x_kit_token: Optional[str] = Header(default=None)) -> None:
    if not kit.check_token(x_kit_token):
        raise HTTPException(status_code=401, detail="Bad kit token")


def teacher_auth(x_teacher_key: Optional[str] = Header(default=None)) -> None:
    if not kit.check_teacher(x_teacher_key):
        raise HTTPException(status_code=401, detail="Teacher key needed")


# --------------------------------------------------------------------- app


@asynccontextmanager
async def lifespan(app: FastAPI):
    db.init_db()
    kit.init()
    engine.start()
    yield
    await engine.stop()


app = FastAPI(title="Smart STEM Experiment Kit", lifespan=lifespan)


@app.get("/", include_in_schema=False)
async def home():
    page = STATIC_DIR / "index.html"
    if page.exists():
        return FileResponse(page)
    return {"message": "The backend is running. The web pages are in the static folder. Try /api/kits"}


# ---------------------------------------------------------------- readings


async def accept(data: dict, ts: float) -> dict:
    """Check one reading. Good ones are saved. Bad ones are stored as flagged."""
    reason = kit.validate(data, ts)
    if reason:
        kit.save_bad(data, ts, reason)
        return {"ok": False, "flag": reason}
    data["ts"] = ts
    saved = db.insert_reading(data)
    await hub.send_all({"type": "reading", "data": saved})
    engine.observe(saved)  # Never raises. The reading is already saved.
    return {"ok": True, "id": saved["id"]}


@app.post("/api/readings", dependencies=[Depends(kit_auth)])
async def post_reading(reading: ReadingIn):
    if not kit.kit_allowed(reading.kit_id):
        raise HTTPException(status_code=403, detail="Kit has not said hello yet")
    data = reading.model_dump()
    return await accept(data, data["ts"] or time.time())


@app.post("/api/readings/batch", dependencies=[Depends(kit_auth)])
async def post_batch(batch: BatchIn):
    """Readings with t_ms (time since the kit started). The laptop clock sets the real time."""
    if not kit.kit_allowed(batch.kit_id):
        raise HTTPException(status_code=403, detail="Kit has not said hello yet")
    if not batch.readings:
        return {"saved": 0, "flagged": 0}
    newest = max(r.t_ms for r in batch.readings)
    arrival = time.time()
    saved = flagged = 0
    for r in sorted(batch.readings, key=lambda x: x.t_ms):
        ts = arrival - (newest - r.t_ms) / 1000.0
        data = {"kit_id": batch.kit_id, "group": batch.group, "experiment": batch.experiment,
                "sensor": r.sensor, "value": r.value, "unit": r.unit}
        result = await accept(data, ts)
        saved += 1 if result["ok"] else 0
        flagged += 0 if result["ok"] else 1
    return {"saved": saved, "flagged": flagged}


@app.get("/api/readings")
async def get_readings(kit_id: Optional[str] = None, limit: int = Query(200, ge=1, le=5000)):
    return db.get_readings(kit_id, limit)


# -------------------------------------------------------------------- kits


@app.get("/api/kits")
async def get_kits():
    return db.get_kits()


@app.post("/api/kits", dependencies=[Depends(teacher_auth)])
async def add_kit(kit: KitIn):
    # Needed for "Add group" in the teacher view.
    return db.add_kit(kit.kit_id, kit.group)


@app.get("/api/config")
async def get_config():
    return {"mode": kit.MODE, "kit_token_required": bool(kit.KIT_TOKEN),
            "teacher_key_required": bool(kit.TEACHER_KEY), "max_hz": kit.MAX_HZ}


@app.post("/api/kits/{kit_id}/hello", dependencies=[Depends(kit_auth)])
async def kit_hello(kit_id: str, body: HelloIn):
    kit.hello(kit_id, body.group, body.fw, body.sensors)
    return {"ok": True}


@app.post("/api/kits/{kit_id}/heartbeat", dependencies=[Depends(kit_auth)])
async def kit_heartbeat(kit_id: str, body: HeartbeatIn):
    kit.heartbeat(kit_id, body.sensors, body.battery)
    return {"ok": True, "commands": len(kit.command_queue.get(kit_id, []))}


@app.get("/api/kits/{kit_id}/commands", dependencies=[Depends(kit_auth)])
async def kit_commands(kit_id: str):
    """The kit asks for waiting commands about once a second."""
    return kit.take_commands(kit_id)


@app.post("/api/kits/{kit_id}/commands")
async def send_command(kit_id: str, body: CommandIn):
    if body.cmd not in kit.COMMANDS:
        raise HTTPException(status_code=400, detail="Unknown command")
    kit.queue_command(kit_id, body.cmd, body.args)
    return {"ok": True}


@app.get("/api/kit-status")
async def all_kit_status():
    """Sensor check for every kit that has said hello (teacher panel)."""
    return {k: {"fw": i.get("fw", ""), "battery": i.get("battery"), "sensors": kit.sensor_messages(k)}
            for k, i in kit.kit_info.items()}


@app.get("/api/kits/{kit_id}/sensors")
async def kit_sensors(kit_id: str):
    """Sensor check: green or red per sensor, in plain words."""
    return kit.sensor_messages(kit_id)


@app.get("/api/bad-readings")
async def bad_readings(limit: int = Query(100, ge=1, le=1000)):
    with db.connect() as conn:
        rows = conn.execute("SELECT * FROM bad_readings ORDER BY id DESC LIMIT ?", (limit,)).fetchall()
    return [dict(r) for r in rows]


# -------------------------------------------------------------------- runs


@app.post("/api/runs")
async def post_run(run: RunIn):
    return db.create_run(run.model_dump())


@app.get("/api/runs")
async def get_runs(group: Optional[str] = None):
    return db.get_runs(group)


# ------------------------------------------------------------------ alerts


@app.get("/api/alerts")
async def get_alerts(resolved: Optional[bool] = None):
    return db.get_alerts(resolved)


@app.post("/api/alerts/{alert_id}/resolve", dependencies=[Depends(teacher_auth)])
async def resolve_alert(alert_id: int):
    alert = db.resolve_alert(alert_id)
    if alert is None:
        raise HTTPException(status_code=404, detail="Alert not found")
    return alert


# --------------------------------------------------------------- sessions


@app.post("/api/sessions/start", dependencies=[Depends(teacher_auth)])
async def start_session(body: SessionStartIn):
    return db.start_session(body.name)


@app.post("/api/sessions/end", dependencies=[Depends(teacher_auth)])
async def end_session():
    session = db.end_session()
    if session is None:
        raise HTTPException(status_code=400, detail="No session is running")
    return session


@app.get("/api/sessions")
async def get_sessions():
    # Needed so the teacher view can pick a session to export.
    return db.get_sessions()


# ------------------------------------------------------------------ export


@app.get("/api/export.csv")
async def export_csv(session_id: Optional[int] = None):
    rows = db.export_rows(session_id)
    out = io.StringIO()
    writer = csv.writer(out)
    writer.writerow(["ts", "time", "kit_id", "group", "experiment", "sensor", "value", "unit", "session_id"])
    for r in rows:
        writer.writerow(
            [
                r["ts"],
                time.strftime("%Y-%m-%d %H:%M:%S", time.localtime(r["ts"])),
                r["kit_id"],
                r["group"],
                r["experiment"],
                r["sensor"],
                r["value"],
                r["unit"],
                r["session_id"] if r["session_id"] is not None else "",
            ]
        )
    name = f"stem_kit_session_{session_id}.csv" if session_id is not None else "stem_kit_all.csv"
    return Response(
        content=out.getvalue(),
        media_type="text/csv",
        headers={"Content-Disposition": f'attachment; filename="{name}"'},
    )


# --------------------------------------------------------------- WebSocket


@app.websocket("/ws")
async def websocket_endpoint(ws: WebSocket):
    """Pushes every new reading and every new alert to the browser.

    Messages look like {"type": "reading", "data": {...}}
    and {"type": "alert", "data": {...}}.
    """
    await hub.connect(ws)
    try:
        while True:
            await ws.receive_text()  # Browsers send nothing. This keeps the socket open.
    except WebSocketDisconnect:
        pass
    finally:
        hub.disconnect(ws)


# Web pages. Mounted last so it never hides an API route.
app.mount("/static", StaticFiles(directory=STATIC_DIR), name="static")
