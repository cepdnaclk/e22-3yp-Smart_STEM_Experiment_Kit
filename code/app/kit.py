"""Real-kit support: settings, validation, kit registry, heartbeat and commands.

Everything here sits next to the old code. The old routes and the fake kit still work.
"""

import json
import os
import time
from typing import Optional

from app import ai, db

# ------------------------------------------------------------------ settings
# All settings come from environment variables. See .env.example.

MODE = os.environ.get("STEM_MODE", "fake").lower()      # "fake" or "real"
KIT_TOKEN = os.environ.get("STEM_KIT_TOKEN", "")        # empty = no check (demo only)
TEACHER_KEY = os.environ.get("STEM_TEACHER_KEY", "")    # empty = no check (demo only)

# ------------------------------------------------------------ sensor limits
# Highest sample rate each sensor can give (readings per second).
MAX_HZ = {"DHT22": 0.5, "BH1750": 10, "HC-SR04": 20, "MPU6050": 100, "HX711": 80, "INA219": 50}

# Allowed units per sensor. Ranges come from ai.NORMAL_RANGE where they exist.
EXTRA_RANGE = {
    ("MPU6050", "deg/s"): (-2000.0, 2000.0),
    ("HX711", "g"): (-200.0, 5000.0),
    ("INA219", "W"): (0.0, 100.0),
}
RANGES = {**ai.NORMAL_RANGE, **EXTRA_RANGE}
UNITS = {}
for (_s, _u) in RANGES:
    UNITS.setdefault(_s, set()).add(_u)

COMMANDS = {"start", "stop", "tare", "calibrate", "set_rate", "ping"}

# --------------------------------------------------------------------- state
# Kept in memory. It is rebuilt when kits say hello again after a restart.
kit_info: dict[str, dict] = {}       # kit_id -> {fw, sensors, status, battery, seen}
command_queue: dict[str, list] = {}  # kit_id -> [{cmd, args}]
_last_ts: dict[tuple, float] = {}    # (kit_id, sensor) -> last accepted time


def init() -> None:
    with db.connect() as conn:
        conn.execute(
            """CREATE TABLE IF NOT EXISTS bad_readings (
                id INTEGER PRIMARY KEY AUTOINCREMENT,
                kit_id TEXT, sensor TEXT, value REAL, unit TEXT,
                ts REAL, reason TEXT)"""
        )


def check_token(token: Optional[str]) -> bool:
    return not KIT_TOKEN or token == KIT_TOKEN


def check_teacher(key: Optional[str]) -> bool:
    return not TEACHER_KEY or key == TEACHER_KEY


def validate(r: dict, ts: float) -> Optional[str]:
    """Return a short reason if the reading is bad, otherwise None."""
    sensor, unit, value = r["sensor"], r.get("unit", ""), r["value"]
    if sensor not in MAX_HZ:
        return "unknown_sensor"
    if unit not in UNITS.get(sensor, ()):
        return "bad_unit"
    if value != value or value in (float("inf"), float("-inf")):
        return "not_a_number"
    low, high = RANGES[(sensor, unit)]
    if not (low <= value <= high):
        return "out_of_range"
    now = time.time()
    if ts > now + 5 or ts < now - 86400:
        return "bad_time"
    # Too fast for this sensor: clamp by dropping the extra readings.
    last = _last_ts.get((r["kit_id"], sensor))
    if last is not None and 0 <= ts - last < 0.8 / MAX_HZ[sensor]:
        return "too_fast"
    _last_ts[(r["kit_id"], sensor)] = ts
    return None


def save_bad(r: dict, ts: float, reason: str) -> None:
    with db.connect() as conn:
        conn.execute(
            "INSERT INTO bad_readings (kit_id, sensor, value, unit, ts, reason) VALUES (?,?,?,?,?,?)",
            (r["kit_id"], r["sensor"], r["value"] if r["value"] == r["value"] else None,
             r.get("unit", ""), ts, reason),
        )


def kit_allowed(kit_id: str) -> bool:
    """In real mode a kit must say hello first. In fake mode any kit is fine."""
    return MODE != "real" or kit_id in kit_info


def hello(kit_id: str, group: str, fw: str, sensors: list) -> None:
    kit_info[kit_id] = {"fw": fw, "sensors": {s: "ok" for s in sensors},
                        "battery": None, "seen": time.time()}
    command_queue.setdefault(kit_id, [])
    db.add_kit(kit_id, group or "")
    touch(kit_id)


def heartbeat(kit_id: str, sensors: dict, battery: Optional[float]) -> None:
    info = kit_info.setdefault(kit_id, {"fw": "", "sensors": {}, "battery": None, "seen": 0})
    info["sensors"].update(sensors)
    info["battery"] = battery
    info["seen"] = time.time()
    touch(kit_id)


def touch(kit_id: str) -> None:
    """A heartbeat counts as 'seen', so a quiet kit is still shown online."""
    with db.connect() as conn:
        conn.execute("UPDATE kits SET last_seen = ? WHERE kit_id = ?", (db.now(), kit_id))


def sensor_messages(kit_id: str) -> dict:
    """Plain-English text per sensor for the student view."""
    words = {"ok": "Working", "missing": "Not connected. Check the cable.",
             "error": "Not giving good readings. Check the cable."}
    info = kit_info.get(kit_id, {})
    return {s: {"state": st, "text": words.get(st, st)} for s, st in info.get("sensors", {}).items()}


def queue_command(kit_id: str, cmd: str, args: dict) -> None:
    command_queue.setdefault(kit_id, []).append({"cmd": cmd, "args": args})
    del command_queue[kit_id][:-20]   # keep the newest 20


def take_commands(kit_id: str) -> list:
    out, command_queue[kit_id] = command_queue.get(kit_id, []), []
    return out
