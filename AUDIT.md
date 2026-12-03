# AUDIT: Smart STEM Kit (before connecting real hardware)

Date: 3 Dec 2026. Nothing has been changed yet. This is a read-only report.

Files read: `app/main.py`, `app/db.py`, `app/ai.py`, `simulator/simulate.py`,
`static/index.html`, `static/student.js`, `static/teacher.js`, `static/style.css` (headers only),
`stm32/Smart_STEM_Kit/Core/Src/main.c`, `Smart_STEM_Kit.ioc`, `docs/EasyEDA/Breadboard Version 4.pdf`.

---

## a) Backend endpoints

There is **no authentication and no API key on any route.** Anyone on the Wi-Fi can call all of them.

| Method | Path | Request body | Response | Called by |
|---|---|---|---|---|
| GET | `/` | none | `static/index.html` | Browser |
| POST | `/api/readings` | `{kit_id, group?, experiment, sensor, value, unit?, ts?}` | `{ok, id}` | Fake kit (one call per reading) |
| GET | `/api/readings` | query: `kit_id?`, `limit` (1 to 5000, default 200) | list of readings | student.js, teacher.js |
| GET | `/api/kits` | none | list of `{kit_id, group, status, last_seen, experiment, sensors[]}` | student.js, teacher.js |
| POST | `/api/kits` | `{kit_id, group}` | `{kit_id, group}` | teacher.js ("Add group") |
| POST | `/api/runs` | `{kit_id, experiment, started_at?, ended_at?, notes?}` | saved run | student.js (save) |
| GET | `/api/runs` | query: `group?` | list of runs | teacher.js |
| GET | `/api/alerts` | query: `resolved?` | list of alerts | student.js, teacher.js |
| POST | `/api/alerts/{id}/resolve` | none | alert, or 404 | teacher.js |
| POST | `/api/sessions/start` | `{name?}` | session | teacher.js |
| POST | `/api/sessions/end` | none | session, or 400 if none running | teacher.js |
| GET | `/api/sessions` | none | list of sessions | teacher.js |
| GET | `/api/export.csv` | query: `session_id?` | CSV file | teacher.js (link) |
| WebSocket | `/ws` | browser sends nothing | pushes `{type:"reading", data}` and `{type:"alert", data}` | student.js, teacher.js |
| (static) | `/static/*` | | files | Browser |

Notes:
- No SSE. `/docs` (Swagger) is added by FastAPI.
- There is **no endpoint** for: kit registration or HELLO, heartbeat, sensor status, commands to the kit
  (start, stop, tare, calibrate, set rate), batch readings, reading flags, run results or AI feedback per run.

## b) Environment variables and keys

**None are used.** There are no `os.environ` or `getenv` calls anywhere. Everything is a constant in code.

| Setting | Where | Value type | Needed by real kit? |
|---|---|---|---|
| `OLLAMA_URL`, `OLLAMA_MODEL`, `OLLAMA_TEMPERATURE`, `OLLAMA_TIMEOUT` | `app/ai.py` lines 84 to 87 | constants | No (backend only) |
| `OFFLINE_AFTER_SECONDS = 10` | `app/db.py` | constant | Yes, must match the heartbeat |
| `DROPOUT_AFTER = 5`, `FORGET_AFTER = 120`, `MIN_READINGS = 20`, `WINDOW_SIZE = 100` | `app/ai.py` | constants | Yes, these assume about 5 readings per second |
| `BASE_URL`, `TICKS_PER_SECOND` | `simulator/simulate.py` | constants | Fake kit only |
| Database file `stem_kit.db` | `app/db.py` | path | Backend only |

Gap against your brief: there is no teacher key, admin key or kit token today, and no `.env.example`.
These must be created in Step Four.

## c) Frontend pages and routes

One page, `static/index.html`. No login. The view is chosen by the URL hash.

