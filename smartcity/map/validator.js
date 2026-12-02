(function (root, factory) {
  if (typeof module === "object" && module.exports) {
    module.exports = factory();
  } else {
    root.SmartCityValidator = factory();
  }
})(typeof globalThis !== "undefined" ? globalThis : this, function () {
  "use strict";

  function parseJsonObject(rawText) {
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
    return { ok: true, data };
  }

  function validateLocationPayload(rawText) {
    const parsed = parseJsonObject(rawText);
    if (!parsed.ok) {
      return parsed;
    }
    const data = parsed.data;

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

  function validateMotionPayload(rawText) {
    const parsed = parseJsonObject(rawText);
    if (!parsed.ok) {
      return parsed;
    }
    const d = parsed.data;
    const requiredNums = ["ax", "ay", "az", "g", "roll", "pitch", "heading"];
    for (const key of requiredNums) {
      if (typeof d[key] !== "number" || !Number.isFinite(d[key])) {
        return { ok: false, error: `Invalid or missing numeric motion field '${key}'.` };
      }
    }
    return {
      ok: true,
      value: {
        ready: Boolean(d.ready),
        mag: Boolean(d.mag),
        cal: Boolean(d.cal),
        ax: d.ax,
        ay: d.ay,
        az: d.az,
        g: d.g,
        roll: d.roll,
        pitch: d.pitch,
        heading: d.heading,
        tipped: Boolean(d.tipped),
        shock: Boolean(d.shock),
      },
    };
  }

  function validateStatusPayload(rawText) {
    const parsed = parseJsonObject(rawText);
    if (!parsed.ok) {
      return parsed;
    }
    const d = parsed.data;
    if (typeof d.fill !== "number" || !Number.isFinite(d.fill) || d.fill < 0 || d.fill > 100) {
      return { ok: false, error: "Invalid status fill percentage (expected 0..100)." };
    }
    const threshold =
      typeof d.threshold === "number" && Number.isFinite(d.threshold)
        ? Math.min(100, Math.max(1, d.threshold))
        : 80;
    const analogTemp =
      d.analog_temp === null || d.analog_temp === undefined
        ? null
        : typeof d.analog_temp === "number" && Number.isFinite(d.analog_temp)
        ? d.analog_temp
        : null;

    return {
      ok: true,
      value: {
        fill: Math.round(d.fill),
        threshold: Math.round(threshold),
        lidLocked: Boolean(d.lid_locked),
        lockMode: typeof d.lock_mode === "string" ? d.lock_mode : "auto",
        collections: typeof d.collections === "number" && Number.isFinite(d.collections) ? d.collections : 0,
        fire: Boolean(d.fire),
        tipped: Boolean(d.tipped),
        shock: Boolean(d.shock),
        tamper: Boolean(d.tamper),
        flashCrcOk: d.flash_crc_ok === undefined ? true : Boolean(d.flash_crc_ok),
        incidents: typeof d.incidents === "number" && Number.isFinite(d.incidents) ? d.incidents : 0,
        analogTemp,
      },
    };
  }

  function validateDiagnosticsPayload(rawText) {
    const parsed = parseJsonObject(rawText);
    if (!parsed.ok) {
      return parsed;
    }
    const d = parsed.data;
    const nums = ["uptime_s", "heap_free", "heap_min", "min_stack", "hw_mask"];
    for (const key of nums) {
      if (typeof d[key] !== "number" || !Number.isFinite(d[key]) || d[key] < 0) {
        return { ok: false, error: `Invalid diagnostics field '${key}'.` };
      }
    }
    return {
      ok: true,
      value: {
        uptimeSeconds: Math.floor(d.uptime_s),
        heapFree: Math.floor(d.heap_free),
        heapMin: Math.floor(d.heap_min),
        minStackWords: Math.floor(d.min_stack),
        resetCause: typeof d.reset === "string" ? d.reset : "UNKNOWN",
        iwdgActive: Boolean(d.iwdg),
        hwMask: Math.floor(d.hw_mask) & 0xff,
        eui48: typeof d.eui48 === "string" ? d.eui48 : "N/A",
      },
    };
  }

  function validateIncidentPayload(rawText) {
    const parsed = parseJsonObject(rawText);
    if (!parsed.ok) {
      return parsed;
    }
    const d = parsed.data;
    if (d.empty === true) {
      return { ok: true, value: { empty: true } };
    }
    if (typeof d.id !== "number" || !Number.isFinite(d.id) || d.id < 1) {
      return { ok: false, error: "Incident missing valid numeric id." };
    }
    if (!Array.isArray(d.g) || d.g.length === 0) {
      return { ok: false, error: "Incident missing waveform sample array 'g'." };
    }
    const samples = [];
    for (const v of d.g) {
      if (typeof v !== "number" || !Number.isFinite(v) || v < 0) {
        return { ok: false, error: "Incident waveform contains non-finite or negative g-value." };
      }
      samples.push(v);
    }
    return {
      ok: true,
      value: {
        empty: false,
        id: Math.floor(d.id),
        type: typeof d.type === "string" ? d.type : "SHOCK",
        peakG: typeof d.peak_g === "number" && Number.isFinite(d.peak_g) ? d.peak_g : Math.max(...samples),
        tilt: typeof d.tilt === "number" && Number.isFinite(d.tilt) ? d.tilt : 0,
        temp: typeof d.temp === "number" && Number.isFinite(d.temp) ? d.temp : null,
        fill: typeof d.fill === "number" && Number.isFinite(d.fill) ? d.fill : null,
        crcOk: Boolean(d.crc_ok),
        samples,
      },
    };
  }

  return {
    validateLocationPayload,
    validateMotionPayload,
    validateStatusPayload,
    validateDiagnosticsPayload,
    validateIncidentPayload,
  };
});
