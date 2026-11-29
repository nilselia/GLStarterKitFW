#!/usr/bin/env python3
"""Simulated GPS and MQTT 3.1.1 publisher for Smart City objects.

Uses only the Python 3 standard library so it runs on Windows and Ubuntu
without extra packages. Publishes JSON location updates to:
    smartcity/objects/<object-id>/location
"""

from __future__ import annotations

import argparse
import json
import math
import socket
import struct
import sys
import time
from pathlib import Path
from typing import Iterable, Tuple

SPEC_PATH = Path(__file__).with_name("object_spec.json")

# Sample waypoints for --simulate (around Central Park Bin / Berlin center)
DEFAULT_WAYPOINTS: list[tuple[float, float]] = [
    (52.5200, 13.4050),
    (52.5215, 13.4092),
    (52.5186, 13.4081),
    (52.5170, 13.4025),
    (52.5200, 13.4050),
]


def load_spec(path: Path = SPEC_PATH) -> dict:
    with path.open("r", encoding="utf-8") as handle:
        return json.load(handle)


def make_topic(object_id: str) -> str:
    return f"smartcity/objects/{object_id}/location"


def build_payload(
    object_id: str,
    object_type: str,
    name: str,
    latitude: float,
    longitude: float,
) -> str:
    data = {
        "id": object_id,
        "type": object_type,
        "name": name,
        "latitude": round(latitude, 6),
        "longitude": round(longitude, 6),
    }
    return json.dumps(data, separators=(",", ":"))


def _encode_remaining_length(length: int) -> bytes:
    if length < 0:
        raise ValueError("MQTT remaining length cannot be negative")
    out = bytearray()
    while True:
        byte = length % 128
        length //= 128
        if length > 0:
            byte |= 0x80
        out.append(byte)
        if length == 0:
            break
    return bytes(out)


def _encode_utf8(text: str) -> bytes:
    raw = text.encode("utf-8")
    return struct.pack("!H", len(raw)) + raw


def encode_mqtt_connect(client_id: str, keepalive: int = 60) -> bytes:
    variable_header = _encode_utf8("MQTT") + bytes([0x04, 0x02]) + struct.pack("!H", keepalive)
    payload = _encode_utf8(client_id)
    remaining = variable_header + payload
    return bytes([0x10]) + _encode_remaining_length(len(remaining)) + remaining


def encode_mqtt_publish(topic: str, payload: str, retain: bool = False) -> bytes:
    header = 0x31 if retain else 0x30
    body = _encode_utf8(topic) + payload.encode("utf-8")
    return bytes([header]) + _encode_remaining_length(len(body)) + body


def encode_mqtt_disconnect() -> bytes:
    return b"\xe0\x00"


class SimpleMqttPublisher:
    """Minimal MQTT 3.1.1 QoS 0 publisher over TCP."""

    def __init__(self, host: str, port: int = 1883, client_id: str = "", timeout: float = 10.0):
        self.host = host
        self.port = port
        self.client_id = client_id or f"smartcity-gps-{int(time.time())}"
        self.timeout = timeout
        self._sock: socket.socket | None = None

    def __enter__(self) -> "SimpleMqttPublisher":
        self.connect()
        return self

    def __exit__(self, exc_type, exc, tb) -> None:
        self.close()

    def connect(self) -> None:
        sock = socket.create_connection((self.host, self.port), timeout=self.timeout)
        sock.settimeout(self.timeout)
        sock.sendall(encode_mqtt_connect(self.client_id))
        connack = self._recv_exact(sock, 4)
        if connack[0] != 0x20 or connack[1] != 0x02 or connack[3] != 0x00:
            sock.close()
            raise ConnectionError(f"MQTT CONNACK rejected: {connack.hex()}")
        self._sock = sock

    def publish(self, topic: str, payload: str, retain: bool = False) -> None:
        if self._sock is None:
            raise RuntimeError("MQTT publisher is not connected")
        self._sock.sendall(encode_mqtt_publish(topic, payload, retain=retain))

    def close(self) -> None:
        if self._sock is not None:
            try:
                self._sock.sendall(encode_mqtt_disconnect())
            except OSError:
                pass
            try:
                self._sock.close()
            finally:
                self._sock = None

    @staticmethod
    def _recv_exact(sock: socket.socket, size: int) -> bytes:
        buf = bytearray()
        while len(buf) < size:
            chunk = sock.recv(size - len(buf))
            if not chunk:
                raise ConnectionError("MQTT broker closed connection unexpectedly")
            buf.extend(chunk)
        return bytes(buf)


def _nmea_to_decimal(coord: str, hemi: str) -> float:
    if not coord or not hemi:
        raise ValueError("Empty NMEA coordinate")
    dot = coord.index(".")
    deg_digits = dot - 2
    degrees = float(coord[:deg_digits])
    minutes = float(coord[deg_digits:])
    value = degrees + minutes / 60.0
    if hemi in ("S", "W"):
        value = -value
    return value


