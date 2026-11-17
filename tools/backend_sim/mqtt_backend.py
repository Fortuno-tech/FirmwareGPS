from __future__ import annotations

import json
import logging
import sqlite3
import ssl
import uuid
from typing import Any

from .database import BackendDatabase
from .simulator import BrokerConfig, _topic


LOGGER = logging.getLogger("firmwaregps.backend.mqtt")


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
        self._client.on_message = self._on_message

    @property
    def connected(self) -> bool:
        return self._client.is_connected()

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

    def _on_connect(
        self,
        client: Any,
        userdata: Any,
        flags: Any,
        reason_code: Any,
        properties: Any,
    ) -> None:
        if getattr(reason_code, "is_failure", False):
            LOGGER.error("Broker rejected MQTT connection: %s", reason_code)
            return
        topics = [
            (_topic(self._config.vehicle_id, channel), 1)
            for channel in ("cmd/ack", "engine", "telemetry")
        ]
        result, _ = client.subscribe(topics)
        if result != self._mqtt.MQTT_ERR_SUCCESS:
            LOGGER.error("MQTT broker rejected subscription request: rc=%s", result)
            return
        LOGGER.info("MQTT connected; subscribed to %s", ", ".join(t for t, _ in topics))

    def _on_message(
        self, client: Any, userdata: Any, message: Any
    ) -> None:
        try:
            payload = json.loads(message.payload.decode("utf-8"))
        except (UnicodeDecodeError, json.JSONDecodeError):
            LOGGER.warning("Discarded invalid JSON received on %s", message.topic)
            return
        if not isinstance(payload, dict):
            LOGGER.warning("Discarded non-object MQTT payload received on %s", message.topic)
            return
        if (
            payload.get("vehicleId") != self._config.vehicle_id
            or payload.get("deviceId") != self._config.device_id
        ):
            LOGGER.warning("Discarded MQTT payload with unexpected device identity on %s", message.topic)
            return
        try:
            self._database.record_event(message.topic, payload)
        except (OSError, ValueError, RuntimeError, sqlite3.Error):
            LOGGER.exception("Could not persist MQTT message received on %s", message.topic)
