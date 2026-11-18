# FirmwareGPS MQTT backend simulator

## First local backend (API + SQLite + web interface)

The package also provides a small single-device backend. It publishes signed
commands, subscribes to every currently published firmware channel, stores
command history and received MQTT messages in SQLite, and serves a web page at
`http://127.0.0.1:8000/`. The page shows broker connection and per-topic
subscription status, command receipts, execution results, and inbound payloads.
Keep it bound to localhost for this first version; it has no user-management
or production deployment layer.

Run the following PowerShell commands from the repository root. If the prompt
is currently in `tools\backend_sim`, first run `Set-Location ..\..`.

Install the dependencies:

```powershell
if (-not (Test-Path .venv\Scripts\python.exe)) { python -m venv .venv }
.\.venv\Scripts\python.exe -m pip install -r tools\backend_sim\requirements.txt
```

Configure a test broker and the identity/key matching a test device. `HMAC_KEY`
is the device's 32-byte root key encoded as 64 hex characters. Never use a
production key for local testing.

```powershell
$env:MQTT_HOST = "localhost"
$env:MQTT_PORT = "1883"
$env:MQTT_TLS = "false"
$env:DEVICE_ID = "DEVICE-1"
$env:VEHICLE_ID = "VEH001"
$env:HMAC_KEY = "<64-hex-character test key>"
$env:COMMAND_SEQUENCE = "1"
$env:BACKEND_API_TOKEN = (.\.venv\Scripts\python.exe -c "import secrets; print(secrets.token_urlsafe(32))").Trim()
$env:BACKEND_API_TOKEN
$env:BACKEND_DATABASE = "tools\backend_sim\backend.sqlite3"
.\.venv\Scripts\python.exe -m uvicorn tools.backend_sim.api:app --host 127.0.0.1 --port 8000
```

Open `http://127.0.0.1:8000/` and paste the API token into the connection
field. The UI can send all commands in the firmware contract and shows receipt
ACKs and execution results as separate statuses. Relay commands require an
explicit confirmation in the UI and API. Badge commands require a colon-
separated 4-, 7-, or 10-byte UID.

The API uses `X-API-Key` authentication:

| Method | Path | Purpose |
|---|---|---|
| `GET` | `/api/status` | MQTT status and configured device identity |
| `POST` | `/api/commands` | Sign, persist, and publish a command |
| `GET` | `/api/commands` | Recent command history |
| `GET` | `/api/commands/{id}` | Command receipt/execution state |
| `GET` | `/api/events` | Recent messages from every subscribed firmware channel |
| `GET` | `/api/battery/history` | Recent battery samples for the dashboard curve |

`GET /api/status` also reports the exact command topic, expected output-topic
subscriptions, HiveMQ connection settings (never credentials), subscription
grant/rejection states, and the number/time of received messages. Inbound
messages with invalid JSON or unexpected device identity are retained with a
diagnostic instead of being silently discarded.

The dashboard battery curve uses samples received on the firmware's `battery`
topic. The firmware currently estimates percentage linearly from voltage for a
3S LiPo pack; this is an indicative voltage-based estimate, not coulomb counting.
Battery monitoring and power-management sleep are separate feature flags.

`COMMAND_SEQUENCE` sets the first sequence only when the SQLite database is
new. Thereafter the sequence is persisted and incremented before publishing.
For an existing device with no database yet, set it higher than that device's
last accepted command sequence. If publishing is unconfirmed, check command
history before retrying: the broker may have received the original message.

This MVP configures one device per process and stores its secret only in the
environment. SQLite is local; use TLS and broker credentials for non-local
brokers. Do not expose this development server directly to a network. A
production deployment still needs managed secret storage, user identities and
roles, encrypted transport to the web/API, multi-device configuration,
operational backups, and monitoring.

## Simulator

This Python 3 command-line scenario tool publishes non-retained QoS 1 commands
on `fleet/<VEHICLE_ID>/cmd`, signs them with the contract's HMAC-SHA256
canonical input, and listens for `cmd/ack`, `engine`, and `telemetry`. The API
backend above subscribes to every current firmware output channel. Telemetry
deliveries in the CLI simulator are deduplicated in-process using exactly
`(deviceId, outboxSeq)`.

