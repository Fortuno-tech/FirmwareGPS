from __future__ import annotations

import asyncio
import hashlib
import hmac
import tempfile
import threading
import unittest
from pathlib import Path
from types import SimpleNamespace
from unittest.mock import patch

import httpx

from tools.backend_sim.api import create_app
from tools.backend_sim.database import BackendDatabase
from tools.backend_sim.mqtt_backend import (
    MqttBackendClient,
    expected_subscription_topics,
    parse_inbound_payload,
)
from tools.backend_sim.simulator import BrokerConfig


def test_config() -> BrokerConfig:
    return BrokerConfig(
        host="localhost",
        port=1883,
        tls=False,
        username=None,
        password=None,
        ca_cert=None,
        device_id="DEVICE-1",
        vehicle_id="VEH001",
        hmac_key=bytes(range(32)),
        command_sequence=7,
    )


class BackendDatabaseTests(unittest.TestCase):
    def test_sequence_and_command_state_survive_database_reopen(self) -> None:
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "backend.sqlite3"
            database = BackendDatabase(path)
            sequence = database.reserve_sequence(7)
            self.assertEqual(sequence, 7)
            payload = {
                "id": "cmd-1",
                "seq": sequence,
                "command": "STOP",
                "mac": "a" * 64,
            }
            database.save_command(
                "cmd-1", sequence, "DEVICE-1", "VEH001", "STOP", payload
            )

            reopened = BackendDatabase(path)
            self.assertEqual(reopened.reserve_sequence(1), 8)
            reopened.update_publish_status("cmd-1", "PUBLISHED")
            reopened.record_event(
                "fleet/VEH001/cmd/ack",
                {
                    "id": "cmd-1",
                    "phase": "RECEIVED_ACCEPTED",
                    "success": True,
                    "error": None,
                },
            )
            reopened.update_publish_status("cmd-1", "PUBLISHED")
            command = reopened.get_command("cmd-1")
            self.assertIsNotNone(command)
            assert command is not None
            self.assertEqual(command["status"], "RECEIVED_ACCEPTED")
            self.assertEqual(command["result"]["id"], "cmd-1")

            reopened.record_event(
                "fleet/VEH001/engine",
                {
                    "event": "command_execution",
                    "id": "cmd-1",
                    "success": False,
                    "error": "RELAY_FAILURE",
                },
            )
            command = reopened.get_command("cmd-1")
            assert command is not None
            self.assertEqual(command["status"], "EXECUTED_FAILURE")
            self.assertEqual(command["error"], "RELAY_FAILURE")
            reopened.record_event(
                "fleet/VEH001/cmd/ack",
                {
                    "id": "cmd-1",
                    "phase": "RECEIVED_ACCEPTED",
                    "success": True,
                    "error": None,
                },
            )
            command = reopened.get_command("cmd-1")
            assert command is not None
            self.assertEqual(command["status"], "EXECUTED_FAILURE")

    def test_inbound_events_keep_identity_diagnostics_and_raw_invalid_payloads(self) -> None:
        with tempfile.TemporaryDirectory() as directory:
            database = BackendDatabase(Path(directory) / "backend.sqlite3")
            mismatched, diagnostic = parse_inbound_payload(
                b'{"deviceId":"OTHER","vehicleId":"VEH001","event":"test"}',
                "DEVICE-1",
                "VEH001",
            )
            self.assertEqual(mismatched["deviceId"], "OTHER")
            self.assertIn("deviceId does not match", diagnostic or "")
            database.record_event(
                "fleet/VEH001/status", mismatched, diagnostic
            )

            invalid, invalid_diagnostic = parse_inbound_payload(
                b"\xffnot-json", "DEVICE-1", "VEH001"
            )
            self.assertEqual(invalid["_rawPayload"], "\ufffdnot-json")
            self.assertEqual(invalid_diagnostic, "Payload is not valid JSON")
            database.record_event(
                "fleet/VEH001/status", invalid, invalid_diagnostic
            )

            events = database.list_events()
            self.assertEqual(len(events), 2)
            self.assertIn("deviceId does not match", events[1]["diagnostic"])
            self.assertEqual(events[0]["payload"]["_rawPayload"], "\ufffdnot-json")

    def test_battery_history_filters_topic_and_returns_latest_samples(self) -> None:
        with tempfile.TemporaryDirectory() as directory:
            database = BackendDatabase(Path(directory) / "backend.sqlite3")
            database.record_event(
                "fleet/VEH001/battery", {"available": True, "percentage": 50.0}
            )
            database.record_event(
                "fleet/VEH001/status", {"mqtt_connected": True}
            )
            database.record_event(
                "fleet/VEH001/battery", {"available": True, "percentage": 49.0}
            )

            samples = database.list_battery_history("VEH001", limit=1)

            self.assertEqual(len(samples), 1)
            self.assertEqual(samples[0]["topic"], "fleet/VEH001/battery")
            self.assertEqual(samples[0]["payload"]["percentage"], 49.0)


