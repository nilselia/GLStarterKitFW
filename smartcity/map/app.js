(function () {
  "use strict";

  const {
    validateLocationPayload,
    validateMotionPayload,
    validateStatusPayload,
    validateDiagnosticsPayload,
    validateIncidentPayload,
  } = window.SmartCityValidator;

  const {
    optimizeCollectionRoute,
    estimateTimeToFullMinutes,
    decodeHwMask,
    classifyBinSeverity,
    needsService,
  } = window.SmartCityAnalytics;

  // Chalmers Johanneberg Municipal Waste Depot (starting point for route optimization).
  const DEPOT = { id: "depot", name: "Chalmers Maintenance Depot", latitude: 57.68815, longitude: 11.97885 };

  const DEMO_SIBLING_BINS = [
    { id: "bin-002", type: "waste_bin", name: "Student Union Plaza Bin", latitude: 57.68902, longitude: 11.97468, fillLevel: 88, threshold: 80, temperature: "22.4", humidity: "46", lidLocked: true, collections: 4 },
    { id: "bin-003", type: "waste_bin", name: "EDIT Building Entrance Bin", latitude: 57.68792, longitude: 11.97942, fillLevel: 35, threshold: 80, temperature: "21.8", humidity: "48", lidLocked: false, collections: 2 },
    { id: "bin-004", type: "waste_bin", name: "Physics Courtyard Bin", latitude: 57.68988, longitude: 11.97765, fillLevel: 92, threshold: 80, temperature: "23.1", humidity: "44", lidLocked: true, tipped: true, collections: 6 },
    { id: "bin-005", type: "waste_bin", name: "Main Library South Bin", latitude: 57.68868, longitude: 11.97622, fillLevel: 45, threshold: 80, temperature: "22.0", humidity: "47", lidLocked: false, collections: 3 },
  ];

  // DOM references
  const form = document.getElementById("config-form");
  const brokerInput = document.getElementById("broker-url");
  const objectIdInput = document.getElementById("object-id");
  const deviceIdInput = document.getElementById("device-id");
  const routeBtn = document.getElementById("route-btn");
  const demoBtn = document.getElementById("demo-btn");
  const banner = document.getElementById("status-banner");

  const kpiBins = document.getElementById("kpi-bins");
  const kpiService = document.getElementById("kpi-service");
  const kpiAlerts = document.getElementById("kpi-alerts");
  const kpiSavings = document.getElementById("kpi-savings");
  const kpiDevice = document.getElementById("kpi-device");

  const detailTopic = document.getElementById("detail-topic");
  const detailId = document.getElementById("detail-id");
  const detailName = document.getElementById("detail-name");
  const detailCoords = document.getElementById("detail-coords");
  const detailUpdated = document.getElementById("detail-updated");
  const severityBadge = document.getElementById("severity-badge");
  const alertPills = document.getElementById("alert-pills");

  const telFill = document.getElementById("tel-fill");
  const telEta = document.getElementById("tel-eta");
  const fillBar = document.getElementById("fill-bar");
  const fillThreshMark = document.getElementById("fill-thresh-mark");
  const telLid = document.getElementById("tel-lid");
  const telCollections = document.getElementById("tel-collections");
  const telTemp = document.getElementById("tel-temp");
  const telAnalogTemp = document.getElementById("tel-analog-temp");
  const telHum = document.getElementById("tel-hum");
  const telLed = document.getElementById("tel-led");

  const emptyBinBtn = document.getElementById("empty-bin-btn");
  const lockLidBtn = document.getElementById("lock-lid-btn");
  const unlockLidBtn = document.getElementById("unlock-lid-btn");
  const autoLidBtn = document.getElementById("auto-lid-btn");
  const thresholdSlider = document.getElementById("threshold-slider");
  const thresholdVal = document.getElementById("threshold-val");
  const applyThresholdBtn = document.getElementById("apply-threshold-btn");
  const calibrateBtn = document.getElementById("calibrate-btn");
  const clearAlertsBtn = document.getElementById("clear-alerts-btn");
  const readIncidentBtn = document.getElementById("read-incident-btn");
  const tamperTestBtn = document.getElementById("tamper-test-btn");

  const compassNeedle = document.getElementById("compass-needle");
  const motHeading = document.getElementById("mot-heading");
  const motTilt = document.getElementById("mot-tilt");
  const motG = document.getElementById("mot-g");
  const motXyz = document.getElementById("mot-xyz");
  const motTip = document.getElementById("mot-tip");
  const motCal = document.getElementById("mot-cal");
  const incidentCrcBadge = document.getElementById("incident-crc-badge");
  const incidentMeta = document.getElementById("incident-meta");

  const diagDevice = document.getElementById("diag-device");
  const diagEui48 = document.getElementById("diag-eui48");
  const diagUptime = document.getElementById("diag-uptime");
  const diagReset = document.getElementById("diag-reset");
  const diagHeap = document.getElementById("diag-heap");
  const diagStack = document.getElementById("diag-stack");
  const diagIwdg = document.getElementById("diag-iwdg");
  const hwGrid = document.getElementById("hw-grid");

  const routeSummary = document.getElementById("route-summary");
  const fleetList = document.getElementById("fleet-list");
  const messageLog = document.getElementById("message-log");
  const trendCanvas = document.getElementById("trend-canvas");
  const waveformCanvas = document.getElementById("waveform-canvas");

  // Map initialization (no markers until valid data arrives)
  const map = L.map("map").setView([57.6891, 11.9762], 15);
  L.maplibreGL({
    style: "https://tiles.openfreemap.org/styles/liberty",
    attribution: "&copy; OpenStreetMap contributors &copy; OpenFreeMap",
  }).addTo(map);

  let client = null;
  let primaryObjectId = "bin-001";
  let detectedDeviceId = "";
  let selectedBinId = null;
  let routeLayer = null;
  let routeVisible = false;
  let demoMode = false;
  let demoTimer = null;
  let firstLocationFramed = false;

  const bins = new Map();
  let latestIncident = null;
  let latestDiag = null;

  function escapeHtml(value) {
    return String(value)
      .replace(/&/g, "&amp;")
      .replace(/</g, "&lt;")
      .replace(/>/g, "&gt;")
      .replace(/"/g, "&quot;");
  }

  function setBanner(kind, text) {
    banner.className = `banner banner-${kind}`;
    banner.textContent = text;
  }

  function appendLog(text, isError) {
    const item = document.createElement("li");
    const stamp = new Date().toLocaleTimeString();
    item.textContent = `[${stamp}] ${text}`;
    if (isError) {
      item.className = "log-error";
    }
    messageLog.prepend(item);
    while (messageLog.children.length > 30) {
      messageLog.removeChild(messageLog.lastChild);
    }
  }

  function severityColor(sev) {
    switch (sev) {
      case "critical": return "#b91c1c";
      case "full": return "#dc2626";
      case "warning": return "#d97706";
      case "ok": return "#16a34a";
      default: return "#2563eb";
    }
  }

  function makeMarkerIcon(sev) {
    const color = severityColor(sev);
    const pulseClass = sev === "critical" ? "marker-critical" : "";
    return L.divIcon({
      className: "",
      html: `<div class="${pulseClass}" style="width:20px;height:20px;border-radius:50%;background:${color};border:3px solid #fff;box-shadow:0 1px 5px rgba(0,0,0,.45);"></div>`,
      iconSize: [20, 20],
      iconAnchor: [10, 10],
      popupAnchor: [0, -12],
    });
  }

  function getOrCreateBin(id) {
    if (!bins.has(id)) {
      bins.set(id, {
        id,
        type: "waste_bin",
        name: id,
        latitude: null,
        longitude: null,
        updatedAt: null,
        fillLevel: null,
        threshold: 80,
        lidLocked: null,
        lockMode: "auto",
        collections: null,
        temperature: null,
        analogTemp: null,
        humidity: null,
        led: null,
        fire: false,
        tipped: false,
        shock: false,
        tamper: false,
        flashCrcOk: true,
        incidents: 0,
        motion: null,
        history: [],
        marker: null,
        popupPinned: false,
        wasPinnedBeforeClick: false,
        lastSeverity: null,
        isDemo: false,
      });
    }
    return bins.get(id);
  }

  function renderMarkerPopup(bin) {
    if (!bin.marker) {
      return;
    }
    const sev = classifyBinSeverity(bin);
    const lines = [
      `<strong>${escapeHtml(bin.name)}</strong>`,
      `ID: <code>${escapeHtml(bin.id)}</code> (${escapeHtml(bin.type)})`,
      `Coords: ${bin.latitude.toFixed(5)}, ${bin.longitude.toFixed(5)}`,
    ];
    if (bin.fillLevel !== null) {
      const label = sev === "critical" ? "ALERT" : bin.fillLevel >= bin.threshold ? "FULL" : "OK";
      const cls = sev === "critical" || bin.fillLevel >= bin.threshold ? "badge-full" : "badge-ok";
      lines.push(`Fill: ${bin.fillLevel}% <span class="badge ${cls}">${label}</span>`);
    }
    if (bin.lidLocked !== null) {
      lines.push(`Lid: ${bin.lidLocked ? "LOCKED" : "OPEN"} (${escapeHtml(bin.lockMode)})`);
    }
    if (bin.temperature !== null) {
      lines.push(`Temp: ${escapeHtml(bin.temperature)} &deg;C`);
    }
    if (bin.humidity !== null) {
      lines.push(`Humidity: ${escapeHtml(bin.humidity)} %`);
    }
    if (bin.fire) lines.push(`<strong style="color:#dc2626">FIRE / OVERHEAT ALARM</strong>`);
    if (bin.tipped) lines.push(`<strong style="color:#dc2626">BIN TIPPED OVER</strong>`);
    if (bin.tamper) lines.push(`<strong style="color:#dc2626">FLASH CRC TAMPER</strong>`);

    if (sev !== bin.lastSeverity) {
      bin.marker.setIcon(makeMarkerIcon(sev));
      bin.lastSeverity = sev;
    }
    bin.marker.setPopupContent(lines.join("<br>"));
  }

  function ensureBinMarker(bin) {
    if (bin.latitude === null || bin.longitude === null) {
      return;
    }
    const coords = [bin.latitude, bin.longitude];
    const sev = classifyBinSeverity(bin);
    if (!bin.marker) {
      bin.lastSeverity = sev;
      bin.marker = L.marker(coords, { icon: makeMarkerIcon(sev) }).addTo(map);
      bin.marker.bindPopup("", { autoPan: false });
      bin.marker.off("click");

      bin.marker.on("mouseover", () => {
        if (!bin.marker.isPopupOpen()) {
          bin.marker.openPopup();
        }
      });
      bin.marker.on("mouseout", () => {
        if (!bin.popupPinned) {
          bin.marker.closePopup();
        }
      });
      bin.marker.on("preclick", () => {
        bin.wasPinnedBeforeClick = bin.popupPinned;
      });
      bin.marker.on("click", () => {
        selectedBinId = bin.id;
        renderAllPanels();
        if (bin.wasPinnedBeforeClick) {
          bin.popupPinned = false;
          if (bin.marker.isPopupOpen()) {
            bin.marker.closePopup();
          }
        } else {
          bin.popupPinned = true;
          if (!bin.marker.isPopupOpen()) {
            bin.marker.openPopup();
          }
        }
        bin.wasPinnedBeforeClick = false;
      });
      bin.marker.on("popupclose", () => {
        bin.popupPinned = false;
      });

      if (!firstLocationFramed) {
        map.setView(coords, 16);
        firstLocationFramed = true;
      }
    } else {
      bin.marker.setLatLng(coords);
    }
    renderMarkerPopup(bin);
  }

  function drawTrendChart(bin) {
    const ctx = trendCanvas.getContext("2d");
    const w = trendCanvas.width;
    const h = trendCanvas.height;
    ctx.clearRect(0, 0, w, h);

    ctx.fillStyle = "#f8fafc";
    ctx.fillRect(0, 0, w, h);
    ctx.strokeStyle = "#e2e8f0";
    ctx.lineWidth = 1;
    for (let y = 18; y < h; y += 22) {
      ctx.beginPath();
      ctx.moveTo(0, y);
      ctx.lineTo(w, y);
      ctx.stroke();
    }

    if (!bin || bin.history.length < 2) {
      ctx.fillStyle = "#94a3b8";
      ctx.font = "11px system-ui, sans-serif";
      ctx.fillText("Waiting for telemetry samples to plot fill % trend...", 12, 50);
      return;
    }

    const pts = bin.history.slice(-30);
    const padX = 10;
    const padY = 12;
    const plotW = w - padX * 2;
    const plotH = h - padY * 2;

    // Threshold dashed line
    const ty = padY + plotH * (1 - bin.threshold / 100);
    ctx.strokeStyle = "#f97316";
    ctx.setLineDash([4, 3]);
    ctx.beginPath();
    ctx.moveTo(padX, ty);
    ctx.lineTo(w - padX, ty);
    ctx.stroke();
    ctx.setLineDash([]);

    // Fill % line
    ctx.strokeStyle = "#2563eb";
    ctx.lineWidth = 2;
    ctx.beginPath();
    pts.forEach((p, idx) => {
      const x = padX + (idx / (pts.length - 1)) * plotW;
      const y = padY + plotH * (1 - Math.min(100, Math.max(0, p.fill)) / 100);
      if (idx === 0) ctx.moveTo(x, y);
      else ctx.lineTo(x, y);
    });
    ctx.stroke();

    ctx.fillStyle = "#475569";
    ctx.font = "10px ui-monospace, monospace";
    ctx.fillText(`Fill % (thresh ${bin.threshold}%)`, padX, 10);
  }

  function drawWaveformChart(incident) {
    const ctx = waveformCanvas.getContext("2d");
    const w = waveformCanvas.width;
    const h = waveformCanvas.height;
    ctx.clearRect(0, 0, w, h);

    ctx.fillStyle = "#f8fafc";
    ctx.fillRect(0, 0, w, h);

    if (!incident || incident.empty || !incident.samples || incident.samples.length === 0) {
      ctx.fillStyle = "#94a3b8";
      ctx.font = "11px system-ui, sans-serif";
      ctx.fillText("No SPI Flash incident loaded. Click 'Read Flash Log'.", 14, 78);
      return;
    }

    const samples = incident.samples;
    const maxY = Math.max(4.5, ...samples) + 0.5;
    const padL = 28;
    const padR = 8;
    const padT = 14;
    const padB = 18;
    const plotW = w - padL - padR;
    const plotH = h - padT - padB;
    const triggerFrac = Math.min(0.95, 50 / Math.max(1, samples.length - 1));
    const trigX = padL + triggerFrac * plotW;

    // Pre-trigger & post-trigger shading
    ctx.fillStyle = "rgba(59, 130, 246, 0.08)";
    ctx.fillRect(padL, padT, trigX - padL, plotH);
    ctx.fillStyle = incident.crcOk ? "rgba(249, 115, 22, 0.12)" : "rgba(220, 38, 38, 0.15)";
    ctx.fillRect(trigX, padT, padL + plotW - trigX, plotH);

    // 2.2 g shock threshold line
    const threshY = padT + plotH * (1 - 2.2 / maxY);
    ctx.strokeStyle = "#d97706";
    ctx.setLineDash([4, 3]);
    ctx.beginPath();
    ctx.moveTo(padL, threshY);
    ctx.lineTo(w - padR, threshY);
    ctx.stroke();

    // t = 0 impact boundary line
    ctx.strokeStyle = "#0f172a";
    ctx.beginPath();
    ctx.moveTo(trigX, padT);
    ctx.lineTo(trigX, padT + plotH);
    ctx.stroke();
    ctx.setLineDash([]);

    // G-force trace
    ctx.strokeStyle = incident.crcOk ? "#16a34a" : "#dc2626";
    ctx.lineWidth = 2;
    ctx.beginPath();
    samples.forEach((g, idx) => {
      const x = padL + (idx / Math.max(1, samples.length - 1)) * plotW;
      const y = padT + plotH * (1 - Math.min(maxY, g) / maxY);
      if (idx === 0) ctx.moveTo(x, y);
      else ctx.lineTo(x, y);
    });
    ctx.stroke();

    // Axes labels
    ctx.fillStyle = "#475569";
    ctx.font = "9px ui-monospace, monospace";
    ctx.fillText(`${maxY.toFixed(1)}g`, 2, padT + 6);
    ctx.fillText("2.2g", 2, threshY + 3);
    ctx.fillText("0g", 8, padT + plotH);
    ctx.fillText("-2.0s", padL, h - 4);
    ctx.fillText("t=0", trigX - 8, h - 4);
    ctx.fillText("+1.0s", w - 32, h - 4);
  }

  function renderKpis() {
    const list = Array.from(bins.values()).filter((b) => b.latitude !== null);
    const needCount = list.filter(needsService).length;
    const alertCount = list.filter((b) => b.fire || b.tipped || b.shock || b.tamper).length;
    kpiBins.textContent = String(list.length);
    kpiService.textContent = String(needCount);
    kpiAlerts.textContent = String(alertCount);
    kpiAlerts.style.color = alertCount > 0 ? "#fca5a5" : "#86efac";
    kpiDevice.textContent = detectedDeviceId ? `${detectedDeviceId.slice(0, 8)}...` : (demoMode ? "Demo Mode" : "Waiting");
  }

  function renderSelectedBin() {
    const bin = (selectedBinId && bins.get(selectedBinId)) || bins.get(primaryObjectId) || Array.from(bins.values())[0] || null;
    const canCommand = Boolean((client && client.connected) || demoMode);
    [emptyBinBtn, lockLidBtn, unlockLidBtn, autoLidBtn, applyThresholdBtn, calibrateBtn, clearAlertsBtn, readIncidentBtn, tamperTestBtn].forEach((b) => {
      b.disabled = !canCommand;
    });

    if (!bin) {
      detailName.textContent = "No bin selected";
      detailId.textContent = "--";
      detailCoords.textContent = "No valid coordinates received";
      detailUpdated.textContent = "--";
      severityBadge.className = "badge badge-muted";
      severityBadge.textContent = "WAIT";
      alertPills.innerHTML = "";
      drawTrendChart(null);
      return;
    }

    const sev = classifyBinSeverity(bin);
    detailName.textContent = bin.name;
    detailId.textContent = bin.id;
    detailTopic.textContent = `smartcity/objects/${bin.id}/location`;
    detailCoords.textContent =
      bin.latitude !== null ? `${bin.latitude.toFixed(5)}, ${bin.longitude.toFixed(5)}` : "No valid coordinates received";
    detailUpdated.textContent = bin.updatedAt || "--";

    severityBadge.className = `badge badge-${sev === "unknown" ? "muted" : sev === "warning" ? "warn" : sev}`;
    severityBadge.textContent = sev.toUpperCase();

    const pills = [];
    if (bin.fire) pills.push('<span class="badge badge-critical">FIRE / OVERHEAT</span>');
    if (bin.tipped) pills.push('<span class="badge badge-critical">TIPPED OVER</span>');
    if (bin.shock) pills.push('<span class="badge badge-critical">VANDALISM SHOCK</span>');
    if (bin.tamper || !bin.flashCrcOk) pills.push('<span class="badge badge-critical">FLASH CRC TAMPER</span>');
    alertPills.innerHTML = pills.join("");

    if (bin.fillLevel !== null) {
      const full = bin.fillLevel >= bin.threshold;
      telFill.innerHTML = `${bin.fillLevel}% <span class="badge ${full ? "badge-full" : "badge-ok"}">${full ? "FULL" : "OK"}</span>`;
      fillBar.style.width = `${bin.fillLevel}%`;
      fillBar.style.background = severityColor(sev);
      fillThreshMark.style.left = `${bin.threshold}%`;
    } else {
      telFill.textContent = "--";
      fillBar.style.width = "0%";
    }

    const etaMin = estimateTimeToFullMinutes(bin.history, bin.threshold);
    telEta.textContent =
      etaMin === null ? "ETA: stable" : etaMin === 0 ? "ETA: FULL NOW" : `ETA: ~${Math.round(etaMin)} min`;

    telLid.textContent = bin.lidLocked === null ? "--" : `${bin.lidLocked ? "LOCKED" : "OPEN"} (${bin.lockMode})`;
    telCollections.textContent = bin.collections === null ? "--" : `#${bin.collections} empties`;
    telTemp.textContent = bin.temperature === null ? "--" : `${bin.temperature} °C`;
    telAnalogTemp.textContent = bin.analogTemp === null ? "--" : `${bin.analogTemp.toFixed(1)} °C`;
    telHum.textContent = bin.humidity === null ? "--" : `${bin.humidity} %`;
    telLed.textContent = bin.led === null ? "--" : bin.led === "1" ? "ON" : "OFF";

    drawTrendChart(bin);

    // Motion tab
    if (bin.motion) {
      const m = bin.motion;
      compassNeedle.setAttribute("transform", `rotate(${Math.round(m.heading)} 50 50)`);
      motHeading.textContent = `${m.heading.toFixed(0)} deg`;
      motTilt.textContent = `R ${m.roll.toFixed(1)}° / P ${m.pitch.toFixed(1)}°`;
      motG.textContent = `${m.g.toFixed(2)} g`;
      motXyz.textContent = `${m.ax.toFixed(2)}, ${m.ay.toFixed(2)}, ${m.az.toFixed(2)} g`;
      motTip.textContent = m.tipped ? "TIPPED!" : "Upright";
      motCal.textContent = m.cal ? "Calibrated" : "Calibrating...";
    }
  }

  function renderIncidentPanel() {
    if (!latestIncident) {
      incidentCrcBadge.className = "badge badge-muted";
      incidentCrcBadge.textContent = "NO DATA";
      drawWaveformChart(null);
      return;
    }
    if (latestIncident.empty) {
      incidentCrcBadge.className = "badge badge-muted";
      incidentCrcBadge.textContent = "FLASH EMPTY";
      incidentMeta.textContent = "SPI NOR Flash incident sectors are currently empty.";
      drawWaveformChart(latestIncident);
      return;
    }
    incidentCrcBadge.className = `badge ${latestIncident.crcOk ? "badge-ok" : "badge-critical"}`;
    incidentCrcBadge.textContent = latestIncident.crcOk ? "HW CRC-32 OK" : "TAMPER FAIL!";
    incidentMeta.textContent = `Event #${latestIncident.id} (${latestIncident.type}) | Peak: ${latestIncident.peakG.toFixed(2)} g | Max Tilt: ${latestIncident.tilt.toFixed(1)}° | Temp: ${latestIncident.temp ?? "--"}°C`;
    drawWaveformChart(latestIncident);
  }

  function renderDiagnosticsPanel() {
    diagDevice.textContent = detectedDeviceId || "--";
    if (!latestDiag) {
      hwGrid.innerHTML = decodeHwMask(0)
        .map((p) => `<div class="hw-chip off"><span>${p.label}</span><span>--</span></div>`)
        .join("");
      return;
    }
    diagEui48.textContent = latestDiag.eui48;
    const hrs = Math.floor(latestDiag.uptimeSeconds / 3600);
    const mins = Math.floor((latestDiag.uptimeSeconds % 3600) / 60);
    const secs = latestDiag.uptimeSeconds % 60;
    diagUptime.textContent = `${hrs}h ${mins}m ${secs}s`;
    diagReset.textContent = latestDiag.resetCause;
    diagHeap.textContent = `${(latestDiag.heapFree / 1024).toFixed(1)} KB (min ${(latestDiag.heapMin / 1024).toFixed(1)} KB)`;
    diagStack.textContent = `${latestDiag.minStackWords} words`;
    diagIwdg.textContent = latestDiag.iwdgActive ? "ACTIVE (10s)" : "OFF";
    hwGrid.innerHTML = decodeHwMask(latestDiag.hwMask)
      .map((p) => `<div class="hw-chip ${p.ok ? "ok" : "off"}"><span>${p.label}</span><span>${p.ok ? "OK" : "OFF"}</span></div>`)
      .join("");
  }

  function renderFleetRoster() {
    fleetList.innerHTML = "";
    const list = Array.from(bins.values()).filter((b) => b.latitude !== null);
    list.sort((a, b) => a.id.localeCompare(b.id));
    for (const bin of list) {
      const sev = classifyBinSeverity(bin);
      const li = document.createElement("li");
      li.className = `fleet-item ${bin.id === selectedBinId ? "selected" : ""}`;
      const fillText = bin.fillLevel !== null ? `${bin.fillLevel}%` : "--";
      li.innerHTML = `<span>${escapeHtml(bin.name)} <small style="color:#64748b">(${escapeHtml(bin.id)})</small></span><span class="badge badge-${sev === "unknown" ? "muted" : sev === "warning" ? "warn" : sev}">${fillText}</span>`;
      li.addEventListener("click", () => {
        selectedBinId = bin.id;
        map.panTo([bin.latitude, bin.longitude]);
        renderAllPanels();
      });
      fleetList.appendChild(li);
    }
  }

  function updateRouteOverlay() {
    if (routeLayer) {
      map.removeLayer(routeLayer);
      routeLayer = null;
    }
    const list = Array.from(bins.values()).filter((b) => b.latitude !== null);
    if (list.length === 0) {
      kpiSavings.textContent = "--";
      return;
    }
    const result = optimizeCollectionRoute(DEPOT, list);
    kpiSavings.textContent =
      result.baselineMeters > 0 ? `${result.savingsPercent.toFixed(0)}% (${Math.round(result.savedMeters)}m)` : "0%";

    if (!routeVisible) {
      return;
    }

    routeLayer = L.layerGroup().addTo(map);
    L.circleMarker([DEPOT.latitude, DEPOT.longitude], {
      radius: 8,
      color: "#0f172a",
      fillColor: "#f97316",
      fillOpacity: 1,
      weight: 2,
    })
      .bindTooltip("Depot Start/End", { permanent: false })
      .addTo(routeLayer);

    if (result.stops.length > 0) {
      const latlngs = [
        [DEPOT.latitude, DEPOT.longitude],
        ...result.stops.map((s) => [s.latitude, s.longitude]),
        [DEPOT.latitude, DEPOT.longitude],
      ];
      L.polyline(latlngs, {
        color: "#0f766e",
        weight: 4,
        dashArray: "8, 6",
        opacity: 0.9,
      }).addTo(routeLayer);

      result.stops.forEach((s, idx) => {
        L.marker([s.latitude, s.longitude], {
          interactive: false,
          icon: L.divIcon({
            className: "",
            html: `<div style="background:#0f172a;color:#fff;font-size:10px;font-weight:700;width:18px;height:18px;border-radius:50%;display:flex;align-items:center;justify-content:center;transform:translate(10px,-16px);">${idx + 1}</div>`,
            iconSize: [18, 18],
          }),
        }).addTo(routeLayer);
      });
    }

    routeSummary.innerHTML =
      `<strong>${result.stops.length}/${result.totalBins} bins scheduled</strong> (skipped ${result.skippedCount} low-fill bins)<br>` +
      `Smart tour: <strong>${Math.round(result.smartMeters)} m</strong> vs Fixed: ${Math.round(result.baselineMeters)} m<br>` +
      `Saved: <strong>${Math.round(result.savedMeters)} m (${result.savingsPercent.toFixed(1)}%)</strong> &bull; ~${result.co2SavedGrams.toFixed(0)} g CO<sub>2</sub>`;
  }

  function renderAllPanels() {
    renderKpis();
    renderSelectedBin();
    renderIncidentPanel();
    renderDiagnosticsPanel();
    renderFleetRoster();
    updateRouteOverlay();
  }

  function handleLocationMessage(rawPayload) {
    const result = validateLocationPayload(rawPayload);
    if (!result.ok) {
      setBanner(
        "error",
        `Invalid location payload rejected: ${result.error} Previous valid marker (if any) was kept unchanged.`
      );
      appendLog(`REJECTED: ${result.error}`, true);
      return;
    }

    const obj = result.value;
    const bin = getOrCreateBin(obj.id);
    bin.type = obj.type;
    bin.name = obj.name;
    bin.latitude = obj.latitude;
    bin.longitude = obj.longitude;
    bin.updatedAt = new Date().toLocaleTimeString();
    bin.isDemo = false;

    if (!selectedBinId || obj.id === primaryObjectId) {
      selectedBinId = selectedBinId || obj.id;
    }

    ensureBinMarker(bin);
    setBanner(
      "ok",
      `Tracking ${obj.name} (${obj.id}) at ${obj.latitude.toFixed(5)}, ${obj.longitude.toFixed(5)}`
    );
    appendLog(`LOC: ${obj.id} -> ${obj.latitude.toFixed(5)}, ${obj.longitude.toFixed(5)}`, false);
    renderAllPanels();
  }

  function handleTelemetryMessage(topic, payload) {
    const parts = topic.split("/");
    let targetBin = bins.get(primaryObjectId) || getOrCreateBin(primaryObjectId);

    if (parts[0] === "SBC" && parts.length >= 3) {
      const msgDeviceId = parts[1];
      if (!detectedDeviceId && msgDeviceId && msgDeviceId.length >= 8) {
        detectedDeviceId = msgDeviceId;
        appendLog(`Auto-detected STM32 Device ID: ${detectedDeviceId}`, false);
        if (client && client.connected) {
          client.subscribe(`SBC/${detectedDeviceId}/#`);
        }
      }
      if (detectedDeviceId && msgDeviceId !== detectedDeviceId) {
        return;
      }
    } else if (parts[0] === "smartcity" && parts[1] === "objects" && parts.length >= 4) {
      targetBin = getOrCreateBin(parts[2]);
    }

    if (topic.endsWith("/fill_level")) {
      const value = Number.parseInt(payload, 10);
      if (Number.isFinite(value) && value >= 0 && value <= 100) {
        targetBin.fillLevel = value;
        targetBin.history.push({ tMs: Date.now(), fill: value });
        if (targetBin.history.length > 60) targetBin.history.shift();
        appendLog(`FILL (${targetBin.id}): ${value}%`, false);
      } else {
        appendLog(`BAD FILL: ${payload}`, true);
      }
    } else if (topic.endsWith("/temperature")) {
      const tempVal = Number.parseFloat(payload);
      if (Number.isFinite(tempVal) && tempVal >= -50 && tempVal <= 150) {
        targetBin.temperature = tempVal.toFixed(1);
      } else {
        appendLog(`BAD TEMP: ${payload}`, true);
      }
    } else if (topic.endsWith("/humidity")) {
      const humVal = Number.parseInt(payload, 10);
      if (Number.isFinite(humVal) && humVal >= 0 && humVal <= 100) {
        targetBin.humidity = String(humVal);
      } else {
        appendLog(`BAD HUMIDITY: ${payload}`, true);
      }
    } else if (topic.endsWith("/leds/green")) {
      const trimmed = payload.trim();
      if (trimmed === "0" || trimmed === "1") {
        targetBin.led = trimmed;
      } else {
        appendLog(`BAD LED: ${payload}`, true);
      }
    } else if (topic.endsWith("/motion")) {
      const res = validateMotionPayload(payload);
      if (res.ok) {
        targetBin.motion = res.value;
        targetBin.tipped = res.value.tipped;
        targetBin.shock = res.value.shock;
      } else {
        appendLog(`BAD MOTION: ${res.error}`, true);
      }
    } else if (topic.endsWith("/status")) {
      const res = validateStatusPayload(payload);
      if (res.ok) {
        const s = res.value;
        targetBin.fillLevel = s.fill;
        targetBin.threshold = s.threshold;
        targetBin.lidLocked = s.lidLocked;
        targetBin.lockMode = s.lockMode;
        targetBin.collections = s.collections;
        targetBin.fire = s.fire;
        targetBin.tipped = s.tipped;
        targetBin.shock = s.shock;
        targetBin.tamper = s.tamper;
        targetBin.flashCrcOk = s.flashCrcOk;
        targetBin.incidents = s.incidents;
        targetBin.analogTemp = s.analogTemp;
        targetBin.history.push({ tMs: Date.now(), fill: s.fill });
        if (targetBin.history.length > 60) targetBin.history.shift();
      } else {
        appendLog(`BAD STATUS: ${res.error}`, true);
      }
    } else if (topic.endsWith("/diagnostics")) {
      const res = validateDiagnosticsPayload(payload);
      if (res.ok) {
        latestDiag = res.value;
      } else {
        appendLog(`BAD DIAG: ${res.error}`, true);
      }
    } else if (topic.endsWith("/incident")) {
      const res = validateIncidentPayload(payload);
      if (res.ok) {
        latestIncident = res.value;
        if (!res.value.empty) {
          targetBin.flashCrcOk = res.value.crcOk;
          targetBin.tamper = !res.value.crcOk;
          appendLog(
            `BLACKBOX #${res.value.id} (${res.value.type}) peak=${res.value.peakG.toFixed(2)}g CRC=${res.value.crcOk ? "OK" : "FAIL"}`,
            !res.value.crcOk
          );
        }
      } else {
        appendLog(`BAD INCIDENT: ${res.error}`, true);
      }
    }

    renderMarkerPopup(targetBin);
    renderAllPanels();
  }

  function sendCommand(payloadObj) {
    const targetId = selectedBinId || primaryObjectId;
    const topic = `smartcity/objects/${targetId}/command`;
    const body = JSON.stringify(payloadObj);

    if (demoMode && (!client || !client.connected || (bins.get(targetId) && bins.get(targetId).isDemo))) {
      applyDemoCommand(targetId, payloadObj);
      appendLog(`DEMO CMD (${targetId}): ${body}`, false);
      return;
    }

    if (!client || !client.connected) {
      return;
    }
    client.publish(topic, body, { qos: 0 }, (err) => {
      if (err) {
        setBanner("error", `Command failed: ${err.message}`);
        appendLog(`CMD ERROR: ${err.message}`, true);
        return;
      }
      appendLog(`CMD -> ${topic}: ${body}`, false);
    });
  }

  function makeSyntheticWaveform(peakG) {
    const samples = [];
    for (let i = 0; i < 75; i += 1) {
      let g = 1.0 + (Math.sin(i * 0.4) * 0.04);
      if (i >= 49 && i <= 54) {
        const d = Math.abs(i - 51);
        g = Math.max(1.0, peakG - d * 0.75);
      } else if (i > 54 && i < 64) {
        g = 1.0 + Math.exp(-(i - 54) * 0.35) * 0.65 * Math.cos((i - 54) * 1.4);
      }
      samples.push(Number(Math.max(0.2, g).toFixed(2)));
    }
    return samples;
  }

  function applyDemoCommand(binId, payloadObj) {
    const bin = bins.get(binId);
    if (!bin) return;
    const act = payloadObj.action;
    if (act === "empty") {
      bin.fillLevel = 0;
      bin.lidLocked = false;
      bin.lockMode = "auto";
      bin.collections = (bin.collections || 0) + 1;
      bin.history.push({ tMs: Date.now(), fill: 0 });
    } else if (act === "lock") {
      bin.lockMode = "lock";
      bin.lidLocked = true;
    } else if (act === "unlock") {
      bin.lockMode = "unlock";
      bin.lidLocked = false;
    } else if (act === "auto") {
      bin.lockMode = "auto";
      bin.lidLocked = bin.fillLevel >= bin.threshold;
    } else if (act === "set_threshold" && typeof payloadObj.value === "number") {
      bin.threshold = payloadObj.value;
      bin.lidLocked = bin.lockMode === "auto" ? bin.fillLevel >= bin.threshold : bin.lidLocked;
    } else if (act === "read_incident") {
      latestIncident = {
        empty: false,
        id: (latestIncident && latestIncident.id) || 1,
        type: "SHOCK",
        peakG: 3.42,
        tilt: 14.5,
        temp: 22.8,
        fill: bin.fillLevel ?? 80,
        crcOk: bin.flashCrcOk,
        samples: makeSyntheticWaveform(3.42),
      };
    } else if (act === "tamper_test") {
      bin.flashCrcOk = false;
      bin.tamper = true;
      latestIncident = {
        empty: false,
        id: (latestIncident && latestIncident.id) || 1,
        type: "SHOCK",
        peakG: 3.42,
        tilt: 14.5,
        temp: 22.8,
        fill: bin.fillLevel ?? 80,
        crcOk: false,
        samples: makeSyntheticWaveform(3.42),
      };
    } else if (act === "clear_alerts") {
      bin.fire = false;
      bin.tipped = false;
      bin.shock = false;
      bin.tamper = false;
      bin.flashCrcOk = true;
      if (latestIncident && !latestIncident.empty) latestIncident.crcOk = true;
    } else if (act === "calibrate" && bin.motion) {
      bin.motion.roll = 0;
      bin.motion.pitch = 0;
      bin.motion.cal = true;
    }
    ensureBinMarker(bin);
    renderAllPanels();
  }

  function toggleDemoMode() {
    demoMode = !demoMode;
    demoBtn.classList.toggle("active", demoMode);
    demoBtn.textContent = demoMode ? "Stop Demo" : "Fleet Demo";

    if (demoMode) {
      const now = Date.now();
      // Add primary bin only if real STM32 hasn't published it yet.
      if (!bins.has(primaryObjectId) || bins.get(primaryObjectId).latitude === null) {
        const b1 = getOrCreateBin(primaryObjectId);
        Object.assign(b1, {
          name: "Chalmers Trash Can",
          latitude: 57.68947,
          longitude: 11.97393,
          fillLevel: 70,
          threshold: 80,
          lidLocked: false,
          lockMode: "auto",
          collections: 5,
          temperature: "22.6",
          analogTemp: 22.8,
          humidity: "45",
          led: "1",
          updatedAt: new Date().toLocaleTimeString(),
          isDemo: true,
          motion: { ready: true, mag: true, cal: true, ax: 0.01, ay: -0.02, az: 1.0, g: 1.0, roll: 1.2, pitch: -0.8, heading: 142, tipped: false, shock: false },
          history: [
            { tMs: now - 1200000, fill: 40 },
            { tMs: now - 600000, fill: 55 },
            { tMs: now, fill: 70 },
          ],
        });
        ensureBinMarker(b1);
      }

      for (const seed of DEMO_SIBLING_BINS) {
        const b = getOrCreateBin(seed.id);
        Object.assign(b, seed, {
          updatedAt: new Date().toLocaleTimeString(),
          isDemo: true,
          analogTemp: Number(seed.temperature) + 0.2,
          motion: { ready: true, mag: true, cal: true, ax: 0.0, ay: 0.0, az: 1.0, g: 1.0, roll: seed.tipped ? 44.2 : 0.6, pitch: 0.4, heading: 215, tipped: Boolean(seed.tipped), shock: false },
          history: [
            { tMs: now - 900000, fill: Math.max(0, seed.fillLevel - 20) },
            { tMs: now, fill: seed.fillLevel },
          ],
        });
        ensureBinMarker(b);
      }

      if (!latestDiag) {
        latestDiag = {
          uptimeSeconds: 1842,
          heapFree: 26480,
          heapMin: 24112,
          minStackWords: 196,
          resetCause: "POR",
          iwdgActive: true,
          hwMask: 0xff,
          eui48: "54:10:EC:2A:7B:19",
        };
      }
      if (!latestIncident) {
        latestIncident = {
          empty: false,
          id: 3,
          type: "SHOCK",
          peakG: 3.42,
          tilt: 14.5,
          temp: 22.8,
          fill: 80,
          crcOk: true,
          samples: makeSyntheticWaveform(3.42),
        };
      }

      selectedBinId = selectedBinId || primaryObjectId;
      routeVisible = true;
      setBanner("ok", "Fleet Demo active: 5 Chalmers campus bins, TSP route optimizer & Black-Box forensics loaded.");
      appendLog("Fleet Demo enabled (live STM32 MQTT messages still override demo bins).", false);
      renderAllPanels();

      demoTimer = setInterval(() => {
        const b1 = bins.get(primaryObjectId);
        if (b1 && b1.isDemo && b1.motion) {
          b1.motion.heading = (b1.motion.heading + 3) % 360;
          b1.motion.g = Number((1.0 + (Math.random() - 0.5) * 0.04).toFixed(2));
          renderSelectedBin();
        }
      }, 2000);
    } else {
      if (demoTimer) {
        clearInterval(demoTimer);
        demoTimer = null;
      }
      for (const [id, b] of Array.from(bins.entries())) {
        if (b.isDemo) {
          if (b.marker) map.removeLayer(b.marker);
          bins.delete(id);
        }
      }
      renderAllPanels();
      appendLog("Fleet Demo stopped.", false);
    }
  }

  function resetAllState() {
    for (const bin of bins.values()) {
      if (bin.marker) map.removeLayer(bin.marker);
    }
    bins.clear();
    if (routeLayer) {
      map.removeLayer(routeLayer);
      routeLayer = null;
    }
    selectedBinId = null;
    latestIncident = null;
    latestDiag = null;
    firstLocationFramed = false;
    renderAllPanels();
  }

  function connect() {
    if (client) {
      client.end(true);
      client = null;
    }

    const brokerUrl = brokerInput.value.trim();
    primaryObjectId = objectIdInput.value.trim() || "bin-001";
    detectedDeviceId = deviceIdInput.value.trim();

    resetAllState();
    detailTopic.textContent = `smartcity/objects/${primaryObjectId}/location`;
    setBanner("waiting", `Connecting to ${brokerUrl}...`);

    client = mqtt.connect(brokerUrl, {
      clientId: `smartcity-ops-${Math.random().toString(16).slice(2, 10)}`,
      clean: true,
      reconnectPeriod: 3000,
    });

    client.on("connect", () => {
      const topics = [
        "smartcity/objects/+/location",
        "smartcity/objects/+/fill_level",
      ];
      if (detectedDeviceId) {
        topics.push(`SBC/${detectedDeviceId}/#`);
      } else {
        topics.push(
          "SBC/+/status",
          "SBC/+/motion",
          "SBC/+/diagnostics",
          "SBC/+/incident",
          "SBC/+/fill_level"
        );
      }

      client.subscribe(topics, (err) => {
        if (err) {
          setBanner("error", `Subscribe failed: ${err.message}`);
          appendLog(`SUBSCRIBE ERROR: ${err.message}`, true);
          return;
        }
        setBanner("waiting", `Connected to ${brokerUrl}. Waiting for location on smartcity/objects/${primaryObjectId}/location...`);
        appendLog(`Subscribed: ${topics.join(", ")}`, false);
        renderAllPanels();
      });
    });

    client.on("message", (topic, payloadBuf) => {
      const text = payloadBuf.toString("utf8");
      if (topic.endsWith("/location")) {
        handleLocationMessage(text);
      } else {
        handleTelemetryMessage(topic, text);
      }
    });

    client.on("error", (err) => {
      setBanner("error", `MQTT error: ${err.message}`);
      appendLog(`MQTT ERROR: ${err.message}`, true);
    });

    client.on("offline", () => {
      setBanner("waiting", "MQTT broker offline. Reconnecting...");
      renderAllPanels();
    });
  }

  // Tab switching
  document.querySelectorAll(".tab").forEach((btn) => {
    btn.addEventListener("click", () => {
      document.querySelectorAll(".tab").forEach((t) => t.classList.remove("active"));
      document.querySelectorAll(".tab-pane").forEach((p) => p.classList.remove("active"));
      btn.classList.add("active");
      document.getElementById(`pane-${btn.dataset.tab}`).classList.add("active");
    });
  });

  // Wire controls
  emptyBinBtn.addEventListener("click", () => sendCommand({ action: "empty" }));
  lockLidBtn.addEventListener("click", () => sendCommand({ action: "lock" }));
  unlockLidBtn.addEventListener("click", () => sendCommand({ action: "unlock" }));
  autoLidBtn.addEventListener("click", () => sendCommand({ action: "auto" }));
  thresholdSlider.addEventListener("input", () => {
    thresholdVal.textContent = `${thresholdSlider.value}%`;
  });
  applyThresholdBtn.addEventListener("click", () =>
    sendCommand({ action: "set_threshold", value: Number(thresholdSlider.value) })
  );
  calibrateBtn.addEventListener("click", () => sendCommand({ action: "calibrate" }));
  clearAlertsBtn.addEventListener("click", () => sendCommand({ action: "clear_alerts" }));
  readIncidentBtn.addEventListener("click", () => sendCommand({ action: "read_incident" }));
  tamperTestBtn.addEventListener("click", () => sendCommand({ action: "tamper_test" }));

  routeBtn.addEventListener("click", () => {
    routeVisible = !routeVisible;
    routeBtn.textContent = routeVisible ? "Hide Route" : "Optimize Route";
    updateRouteOverlay();
  });

  demoBtn.addEventListener("click", toggleDemoMode);
  form.addEventListener("submit", (e) => {
    e.preventDefault();
    connect();
  });

  renderAllPanels();
  connect();
})();
