#!/usr/bin/env python3
"""Smart City Waste Bin Fleet & Virtual STM32F407 Board Simulator (stdlib-only).

Publishes multi-bin Chalmers campus telemetry over MQTT 3.1.1 and computes
STM32-compatible MPEG-2 hardware CRC-32 checksums for black-box incident verification.
"""

from __future__ import annotations

import argparse
import json
import math
import struct
import time
from dataclasses import dataclass, field
from typing import Iterable

from gps_publisher import SimpleMqttPublisher, build_payload, load_spec, make_topic

# STM32F407 hardware CRC-32 parameters: MPEG-2 polynomial 0x04C11DB7, init 0xFFFFFFFF,
# 32-bit little-endian word input, no bit reflection, no final XOR.
STM32_CRC32_POLY = 0x04C11DB7


def stm32_crc32(data: bytes) -> int:
    """Exact software equivalent of STM32F407 hardware CRC->DR unit."""
    rem = len(data) % 4
    if rem:
        data = data + b"\x00" * (4 - rem)
    crc = 0xFFFFFFFF
    for offset in range(0, len(data), 4):
        (word,) = struct.unpack_from("<I", data, offset)
        crc ^= word
        for _ in range(32):
            if crc & 0x80000000:
                crc = ((crc << 1) ^ STM32_CRC32_POLY) & 0xFFFFFFFF
            else:
                crc = (crc << 1) & 0xFFFFFFFF
    return crc


def haversine_meters(lat1: float, lon1: float, lat2: float, lon2: float) -> float:
    r = 6371000.0
    p1, p2 = math.radians(lat1), math.radians(lat2)
    dp = math.radians(lat2 - lat1)
    dl = math.radians(lon2 - lon1)
    a = math.sin(dp / 2) ** 2 + math.cos(p1) * math.cos(p2) * math.sin(dl / 2) ** 2
    return 2.0 * r * math.atan2(math.sqrt(a), math.sqrt(1.0 - a))


@dataclass
class SimulatedBin:
    bin_id: str
    name: str
    latitude: float
    longitude: float
    fill: int = 30
    threshold: int = 80
    temperature: float = 22.4
    humidity: int = 46
    tipped: bool = False
    collections: int = 2
    incidents: int = 1
    history: list[int] = field(default_factory=list)


CHALMERS_FLEET: list[SimulatedBin] = [
    SimulatedBin("bin-001", "Chalmers Trash Can", 57.68947, 11.97393, fill=80, collections=5),
    SimulatedBin("bin-002", "Student Union Plaza Bin", 57.68902, 11.97468, fill=88, collections=4),
    SimulatedBin("bin-003", "EDIT Building Entrance Bin", 57.68792, 11.97942, fill=35, collections=2),
    SimulatedBin("bin-004", "Physics Courtyard Bin", 57.68988, 11.97765, fill=92, tipped=True, collections=6),
    SimulatedBin("bin-005", "Main Library South Bin", 57.68868, 11.97622, fill=45, collections=3),
]


def make_shock_waveform(peak_g: float = 3.4) -> list[float]:
    """Generates a 75-point (25 Hz, 3.0 s) pre/post impact waveform."""
    samples: list[float] = []
    for idx in range(75):
        g = 1.0 + 0.03 * math.sin(idx * 0.4)
        if 49 <= idx <= 54:
            g = max(1.0, peak_g - abs(idx - 51) * 0.7)
        elif 54 < idx < 64:
            g = 1.0 + math.exp(-(idx - 54) * 0.35) * 0.6 * math.cos((idx - 54) * 1.3)
        samples.append(round(max(0.2, g), 2))
    return samples


