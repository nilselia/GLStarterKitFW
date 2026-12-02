import json
import unittest

import fleet_simulator


class TestFleetAndProtocol(unittest.TestCase):
    def test_stm32_mpeg2_crc32_golden_vector(self):
        # Known STM32F407 CRC-32 (MPEG-2, poly 0x04C11DB7, init 0xFFFFFFFF, LE 32-bit words).
        # Feeding single 32-bit word 0x00000000:
        # 0xFFFFFFFF -> 32 shifts with poly 0x04C11DB7 = 0xC704DD7B.
        self.assertEqual(fleet_simulator.stm32_crc32(b"\x00\x00\x00\x00"), 0xC704DD7B)
        # Flipping 1 bit MUST change the CRC (tamper detection guarantee).
        original = b"SBN1\x01\x00\x50\x50" + b"\x00" * 16
        tampered = bytearray(original)
        tampered[10] ^= 0x01
        self.assertNotEqual(
            fleet_simulator.stm32_crc32(original),
            fleet_simulator.stm32_crc32(bytes(tampered)),
        )

    def test_shock_waveform_structure(self):
        wf = fleet_simulator.make_shock_waveform(3.5)
        self.assertEqual(len(wf), 75)
        self.assertGreaterEqual(max(wf), 3.4)
        self.assertLess(wf[10], 1.5)  # Pre-trigger calm baseline (~1 g)

    def test_virtual_board_messages_schema(self):
        b = fleet_simulator.CHALMERS_FLEET[0]
        msgs = dict(fleet_simulator.build_virtual_board_messages("DEADBEEF0011223344556677", b, 120))
        self.assertIn("smartcity/objects/bin-001/location", msgs)
        self.assertIn("SBC/DEADBEEF0011223344556677/status", msgs)
        self.assertIn("SBC/DEADBEEF0011223344556677/motion", msgs)
        self.assertIn("SBC/DEADBEEF0011223344556677/diagnostics", msgs)

        status = json.loads(msgs["SBC/DEADBEEF0011223344556677/status"])
        self.assertEqual(status["fill"], b.fill)
        self.assertEqual(status["lid_locked"], 1)
        self.assertEqual(status["flash_crc_ok"], 1)

        diag = json.loads(msgs["SBC/DEADBEEF0011223344556677/diagnostics"])
        self.assertEqual(diag["hw_mask"], 0xFF)
        self.assertEqual(diag["iwdg"], 1)

    def test_incident_message_schema(self):
        topic, raw = fleet_simulator.build_incident_message("DEADBEEF0011223344556677", event_id=7, peak_g=3.8, crc_ok=False)
        self.assertEqual(topic, "SBC/DEADBEEF0011223344556677/incident")
        data = json.loads(raw)
        self.assertEqual(data["id"], 7)
        self.assertEqual(data["crc_ok"], 0)
        self.assertEqual(len(data["g"]), 75)

    def test_haversine_distance(self):
        d = fleet_simulator.haversine_meters(57.68947, 11.97393, 57.68815, 11.97885)
        self.assertGreater(d, 300.0)
        self.assertLess(d, 360.0)


if __name__ == "__main__":
    unittest.main()
