from __future__ import annotations

import json
import logging
import sqlite3
import ssl
import threading
import time
import uuid
from typing import Any

from .database import BackendDatabase
from .simulator import BrokerConfig, DEVICE_PUBLISHED_CHANNELS, _topic


LOGGER = logging.getLogger("firmwaregps.backend.mqtt")


def expected_subscription_topics(vehicle_id: str) -> tuple[str, ...]:
    return tuple(
        _topic(vehicle_id, channel) for channel in DEVICE_PUBLISHED_CHANNELS
    )


def parse_inbound_payload(
    raw_payload: bytes, expected_device_id: str, expected_vehicle_id: str
) -> tuple[dict[str, Any], str | None]:
    text = raw_payload.decode("utf-8", errors="replace")
    try:
        decoded = json.loads(text)
    except json.JSONDecodeError:
        return {"_rawPayload": text}, "Payload is not valid JSON"

    if not isinstance(decoded, dict):
        return (
            {"_rawPayload": text, "_decodedValue": decoded},
            "JSON payload root is not an object",
        )

    identity_errors = []
    if decoded.get("deviceId") != expected_device_id:
        identity_errors.append("deviceId does not match backend configuration")
    if decoded.get("vehicleId") != expected_vehicle_id:
        identity_errors.append("vehicleId does not match backend configuration")
    return decoded, "; ".join(identity_errors) or None


