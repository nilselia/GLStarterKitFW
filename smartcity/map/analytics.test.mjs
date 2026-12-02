import test from "node:test";
import assert from "node:assert/strict";
import analytics from "./analytics.js";
import validator from "./validator.js";

const {
  haversineMeters,
  optimizeCollectionRoute,
  estimateTimeToFullMinutes,
  decodeHwMask,
  classifyBinSeverity,
} = analytics;

const {
  validateMotionPayload,
  validateStatusPayload,
  validateDiagnosticsPayload,
  validateIncidentPayload,
} = validator;

test("validates motion, status, diagnostics, and incident JSON payloads", () => {
  const m = validateMotionPayload(
    JSON.stringify({ ready: 1, mag: 1, cal: 1, ax: 0.01, ay: -0.02, az: 1.0, g: 1.0, roll: 1.2, pitch: -0.5, heading: 180.0, tipped: 0, shock: 0 })
  );
  assert.equal(m.ok, true);
  assert.equal(m.value.heading, 180.0);
  assert.equal(validateMotionPayload('{"ax":"bad"}').ok, false);

  const s = validateStatusPayload(
    JSON.stringify({ fill: 80, threshold: 80, lid_locked: 1, lock_mode: "auto", collections: 3, fire: 0, tipped: 0, shock: 0, tamper: 0, flash_crc_ok: 1, incidents: 2, analog_temp: 23.1 })
  );
  assert.equal(s.ok, true);
  assert.equal(s.value.lidLocked, true);
  assert.equal(s.value.analogTemp, 23.1);
  assert.equal(validateStatusPayload('{"fill":150}').ok, false);

  const d = validateDiagnosticsPayload(
    JSON.stringify({ uptime_s: 120, heap_free: 24576, heap_min: 22000, min_stack: 180, reset: "POR", iwdg: 1, hw_mask: 255, eui48: "54:10:EC:2A:7B:19" })
  );
  assert.equal(d.ok, true);
  assert.equal(d.value.iwdgActive, true);
  assert.equal(validateDiagnosticsPayload('{"uptime_s":-5}').ok, false);

  const inc = validateIncidentPayload(
    JSON.stringify({ empty: false, id: 1, type: "SHOCK", peak_g: 3.4, tilt: 12.1, temp: 22.5, fill: 80, crc_ok: 1, g: [1.0, 3.4, 1.1] })
  );
  assert.equal(inc.ok, true);
  assert.equal(inc.value.crcOk, true);
  assert.equal(inc.value.samples.length, 3);
  assert.equal(validateIncidentPayload('{"empty":true}').ok, true);
  assert.equal(validateIncidentPayload('{"empty":false,"id":1,"g":[]}').ok, false);
});

test("haversineMeters computes accurate distance on Chalmers campus", () => {
  const a = { latitude: 57.68947, longitude: 11.97393 };
  const b = { latitude: 57.68815, longitude: 11.97885 };
  const d = haversineMeters(a, b);
  assert.ok(d > 300 && d < 360, `Expected ~328 m, got ${d}`);
});

test("optimizeCollectionRoute skips low-fill bins and saves distance & CO2", () => {
  const depot = { latitude: 57.68815, longitude: 11.97885 };
  const fleet = [
    { id: "bin-001", latitude: 57.68947, longitude: 11.97393, fillLevel: 85, threshold: 80 },
    { id: "bin-002", latitude: 57.68902, longitude: 11.97468, fillLevel: 20, threshold: 80 },
    { id: "bin-003", latitude: 57.69200, longitude: 11.97100, fillLevel: 15, threshold: 80 },
    { id: "bin-004", latitude: 57.68988, longitude: 11.97765, fillLevel: 40, threshold: 80, tipped: true },
  ];
  const res = optimizeCollectionRoute(depot, fleet);
  assert.equal(res.stops.length, 2);
  assert.equal(res.skippedCount, 2);
  assert.ok(res.smartMeters < res.baselineMeters);
  assert.ok(res.savingsPercent > 10);
  assert.ok(res.co2SavedGrams > 0);
});

test("estimateTimeToFullMinutes predicts ETA from rising fill history", () => {
  const t0 = 1_700_000_000_000;
  const history = [
    { tMs: t0, fill: 20 },
    { tMs: t0 + 10 * 60_000, fill: 40 },
    { tMs: t0 + 20 * 60_000, fill: 60 },
  ];
  const eta = estimateTimeToFullMinutes(history, 80);
  assert.ok(Math.abs(eta - 10) < 0.01, `Expected 10 min, got ${eta}`);
  assert.equal(estimateTimeToFullMinutes([{ tMs: t0, fill: 85 }, { tMs: t0 + 60_000, fill: 85 }], 80), 0);
});

test("decodeHwMask and classifyBinSeverity handle all hardware bits and alert states", () => {
  const decoded = decodeHwMask(0xff);
  assert.equal(decoded.length, 8);
  assert.ok(decoded.every((p) => p.ok));
  assert.equal(classifyBinSeverity({ fillLevel: 20, threshold: 80 }), "ok");
  assert.equal(classifyBinSeverity({ fillLevel: 65, threshold: 80 }), "warning");
  assert.equal(classifyBinSeverity({ fillLevel: 80, threshold: 80 }), "full");
  assert.equal(classifyBinSeverity({ fillLevel: 10, threshold: 80, fire: true }), "critical");
  assert.equal(classifyBinSeverity({ fillLevel: 10, threshold: 80, tamper: true }), "critical");
});
