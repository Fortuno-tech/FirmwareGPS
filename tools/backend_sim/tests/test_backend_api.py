from __future__ import annotations

import asyncio
import hashlib
import hmac
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

import httpx

from tools.backend_sim.api import create_app
from tools.backend_sim.database import BackendDatabase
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


if __name__ == "__main__":
    unittest.main()
