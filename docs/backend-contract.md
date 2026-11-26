# Backend contract (current firmware)

This contract describes the wire behavior implemented by the firmware. Vehicle
topics use the `vehicleId` provisioned into NVS. On devices provisioned before
that value was stored, the firmware falls back to `VEH001`. The default topic
examples below use `VEH001`; substitute the provisioned ID in each topic. The
device identifier is loaded from provisioned NVS and is not the vehicle ID.
Vehicle IDs must be 1–31 ASCII letters, digits, `_`, or `-`.
The provisioned `deviceId` is the canonical identity used in payloads and in
the command HMAC. It must be 1–63 ASCII letters, digits, `_`, or `-`. For a new
device, the local setup page may use `AUTO` as the deviceId; the firmware then
stores `ESP32_<12-hex-digit-WIFI-STA-MAC>`. Existing custom device IDs remain
supported and are stored unchanged; on every boot, the same stored ID is used
in JSON payloads and to verify command HMACs.

## Initial local provisioning

An unprovisioned device starts a protected Wi-Fi SoftAP and local web setup
portal. Open `http://192.168.4.1/` in the browser; `ws://192.168.4.1:81/` is
the page's background WebSocket connection, not a page URL. The AP accepts one
station, serves the page on HTTP port 80, and receives configuration over
WebSocket port 81. In this mode, the relay remains cut and only NVS and the
portal are initialized: logger/SD, I2C, SIM7600, GNSS, application, cellular
data, and MQTT do not start. Wi-Fi is shut down after provisioning; normal
network/MQTT operation continues to use the SIM7600 cellular modem. The SSID
and WPA2 password are private
deployment values supplied in the ignored local file
`include/config/provisioning_secrets.h`; the tracked
`include/config/provisioning_secrets.h.example` contains placeholders only.
The browser must authenticate the temporary WebSocket session by re-entering
the AP password. The session expires after five minutes of inactivity or when
the browser disconnects.

After authentication, the page submits one complete JSON object containing
`rootKeyHex`, `otaPublicKeyHex`, `deviceId`, `vehicleId`, `mqttClientId`,
`mqttUsername`, `mqttPassword`, and `certificateBase64`. The firmware validates
every field, persists MQTT credentials encrypted with AES-256-GCM, stages the
validated CA in NVS with the other provisioning values, then writes
`prov_complete` last as a commit marker. A partial write does not allow the
application or network operation to start.
Existing complete records without the marker remain compatible. Secrets are not echoed
to the browser, serial console, or firmware logs. The serial provisioning
frame for root/MQTT credentials is no longer accepted; the short serial
maintenance window retains only the existing RFID and modem-certificate
administration commands.

The operator selects the repository's public
`tools/certificates/hivemq-ca.pem`; the page sends its normalized PEM bytes as
Base64 in the configuration WebSocket message. The firmware checks its size
and SHA-256 against the expected CA before staging it. After reboot,
ConnectivityTask checks for `hivemq-ca.pem` on the SIM7600 and installs the
staged copy if it is missing. The staging value is removed only after the
certificate is confirmed present; the certificate is ultimately stored on the
modem.

## Topics, QoS, and retain

| Direction | Topic | QoS | Retain | Purpose |
|---|---|---:|---|---|
| Device subscribes | `fleet/VEH001/cmd` | 1 | Backend MUST publish non-retained commands | Signed remote commands |
| Device publishes | `fleet/VEH001/cmd/ack` | 1 | No | Receipt decision (`RECEIVED_ACCEPTED` / `RECEIVED_REJECTED`) |
| Device publishes | `fleet/VEH001/engine` | 1 | No | Engine state and post-execution command confirmation |
| Device publishes | `fleet/VEH001/telemetry` | 1 | No | Aggregate telemetry |
| Device publishes | `fleet/VEH001/gps` | 1 | No | GPS channel |
| Device publishes | `fleet/VEH001/fuel` | 1 | No | Fuel channel |
| Device publishes | `fleet/VEH001/battery` | 1 | No | INA219 battery voltage and estimated level |
| Device publishes | `fleet/VEH001/button` | 1 | No | Physical button events |
| Device publishes | `fleet/VEH001/rfid` | 1 | No | RFID event |
| Device publishes | `fleet/VEH001/alarm` | 1 | No | Alarm |
| Device publishes | `fleet/VEH001/status` | 1 | No | Device status |