## Configure

Install the requirements (the MQTT-only simulator itself needs just `paho-mqtt`):

```powershell
.\.venv\Scripts\python.exe -m pip install -r tools\backend_sim\requirements.txt
```

Set the broker and test identity from the shell. `HMAC_TEST_KEY` must be a
32-byte test key encoded as 64 hex characters; use a test-only device key, not
a production credential.

```powershell
$env:MQTT_HOST = "localhost"
$env:MQTT_PORT = "1883"
$env:MQTT_TLS = "false"
$env:MQTT_USERNAME = ""
$env:MQTT_PASSWORD = ""
$env:DEVICE_ID = "DEVICE-1"
$env:VEHICLE_ID = "VEH001"
$env:HMAC_TEST_KEY = "<64-hex-character test key>"
$env:COMMAND_SEQUENCE = "1"
```

Alternatively, set `MQTT_BROKER_URL` to `mqtt://host:1883` or
`mqtts://host:8883`. `MQTT_HOST`/`MQTT_PORT` override URL values; `MQTT_TLS`
overrides the URL's TLS default. `MQTT_USER` is accepted as an alias for
`MQTT_USERNAME`. For a private TLS CA, set `MQTT_TLS_CA_CERT` to its PEM path.
TLS certificate and hostname verification remain enabled.

## Mosquitto

Run Mosquitto locally with its default listener (`mosquitto -v`) or configure a
test-only listener with credentials as appropriate. For a default local broker,
use the configuration above, then attach the simulator and a test device to the
same broker:

```powershell
.\.venv\Scripts\python.exe -m tools.backend_sim --scenario valid
```

The simulator publishes only after all three response subscriptions are active.
Ensure the device is online and accepts commands for the configured vehicle ID.

## Current firmware and HiveMQ Cloud

The firmware subscribes only to `fleet/<vehicleId>/cmd` (QoS 1, non-retained).
It accepts signed JSON commands; publishing plain text or unsigned JSON will
not execute them. The backend publishes to this exact topic and listens on all
currently published device channels:
`cmd/ack`, `engine`, `telemetry`, `gps`, `fuel`, `battery`, `button`, `rfid`,
`alarm`, and `status`.

The most recent firmware log supplied for this project reports these provisioned
identities:

```text
vehicleId = FORTICO_Firmware
deviceId  = FORTICO_fleet
```

Use the values actually printed by the device at boot; the provisioned values
override firmware defaults. The backend `HMAC_KEY` must be the same 32-byte
root key provisioned on that device, encoded as 64 hex characters. Do not put
the production key in source control. The initial `COMMAND_SEQUENCE` must be
greater than the device's last accepted command sequence; SQLite then persists
and increments it.

Configure a dedicated HiveMQ Cloud test user with permissions for the command
topic and all output topics. The device user needs to subscribe to
`fleet/FORTICO_Firmware/cmd` and publish its channels; the backend user needs
to publish to `fleet/FORTICO_Firmware/cmd` and subscribe to the explicit output
topics listed above. Avoid granting the backend a wildcard subscription that
also includes `/cmd`, so it does not display its own command publications as
device messages.
Restrict these permissions to the test device where possible.

Set the cluster hostname, TLS listener, and dedicated test account in the
PowerShell session (run from the repository root; replace placeholders
locally and do not commit credentials):

```powershell
$env:MQTT_HOST = "<exact cluster hostname from HiveMQ Cloud>"
$env:MQTT_PORT = "8883"
$env:MQTT_TLS = "true"
$env:MQTT_USERNAME = "<test-account>"
$env:MQTT_PASSWORD = "<test-password>"
$env:VEHICLE_ID = "FORTICO_Firmware"
$env:DEVICE_ID = "FORTICO_fleet"
$env:HMAC_KEY = "<64-hex-character test-device root key>"
$env:COMMAND_SEQUENCE = "100000" # Replace with a number greater than the device's last accepted sequence
$env:BACKEND_API_TOKEN = (.\.venv\Scripts\python.exe -c "import secrets; print(secrets.token_urlsafe(32))").Trim()
$env:BACKEND_API_TOKEN
$env:BACKEND_DATABASE = "tools\backend_sim\backend.sqlite3"
.\.venv\Scripts\python.exe -m uvicorn tools.backend_sim.api:app --host 127.0.0.1 --port 8000
```

