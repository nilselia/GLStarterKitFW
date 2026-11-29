(function () {
  "use strict";

  const { validateLocationPayload } = window.SmartCityValidator;

  const form = document.getElementById("config-form");
  const brokerInput = document.getElementById("broker-url");
  const objectIdInput = document.getElementById("object-id");
  const deviceIdInput = document.getElementById("device-id");
  const banner = document.getElementById("status-banner");

  const detailTopic = document.getElementById("detail-topic");
  const detailId = document.getElementById("detail-id");
  const detailType = document.getElementById("detail-type");
  const detailName = document.getElementById("detail-name");
  const detailCoords = document.getElementById("detail-coords");
  const detailUpdated = document.getElementById("detail-updated");

  const telFill = document.getElementById("tel-fill");
  const telTemp = document.getElementById("tel-temp");
  const telHum = document.getElementById("tel-hum");
  const telLed = document.getElementById("tel-led");
  const emptyBinBtn = document.getElementById("empty-bin-btn");
  const messageLog = document.getElementById("message-log");

  const BIN_FULL_THRESHOLD = 80;

  // Initialize OpenStreetMap view without placing any marker until valid data arrives.
  const map = L.map("map").setView([52.52, 13.405], 4);

  // OpenFreeMap vector tiles (OpenStreetMap data, no API key, works on file:// and http://)
  L.maplibreGL({
    style: "https://tiles.openfreemap.org/styles/liberty",
    attribution: "&copy; OpenStreetMap contributors &copy; OpenFreeMap",
  }).addTo(map);

  let client = null;
  let marker = null;
  let currentObject = null;
  let currentCommandTopic = null;
  let popupPinned = false;
  let wasPinnedBeforeClick = false;
  let lastMarkerColor = null;
  const telemetry = { fillLevel: null, temperature: null, humidity: null, led: null };

  function markerColor(fillLevel) {
    return fillLevel === null ? "#2563eb" : fillLevel >= BIN_FULL_THRESHOLD ? "#dc2626" : "#16a34a";
  }

  function makeMarkerIcon(fillLevel) {
    const color = markerColor(fillLevel);
    return L.divIcon({
      className: "",
      html: `<div style="width:20px;height:20px;border-radius:50%;background:${color};border:3px solid #fff;box-shadow:0 1px 4px rgba(0,0,0,.45);"></div>`,
      iconSize: [20, 20],
      iconAnchor: [10, 10],
      popupAnchor: [0, -12],
    });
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
    while (messageLog.children.length > 20) {
      messageLog.removeChild(messageLog.lastChild);
    }
  }

  function escapeHtml(value) {
    return String(value)
      .replace(/&/g, "&amp;")
      .replace(/</g, "&lt;")
      .replace(/>/g, "&gt;")
      .replace(/"/g, "&quot;");
  }

  function renderPopup() {
    if (!marker || !currentObject) {
      return;
    }
    const lines = [
      `<strong>${escapeHtml(currentObject.name)}</strong>`,
      `ID: <code>${escapeHtml(currentObject.id)}</code>`,
      `Type: ${escapeHtml(currentObject.type)}`,
      `Coords: ${currentObject.latitude.toFixed(5)}, ${currentObject.longitude.toFixed(5)}`,
    ];
    if (telemetry.fillLevel !== null) {
      const full = telemetry.fillLevel >= BIN_FULL_THRESHOLD;
      const badge = full
        ? '<span class="badge badge-full">FULL</span>'
        : '<span class="badge badge-ok">OK</span>';
      lines.push(`Fill Level: ${telemetry.fillLevel}% ${badge}`);
    }
    if (telemetry.temperature !== null) {
      lines.push(`Temp: ${escapeHtml(telemetry.temperature)} &deg;C`);
    }
    if (telemetry.humidity !== null) {
      lines.push(`Humidity: ${escapeHtml(telemetry.humidity)} %`);
    }
    if (telemetry.led !== null) {
      lines.push(`Green LED: ${telemetry.led === "1" ? "ON" : "OFF"}`);
    }
    const color = markerColor(telemetry.fillLevel);
    if (color !== lastMarkerColor) {
      marker.setIcon(makeMarkerIcon(telemetry.fillLevel));
      lastMarkerColor = color;
    }
    marker.setPopupContent(lines.join("<br>"));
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
    currentObject = obj;

    const coords = [obj.latitude, obj.longitude];
    if (!marker) {
      popupPinned = false;
      wasPinnedBeforeClick = false;
      lastMarkerColor = markerColor(telemetry.fillLevel);
      marker = L.marker(coords, { icon: makeMarkerIcon(telemetry.fillLevel) }).addTo(map);
      marker.bindPopup("", { autoPan: false });
      marker.off("click");

      marker.on("mouseover", () => {
        if (!marker.isPopupOpen()) {
          marker.openPopup();
        }
      });

      marker.on("mouseout", () => {
        if (!popupPinned) {
          marker.closePopup();
        }
      });

      marker.on("preclick", () => {
        wasPinnedBeforeClick = popupPinned;
      });

      marker.on("click", () => {
        if (wasPinnedBeforeClick) {
          popupPinned = false;
          if (marker.isPopupOpen()) {
            marker.closePopup();
          }
        } else {
          popupPinned = true;
          if (!marker.isPopupOpen()) {
            marker.openPopup();
          }
        }
        wasPinnedBeforeClick = false;
      });

      marker.on("popupclose", () => {
        popupPinned = false;
      });

      map.setView(coords, 15);
    } else {
      marker.setLatLng(coords);
      map.panTo(coords);
    }

    detailId.textContent = obj.id;
    detailType.textContent = obj.type;
    detailName.textContent = obj.name;
    detailCoords.textContent = `${obj.latitude.toFixed(5)}, ${obj.longitude.toFixed(5)}`;
    detailUpdated.textContent = new Date().toLocaleTimeString();

    renderPopup();
    setBanner(
      "ok",
      `Tracking ${obj.name} (${obj.id}, ${obj.type}) at ${obj.latitude.toFixed(5)}, ${obj.longitude.toFixed(5)}`
    );
    appendLog(`OK: ${obj.id} -> ${obj.latitude.toFixed(5)}, ${obj.longitude.toFixed(5)}`, false);
  }

  function handleTelemetryMessage(topic, payload) {
    if (topic.endsWith("/fill_level")) {
      const value = Number.parseInt(payload, 10);
      if (Number.isFinite(value) && value >= 0 && value <= 100) {
        telemetry.fillLevel = value;
        const full = value >= BIN_FULL_THRESHOLD;
        telFill.innerHTML = `${value}% <span class="badge ${full ? "badge-full" : "badge-ok"}">${full ? "FULL" : "OK"}</span>`;
        appendLog(`FILL: ${value}% (${full ? "FULL" : "OK"})`, false);
      }
    } else if (topic.endsWith("/temperature")) {
      telemetry.temperature = payload;
      telTemp.textContent = `${payload} °C`;
    } else if (topic.endsWith("/humidity")) {
      telemetry.humidity = payload;
      telHum.textContent = `${payload} %`;
    } else if (topic.endsWith("/leds/green")) {
      telemetry.led = payload;
      telLed.textContent = payload === "1" ? "ON" : "OFF";
    }
    renderPopup();
  }

  function resetState(locationTopic) {
    if (marker) {
      map.removeLayer(marker);
      marker = null;
    }
    currentObject = null;
    popupPinned = false;
    wasPinnedBeforeClick = false;
    lastMarkerColor = null;
    telemetry.fillLevel = null;
    telemetry.temperature = null;
    telemetry.humidity = null;
    telemetry.led = null;

    detailTopic.textContent = locationTopic;
    detailId.textContent = "--";
    detailType.textContent = "--";
    detailName.textContent = "--";
    detailCoords.textContent = "No valid coordinates received";
    detailUpdated.textContent = "--";

    telFill.textContent = "--";
    telTemp.textContent = "--";
    telHum.textContent = "--";
    telLed.textContent = "--";
  }

  function connect() {
    if (client) {
      client.end(true);
      client = null;
    }

    const brokerUrl = brokerInput.value.trim();
    const objectId = objectIdInput.value.trim();
    const deviceId = deviceIdInput.value.trim();
    const locationTopic = `smartcity/objects/${objectId}/location`;
    const objectFillTopic = `smartcity/objects/${objectId}/fill_level`;
    currentCommandTopic = `smartcity/objects/${objectId}/command`;
    emptyBinBtn.disabled = true;

    resetState(locationTopic);
    setBanner("waiting", `Connecting to ${brokerUrl}...`);

    client = mqtt.connect(brokerUrl, {
      clientId: `smartcity-map-${Math.random().toString(16).slice(2, 10)}`,
      clean: true,
      reconnectPeriod: 3000,
    });

    client.on("connect", () => {
      emptyBinBtn.disabled = false;
      const topics = [locationTopic, objectFillTopic];
      if (deviceId) {
        topics.push(
          `SBC/${deviceId}/fill_level`,
          `SBC/${deviceId}/temperature`,
          `SBC/${deviceId}/humidity`,
          `SBC/${deviceId}/leds/green`
        );
      }
      client.subscribe(topics, (err) => {
        if (err) {
          setBanner("error", `Failed to subscribe to ${locationTopic}: ${err.message}`);
          appendLog(`SUBSCRIBE ERROR: ${err.message}`, true);
          return;
        }
        setBanner(
          "waiting",
          `Connected. Waiting for location data on ${locationTopic}...`
        );
        appendLog(`Subscribed to ${topics.join(", ")}`, false);
      });
    });

    client.on("message", (topic, payloadBuf) => {
      const text = payloadBuf.toString("utf8");
      if (topic === locationTopic) {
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
      emptyBinBtn.disabled = true;
      setBanner("waiting", "MQTT broker offline. Reconnecting...");
    });
  }

  emptyBinBtn.addEventListener("click", () => {
    if (!client || !client.connected || !currentCommandTopic) {
      return;
    }
    const payload = JSON.stringify({ action: "empty" });
    client.publish(currentCommandTopic, payload, { qos: 0 }, (err) => {
      if (err) {
        setBanner("error", `Failed to send command: ${err.message}`);
        appendLog(`CMD ERROR: ${err.message}`, true);
        return;
      }
      appendLog(`CMD -> ${currentCommandTopic}: ${payload}`, false);
    });
  });

  form.addEventListener("submit", (event) => {
    event.preventDefault();
    connect();
  });

  connect();
})();
