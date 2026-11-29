(function (root, factory) {
  if (typeof module === "object" && module.exports) {
    module.exports = factory();
  } else {
    root.SmartCityValidator = factory();
  }
})(typeof globalThis !== "undefined" ? globalThis : this, function () {
  "use strict";

  function validateLocationPayload(rawText) {
    if (typeof rawText !== "string" || rawText.trim() === "") {
      return { ok: false, error: "Empty payload received." };
    }

    let data;
    try {
      data = JSON.parse(rawText);
    } catch (_err) {
      return { ok: false, error: "Malformed JSON payload." };
    }

    if (data === null || typeof data !== "object" || Array.isArray(data)) {
      return { ok: false, error: "Payload must be a JSON object." };
    }

    const id = typeof data.id === "string" ? data.id.trim() : "";
    const type = typeof data.type === "string" ? data.type.trim() : "";
    const name = typeof data.name === "string" ? data.name.trim() : "";

    if (!id || !type || !name) {
      return {
        ok: false,
        error: "Missing required object identity fields (id, type, name).",
      };
    }

    const lat = data.latitude;
    const lon = data.longitude;

    if (typeof lat !== "number" || typeof lon !== "number") {
      return {
        ok: false,
        error: "Missing or non-numeric latitude/longitude coordinates.",
      };
    }

    if (!Number.isFinite(lat) || !Number.isFinite(lon)) {
      return { ok: false, error: "Coordinates must be finite numbers." };
    }

    if (lat < -90 || lat > 90) {
      return {
        ok: false,
        error: `Latitude ${lat} is out of valid range [-90, 90].`,
      };
    }

    if (lon < -180 || lon > 180) {
      return {
        ok: false,
        error: `Longitude ${lon} is out of valid range [-180, 180].`,
      };
    }

    return {
      ok: true,
      value: {
        id,
        type,
        name,
        latitude: lat,
        longitude: lon,
      },
    };
  }

  return { validateLocationPayload };
});
