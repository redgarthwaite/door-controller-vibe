/**
 * Door Controller Host Server
 *
 * - Accepts the ESP32 device WebSocket at /ws  (presence stream)
 * - Serves the browser dashboard and relays events at /dashboard
 * - Connects to a local Mosquitto MQTT broker for credentials & unlock commands
 */

const express = require('express');
const https = require('https');
const { WebSocketServer, WebSocket } = require('ws');
const mqtt = require('mqtt');
const fs = require('fs');
const path = require('path');

// ---------------------------------------------------------------------------
// Configuration (override with env vars)
// ---------------------------------------------------------------------------
const HTTPS_PORT     = parseInt(process.env.HTTPS_PORT, 10) || 3000;
const MQTT_URL       = process.env.MQTT_URL || 'mqtts://localhost:8883';
const ALLOWLIST_PATH = path.join(__dirname, 'allowlist.json');
const CERT_DIR       = path.join(__dirname, '..', 'certs');

// MQTT topics
const TOPIC_STATUS     = 'door/status';
const TOPIC_CREDENTIAL = 'door/credential';
const TOPIC_COMMAND    = 'door/command';
const TOPIC_STATE      = 'door/state';

// ---------------------------------------------------------------------------
// Allow-list helpers
// ---------------------------------------------------------------------------
function loadAllowlist() {
  try {
    return JSON.parse(fs.readFileSync(ALLOWLIST_PATH, 'utf8'));
  } catch {
    return { entries: [] };
  }
}

function saveAllowlist(list) {
  fs.writeFileSync(ALLOWLIST_PATH, JSON.stringify(list, null, 2) + '\n');
}

function isAllowed(uid) {
  const list = loadAllowlist();
  return list.entries.some(e => e.uid.toUpperCase() === uid.toUpperCase());
}

// ---------------------------------------------------------------------------
// TLS credentials
// ---------------------------------------------------------------------------
const tlsOptions = {
  key:  fs.readFileSync(path.join(CERT_DIR, 'server.key')),
  cert: fs.readFileSync(path.join(CERT_DIR, 'server.crt')),
  ca:   fs.readFileSync(path.join(CERT_DIR, 'ca.crt')),
};

// ---------------------------------------------------------------------------
// Express + HTTPS server
// ---------------------------------------------------------------------------
const app = express();
app.use(express.static(path.join(__dirname, 'public')));
const server = https.createServer(tlsOptions, app);

// ---------------------------------------------------------------------------
// WebSocket servers (device & browser share the HTTP server, different paths)
// ---------------------------------------------------------------------------
const deviceWss  = new WebSocketServer({ noServer: true });
const browserWss = new WebSocketServer({ noServer: true });

server.on('upgrade', (req, socket, head) => {
  const { pathname } = new URL(req.url, `https://${req.headers.host}`);
  if (pathname === '/ws') {
    deviceWss.handleUpgrade(req, socket, head, ws => deviceWss.emit('connection', ws, req));
  } else if (pathname === '/dashboard') {
    browserWss.handleUpgrade(req, socket, head, ws => browserWss.emit('connection', ws, req));
  } else {
    socket.destroy();
  }
});

// Broadcast a JSON message to every connected browser
function broadcastToBrowsers(msg) {
  const payload = typeof msg === 'string' ? msg : JSON.stringify(msg);
  for (const client of browserWss.clients) {
    if (client.readyState === WebSocket.OPEN) {
      client.send(payload);
    }
  }
}

// Track latest device status and fw version for new browser connections
let latestDeviceStatus = 'offline';
let latestFwVersion = null;
let latestDoorState = { state: 'locked' };

// ---------------------------------------------------------------------------
// Device WebSocket — presence stream
// ---------------------------------------------------------------------------
deviceWss.on('connection', (ws) => {
  console.log('[device] WebSocket connected');

  ws.on('message', (raw) => {
    try {
      const data = JSON.parse(raw);
      if (data.fw_version) latestFwVersion = data.fw_version;
      broadcastToBrowsers({ type: 'presence', data });
    } catch (err) {
      console.error('[device] bad JSON:', err.message);
    }
  });

  ws.on('close', () => console.log('[device] WebSocket disconnected'));
  ws.on('error', (err) => console.error('[device] WS error:', err.message));
});

// ---------------------------------------------------------------------------
// Browser WebSocket — dashboard clients
// ---------------------------------------------------------------------------
browserWss.on('connection', (ws) => {
  console.log('[browser] dashboard client connected');

  // Send current state snapshot so the browser is up to date immediately
  ws.send(JSON.stringify({ type: 'device_status', data: { status: latestDeviceStatus } }));
  ws.send(JSON.stringify({ type: 'door_state', data: latestDoorState }));
  if (latestFwVersion) {
    ws.send(JSON.stringify({ type: 'fw_version', data: { fw_version: latestFwVersion } }));
  }

  ws.on('message', (raw) => {
    try {
      const msg = JSON.parse(raw);
      handleBrowserMessage(ws, msg);
    } catch (err) {
      console.error('[browser] bad JSON:', err.message);
    }
  });

  ws.on('close', () => console.log('[browser] dashboard client disconnected'));
});

