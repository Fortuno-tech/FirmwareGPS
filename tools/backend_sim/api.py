from __future__ import annotations

import hmac
import logging
import os
import re
import sqlite3
import time
import uuid
from contextlib import asynccontextmanager
from dataclasses import dataclass
from pathlib import Path
from typing import Any, AsyncIterator

from fastapi import Depends, FastAPI, Header, HTTPException, Query
from fastapi.responses import HTMLResponse
from pydantic import BaseModel, Field

from .database import BackendDatabase
from .mqtt_backend import MqttBackendClient
from .simulator import (
    BADGE_COMMANDS,
    COMMANDS,
    BrokerConfig,
    ConfigurationError,
    build_command,
)


LOGGER = logging.getLogger("firmwaregps.backend")
RELAY_COMMANDS = {"STOP", "ENGINE_OFF", "KILL", "ENGINE_ON"}
BADGE_UID_PATTERN = re.compile(
    r"^(?:[0-9A-Fa-f]{2}:){3}(?:[0-9A-Fa-f]{2})$|"
    r"^(?:[0-9A-Fa-f]{2}:){6}(?:[0-9A-Fa-f]{2})$|"
    r"^(?:[0-9A-Fa-f]{2}:){9}(?:[0-9A-Fa-f]{2})$"
)


@dataclass
class BackendRuntime:
    config: BrokerConfig
    api_token: str
    database: BackendDatabase
    mqtt: MqttBackendClient | None


class CommandSubmission(BaseModel):
    command: str
    badge_uid: str | None = Field(default=None, alias="badgeUid")
    confirmed: bool = False


