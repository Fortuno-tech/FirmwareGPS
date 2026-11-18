# MQTT command authentication

The device accepts commands only on its configured `fleet/<vehicle-id>/cmd`
topic. A command payload is a JSON object with these fields:

```json
{
  "id": "command-unique-id",
  "seq": 123,
  "command": "STOP",
  "timestamp": 1794000000,
  "mac": "64 hexadecimal characters"
}
```

The receipt ACK on `fleet/<vehicle-id>/cmd/ack` means only that the command was
received and accepted for processing (or rejected); it does not mean the relay
has executed the action. Its `phase` field is `RECEIVED_ACCEPTED` or
`RECEIVED_REJECTED`. A lost receipt ACK does not cancel an already queued
command.

For relay commands (`STOP`, `ENGINE_OFF`, `KILL`, and `ENGINE_ON`), the
controller publishes a second confirmation on
`fleet/<vehicle-id>/engine` only after `RelayManager` has processed the relay
action. The confirmation is correlated by command `id`:

```json
{
  "event": "command_execution",
  "id": "command-unique-id",
  "deviceId": "device-id",
  "vehicleId": "vehicle-id",
  "timestamp": "2026-11-06T12:34:56Z",
  "command": "ENGINE_ON",
  "success": true,
  "error": null,
  "relay": "ENGAGED",
  "firmware": "version"
}
```

`success` is true only when the controller permits the action, the relay driver
reports success, and the final relay state matches the requested action.
Failures include a stable `error` code and actual `relay` state. The message
uses the telemetry outbox, so a broker outage may delay it; delivery is
at-least-once and consumers should deduplicate using `deviceId` and
`outboxSeq`. Do not infer completion from the receipt ACK.

An accepted `KILL` also clears local authentication and latches engine-on
rejection for the current boot, matching the controller's kill lock. A new
boot is still cut by the normal startup policy.

The command handler's secure constructor requires injection of the provisioned
security service, command-security guard, storage audit service, and local
authentication service. The compatibility constructor fails closed and rejects
commands with `SECURITY_NOT_CONFIGURED`; production startup must use the secure
constructor.

`id` is 1–63 ASCII letters, digits, `_`, or `-`; `seq` is a positive,
strictly increasing unsigned 64-bit number for that device. `command` must be
one of `STOP`, `ENGINE_OFF`, `KILL`, `ENGINE_ON`, `SOS_ACK`, `GET_STATUS`,
`BADGE_ADD`, or `BADGE_REMOVE`. Badge management commands require a `badgeUid`
field in colon-separated hexadecimal notation for a 4-, 7-, or 10-byte UID.
The firmware normalizes hexadecimal letters to uppercase before validating
and signing the UID. Do not include `badgeUid` on other commands.
`mac` is HMAC-SHA256 with that device's provisioned 32-byte root secret; the
firmware contains no production key. MAC input is UTF-8 bytes with no trailing
newline:

```text
FORTICO-CMD-V1\n<device-id>\n<id>\n<seq>\n<command>\n<timestamp-or-hyphen>
```

For `BADGE_ADD` and `BADGE_REMOVE`, append one more LF-separated field
containing the normalized uppercase `badgeUid`. Existing command canonical
strings remain unchanged.

The final field is `-` when `timestamp` is omitted. When present, `timestamp`
is Unix seconds and is covered by the MAC. The
firmware enforces a 60-second absolute validity window only after network time
has synchronized the RTC during the current boot; in that state a timestamp
is mandatory. Without reliable time, sequence persistence and MAC validation
remain mandatory, while timestamp age is not evaluated.

The device persists the highest accepted sequence and a 16-ID sliding history
before performing an action. Repeated IDs within that window and any sequence
not greater than the persisted high-water mark are rejected, including after a
restart. Invalid signatures, expired timestamps, replayed sequences/IDs,
missing replay state, and policy rejections are audited locally when the SD
log is available and emitted through the firmware logger.

Action policy is enforced locally: remote `ENGINE_ON` requires an authorized
RFID badge to remain locally authenticated; `STOP` and `ENGINE_OFF` always
request a relay cut; `KILL` is accepted only with a valid, fresh GPS fix and
reported speed at or below 0.5 km/h.

New firmware no longer seeds a shared RFID UID. Badge records can be added or
removed through either the local serial provisioning window or signed,
non-retained MQTT commands. Remote badge changes use the same per-device
root-key HMAC and anti-replay sequence as other commands; backend authorization
and broker ACLs must therefore restrict who may issue them. Successful
commands are applied to the hashed NVS allowlist before a positive receipt ACK.
Badge-specific errors distinguish duplicates, capacity exhaustion, missing
badges, and storage failures. Startup preserves all stored badges, including
the legacy UID `91:51:E2:06`; it is not seeded into an empty allowlist. Remove
it explicitly through the badge-removal command if it should no longer be
trusted.
Removing a badge also clears the current local authentication, so the driver
must present an authorized badge again before engine-on authorization is
available.

Devices provisioned before this replay-state format have no persisted command
checkpoint and therefore reject remote commands closed until that state is
initialized through an approved provisioning/migration procedure. The MQTT
backend must implement this payload and canonical MAC format before sending
commands.