class MqttBackendClient:
    def __init__(self, config: BrokerConfig, database: BackendDatabase) -> None:
        try:
            import paho.mqtt.client as mqtt
        except ImportError as exc:
            raise RuntimeError(
                "Missing dependency; install tools/backend_sim/requirements.txt"
            ) from exc

        self._mqtt = mqtt
        self._config = config
        self._database = database
        self._expected_topics = expected_subscription_topics(config.vehicle_id)
        self._state_lock = threading.Lock()
        self._subscription_status = {
            topic: "not_connected" for topic in self._expected_topics
        }
        self._pending_subscriptions: dict[int, tuple[str, ...]] = {}
        self._last_error: str | None = None
        self._received_count = 0
        self._last_message_at: float | None = None
        self._client = mqtt.Client(
            callback_api_version=mqtt.CallbackAPIVersion.VERSION2,
            client_id=f"firmwaregps-backend-{uuid.uuid4().hex[:12]}",
        )
        if config.username is not None or config.password is not None:
            self._client.username_pw_set(config.username, config.password)
        if config.tls:
            self._client.tls_set(
                ca_certs=config.ca_cert,
                cert_reqs=ssl.CERT_REQUIRED,
                tls_version=ssl.PROTOCOL_TLS_CLIENT,
            )
        self._client.reconnect_delay_set(min_delay=1, max_delay=30)
        self._client.on_connect = self._on_connect
        self._client.on_subscribe = self._on_subscribe
        self._client.on_disconnect = self._on_disconnect
        self._client.on_message = self._on_message

    @property
    def connected(self) -> bool:
        return self._client.is_connected()

    @property
    def status(self) -> dict[str, Any]:
        connected = self.connected
        with self._state_lock:
            subscriptions = [
                {"topic": topic, "status": state}
                for topic, state in self._subscription_status.items()
            ]
            return {
                "connected": connected,
                "subscriptions_ready": connected and all(
                    item["status"] == "subscribed" for item in subscriptions
                ),
                "subscriptions": subscriptions,
                "last_error": self._last_error,
                "received_count": self._received_count,
                "last_message_at": self._last_message_at,
            }

    def start(self) -> None:
        self._client.connect_async(
            self._config.host, self._config.port, keepalive=60
        )
        self._client.loop_start()

    def stop(self) -> None:
        self._client.disconnect()
        self._client.loop_stop()

    def publish_command(
        self, vehicle_id: str, payload: dict[str, Any]
    ) -> None:
        if not self.connected:
            raise ConnectionError("MQTT broker is not connected")
        info = self._client.publish(
            _topic(vehicle_id, "cmd"),
            payload=json.dumps(payload, separators=(",", ":")).encode("utf-8"),
            qos=1,
            retain=False,
        )
        if info.rc != self._mqtt.MQTT_ERR_SUCCESS:
            raise RuntimeError(f"MQTT publish failed with code {info.rc}")
        info.wait_for_publish(timeout=10)
        if not info.is_published():
            raise TimeoutError("Timed out waiting for MQTT QoS 1 publish acknowledgement")

    @staticmethod
    def _reason_code_failed(reason_code: Any) -> bool:
        is_failure = getattr(reason_code, "is_failure", None)
        if is_failure is not None:
            return bool(is_failure)
        try:
            return int(reason_code) >= 128
        except (TypeError, ValueError):
            return False

    def _on_connect(
        self,
        client: Any,
        userdata: Any,
        flags: Any,
        reason_code: Any,
        properties: Any,
    ) -> None:
        if self._reason_code_failed(reason_code):
            error = f"Broker rejected MQTT connection: {reason_code}"
            with self._state_lock:
                self._last_error = error
            LOGGER.error("%s", error)
            return
        with self._state_lock:
            self._last_error = None
            self._subscription_status = {
                topic: "pending" for topic in self._expected_topics
            }
        result, message_id = client.subscribe(
            [(topic, 1) for topic in self._expected_topics]
        )
        if result != self._mqtt.MQTT_ERR_SUCCESS:
            error = f"MQTT broker rejected subscription request: rc={result}"
            with self._state_lock:
                self._last_error = error
                self._subscription_status = {
                    topic: "request_failed" for topic in self._expected_topics
                }
            LOGGER.error("%s", error)
            return
        with self._state_lock:
            self._pending_subscriptions[message_id] = self._expected_topics
        LOGGER.info(
            "MQTT connected; requested subscriptions: %s",
            ", ".join(self._expected_topics),
        )

    def _on_subscribe(
        self,
        client: Any,
        userdata: Any,
        message_id: int,
        reason_codes: Any,
        properties: Any,
    ) -> None:
        del client, userdata, properties
        with self._state_lock:
            topics = self._pending_subscriptions.pop(message_id, ())
            errors = []
            for index, topic in enumerate(topics):
                if index >= len(reason_codes):
                    self._subscription_status[topic] = "missing_ack"
                    errors.append(f"{topic}: missing SUBACK result")
                    continue
                reason_code = reason_codes[index]
                if self._reason_code_failed(reason_code):
                    state = f"rejected ({reason_code})"
                    errors.append(f"{topic}: {state}")
                else:
                    state = "subscribed"
                self._subscription_status[topic] = state
            if errors:
                self._last_error = "Subscription failure: " + "; ".join(errors)
                LOGGER.error("%s", self._last_error)
            else:
                self._last_error = None
                LOGGER.info("HiveMQ granted all firmware telemetry subscriptions")

    def _on_disconnect(
        self,
        client: Any,
        userdata: Any,
        disconnect_flags: Any,
        reason_code: Any,
        properties: Any,
    ) -> None:
        del client, userdata, disconnect_flags, properties
        with self._state_lock:
            self._subscription_status = {
                topic: "not_connected" for topic in self._expected_topics
            }
            if self._reason_code_failed(reason_code):
                self._last_error = f"MQTT disconnected: {reason_code}"

    def _on_message(
        self, client: Any, userdata: Any, message: Any
    ) -> None:
        del client, userdata
        payload, diagnostic = parse_inbound_payload(
            message.payload, self._config.device_id, self._config.vehicle_id
        )
        received_at = time.time()
        with self._state_lock:
            self._received_count += 1
            self._last_message_at = received_at
        if diagnostic:
            LOGGER.warning("MQTT message on %s: %s", message.topic, diagnostic)
        try:
            self._database.record_event(message.topic, payload, diagnostic)
        except (OSError, ValueError, RuntimeError, sqlite3.Error):
            LOGGER.exception("Could not persist MQTT message received on %s", message.topic)