| Route | View | Script | Endpoints and channels used |
|---|---|---|---|
| `/#teacher` (default) | Teacher | `teacher.js` | GET `/api/kits`, `/api/alerts`, `/api/runs`, `/api/sessions`, `/api/readings`; POST `/api/kits`, `/api/sessions/start`, `/api/sessions/end`, `/api/alerts/{id}/resolve`; GET `/api/export.csv`; WebSocket `/ws` |
| `/#student?kit=K01` | Student | `student.js` | GET `/api/kits`, `/api/alerts?resolved=false`, `/api/readings`; POST `/api/runs`; WebSocket `/ws` |

- The student kit comes from `?kit=` (default `K01`).
- The experiment list is **hard-coded in `student.js`**: friction, pendulum, spring, ohm, heat, light (6 experiments).
  `ai.py` has the same 6 names. The handbook plans 20.
- Each experiment lists its sensor channels, for example `{sensor:"HX711", unit:"N"}`.
- Start, Stop and Reset exist only in the browser. Nothing is sent to the kit.
- Charts keep at most 500 points (teacher). Nothing is stored in the browser.
- Missing today: login or role select, experiment library with sensor warnings, results table and summary,
  compare two runs, teacher review and marks, kit settings page, sensor check, load cell calibration.

## d) What the fake kit sends today

- **Transport:** HTTP `POST /api/readings`, JSON, **one reading per call**.
- **Fields:** `kit_id` (string, K01 to K04), `group` (G1 to G4), `experiment` (string id), `sensor` (string),
  `value` (float, 3 decimals), `unit` (string), `ts` (float, seconds since 1970, from the laptop clock).
- **Sensor ids used:** `HX711`, `HC-SR04`, `MPU6050`, `INA219`. (`DHT22` and `BH1750` are never simulated.)
- **Units used:** `N`, `cm`, `m/s2`, `V`, `mA`. The AI also knows `C`, `%`, `lux`.
- **Rate:** 5 readings per second per kit tick, so 5 Hz for every sensor channel.
- **Identity:** the `kit_id` string in every reading. No registration, no token.
- **Start and stop:** none. The kit runs one fixed experiment forever and puts the experiment name in every reading.
  A "run" is created only when the student presses Save in the browser (start and end times set by the browser).
- **Faults it makes:** spike (3 readings), flat (10 s), dropout (12 s of silence).
- **Dropout is how "offline" works:** no reading for 10 s means offline.

## e) Fake kit versus real hardware

**The fake kit does that the real hardware cannot:**
1. Perfect timing at 5 Hz for every sensor. The DHT22 can only give 0.5 Hz. The MPU6050 can do 100 Hz.
2. One clean number per sensor. The real MPU6050 gives 3-axis acceleration and 3-axis gyro (6 values).
3. A trusted laptop clock in `ts`. The STM32 and ESP32 have no real-time clock.
4. One HTTP call per reading. At 100 Hz plus other sensors this is too heavy for the ESP32 and for SQLite
   (each insert opens a connection and commits).
5. The experiment is known at all times. The real kit only knows it after a START command.
6. The kit never needs commands. The real kit needs tare, calibrate, start, stop and set rate.
7. Instant, always-connected network.

**The real hardware does that the fake kit does not:**
1. Wi-Fi drops and returns. Buffered readings arrive late, in a burst, possibly out of order or duplicated.
2. A sensor can be missing, unplugged or fail mid-run while the others keep working.
3. Real noise, drift and quantisation. The HC-SR04 gives out-of-range or zero readings. The HX711 needs tare and calibration.
4. DHT22 slow reads and occasional failed reads.
5. The STM32 can reboot (a new HELLO) and the ESP32 can reboot (a new session).
6. UART line errors (bad checksum, partial lines).
7. Power state (two 18650 cells). Nothing in the backend reads battery state today.

---

## Mismatch list (needs your OK before I fix)

**Backend**
1. No auth. Need a kit token for the ESP32 and a separate teacher key. (No keys exist yet.)
2. No kit registration, heartbeat, or per-sensor status. "Online" is only inferred from readings.
3. No command channel from backend to kit. Proposal: the ESP32 polls `GET /api/kits/{id}/commands` every 1 s
   (simple, works through any school Wi-Fi, no extra WebSocket on the ESP32).