def parse_gps_line(line: str) -> Tuple[float, float] | None:
    """Parse a FakeGPS NMEA sentence ($GPGGA/$GPRMC) or 'lat,lon' line."""
    text = line.strip().strip('"').strip("'").strip()
    if not text or text.startswith("#"):
        return None

    if text.startswith("$"):
        body = text.split("*", 1)[0]
        parts = body.split(",")
        sentence = parts[0]
        if sentence.endswith("GGA") and len(parts) >= 6:
            return _nmea_to_decimal(parts[2], parts[3]), _nmea_to_decimal(parts[4], parts[5])
        if sentence.endswith("RMC") and len(parts) >= 7:
            if parts[2] != "A":
                return None
            return _nmea_to_decimal(parts[3], parts[4]), _nmea_to_decimal(parts[5], parts[6])
        return None

    parts = [p.strip() for p in text.split(",")]
    if len(parts) == 2:
        lat, lon = float(parts[0]), float(parts[1])
        if math.isfinite(lat) and math.isfinite(lon):
            return lat, lon
    raise ValueError(f"Unrecognized GPS line: {text!r}")


def build_invalid_payload(case: str, object_id: str, object_type: str, name: str) -> str:
    if case == "missing_coords":
        return json.dumps({"id": object_id, "type": object_type, "name": name})
    if case == "out_of_range":
        return build_payload(object_id, object_type, name, 123.45, -250.0)
    if case == "bad_json":
        return "{not-valid-json"
    if case == "non_numeric":
        return json.dumps({
            "id": object_id,
            "type": object_type,
            "name": name,
            "latitude": "north",
            "longitude": "east",
        })
    raise ValueError(f"Unknown invalid case: {case}")


def iter_coordinates(args: argparse.Namespace, spec: dict) -> Iterable[tuple[float, float]]:
    if args.nmea:
        with open(args.nmea, "r", encoding="utf-8") as handle:
            for line in handle:
                parsed = parse_gps_line(line)
                if parsed is not None:
                    yield parsed
        return

    if args.stdin:
        for line in sys.stdin:
            parsed = parse_gps_line(line)
            if parsed is not None:
                yield parsed
        return

    if args.simulate:
        for point in DEFAULT_WAYPOINTS:
            yield point
        return

    lat = args.lat if args.lat is not None else float(spec["default_latitude"])
    lon = args.lon if args.lon is not None else float(spec["default_longitude"])
    yield (lat, lon)


def parse_args(argv: list[str] | None = None) -> argparse.Namespace:
    spec = load_spec()
    parser = argparse.ArgumentParser(description="Publish simulated Smart City GPS coordinates over MQTT.")
    parser.add_argument("--broker", default=spec["broker"]["host"], help="MQTT broker host")
    parser.add_argument("--port", type=int, default=int(spec["broker"]["tcp_port"]), help="MQTT TCP port")
    parser.add_argument("--id", dest="object_id", default=spec["id"], help="Smart City object ID")
    parser.add_argument("--type", dest="object_type", default=spec["type"], help="Smart City object type")
    parser.add_argument("--name", default=spec["name"], help="Human-readable object name")
    parser.add_argument("--lat", type=float, default=None, help="Latitude in decimal degrees")
    parser.add_argument("--lon", type=float, default=None, help="Longitude in decimal degrees")
    parser.add_argument("--simulate", action="store_true", help="Stream sample GPS waypoints")
    parser.add_argument("--interval", type=float, default=2.0, help="Seconds between simulated updates")
    parser.add_argument("--nmea", default=None, help="Path to file with FakeGPS NMEA or lat,lon lines")
    parser.add_argument("--stdin", action="store_true", help="Read NMEA or lat,lon lines from stdin")
    parser.add_argument("--retain", action="store_true", help="Set MQTT retain flag on published messages")
    parser.add_argument(
        "--invalid",
        choices=["missing_coords", "out_of_range", "bad_json", "non_numeric"],
        default=None,
        help="Publish an intentionally invalid payload to test map error handling",
    )
    return parser.parse_args(argv)


def main(argv: list[str] | None = None) -> int:
    spec = load_spec()
    args = parse_args(argv)
    topic = make_topic(args.object_id)

    with SimpleMqttPublisher(args.broker, args.port) as client:
        if args.invalid:
            payload = build_invalid_payload(args.invalid, args.object_id, args.object_type, args.name)
            client.publish(topic, payload, retain=args.retain)
            print(f"Published INVALID ({args.invalid}) to {topic}: {payload}")
            return 0

        coords = list(iter_coordinates(args, spec))
        for idx, (lat, lon) in enumerate(coords):
            payload = build_payload(args.object_id, args.object_type, args.name, lat, lon)
            client.publish(topic, payload, retain=args.retain)
            print(f"[{idx + 1}/{len(coords)}] Published to {topic}: {payload}")
            if idx + 1 < len(coords) and args.interval > 0:
                time.sleep(args.interval)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
