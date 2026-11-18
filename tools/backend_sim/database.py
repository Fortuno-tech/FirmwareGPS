from __future__ import annotations

import json
import sqlite3
import time
from contextlib import contextmanager
from pathlib import Path
from typing import Any, Iterator

from .simulator import UINT64_MAX


class BackendDatabase:
    def __init__(self, path: str | Path) -> None:
        self.path = str(path)
        if self.path != ":memory:":
            Path(self.path).parent.mkdir(parents=True, exist_ok=True)
        with self._connect() as connection:
            connection.executescript(
                """
                CREATE TABLE IF NOT EXISTS metadata (
                    key TEXT PRIMARY KEY,
                    value TEXT NOT NULL
                );
                CREATE TABLE IF NOT EXISTS commands (
                    id TEXT PRIMARY KEY,
                    sequence TEXT NOT NULL UNIQUE,
                    device_id TEXT NOT NULL,
                    vehicle_id TEXT NOT NULL,
                    command TEXT NOT NULL,
                    payload TEXT NOT NULL,
                    status TEXT NOT NULL,
                    result TEXT,
                    error TEXT,
                    created_at REAL NOT NULL,
                    updated_at REAL NOT NULL
                );
                CREATE TABLE IF NOT EXISTS inbound_events (
                    id INTEGER PRIMARY KEY AUTOINCREMENT,
                    topic TEXT NOT NULL,
                    payload TEXT NOT NULL,
                    received_at REAL NOT NULL,
                    diagnostic TEXT
                );
                CREATE INDEX IF NOT EXISTS idx_inbound_events_topic_id
                    ON inbound_events(topic, id DESC);
                """
            )
            event_columns = {
                row["name"]
                for row in connection.execute(
                    "PRAGMA table_info(inbound_events)"
                ).fetchall()
            }
            if "diagnostic" not in event_columns:
                connection.execute(
                    "ALTER TABLE inbound_events ADD COLUMN diagnostic TEXT"
                )

    @contextmanager
    def _connect(self) -> Iterator[sqlite3.Connection]:
        connection = sqlite3.connect(self.path, timeout=10)
        connection.row_factory = sqlite3.Row
        try:
            yield connection
            connection.commit()
        except Exception:
            connection.rollback()
            raise
        finally:
            connection.close()

    def reserve_sequence(self, first_sequence: int) -> int:
        if not 1 <= first_sequence <= UINT64_MAX:
            raise ValueError("Initial command sequence must be a positive uint64")
        with self._connect() as connection:
            connection.execute("BEGIN IMMEDIATE")
            row = connection.execute(
                "SELECT value FROM metadata WHERE key = 'last_sequence'"
            ).fetchone()
            last_sequence = (
                int(row["value"]) if row is not None else first_sequence - 1
            )
            sequence = last_sequence + 1
            if sequence > UINT64_MAX:
                raise OverflowError("Command sequence reached the uint64 limit")
            connection.execute(
                """
                INSERT INTO metadata (key, value) VALUES ('last_sequence', ?)
                ON CONFLICT(key) DO UPDATE SET value = excluded.value
                """,
                (str(sequence),),
            )
            return sequence

    def save_command(
        self,
        command_id: str,
        sequence: int,
        device_id: str,
        vehicle_id: str,
        command: str,
        payload: dict[str, Any],
    ) -> None:
        now = time.time()
        with self._connect() as connection:
            connection.execute(
                """
                INSERT INTO commands
                    (id, sequence, device_id, vehicle_id, command, payload,
                     status, created_at, updated_at)
                VALUES (?, ?, ?, ?, ?, ?, 'QUEUED', ?, ?)
                """,
                (
                    command_id,
                    str(sequence),
                    device_id,
                    vehicle_id,
                    command,
                    json.dumps(payload, separators=(",", ":")),
                    now,
                    now,
                ),
            )

    def update_publish_status(
        self, command_id: str, status: str, error: str | None = None
    ) -> None:
        with self._connect() as connection:
            connection.execute(
                """
                UPDATE commands
                SET status = ?, error = ?, updated_at = ?
                WHERE id = ? AND status = 'QUEUED'
                """,
                (status, error, time.time(), command_id),
            )

    def record_event(
        self, topic: str, payload: dict[str, Any], diagnostic: str | None = None
    ) -> None:
        now = time.time()
        encoded = json.dumps(payload, separators=(",", ":"), ensure_ascii=False)
        with self._connect() as connection:
            connection.execute(
                """
                INSERT INTO inbound_events (topic, payload, received_at, diagnostic)
                VALUES (?, ?, ?, ?)
                """,
                (topic, encoded, now, diagnostic),
            )
            command_id = payload.get("id")
            if not isinstance(command_id, str):
                return
            if topic.endswith("/cmd/ack"):
                phase = payload.get("phase")
                if phase not in {"RECEIVED_ACCEPTED", "RECEIVED_REJECTED"}:
                    return
                connection.execute(
                    """
                    UPDATE commands
                    SET status = ?, result = ?, error = ?, updated_at = ?
                    WHERE id = ?
                      AND status NOT IN ('EXECUTED_SUCCESS', 'EXECUTED_FAILURE')
                    """,
                    (
                        phase,
                        encoded,
                        payload.get("error"),
                        now,
                        command_id,
                    ),
                )
            elif topic.endswith("/engine") and payload.get("event") == "command_execution":
                status = (
                    "EXECUTED_SUCCESS"
                    if payload.get("success") is True
                    else "EXECUTED_FAILURE"
                )
                connection.execute(
                    """
                    UPDATE commands
                    SET status = ?, result = ?, error = ?, updated_at = ?
                    WHERE id = ?
                    """,
                    (status, encoded, payload.get("error"), now, command_id),
                )

    def list_commands(self, limit: int = 50) -> list[dict[str, Any]]:
        with self._connect() as connection:
            rows = connection.execute(
                "SELECT * FROM commands ORDER BY created_at DESC LIMIT ?",
                (limit,),
            ).fetchall()
        return [self._command_record(row) for row in rows]

    def get_command(self, command_id: str) -> dict[str, Any] | None:
        with self._connect() as connection:
            row = connection.execute(
                "SELECT * FROM commands WHERE id = ?", (command_id,)
            ).fetchone()
        return self._command_record(row) if row is not None else None

    def list_events(self, limit: int = 100) -> list[dict[str, Any]]:
        with self._connect() as connection:
            rows = connection.execute(
                "SELECT * FROM inbound_events ORDER BY id DESC LIMIT ?",
                (limit,),
            ).fetchall()
        return [self._event_record(row) for row in rows]

    def list_battery_history(
        self, vehicle_id: str, limit: int = 120
    ) -> list[dict[str, Any]]:
        with self._connect() as connection:
            rows = connection.execute(
                """
                SELECT * FROM inbound_events
                WHERE topic = ?
                ORDER BY id DESC
                LIMIT ?
                """,
                (f"fleet/{vehicle_id}/battery", limit),
            ).fetchall()
        return [self._event_record(row) for row in rows]

    @staticmethod
    def _event_record(row: sqlite3.Row) -> dict[str, Any]:
        return {
            "id": row["id"],
            "topic": row["topic"],
            "payload": json.loads(row["payload"]),
            "received_at": row["received_at"],
            "diagnostic": row["diagnostic"],
        }

    @staticmethod
    def _command_record(row: sqlite3.Row) -> dict[str, Any]:
        return {
            "id": row["id"],
            "sequence": int(row["sequence"]),
            "device_id": row["device_id"],
            "vehicle_id": row["vehicle_id"],
            "command": row["command"],
            "payload": json.loads(row["payload"]),
            "status": row["status"],
            "result": json.loads(row["result"]) if row["result"] else None,
            "error": row["error"],
            "created_at": row["created_at"],
            "updated_at": row["updated_at"],
        }