If the cluster requires a non-system CA bundle, set `MQTT_TLS_CA_CERT` to the
PEM file. Do not disable certificate verification.
Open `http://127.0.0.1:8000/`, enter the API token displayed by the
`$env:BACKEND_API_TOKEN` command, and wait until the output-topic subscriptions show
`subscribed`. Start with `GET_STATUS`; use relay commands only on a safe test
vehicle. An MQTT PUBACK means HiveMQ accepted the publication, not that the
firmware received or executed it. Confirm the separate device ACK and
`command_execution` event in the dashboard.

If the firmware log still contains repeated
`[SIM7600][SLOW_AT] ... command=AT` and
`initialisation modem echouee`, it has not reached MQTT: no backend configuration
can deliver commands until the modem answers AT and the firmware connects to
HiveMQ. If the device is online but no ACK appears, check the exact vehicle
topic, HiveMQ ACLs, the device root key, the device ID, and a sequence higher
than the device's persisted sequence. A `RECEIVED_REJECTED` ACK in the UI means
the MQTT delivery worked; inspect its `error` field for the firmware rejection
reason.

## Scenarios

```powershell
.\.venv\Scripts\python.exe -m tools.backend_sim --scenario valid
.\.venv\Scripts\python.exe -m tools.backend_sim --scenario replay
.\.venv\Scripts\python.exe -m tools.backend_sim --scenario expired
.\.venv\Scripts\python.exe -m tools.backend_sim --scenario invalid_signature
.\.venv\Scripts\python.exe -m tools.backend_sim --scenario unauthorized_action
.\.venv\Scripts\python.exe -m tools.backend_sim --scenario decreasing_sequence
.\.venv\Scripts\python.exe -m tools.backend_sim --scenario kill_no_valid_gps
.\.venv\Scripts\python.exe -m tools.backend_sim --scenario all
```

The scenarios expect these receipt outcomes from the contract:

| Scenario | Expected receipt |
|---|---|
| `valid` | `RECEIVED_ACCEPTED`, `error: null`, followed by execution confirmation |
| `replay` | First accepted, identical second payload `RECEIVED_REJECTED`, `REPLAY` |
| `expired` | `RECEIVED_REJECTED`, `EXPIRED` |
| `invalid_signature` | `RECEIVED_REJECTED`, `BAD_MAC` |
| `unauthorized_action` | `RECEIVED_REJECTED`, `LOCAL_AUTH_REQUIRED` for `ENGINE_ON` without local auth |
| `decreasing_sequence` | Higher sequence accepted, lower sequence rejected with `REPLAY` |
| `kill_no_valid_gps` | `RECEIVED_REJECTED`, `KILL_MOTION_UNSAFE` |

Use a test device with a reliable clock for timestamp scenarios. `COMMAND_SEQUENCE`
must be greater than the device's last accepted command sequence; reset the test
device's replay state or choose a higher value before each independent run.
`all` uses consecutive values starting at `COMMAND_SEQUENCE` and is intended for
a fresh test device. The KILL scenario cannot control GPS: run it only when the
device has no valid recent GPS fix, as the expected firmware policy requires.
The `unauthorized_action` case likewise assumes no active local authentication.
Accepted STOP commands require an execution confirmation before the scenario
passes; rejected commands are checked against the receipt phase and error.

Telemetry is reported as `new` or `duplicate` by `(deviceId, outboxSeq)`; this
in-memory demonstration is reset when the simulator exits and is not a
persistent production backend.

## Pure-logic tests

No broker is needed:

```powershell
.\.venv\Scripts\python.exe -m unittest discover -s tools\backend_sim\tests -v
```
