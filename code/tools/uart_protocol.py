"""UART protocol between the STM32 and the ESP32-S3. See PROTOCOL.md.

Line format:   $TYPE,key=value,key=value*CC\\n      CC = CRC8 (hex, 2 digits)
CRC8: polynomial 0x07, start value 0, over every byte between '$' and '*'.

Use this file to:
  python tools/uart_protocol.py selftest           check the encoder and decoder
  python tools/uart_protocol.py sample             print one example of every message
  python tools/uart_protocol.py monitor COM5       read the STM32 alone and check every line
"""

import sys

RATE_LIMIT_HZ = {"DHT22": 0.5, "BH1750": 10, "HC-SR04": 20, "MPU6050": 100, "HX711": 80, "INA219": 50}
FROM_STM = {"HELLO", "DATA", "STATUS", "ACK", "NACK", "HB"}
FROM_ESP = {"START", "STOP", "TARE", "CAL", "RATE", "PING"}


def crc8(data: bytes) -> int:
    crc = 0
    for b in data:
        crc ^= b
        for _ in range(8):
            crc = ((crc << 1) ^ 0x07) & 0xFF if crc & 0x80 else (crc << 1) & 0xFF
    return crc


def encode(msg_type: str, **fields) -> str:
    body = msg_type + "".join(f",{k}={v}" for k, v in fields.items())
    return f"${body}*{crc8(body.encode()):02X}\n"


def decode(line: str):
    """Return (type, fields). Raise ValueError for any bad line. Never crashes."""
    line = line.strip()
    if not line.startswith("$") or "*" not in line:
        raise ValueError("no start or checksum")
    body, _, tail = line[1:].rpartition("*")
    try:
        given = int(tail, 16)
    except ValueError:
        raise ValueError("bad checksum text")
    if crc8(body.encode()) != given:
        raise ValueError("checksum does not match")
    parts = body.split(",")
    fields = {}
    for p in parts[1:]:
        k, eq, v = p.partition("=")
        if not eq or not k:
            raise ValueError("bad field")
        fields[k] = v
    if parts[0] not in FROM_STM | FROM_ESP:
        raise ValueError("unknown message")
    return parts[0], fields


SAMPLES = [
    encode("HELLO", fw="0.1.0", sensors="DHT22;BH1750;HC-SR04;MPU6050;HX711;INA219"),
    encode("DATA", t=12345, s="BH1750", v="312.5", u="lux"),
    encode("DATA", t=12350, s="MPU6050", v="9.81", u="m/s2"),
    encode("DATA", t=12350, s="MPU6050", v="3.2", u="deg/s"),
    encode("DATA", t=12400, s="INA219", v="4.98", u="V"),
    encode("DATA", t=12400, s="INA219", v="24.9", u="mA"),
    encode("STATUS", s="BH1750", st="missing"),
    encode("ACK", cmd="TARE"),
    encode("NACK", cmd="TARE", why="no_sensor"),
    encode("HB", t=13000, up=13),
    encode("START", exp="pendulum", sensors="MPU6050", hz=50),
    encode("STOP"),
    encode("TARE"),
    encode("CAL", g=200),
    encode("RATE", s="MPU6050", hz=50),
    encode("PING"),
]


def selftest() -> None:
    assert crc8(b"123456789") == 0xF4, "CRC8 check value"
    for line in SAMPLES:
        t, f = decode(line)
        assert t in FROM_STM | FROM_ESP
    bad = ["", "garbage", "$DATA,t=1*ZZ", "$DATA,t=1*00", "$FOO*00",
           SAMPLES[1].replace("312.5", "999.9"), SAMPLES[1][:-4], "$DATA,t=1,s*00"]
    for line in bad:
        try:
            decode(line)
            raise AssertionError("should have been rejected: " + repr(line))
        except ValueError:
            pass
    print("selftest passed:", len(SAMPLES), "good lines decoded,", len(bad), "bad lines rejected")


def monitor(port: str) -> None:
    try:
        import serial  # pip install pyserial
    except ImportError:
        sys.exit("Run: pip install pyserial")
    good = badlines = 0
    with serial.Serial(port, 115200, timeout=2) as ser:
        print("Listening on", port, "(Ctrl+C to stop)")
        try:
            while True:
                raw = ser.readline().decode(errors="replace").rstrip()
                if not raw:
                    continue
                try:
                    t, f = decode(raw)
                    good += 1
                    print("OK ", t, f)
                except ValueError as e:
                    badlines += 1
                    print("BAD", e, "|", raw)
        except KeyboardInterrupt:
            print(f"\nGood lines: {good}   Bad lines: {badlines}")


if __name__ == "__main__":
    cmd = sys.argv[1] if len(sys.argv) > 1 else "selftest"
    if cmd == "selftest":
        selftest()
    elif cmd == "sample":
        print("".join(SAMPLES), end="")
    elif cmd == "monitor" and len(sys.argv) > 2:
        monitor(sys.argv[2])
    else:
        print(__doc__)
