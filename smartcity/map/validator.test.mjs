import assert from "node:assert/strict";
import test from "node:test";
import validator from "./validator.js";

const { validateLocationPayload } = validator;

test("accepts valid Smart City location payload", () => {
  const payload = JSON.stringify({
    id: "bin-001",
    type: "waste_bin",
    name: "Central Park Bin",
    latitude: 52.52,
    longitude: 13.405,
  });
  const res = validateLocationPayload(payload);
  assert.equal(res.ok, true);
  assert.deepEqual(res.value, {
    id: "bin-001",
    type: "waste_bin",
    name: "Central Park Bin",
    latitude: 52.52,
    longitude: 13.405,
  });
});

test("rejects empty and malformed JSON", () => {
  assert.equal(validateLocationPayload("").ok, false);
  assert.equal(validateLocationPayload("{not-valid-json").ok, false);
  assert.equal(validateLocationPayload("[]").ok, false);
});

test("rejects missing identity fields or coordinates", () => {
  assert.equal(
    validateLocationPayload(JSON.stringify({ id: "bin-001", type: "waste_bin", name: "Bin" })).ok,
    false
  );
  assert.equal(
    validateLocationPayload(JSON.stringify({ id: "", type: "waste_bin", name: "Bin", latitude: 1, longitude: 2 })).ok,
    false
  );
});

test("rejects non-numeric and out-of-range coordinates", () => {
  assert.equal(
    validateLocationPayload(
      JSON.stringify({ id: "bin-001", type: "waste_bin", name: "Bin", latitude: "52.5", longitude: 13.4 })
    ).ok,
    false
  );
  assert.equal(
    validateLocationPayload(
      JSON.stringify({ id: "bin-001", type: "waste_bin", name: "Bin", latitude: 95, longitude: 13.4 })
    ).ok,
    false
  );
  assert.equal(
    validateLocationPayload(
      JSON.stringify({ id: "bin-001", type: "waste_bin", name: "Bin", latitude: 52.5, longitude: -181 })
    ).ok,
    false
  );
});
