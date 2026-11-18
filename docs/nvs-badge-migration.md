# NVS badge whitelist migration

The deployed legacy blob format is a `uint32_t` badge count followed by two
32-byte badge digests. The versioned target format is `magic` (`0x46525431`),
`version` (`1`), a `uint16_t` count, then the same two digest slots. Historical
firmware source used this legacy layout with the 32-byte `SecurityService`
badge hash.

Migration is controlled by `FORTICO_ENABLE_NVS_MIGRATION`, default `0`
(disabled). It can also be explicitly enabled by the `StorageService`
constructor for controlled rollout and software tests. When enabled, startup
promotes the legacy blob to version 1 without changing its badge entries; the
update is idempotent if startup runs again. Unknown, malformed versioned data
or an invalid legacy count fails storage startup closed.

When disabled, the legacy blob remains readable/writable in its original
format. Startup no longer removes the previously shared UID
`91:51:E2:06`. If that UID is already in NVS, it remains authorized across
reboots; an operator must explicitly remove it with the badge-removal flow if
it should no longer be trusted. The migration does not add a credential,
secret, or default badge. Enabling the format flag requires a staged rollout
and a recovery plan.

Native tests cover legacy and versioned blobs, repeated migration, an empty
NVS namespace, disabled-by-default format behavior, and preservation of the
legacy shared UID across restart. They do not prove compatibility with every
field-provisioned NVS image; collect representative backups before enabling
migration on deployed vehicles.