class BackendApiTests(unittest.TestCase):
    def test_api_requires_key_and_checks_command_confirmation(self) -> None:
        async def run() -> None:
            with tempfile.TemporaryDirectory() as directory:
                app = create_app(
                    config=test_config(),
                    database_path=str(Path(directory) / "api.sqlite3"),
                    api_token="test-api-token-that-is-long-enough",
                    start_mqtt=False,
                )
                async with app.router.lifespan_context(app):
                    async with httpx.AsyncClient(
                        transport=httpx.ASGITransport(app=app),
                        base_url="http://test",
                    ) as client:
                        self.assertEqual(
                            (await client.get("/api/status")).status_code, 401
                        )
                        response = await client.get(
                            "/api/status",
                            headers={
                                "X-API-Key": "test-api-token-that-is-long-enough"
                            },
                        )
                        self.assertEqual(response.status_code, 200)
                        self.assertFalse(response.json()["mqtt_connected"])
                        self.assertFalse(
                            response.json()["mqtt_subscriptions_ready"]
                        )
                        self.assertEqual(
                            response.json()["command_topic"],
                            "fleet/VEH001/cmd",
                        )

                        relay_command = await client.post(
                            "/api/commands",
                            headers={
                                "X-API-Key": "test-api-token-that-is-long-enough"
                            },
                            json={"command": "STOP"},
                        )
                        self.assertEqual(relay_command.status_code, 422)

                        missing_badge = await client.post(
                            "/api/commands",
                            headers={
                                "X-API-Key": "test-api-token-that-is-long-enough"
                            },
                            json={"command": "BADGE_ADD"},
                        )
                        self.assertEqual(missing_badge.status_code, 422)

        asyncio.run(run())

    def test_api_battery_history_requires_key_and_returns_samples(self) -> None:
        async def run() -> None:
            with tempfile.TemporaryDirectory() as directory:
                app = create_app(
                    config=test_config(),
                    database_path=str(Path(directory) / "api.sqlite3"),
                    api_token="test-api-token-that-is-long-enough",
                    start_mqtt=False,
                )
                async with app.router.lifespan_context(app):
                    runtime = app.state.runtime
                    runtime.database.record_event(
                        "fleet/VEH001/battery",
                        {
                            "available": True,
                            "voltage": 12.1,
                            "percentage": 76.2,
                        },
                    )
                    async with httpx.AsyncClient(
                        transport=httpx.ASGITransport(app=app),
                        base_url="http://test",
                    ) as client:
                        unauthorized = await client.get(
                            "/api/battery/history"
                        )
                        self.assertEqual(unauthorized.status_code, 401)
                        response = await client.get(
                            "/api/battery/history",
                            headers={
                                "X-API-Key": "test-api-token-that-is-long-enough"
                            },
                        )
                        self.assertEqual(response.status_code, 200)
                        self.assertEqual(
                            response.json()[0]["payload"]["percentage"], 76.2
                        )

        asyncio.run(run())

    def test_api_signs_and_publishes_command_and_persists_receipt(self) -> None:
        class FakeMqtt:
            instances: list["FakeMqtt"] = []

            def __init__(self, config: BrokerConfig, database: BackendDatabase) -> None:
                self.published: list[tuple[str, dict[str, object]]] = []
                self.__class__.instances.append(self)

            @property
            def connected(self) -> bool:
                return True

            def start(self) -> None:
                pass

            def stop(self) -> None:
                pass

            def publish_command(
                self, vehicle_id: str, payload: dict[str, object]
            ) -> None:
                self.published.append((vehicle_id, payload))

        async def run() -> None:
            with tempfile.TemporaryDirectory() as directory:
                app = create_app(
                    config=test_config(),
                    database_path=str(Path(directory) / "api.sqlite3"),
                    api_token="test-api-token-that-is-long-enough",
                )
                async with app.router.lifespan_context(app):
                    async with httpx.AsyncClient(
                        transport=httpx.ASGITransport(app=app),
                        base_url="http://test",
                    ) as client:
                        response = await client.post(
                            "/api/commands",
                            headers={
                                "X-API-Key": "test-api-token-that-is-long-enough"
                            },
                            json={"command": "BADGE_ADD", "badgeUid": "12:34:ab:cd"},
                        )
                        self.assertEqual(response.status_code, 201)
                        record = response.json()
                        self.assertEqual(record["sequence"], 7)
                        self.assertEqual(record["status"], "PUBLISHED")
                        self.assertEqual(record["payload"]["badgeUid"], "12:34:AB:CD")
                        canonical = (
                            "FORTICO-CMD-V1\nDEVICE-1\n"
                            f"{record['id']}\n7\nBADGE_ADD\n"
                            f"{record['payload']['timestamp']}\n12:34:AB:CD"
                        ).encode("ascii")
                        expected_mac = hmac.new(
                            bytes(range(32)), canonical, hashlib.sha256
                        ).hexdigest()
                        self.assertEqual(record["payload"]["mac"], expected_mac)
                        self.assertEqual(FakeMqtt.instances[-1].published[0][0], "VEH001")

        FakeMqtt.instances.clear()
        with patch("tools.backend_sim.api.MqttBackendClient", FakeMqtt):
            asyncio.run(run())