function handleBrowserMessage(ws, msg) {
  switch (msg.type) {
    case 'manual_unlock': {
      const unlockTime = msg.unlock_time || 5;
      const cmd = JSON.stringify({ action: 'grant', unlock_time: unlockTime });
      mqttClient.publish(TOPIC_COMMAND, cmd, { qos: 1 });
      console.log(`[browser] manual unlock for ${unlockTime}s`);
      break;
    }
    case 'add_uid': {
      const list = loadAllowlist();
      const uid = (msg.uid || '').toUpperCase();
      if (uid && !list.entries.some(e => e.uid.toUpperCase() === uid)) {
        list.entries.push({ uid, name: msg.name || uid });
        saveAllowlist(list);
      }
      ws.send(JSON.stringify({ type: 'allowlist', data: loadAllowlist() }));
      broadcastToBrowsers({ type: 'allowlist', data: loadAllowlist() });
      break;
    }
    case 'remove_uid': {
      const list = loadAllowlist();
      const target = (msg.uid || '').toUpperCase();
      list.entries = list.entries.filter(e => e.uid.toUpperCase() !== target);
      saveAllowlist(list);
      ws.send(JSON.stringify({ type: 'allowlist', data: loadAllowlist() }));
      broadcastToBrowsers({ type: 'allowlist', data: loadAllowlist() });
      break;
    }
    case 'get_allowlist': {
      ws.send(JSON.stringify({ type: 'allowlist', data: loadAllowlist() }));
      break;
    }
    default:
      console.log('[browser] unknown message type:', msg.type);
  }
}

// ---------------------------------------------------------------------------
// MQTT client
// ---------------------------------------------------------------------------
const mqttClient = mqtt.connect(MQTT_URL, {
  clientId: 'door-host-server',
  clean: true,
  reconnectPeriod: 2000,
  ca: [fs.readFileSync(path.join(CERT_DIR, 'ca.crt'))],
});

mqttClient.on('connect', () => {
  console.log('[mqtt] connected to', MQTT_URL);
  mqttClient.subscribe([TOPIC_STATUS, TOPIC_CREDENTIAL, TOPIC_STATE], { qos: 1 }, (err) => {
    if (err) console.error('[mqtt] subscribe error:', err.message);
    else console.log('[mqtt] subscribed to', TOPIC_STATUS, TOPIC_CREDENTIAL, TOPIC_STATE);
  });
});

mqttClient.on('message', (topic, payload) => {
  const raw = payload.toString();
  console.log(`[mqtt] ${topic}: ${raw}`);

  switch (topic) {
    case TOPIC_STATUS: {
      latestDeviceStatus = raw;  // "online" or "offline"
      broadcastToBrowsers({ type: 'device_status', data: { status: raw } });
      break;
    }
    case TOPIC_CREDENTIAL: {
      try {
        const cred = JSON.parse(raw);
        const uid = (cred.uid || '').toUpperCase();
        const allowed = isAllowed(uid);
        const decision = allowed ? 'grant' : 'deny';
        const unlockTime = 5;

        // Publish access decision back to device
        const cmd = allowed
          ? { action: 'grant', unlock_time: unlockTime }
          : { action: 'deny' };
        mqttClient.publish(TOPIC_COMMAND, JSON.stringify(cmd), { qos: 1 });

        // Notify browsers
        broadcastToBrowsers({
          type: 'credential',
          data: { uid, timestamp: cred.timestamp, decision, unlock_time: unlockTime },
        });

        console.log(`[access] UID ${uid} → ${decision}`);
      } catch (err) {
        console.error('[mqtt] bad credential JSON:', err.message);
      }
      break;
    }
    case TOPIC_STATE: {
      try {
        const state = JSON.parse(raw);
        latestDoorState = state;
        broadcastToBrowsers({ type: 'door_state', data: state });
      } catch (err) {
        console.error('[mqtt] bad door state JSON:', err.message);
      }
      break;
    }
  }
});

mqttClient.on('error', (err) => console.error('[mqtt] error:', err.message));
mqttClient.on('offline', () => console.log('[mqtt] offline — will reconnect'));
mqttClient.on('reconnect', () => console.log('[mqtt] reconnecting…'));

// ---------------------------------------------------------------------------
// Start
// ---------------------------------------------------------------------------
server.listen(HTTPS_PORT, () => {
  console.log(`Door Controller Host running on https://localhost:${HTTPS_PORT}`);
  console.log(`  Dashboard:  https://localhost:${HTTPS_PORT}/`);
  console.log(`  Device WS:  wss://localhost:${HTTPS_PORT}/ws`);
  console.log(`  Browser WS: wss://localhost:${HTTPS_PORT}/dashboard`);
  console.log(`  MQTT:       ${MQTT_URL}`);
});