The SIM7600 client publishes QoS 1 without a retained flag. The command
subscription requests QoS 1. Although the topic constants include OTA and LWT,
the current active connection path does not subscribe to OTA or configure an
LWT; those are not part of the active wire contract. The status topic is not
retained by the active publisher.

## Command JSON

`fleet/VEH001/cmd` accepts one JSON object with these fields (field order in
the JSON is not significant). `badgeUid` is required only for badge-management
commands and forbidden for all other commands:

```json
{
  "id": "cmd-valid-001",
  "seq": 1,
  "command": "STOP",
  "timestamp": 1000,
  "mac": "64 lowercase or uppercase hexadecimal characters"
}
```

`id` is 1–63 ASCII letters, digits, `_`, or `-`. `seq` is a positive unsigned
64-bit integer and must be strictly greater than the last accepted sequence
persisted in NVS. Commands are `STOP`, `ENGINE_OFF`, `KILL`, `ENGINE_ON`,
`SOS_ACK`, `GET_STATUS`, `BADGE_ADD`, and `BADGE_REMOVE`. Badge operations
require `badgeUid`, an ISO14443-A UID in colon-separated hexadecimal notation:
4-byte (`XX:XX:XX:XX`), 7-byte, or 10-byte. Hexadecimal letters are normalized
to uppercase by the firmware before validation and signing. Duplicate IDs in
the persisted 16-ID history are rejected even when the sequence is higher.

Example remote badge addition (replace the MAC placeholder with the
HMAC-SHA256 of the canonical string shown below):

```json
{
  "id": "badge-add-001",
  "seq": 123,
  "command": "BADGE_ADD",
  "badgeUid": "12:34:56:78",
  "timestamp": 1794000000,
  "mac": "<64-hex-HMAC>"
}
```

```text
FORTICO-CMD-V1\nDEVICE-1\nbadge-add-001\n123\nBADGE_ADD\n1794000000\n12:34:56:78
```

`timestamp`, when present, is an unsigned Unix timestamp in whole seconds. A
reliable RTC requires a timestamp; the absolute difference from device time
must be at most 60 seconds (the boundary is inclusive). If the clock is not
reliable, the time-window check is inactive; the persisted sequence and MAC
checks remain mandatory. The timestamp is still authenticated if supplied.
The firmware logs that the temporal window is inactive. Native test
`testUnsyncedClockUsesPersistentSequenceWithoutTimeWindow` exercises an
untimestamped signed command accepted once and rejected as a replay after the
sequence state is persisted. This is a software test, not a power-on test with
the SIM7600 and RTC disconnected.

### Canonical HMAC-SHA256 input

The MAC is HMAC-SHA256 using the device's provisioned 32-byte root key. The
input is UTF-8/ASCII bytes, with no trailing newline:

```text
FORTICO-CMD-V1\n<deviceId>\n<id>\n<seq>\n<command>\n<timestamp-or-hyphen>
```

For `BADGE_ADD` and `BADGE_REMOVE`, append `\n<badgeUid>` after the timestamp
field; the UID in the canonical string must be uppercase. Existing command
canonical strings are unchanged.

Fields are always in the displayed order, irrespective of JSON property
order. Decimal integers have no sign or leading zeroes. The separators are
single LF bytes (`0x0a`). If the timestamp is absent, its canonical field is
the single ASCII hyphen (`-`). `mac` is not part of the canonical input.

## Receipt ACK and execution confirmation

