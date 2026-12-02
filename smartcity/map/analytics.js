(function (root, factory) {
  if (typeof module === "object" && module.exports) {
    module.exports = factory();
  } else {
    root.SmartCityAnalytics = factory();
  }
})(typeof globalThis !== "undefined" ? globalThis : this, function () {
  "use strict";

  const EARTH_RADIUS_M = 6371000;
  // Approximate municipal garbage truck emission factor: ~850 g CO2/km.
  const TRUCK_CO2_G_PER_KM = 850;

  const HW_PERIPHERALS = [
    { bit: 1 << 0, key: "i2c1", label: "I2C1 Bus" },
    { bit: 1 << 1, key: "pca9685", label: "PCA9685 PWM" },
    { bit: 1 << 2, key: "lsm_ag", label: "LSM9DS1 A/G" },
    { bit: 1 << 3, key: "lsm_mag", label: "LSM9DS1 Mag" },
    { bit: 1 << 4, key: "flash", label: "SST25VF016B" },
    { bit: 1 << 5, key: "eeprom", label: "24AA02E48" },
    { bit: 1 << 6, key: "lm335", label: "LM335Z ADC" },
    { bit: 1 << 7, key: "iwdg", label: "IWDG Watchdog" },
  ];

  function toRad(deg) {
    return (deg * Math.PI) / 180;
  }

  function haversineMeters(a, b) {
    const dLat = toRad(b.latitude - a.latitude);
    const dLon = toRad(b.longitude - a.longitude);
    const lat1 = toRad(a.latitude);
    const lat2 = toRad(b.latitude);
    const sinLat = Math.sin(dLat / 2);
    const sinLon = Math.sin(dLon / 2);
    const h = sinLat * sinLat + Math.cos(lat1) * Math.cos(lat2) * sinLon * sinLon;
    return 2 * EARTH_RADIUS_M * Math.atan2(Math.sqrt(h), Math.sqrt(1 - h));
  }

  function tourLengthMeters(depot, stops) {
    if (stops.length === 0) {
      return 0;
    }
    let total = haversineMeters(depot, stops[0]);
    for (let i = 0; i + 1 < stops.length; i += 1) {
      total += haversineMeters(stops[i], stops[i + 1]);
    }
    total += haversineMeters(stops[stops.length - 1], depot);
    return total;
  }

  function nearestNeighborOrder(depot, bins) {
    const remaining = bins.slice();
    const ordered = [];
    let current = depot;
    while (remaining.length > 0) {
      let bestIdx = 0;
      let bestDist = Infinity;
      for (let i = 0; i < remaining.length; i += 1) {
        const d = haversineMeters(current, remaining[i]);
        if (d < bestDist) {
          bestDist = d;
          bestIdx = i;
        }
      }
      current = remaining.splice(bestIdx, 1)[0];
      ordered.push(current);
    }
    return ordered;
  }

  function twoOptImprove(depot, stops) {
    if (stops.length < 3) {
      return stops;
    }
    let route = stops.slice();
    let bestDist = tourLengthMeters(depot, route);
    let improved = true;
    let guard = 0;
    while (improved && guard < 100) {
      improved = false;
      guard += 1;
      for (let i = 0; i < route.length - 1; i += 1) {
        for (let k = i + 1; k < route.length; k += 1) {
          const candidate = route
            .slice(0, i)
            .concat(route.slice(i, k + 1).reverse(), route.slice(k + 1));
          const dist = tourLengthMeters(depot, candidate);
          if (dist + 0.01 < bestDist) {
            route = candidate;
            bestDist = dist;
            improved = true;
          }
        }
      }
    }
    return route;
  }

  function needsService(bin) {
    const threshold = typeof bin.threshold === "number" ? bin.threshold : 80;
    const fillHigh = typeof bin.fillLevel === "number" && bin.fillLevel >= threshold;
    return Boolean(fillHigh || bin.fire || bin.tipped || bin.shock || bin.tamper);
  }

  function classifyBinSeverity(bin) {
    if (bin.fire || bin.tipped || bin.tamper || bin.shock) {
      return "critical";
    }
    if (typeof bin.fillLevel !== "number") {
      return "unknown";
    }
    const threshold = typeof bin.threshold === "number" ? bin.threshold : 80;
    if (bin.fillLevel >= threshold) {
      return "full";
    }
    if (bin.fillLevel >= Math.max(50, threshold - 20)) {
      return "warning";
    }
    return "ok";
  }

  function optimizeCollectionRoute(depot, allBins) {
    const validBins = allBins.filter(
      (b) => typeof b.latitude === "number" && typeof b.longitude === "number"
    );
    const serviceBins = validBins.filter(needsService);

    const baselineOrder = twoOptImprove(depot, nearestNeighborOrder(depot, validBins));
    const baselineMeters = tourLengthMeters(depot, baselineOrder);

    const smartOrder = twoOptImprove(depot, nearestNeighborOrder(depot, serviceBins));
    const smartMeters = tourLengthMeters(depot, smartOrder);

    const savedMeters = Math.max(0, baselineMeters - smartMeters);
    const savingsPercent = baselineMeters > 0 ? (savedMeters / baselineMeters) * 100 : 0;
    const co2SavedGrams = (savedMeters / 1000) * TRUCK_CO2_G_PER_KM;

    return {
      depot,
      stops: smartOrder,
      skippedCount: validBins.length - serviceBins.length,
      totalBins: validBins.length,
      baselineMeters,
      smartMeters,
      savedMeters,
      savingsPercent,
      co2SavedGrams,
    };
  }

  // Ordinary least squares fill slope -> estimated minutes until threshold.
  function estimateTimeToFullMinutes(samples, threshold = 80) {
    if (!Array.isArray(samples) || samples.length < 2) {
      return null;
    }
    const latest = samples[samples.length - 1];
    if (latest.fill >= threshold) {
      return 0;
    }
    const t0 = samples[0].tMs;
    let sumX = 0;
    let sumY = 0;
    let sumXX = 0;
    let sumXY = 0;
    const n = samples.length;
    for (const s of samples) {
      const xMin = (s.tMs - t0) / 60000;
      const y = s.fill;
      sumX += xMin;
      sumY += y;
      sumXX += xMin * xMin;
      sumXY += xMin * y;
    }
    const denom = n * sumXX - sumX * sumX;
    if (Math.abs(denom) < 1e-9) {
      return null;
    }
    const slopePerMin = (n * sumXY - sumX * sumY) / denom;
    if (slopePerMin <= 0.01) {
      return null;
    }
    const remaining = threshold - latest.fill;
    return Math.max(0, remaining / slopePerMin);
  }

  function decodeHwMask(mask) {
    const val = Number.isFinite(mask) ? Math.floor(mask) & 0xff : 0;
    return HW_PERIPHERALS.map((p) => ({
      key: p.key,
      label: p.label,
      ok: (val & p.bit) !== 0,
    }));
  }

  return {
    haversineMeters,
    optimizeCollectionRoute,
    estimateTimeToFullMinutes,
    decodeHwMask,
    classifyBinSeverity,
    needsService,
  };
});