class MqttMonitoringTests(unittest.TestCase):
    def test_subscribes_to_every_current_firmware_output_topic(self) -> None:
        self.assertEqual(
            expected_subscription_topics("VEH001"),
            (
                "fleet/VEH001/cmd/ack",
                "fleet/VEH001/engine",
                "fleet/VEH001/telemetry",
                "fleet/VEH001/gps",
                "fleet/VEH001/fuel",
                "fleet/VEH001/battery",
                "fleet/VEH001/button",
                "fleet/VEH001/rfid",
                "fleet/VEH001/alarm",
                "fleet/VEH001/status",
            ),
        )

    def test_subscription_status_waits_for_broker_grants(self) -> None:
        class FakeBroker:
            def __init__(self) -> None:
                self.requested_topics = []

            def subscribe(self, topics):
                self.requested_topics = topics
                return 0, 42

            def is_connected(self) -> bool:
                return True

        backend = object.__new__(MqttBackendClient)
        backend._mqtt = SimpleNamespace(MQTT_ERR_SUCCESS=0)
        backend._config = test_config()
        backend._expected_topics = expected_subscription_topics("VEH001")
        backend._state_lock = threading.Lock()
        backend._subscription_status = {
            topic: "not_connected" for topic in backend._expected_topics
        }
        backend._pending_subscriptions = {}
        backend._last_error = None
        backend._received_count = 0
        backend._last_message_at = None
        backend._client = FakeBroker()

        backend._on_connect(backend._client, None, None, 0, None)
        self.assertEqual(
            backend._client.requested_topics,
            [(topic, 1) for topic in backend._expected_topics],
        )
        self.assertFalse(backend.status["subscriptions_ready"])

        backend._on_subscribe(
            None,
            None,
            42,
            [0] * len(backend._expected_topics),
            None,
        )
        self.assertTrue(backend.status["subscriptions_ready"])


if __name__ == "__main__":
    unittest.main()