4. No batch endpoint and no per-reading validation (unit, range, timestamp). Proposal: add
   `POST /api/readings/batch` and flag bad readings in a new `flag` column. Keep `POST /api/readings` working.
5. Timestamps are trusted from the sender. Proposal: the ESP32 sends `t_ms` since it started, and the backend
   converts it using its own arrival time, so a missing clock or a wrong clock cannot break anything.
6. The AI constants assume about 5 Hz (`DROPOUT_AFTER = 5 s`, `MIN_READINGS = 20`, `FLAT_COUNT`).
   A DHT22 at 0.5 Hz would be flagged "no data" every 5 s and needs 40 s before checks start. Need per-sensor rates.
7. Sample-rate limits are not enforced anywhere.

**Frontend**
8. No login or role select. Experiment list is fixed at 6, not the 20 in the handbook plan.
9. No sensor-missing warning, kit settings page, sensor check, load cell calibration, tare button,
   compare runs, per-run CSV, teacher review or marks.
10. Student Start and Stop do not talk to the kit.

**Hardware and wiring (from Breadboard Version 4, rev 1.0)**
11. STM32 firmware today is only an I2C scanner and a "STM32 alive" line. No sensor code exists.
    The `.ioc` has only I2C1 (PB6/PB7) and USART2 (PA2/PA3). No timers or GPIOs are set up yet.
12. There is **no ESP32 firmware** in the repo.
13. **Possible wiring mistake:** the net `UART_RX` joins STM32 PA3 (USART2_RX) to ESP32 GPIO17, and the net
    `UART_TX` joins STM32 PA2 (USART2_TX) to ESP32 GPIO18. If both ends really share one net, that connects
    RX to RX and TX to TX. It must cross (STM32 TX to ESP32 RX, STM32 RX to ESP32 TX).
14. Sensor power: the INA219 module is on 3V3 with its load on 5V (`IN+` = 5V, `IN-` = `INA_LOAD`, 200 ohm test load).
    Fine for the test load. For the real experiment circuit, bus voltage must stay under 26 V and current
    under about 3.2 A with the default shunt.

## Pin map read from the schematic (nothing invented)

| Signal | STM32F407 pin | Notes |
|---|---|---|
| I2C1 SCL / SDA | PB6 / PB7 | BH1750 (0x23, ADDR=GND), MPU6050 (0x68), INA219 (0x40, A0=A1=GND) |
| HC-SR04 TRIG | PC7 | |
| HC-SR04 ECHO | PC6 | through the 2 k / 1 k divider (`ECHO_3V3`), timer capable pin |
| DHT22 DATA | PC1 | single wire |
| HX711 DT / SCK | PC2 / PC3 | `HX_DT` = PC2, `HX_SCK` = PC3 |
| UART to ESP32 | PA2 (TX), PA3 (RX) | USART2, 115200 8N1 |
| ST-Link | PA13 SWDIO, PA14 SWCLK, NRST | |

| Signal | ESP32-S3 pin |
|---|---|
| UART_RX / UART_TX | GPIO17 / GPIO18 |
| TFT_CS, TFT_DC | GPIO10, GPIO14 |
| TFT_MOSI, TFT_SCK | GPIO11, GPIO12 |
| TFT_RST, TFT_LED | GPIO21, GPIO38 |
| Touch T_CS, T_IRQ, T_DO | GPIO15, GPIO16, GPIO13 (T_DIN and T_CLK share TFT_MOSI and TFT_SCK) |

## Questions I need answered before Step Two

1. **UART wiring:** are STM32 PA2/PA3 crossed to ESP32 GPIO17/GPIO18 on the real board (TX to RX), or wired straight as the net names suggest?
2. **MPU6050 value:** should the backend get one number (total acceleration in m/s2, like the fake kit) or all three axes plus gyro? I suggest sending the total plus the 3 axes as separate sensor channels.
3. **Wi-Fi:** will the school Wi-Fi have internet, or only the teacher laptop? (This decides whether the ESP32 can use NTP; my plan above does not need it.)