def create_app(
    *,
    config: BrokerConfig | None = None,
    database_path: str | None = None,
    api_token: str | None = None,
    start_mqtt: bool = True,
) -> FastAPI:
    @asynccontextmanager
    async def lifespan(app: FastAPI) -> AsyncIterator[None]:
        try:
            effective_config = config or BrokerConfig.from_env()
        except ConfigurationError as exc:
            raise RuntimeError(str(exc)) from exc
        token = api_token or os.environ.get("BACKEND_API_TOKEN")
        if not token or len(token) < 24:
            raise RuntimeError(
                "Set BACKEND_API_TOKEN to a random value of at least 24 characters"
            )
        db_path = database_path or os.environ.get(
            "BACKEND_DATABASE",
            str(Path(__file__).with_name("backend.sqlite3")),
        )
        database = BackendDatabase(db_path)
        mqtt = MqttBackendClient(effective_config, database) if start_mqtt else None
        app.state.runtime = BackendRuntime(
            effective_config, token, database, mqtt
        )
        try:
            if mqtt is not None:
                mqtt.start()
            yield
        finally:
            runtime: BackendRuntime | None = app.state.runtime
            try:
                if runtime is not None and runtime.mqtt is not None:
                    runtime.mqtt.stop()
            finally:
                app.state.runtime = None

    app = FastAPI(
        title="FirmwareGPS backend", version="0.1.0", lifespan=lifespan
    )
    app.state.runtime = None

    def runtime_or_error() -> BackendRuntime:
        runtime: BackendRuntime | None = app.state.runtime
        if runtime is None:
            raise HTTPException(status_code=503, detail="Backend is not initialized")
        return runtime

    def authorize(x_api_key: str | None = Header(default=None)) -> None:
        runtime = runtime_or_error()
        if x_api_key is None or not hmac.compare_digest(
            x_api_key, runtime.api_token
        ):
            raise HTTPException(status_code=401, detail="Invalid API key")

    @app.get("/", response_class=HTMLResponse, include_in_schema=False)
    def index() -> str:
        return Path(__file__).with_name("index.html").read_text(encoding="utf-8")

    @app.get("/api/status", dependencies=[Depends(authorize)])
    def get_status() -> dict[str, Any]:
        runtime = runtime_or_error()
        mqtt_status = (
            runtime.mqtt.status
            if runtime.mqtt is not None
            else {
                "connected": False,
                "subscriptions_ready": False,
                "subscriptions": [],
                "last_error": None,
                "received_count": 0,
                "last_message_at": None,
            }
        )
        return {
            "mqtt_connected": mqtt_status["connected"],
            "mqtt_subscriptions_ready": mqtt_status["subscriptions_ready"],
            "mqtt_subscriptions": mqtt_status["subscriptions"],
            "mqtt_last_error": mqtt_status["last_error"],
            "mqtt_received_count": mqtt_status["received_count"],
            "mqtt_last_message_at": mqtt_status["last_message_at"],
            "mqtt_host": runtime.config.host,
            "mqtt_port": runtime.config.port,
            "mqtt_tls": runtime.config.tls,
            "command_topic": f"fleet/{runtime.config.vehicle_id}/cmd",
            "device_id": runtime.config.device_id,
            "vehicle_id": runtime.config.vehicle_id,
        }

    @app.post("/api/commands", status_code=201, dependencies=[Depends(authorize)])
    def create_command(request: CommandSubmission) -> dict[str, Any]:
        runtime = runtime_or_error()
        command = request.command
        if command not in COMMANDS:
            raise HTTPException(status_code=422, detail="Unsupported command")
        badge_uid = request.badge_uid
        if command in BADGE_COMMANDS:
            if badge_uid is None or not BADGE_UID_PATTERN.fullmatch(badge_uid):
                raise HTTPException(
                    status_code=422,
                    detail="Badge commands require a 4, 7, or 10-byte colon-separated badgeUid",
                )
            badge_uid = badge_uid.upper()
        elif badge_uid is not None:
            raise HTTPException(
                status_code=422,
                detail="badgeUid is only valid for badge commands",
            )
        if command in RELAY_COMMANDS and not request.confirmed:
            raise HTTPException(
                status_code=422,
                detail="Explicit confirmation is required for relay commands",
            )
        if runtime.mqtt is None or not runtime.mqtt.connected:
            raise HTTPException(status_code=503, detail="MQTT broker is not connected")

        try:
            sequence = runtime.database.reserve_sequence(
                runtime.config.command_sequence
            )
            command_id = f"cmd-{uuid.uuid4().hex}"
            timestamp = int(time.time())
            payload = build_command(
                runtime.config.hmac_key,
                runtime.config.device_id,
                command_id,
                sequence,
                command,
                timestamp,
                badge_uid,
            )
            runtime.database.save_command(
                command_id,
                sequence,
                runtime.config.device_id,
                runtime.config.vehicle_id,
                command,
                payload,
            )
        except (OSError, OverflowError, ValueError, sqlite3.Error):
            LOGGER.exception("Could not prepare command for MQTT publication")
            raise HTTPException(status_code=500, detail="Could not prepare command")

        try:
            runtime.mqtt.publish_command(runtime.config.vehicle_id, payload)
            runtime.database.update_publish_status(command_id, "PUBLISHED")
        except (
            ConnectionError,
            RuntimeError,
            TimeoutError,
            OSError,
            sqlite3.Error,
        ) as exc:
            LOGGER.exception("MQTT publish outcome is uncertain for %s", command_id)
            runtime.database.update_publish_status(
                command_id, "PUBLISH_UNCONFIRMED", str(exc)
            )
            raise HTTPException(
                status_code=502,
                detail={
                    "message": "Publish was not confirmed; check command status before retrying",
                    "command_id": command_id,
                },
            ) from exc

        record = runtime.database.get_command(command_id)
        if record is None:
            LOGGER.error("Published command %s is missing from the database", command_id)
            raise HTTPException(status_code=500, detail="Command record unavailable")
        return record

    @app.get("/api/commands", dependencies=[Depends(authorize)])
    def list_commands(limit: int = Query(default=50, ge=1, le=200)) -> list[dict[str, Any]]:
        return runtime_or_error().database.list_commands(limit)

    @app.get("/api/commands/{command_id}", dependencies=[Depends(authorize)])
    def get_command(command_id: str) -> dict[str, Any]:
        record = runtime_or_error().database.get_command(command_id)
        if record is None:
            raise HTTPException(status_code=404, detail="Command not found")
        return record

    @app.get("/api/events", dependencies=[Depends(authorize)])
    def list_events(limit: int = Query(default=100, ge=1, le=500)) -> list[dict[str, Any]]:
        return runtime_or_error().database.list_events(limit)

    @app.get("/api/battery/history", dependencies=[Depends(authorize)])
    def list_battery_history(
        limit: int = Query(default=120, ge=1, le=500),
    ) -> list[dict[str, Any]]:
        runtime = runtime_or_error()
        return runtime.database.list_battery_history(
            runtime.config.vehicle_id, limit
        )

    return app


app = create_app()
