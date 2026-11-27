import json
import unittest
from pathlib import Path

import gps_publisher


class TestGpsPublisher(unittest.TestCase):
    def test_load_spec_and_topic(self):
        spec = gps_publisher.load_spec(Path(__file__).with_name("object_spec.json"))
        self.assertEqual(spec["id"], "bin-001")
        self.assertEqual(spec["type"], "waste_bin")
        self.assertEqual(gps_publisher.make_topic(spec["id"]), "smartcity/objects/bin-001/location")

    def test_build_payload(self):
        raw = gps_publisher.build_payload("bin-001", "waste_bin", "Central Park Bin", 52.52, 13.405)
        parsed = json.loads(raw)
        self.assertEqual(
            parsed,
            {
                "id": "bin-001",
                "type": "waste_bin",
                "name": "Central Park Bin",
                "latitude": 52.52,
                "longitude": 13.405,
            },
        )

    def test_encode_mqtt_packets(self):
        connect = gps_publisher.encode_mqtt_connect("test-client")
        self.assertEqual(connect[0], 0x10)
        self.assertIn(b"MQTT", connect)
        self.assertIn(b"test-client", connect)

        pub = gps_publisher.encode_mqtt_publish("smartcity/objects/bin-001/location", '{"ok":1}')
        self.assertEqual(pub[0], 0x30)
        self.assertIn(b"smartcity/objects/bin-001/location", pub)
        self.assertIn(b'{"ok":1}', pub)

    def test_parse_nmea_and_csv(self):
        # 52 deg 31.2000' N = 52.52, 13 deg 24.3000' E = 13.405
        gga = "$GPGGA,123519,5231.2000,N,01324.3000,E,1,08,0.9,545.4,M,46.9,M,,*47"
        lat, lon = gps_publisher.parse_gps_line(gga)
        self.assertAlmostEqual(lat, 52.52, places=4)
        self.assertAlmostEqual(lon, 13.405, places=4)

        rmc = "$GPRMC,123519,A,5231.2000,S,01324.3000,W,022.4,084.4,230394,003.1,W*6A"
        lat_s, lon_w = gps_publisher.parse_gps_line(rmc)
        self.assertAlmostEqual(lat_s, -52.52, places=4)
        self.assertAlmostEqual(lon_w, -13.405, places=4)

        lat_csv, lon_csv = gps_publisher.parse_gps_line("57.6897, 11.9742")
        self.assertAlmostEqual(lat_csv, 57.6897, places=4)
        self.assertAlmostEqual(lon_csv, 11.9742, places=4)

        # Windows cmd.exe echo includes literal quotes around the piped string
        lat_q, lon_q = gps_publisher.parse_gps_line('"57.6897,11.9742"')
        self.assertAlmostEqual(lat_q, 57.6897, places=4)
        self.assertAlmostEqual(lon_q, 11.9742, places=4)

    def test_invalid_payload_builders(self):
        self.assertEqual(
            gps_publisher.build_invalid_payload("bad_json", "bin-001", "waste_bin", "Central Park Bin"),
            "{not-valid-json",
        )
        missing = json.loads(
            gps_publisher.build_invalid_payload("missing_coords", "bin-001", "waste_bin", "Central Park Bin")
        )
        self.assertNotIn("latitude", missing)


if __name__ == "__main__":
    unittest.main()
