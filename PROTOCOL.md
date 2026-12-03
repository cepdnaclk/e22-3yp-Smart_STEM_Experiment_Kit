# UART protocol: STM32 and ESP32-S3

Simple on purpose. The STM32 can write these lines with `snprintf`. No JSON library needed.

## Link
- USART2 on the STM32 (PA2 = TX, PA3 = RX). ESP32-S3: GPIO18 = TX, GPIO17 = RX.
- **TX of one side must go to RX of the other side.** Check this on the board (see AUDIT.md, item 13).
- 115200 baud, 8N1, 3.3 V logic, common GND.
- One message per line, ending in `\n`.

## Line format
```
$TYPE,key=value,key=value*CC\n
```
- `CC` is the CRC8 in 2 hex digits (capital letters). Polynomial 0x07, start value 0.
- The CRC covers every byte after `$` and before `*`. Check value: CRC8 of `123456789` is `F4`.
- A line with a bad CRC, a missing `*`, or an unknown type is **dropped**. Nothing crashes.
- No commas or `*` inside values. Lists use `;` (example `sensors=BH1750;INA219`).
- Maximum line length: 120 characters.

## Names and units
These are the same names the backend already uses, so the ESP32 only forwards them.

| Sensor id | Unit | Value | Max rate |
|---|---|---|---|
| DHT22 | C, % | temperature, humidity | 0.5 Hz |
| BH1750 | lux | light | 10 Hz |
| HC-SR04 | cm | distance (2 to 400) | 20 Hz |
| MPU6050 | m/s2, deg/s | total acceleration, total gyro | 100 Hz |
| HX711 | N, g | force, mass | 10 or 80 Hz |
| INA219 | V, mA | bus voltage, current | 50 Hz |

One `DATA` line carries one value. A sensor with two values (DHT22, MPU6050, INA219) sends two lines
with the same `t`. The backend and the frontend clamp anything faster than the table.

## STM32 to ESP32

| Type | Fields | Example |
|---|---|---|
| HELLO | `fw`, `sensors` (found) | `$HELLO,fw=0.1.0,sensors=DHT22;BH1750;HC-SR04;MPU6050;HX711;INA219*CC` |
| DATA | `t` (ms since boot), `s`, `v`, `u` | `$DATA,t=12345,s=BH1750,v=312.5,u=lux*CC` |
| STATUS | `s`, `st` = ok, missing or error | `$STATUS,s=BH1750,st=missing*CC` |
| ACK | `cmd` | `$ACK,cmd=TARE*CC` |
| NACK | `cmd`, `why` | `$NACK,cmd=TARE,why=no_sensor*CC` |
| HB | `t`, `up` (seconds) | `$HB,t=13000,up=13*CC` |

- Send HELLO once at boot, and again if the ESP32 sends PING and has not seen HELLO.
- Send HB every 1 s. If the ESP32 sees no HB for 3 s, it shows "Sensor board not connected".
- Send STATUS when a sensor changes state, and once per sensor after HELLO.
- Sensors that are not started send nothing. A failed sensor sends STATUS `error` and the others keep running.

## ESP32 to STM32

| Type | Fields | Example |
|---|---|---|
| START | `exp`, `sensors`, `hz` | `$START,exp=pendulum,sensors=MPU6050,hz=50*CC` |
| STOP | none | `$STOP*CC` |
| TARE | none (HX711) | `$TARE*CC` |
| CAL | `g` (known mass in grams) | `$CAL,g=200*CC` |
| RATE | `s`, `hz` | `$RATE,s=MPU6050,hz=50*CC` |
| PING | none | `$PING*CC` |

- The STM32 answers every command with ACK or NACK. `why` is one of: `bad_crc`, `unknown`, `no_sensor`, `bad_rate`, `busy`.
- The STM32 clamps `hz` to the table above and answers NACK `bad_rate` if the value is 0 or too high.
- CAL stores the calibration factor in flash. TARE sets the zero point.

## Data path to the backend
The ESP32 turns each valid `DATA` line into one item of `POST /api/readings/batch`
(`sensor`, `value`, `unit`, `t_ms`) and sends them every 1 s, up to 500 per call, with the header `X-Kit-Token`.
On boot it calls `POST /api/kits/{id}/hello`, then `POST /api/kits/{id}/heartbeat` every 1 s, and polls
`GET /api/kits/{id}/commands` every 1 s. Each command becomes a line from the table above.

| Backend command | UART line |
|---|---|
| start | `$START,exp=...,sensors=...,hz=...*CC` |
| stop, tare, ping | `$STOP*CC`, `$TARE*CC`, `$PING*CC` |
| calibrate (`mass_g`) | `$CAL,g=...*CC` |
| set_rate (`s`, `hz`) | `$RATE,s=...,hz=...*CC` |

## Test it
```
python tools/uart_protocol.py selftest
python tools/uart_protocol.py sample
python tools/uart_protocol.py monitor COM5
```
`monitor` reads the STM32 alone (before the ESP32 is connected) and prints OK or BAD for every line.