def build_virtual_board_messages(device_id: str, b: SimulatedBin, uptime_s: int) -> list[tuple[str, str]]:
    """Builds the full set of STM32F407 Smart Bin Pro MQTT telemetry messages."""
    lid_locked = 1 if b.fill >= b.threshold else 0
    msgs: list[tuple[str, str]] = [
        (make_topic(b.bin_id), build_payload(b.bin_id, "waste_bin", b.name, b.latitude, b.longitude)),
        (f"SBC/{device_id}/fill_level", str(b.fill)),
        (f"SBC/{device_id}/temperature", f"{b.temperature:.1f}"),
        (f"SBC/{device_id}/humidity", str(b.humidity)),
        (f"SBC/{device_id}/leds/green", "1" if not lid_locked else "0"),
        (
            f"SBC/{device_id}/status",
            json.dumps(
                {
                    "fill": b.fill,
                    "threshold": b.threshold,
                    "lid_locked": lid_locked,
                    "lock_mode": "auto",
                    "collections": b.collections,
                    "fire": 1 if b.temperature >= 50.0 else 0,
                    "tipped": 1 if b.tipped else 0,
                    "shock": 0,
                    "tamper": 0,
                    "flash_crc_ok": 1,
                    "incidents": b.incidents,
                    "analog_temp": round(b.temperature + 0.2, 1),
                },
                separators=(",", ":"),
            ),
        ),
        (
            f"SBC/{device_id}/motion",
            json.dumps(
                {
                    "ready": 1,
                    "mag": 1,
                    "cal": 1,
                    "ax": 0.01,
                    "ay": -0.02,
                    "az": 1.00,
                    "g": 1.00,
                    "roll": 42.5 if b.tipped else 1.1,
                    "pitch": -0.7,
                    "heading": float((uptime_s * 5) % 360),
                    "tipped": 1 if b.tipped else 0,
                    "shock": 0,
                },
                separators=(",", ":"),
            ),
        ),
        (
            f"SBC/{device_id}/diagnostics",
            json.dumps(
                {
                    "uptime_s": uptime_s,
                    "heap_free": 26480,
                    "heap_min": 24112,
                    "min_stack": 196,
                    "reset": "POR",
                    "iwdg": 1,
                    "hw_mask": 0xFF,
                    "eui48": "54:10:EC:2A:7B:19",
                },
                separators=(",", ":"),
            ),
        ),
    ]
    return msgs


def build_incident_message(device_id: str, event_id: int = 1, peak_g: float = 3.42, crc_ok: bool = True) -> tuple[str, str]:
    payload = json.dumps(
        {
            "empty": False,
            "id": event_id,
            "type": "SHOCK",
            "peak_g": peak_g,
            "tilt": 12.4,
            "temp": 22.8,
            "fill": 80,
            "crc_ok": 1 if crc_ok else 0,
            "g": make_shock_waveform(peak_g),
        },
        separators=(",", ":"),
    )
    return f"SBC/{device_id}/incident", payload


def parse_args(argv: list[str] | None = None) -> argparse.Namespace:
    spec = load_spec()
    parser = argparse.ArgumentParser(description="Simulate a Chalmers multi-bin Smart City fleet over MQTT.")
    parser.add_argument("--broker", default=spec["broker"]["host"], help="MQTT broker host")
    parser.add_argument("--port", type=int, default=int(spec["broker"]["tcp_port"]), help="MQTT TCP port")
    parser.add_argument("--device-id", default="SIM000000000000000000001", help="24-char hex virtual STM32 Device ID")
    parser.add_argument("--virtual-board", action="store_true", help="Also publish bin-001 full STM32 telemetry")
    parser.add_argument("--cycles", type=int, default=3, help="Number of publish cycles (0 = run forever)")
    parser.add_argument("--interval", type=float, default=5.0, help="Seconds between cycles")
    return parser.parse_args(argv)


def iter_fleet_messages(fleet: Iterable[SimulatedBin], include_primary: bool, device_id: str, uptime_s: int) -> list[tuple[str, str]]:
    out: list[tuple[str, str]] = []
    for b in fleet:
        if b.bin_id == "bin-001" and not include_primary:
            continue
        if b.bin_id == "bin-001" and include_primary:
            out.extend(build_virtual_board_messages(device_id, b, uptime_s))
        else:
            out.append((make_topic(b.bin_id), build_payload(b.bin_id, "waste_bin", b.name, b.latitude, b.longitude)))
            out.append((f"smartcity/objects/{b.bin_id}/fill_level", str(b.fill)))
    return out


def main(argv: list[str] | None = None) -> int:
    args = parse_args(argv)
    start = time.monotonic()
    cycle = 0
    with SimpleMqttPublisher(args.broker, args.port, client_id="smartcity-fleet-sim") as client:
        while args.cycles == 0 or cycle < args.cycles:
            uptime_s = max(1, int(time.monotonic() - start))
            msgs = iter_fleet_messages(CHALMERS_FLEET, args.virtual_board, args.device_id, uptime_s)
            if args.virtual_board and cycle == 0:
                msgs.append(build_incident_message(args.device_id))
            for topic, payload in msgs:
                client.publish(topic, payload)
            print(f"[cycle {cycle + 1}] Published {len(msgs)} Smart City fleet messages to {args.broker}:{args.port}")
            cycle += 1
            if args.cycles == 0 or cycle < args.cycles:
                time.sleep(args.interval)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