The receipt ACK on `fleet/VEH001/cmd/ack` is queued after security validation
and command acceptance/rejection. It means **received and accepted/rejected for
processing**, not that a relay action completed:

```json
{
  "phase": "RECEIVED_ACCEPTED",
  "id": "cmd-valid-001",
  "deviceId": "DEVICE-1",
  "vehicleId": "VEH001",
  "timestamp": "2026-11-06T12:34:56Z",
  "command": "STOP",
  "success": true,
  "error": null,
  "firmware": "version"
}
```

After the controller executes a relay action, it queues a correlated message
on `fleet/VEH001/engine`. It is emitted for success or failure:

```json
{
  "event": "command_execution",
  "id": "cmd-valid-001",
  "deviceId": "DEVICE-1",
  "vehicleId": "VEH001",
  "timestamp": "2026-11-06T12:34:56Z",
  "command": "STOP",
  "success": true,
  "error": null,
  "relay": "LOCKED",
  "firmware": "version"
}
```

Execution `success` requires the controller to permit the action, the relay
driver to report success, and the final relay state to match the request.
Failure uses a stable error string and reports the observed relay state. Either
message can be delayed or lost before delivery; commands are not retried by
the firmware, and the backend must correlate both phases by `id`. A missing
receipt ACK does not prove that the queued action was canceled.

Badge commands change the hashed RFID allowlist in NVS synchronously. A
positive receipt means the NVS operation succeeded; these commands do not
produce an engine execution event. Possible badge-specific receipt errors are
`INVALID_BADGE_UID`, `BADGE_ALREADY_PRESENT`, `BADGE_CAPACITY_REACHED`,
`BADGE_NOT_FOUND`, `BADGE_STORAGE_UNAVAILABLE`, and `BADGE_UPDATE_FAILED`.
The allowlist currently holds at most two badges. A failed operation does not
produce a success-shaped ACK. Since the command sequence is persisted during
authorization, the backend must use a new, higher sequence even after a
rejected operation. Badge management has the same device root-key privilege as
other signed commands; backend authorization and broker ACLs must restrict it.
Removing a badge clears the current local authentication; the driver must
present an authorized badge again before engine-on authorization is available.

## Telemetry envelope and deduplication

The channel payload is JSON. Its root `deviceId` identifies the device; the
persisted outbox adds an integer `outboxSeq` root property immediately before
publishing, for example:

```json
{
  "outboxSeq": 42,
  "deviceId": "DEVICE-1",
  "vehicleId": "VEH001",
  "timestamp": "2026-11-06T12:34:56Z"
}
```

The stored sequence is monotone and survives reboot. The backend deduplication
key for outbox deliveries is the pair `(deviceId, outboxSeq)`, not command
`seq` and not MQTT packet identifier. The record remains in the SD outbox until
the publish call succeeds; QoS 1 may still result in broker/client redelivery,
so consumers must deduplicate.

Periodic `fuel` and `battery` state snapshots are an exception: they use a
volatile latest-value mailbox and publish directly without `outboxSeq`. A newer
unsent snapshot replaces the older one; a failed publish is retried in RAM, but
a restart before delivery can lose the pending value. Consumers must not require
`outboxSeq` on these two topics, and should treat them as replaceable state
snapshots rather than a durable event history. MQTT QoS 1 redelivery can still
produce duplicates, with no persistent sequence available to deduplicate them.

Channel payloads are currently produced as follows:

* `telemetry`: `deviceId`, `vehicleId`, nullable ISO-8601 UTC `timestamp`,
  nested `gps`, `fuel`, `battery`, `rfid`, `engine`, plus `network`, `sdcard`,
  and `firmware`.
* `gps`: device/vehicle IDs, nullable timestamp, latitude, longitude, altitude,
  speed, course, satellites, `fix`, and `fixAgeMs`.
* `fuel`: device/vehicle IDs, nullable timestamp, liters, percentage, anomaly.
  Published every 30 seconds, including while waiting for a driver badge.
* `battery`: device/vehicle IDs, nullable timestamp, `available`, voltage,
  approximate voltage-derived percentage, and critical flag. Voltage and
  percentage are `null` while unavailable. The percentage is a rough Li-Po
  3S voltage estimate, not a state-of-charge measurement. This channel is sent
  every 30 seconds, including while waiting for a badge. Battery monitoring is
  disabled by default until the pack and INA219 are connected and validated.
  When enabled, the firmware expects an INA219 at I2C address `0x40` and reads
  bus voltage only. Do not route starter-motor current through the module.
* `button`: device/vehicle IDs, nullable timestamp, button name, pressed event,
  stable reason, and pressed state. A physical SOS press is published on
  `fleet/<vehicleId>/button`.
* `alarm`: device/vehicle IDs, nullable timestamp, an alert `type`, a stable
  machine-readable `reason`, severity, and active flag. A physical SOS button
  press is reported as `type: "SOS"` and `reason: "SOS_BUTTON_PRESSED"`.
* `rfid`: event data and authorization result.
* `engine`: relay state and local authorization, or the execution confirmation
  schema above.
* `status`: uptime, free heap, temperature, connectivity/service states,
  nullable timestamp, and firmware.

An invalid/unavailable RTC is represented by JSON `null` for ordinary
telemetry timestamps. Execution events use the same context builder.

## Error codes and policy outcomes

The receipt's `error` is `null` on acceptance; otherwise the current handler
can report `INVALID_PAYLOAD`, `SECURITY_NOT_CONFIGURED`,
`DEVICE_ID_UNAVAILABLE`, `INVALID_COMMAND`, `TIME_REQUIRED`, `EXPIRED`,
`BAD_MAC`, `REPLAY_STATE_UNAVAILABLE`, `REPLAY`,
`REPLAY_STATE_WRITE_FAILED`, `LOCAL_AUTH_REQUIRED`, `INVALID_TOPIC`,
`ENGINE_OFF_REJECTED`, `KILL_MOTION_UNSAFE`, `KILL_REJECTED`,
`KILL_LATCHED`, `ENGINE_ON_REJECTED`, `STATUS_REJECTED`,
`INVALID_BADGE_UID`, `BADGE_ALREADY_PRESENT`, `BADGE_CAPACITY_REACHED`,
`BADGE_NOT_FOUND`, `BADGE_STORAGE_UNAVAILABLE`, `BADGE_UPDATE_FAILED`, or
`UNKNOWN_COMMAND`.
Malformed payloads use `id: "unknown"` and `command: "UNKNOWN"` in the
negative receipt ACK; invalid topics are audited but are not ACKed. The
post-execution confirmation uses controller/relay error codes defined by the
controller and carries the actual relay state.

## Test vectors

These are documentation-only keys and commands. The key is the 32-byte
sequence `00` through `1f`; it is never a device credential. The native
`test_mqtt_command_security` tests use these same canonical strings and MACs.
The evaluation clock is Unix second `1000`.

**Valid, then replayed** (the exact same payload is sent twice; first accepted,
second rejected as `REPLAY`):

```json
{"id":"cmd-valid-001","seq":1,"command":"STOP","timestamp":1000,"mac":"1c84b54cfae68b9b598d1e5dc6d777b1cf1fe0c11674b23d9a81913e101f04f5"}
```

Canonical input:

```text
FORTICO-CMD-V1\nDEVICE-1\ncmd-valid-001\n1\nSTOP\n1000
```

**Expired** (valid signature; 100 seconds old, therefore rejected as
`EXPIRED`):

```json
{"id":"cmd-expired-001","seq":2,"command":"STOP","timestamp":900,"mac":"0c7e0dc999d1a3364182f2c789d9d43a0decadb76957a7de8dc87cf0b1002138"}
```

Canonical input:

```text
FORTICO-CMD-V1\nDEVICE-1\ncmd-expired-001\n2\nSTOP\n900
```
