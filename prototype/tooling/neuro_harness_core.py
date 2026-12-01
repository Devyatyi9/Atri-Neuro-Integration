"""Shared WebSocket loopback harness for the ATRI Neuro protocol.

Extracted from neuro_harness_mcp.py so the same Harness/frame logic can back
both the interactive MCP tool (neuro_harness_mcp.py) and the standalone
assert-based regression script (neuro_harness_test.py) without duplication.
Importing this module has no side effects -- unlike the MCP entry point, it
does not create a Harness() or bind a socket at import time.
"""

import base64
import hashlib
import json
import os
import socket
import struct
import threading
import time
from collections import deque
from typing import Any

HOST = "127.0.0.1"
PORT = int(os.environ.get("NEURO_HARNESS_PORT", "8000"))
ACTION_RESULT_LIMIT_S = 20.0
MAX_EVENTS = 256
# How long the server keeps a line open without speech/ended: shortly after the
# announced duration, or about this long when none was announced.
SPEECH_DEFAULT_LIMIT_MS = 30_000
SPEECH_END_SLACK_MS = 2_000
# A context message this close to a spoken line, carrying its text, is the line
# sent twice. A later one may be a deliberate recap.
SPEECH_DUPLICATE_WINDOW_MS = 1_000
SPEECH_LIMITS = {"id": 256, "speaker": 200, "text": 4000}


def _recv_exact(connection: socket.socket, length: int) -> bytes:
    data = bytearray()
    while len(data) < length:
        chunk = connection.recv(length - len(data))
        if not chunk:
            raise ConnectionError("WebSocket closed")
        data.extend(chunk)
    return bytes(data)


def _read_frame(connection: socket.socket) -> tuple[int, bytes]:
    first, second = _recv_exact(connection, 2)
    opcode = first & 0x0F
    masked = second & 0x80
    length = second & 0x7F
    if length == 126:
        length = struct.unpack("!H", _recv_exact(connection, 2))[0]
    elif length == 127:
        length = struct.unpack("!Q", _recv_exact(connection, 8))[0]
    if length > 1_048_576:
        raise ValueError("WebSocket frame is too large")
    mask = _recv_exact(connection, 4) if masked else b""
    payload = _recv_exact(connection, length)
    if masked:
        payload = bytes(value ^ mask[index % 4] for index, value in enumerate(payload))
    return opcode, payload


def _send_frame(connection: socket.socket, opcode: int, payload: bytes = b"") -> None:
    length = len(payload)
    if length < 126:
        header = bytes((0x80 | opcode, length))
    elif length <= 0xFFFF:
        header = bytes((0x80 | opcode, 126)) + struct.pack("!H", length)
    else:
        header = bytes((0x80 | opcode, 127)) + struct.pack("!Q", length)
    connection.sendall(header + payload)


class Harness:
    def __init__(self, port: int | None = None, character: str = "test") -> None:
        # The port is per-instance so a caller can put the harness somewhere
        # else and leave the default free for another server -- Gary and Randy
        # both want 8000 and neither offers a way to move.
        self._port = PORT if port is None else port
        # The characterId the startup acknowledgement names; the real server
        # sends "neuro" or "evil".
        self._character = character
        self._connection: socket.socket | None = None
        self._events: deque[dict[str, Any]] = deque(maxlen=MAX_EVENTS)
        self._next_sequence = 1
        self._lock = threading.Lock()
        self._event_ready = threading.Condition(self._lock)
        self._listener = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        self._listener.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        self._listener.bind((HOST, self._port))
        self._listener.listen(1)
        # Server-side action registry, mirroring what a real server maintains.
        # Recording raw messages is not enough to catch protocol-state bugs: a
        # missing actions/unregister looked perfectly fine in the event log for a
        # full day while the action stayed live on the real server.
        self._actions: dict[str, dict[str, Any]] = {}
        self._protocol_notes: deque[str] = deque(maxlen=MAX_EVENTS)
        # Action id -> when it was sent, so a late result can be named. The real
        # server gives up after about 20 seconds, treats the action as failed and
        # discards a result that arrives afterwards, so a game that answers
        # slower than that is silently broken rather than merely slow.
        self._pending_actions: dict[str, float] = {}
        # Every action id sent on this connection, to catch a reuse.
        self._sent_action_ids: set[str] = set()
        # Names of an outstanding actions/force, or None when none is pending.
        # The force is satisfied once one of its actions is dispatched.
        self._forced_names: list[str] | None = None
        # The id of the action sent to answer the outstanding force, if one has
        # been sent. The force is not retired until its result arrives.
        self._forced_action_id: str | None = None
        # Every line reported on this connection, oldest first, and the ids of
        # the ones still being spoken.
        self._speech: deque[dict[str, Any]] = deque(maxlen=MAX_EVENTS)
        self._open_speech: dict[str, dict[str, Any]] = {}
        self._ended_speech_ids: set[str] = set()
        self._recent_contexts: deque[tuple[int, str]] = deque(maxlen=16)
        threading.Thread(target=self._accept_loop, daemon=True).start()

    def _apply_action_timing(self, message: dict[str, Any]) -> None:
        """Flag results the real server would already have given up on."""
        data = message.get("data") or {}
        action_id = data.get("id")
        if not action_id:
            return
        if action_id == self._forced_action_id:
            # A forced action that failed leaves the force standing: the server
            # puts it back and asks again. Only a success completes it.
            if data.get("success"):
                self._forced_names = None
            self._forced_action_id = None
            self._drop_dead_force()
        sent_at = self._pending_actions.pop(action_id, None)
        if sent_at is None:
            self._protocol_notes.append(
                f"result for an action nobody sent: {action_id}")
            return
        elapsed = time.time() - sent_at
        if elapsed > ACTION_RESULT_LIMIT_S:
            self._protocol_notes.append(
                f"action/result after {elapsed:.1f}s, past the server's "
                f"~{ACTION_RESULT_LIMIT_S:.0f}s limit: {action_id}")

    def _apply_action_registry(self, message: dict[str, Any]) -> None:
        """Track the action set the way the reference server does.

        actions/register is additive and never implies removal; only
        actions/unregister deactivates. Re-registering a name that is already
        active is legitimate and replaces its definition -- the specification
        changed on 2026-08-22, from "it will be ignored" to "the new definition
        replaces the old one" -- so that is not flagged, including the complete
        snapshot sent after actions/reregister_all during reconnect.
        """
        command = message.get("command")
        data = message.get("data") or {}
        if command == "actions/register":
            for action in data.get("actions") or []:
                name = action.get("name")
                if not name:
                    continue
                self._actions[name] = {"action": action, "active": True}
        elif command == "actions/unregister":
            for name in data.get("action_names") or []:
                existing = self._actions.get(name)
                if existing is None:
                    self._protocol_notes.append(
                        f"unregister of never-registered action: {name}")
                elif not existing["active"]:
                    self._protocol_notes.append(
                        f"unregister of already-inactive action: {name}")
                else:
                    existing["active"] = False
            self._drop_dead_force()
        elif command == "actions/force":
            if "silent" in data and not isinstance(data["silent"], bool):
                self._protocol_notes.append("actions/force: silent is not a boolean")
            # The server handles one thing at a time: it refuses a force while
            # an action result is still owed, and it handles one force at a
            # time. Both were caught by Gary before this harness could see
            # them, which is the gap these notes close.
            if self._pending_actions:
                owed = ", ".join(sorted(self._pending_actions))
                self._protocol_notes.append(
                    f"actions/force while a result is still owed: {owed}")
            if self._forced_names is not None:
                self._protocol_notes.append(
                    "actions/force while an earlier force is unanswered: "
                    f"{', '.join(self._forced_names)}")
            self._forced_names = list(data.get("action_names") or [])
            for name in self._forced_names:
                entry = self._actions.get(name)
                if entry is None or not entry["active"]:
                    self._protocol_notes.append(
                        f"actions/force names an action that is not "
                        f"registered: {name}")

    def _apply_speech(self, message: dict[str, Any]) -> None:
        """Track spoken lines and note what the specification does not allow."""
        command = message.get("command")
        data = message.get("data") or {}
        now = int(time.time() * 1000)
        if command == "context":
            text = data.get("message") or ""
            self._recent_contexts.append((now, text))
            for line in self._speech:
                if (line["text"] and line["text"] in text
                        and now - line["started_ms"] <= SPEECH_DUPLICATE_WINDOW_MS):
                    self._protocol_notes.append(
                        f"line sent both as speech and as context: {line['id']}")
        elif command == "speech/started":
            self._start_speech(data, now)
        elif command == "speech/ended":
            line_id = data.get("id")
            line = self._open_speech.pop(line_id, None)
            if line is None:
                self._protocol_notes.append(
                    f"speech/ended for a line that is not open: {line_id}")
                return
            line["ended_ms"] = now
            self._ended_speech_ids.add(line_id)

    def _start_speech(self, data: dict[str, Any], now: int) -> None:
        line_id = data.get("id")
        problems = []
        for field, limit in SPEECH_LIMITS.items():
            value = data.get(field)
            if value is None and field == "text":
                continue
            if not isinstance(value, str):
                problems.append(f"{field} is not a string")
            elif len(value) > limit:
                problems.append(f"{field} is longer than {limit}")
        if line_id == "":
            problems.append("id is empty")
        duration = data.get("expected_duration_ms")
        if duration is not None and (type(duration) is not int
                                     or not 0 <= duration <= 600_000):
            problems.append("expected_duration_ms is not an integer 0..600000")
        reply = data.get("reply", "maybe")
        if reply not in ("never", "maybe", "always"):
            problems.append(f"unknown reply: {reply}")
        unknown = set(data) - {"id", "speaker", "text", "expected_duration_ms",
                               "reply", "responder"}
        if unknown:
            problems.append(f"unknown fields: {', '.join(sorted(unknown))}")
        for problem in problems:
            self._protocol_notes.append(f"speech/started {line_id}: {problem}")
        if not isinstance(line_id, str):
            return
        if line_id in self._ended_speech_ids:
            self._protocol_notes.append(
                f"speech/started reuses an ended id, which is ignored: {line_id}")
            return
        if line_id in self._open_speech:
            self._protocol_notes.append(
                f"speech/started for a line already open: {line_id}")
            return
        text = data.get("text")
        text = text if isinstance(text, str) else None
        if text and any(text in context and now - sent <= SPEECH_DUPLICATE_WINDOW_MS
                        for sent, context in self._recent_contexts):
            self._protocol_notes.append(
                f"line sent both as speech and as context: {line_id}")
        line = {"id": line_id, "speaker": data.get("speaker"), "text": text,
                "reply": reply, "expected_duration_ms": duration,
                "started_ms": now, "ended_ms": None}
        self._speech.append(line)
        self._open_speech[line_id] = line

    def _forget_speech(self) -> None:
        self._speech.clear()
        self._open_speech.clear()
        self._ended_speech_ids.clear()
        self._recent_contexts.clear()

    def speech(self) -> dict[str, Any]:
        """Lines the game reported on this connection, and which are open."""
        with self._lock:
            return {"lines": [dict(line) for line in self._speech],
                    "open": sorted(self._open_speech)}

    def speech_finished(self, is_final: bool = True, cancelled: bool = False,
                        reason: str | None = None) -> None:
        """Send speech_finished, the server's report on Neuro's own speech."""
        data: dict[str, Any] = {"isFinal": is_final}
        if cancelled:
            data["cancelled"] = True
        if reason is not None:
            data["reason"] = reason
        self.send({"command": "speech_finished", "data": data})

    def speak(self, duration_ms: int, progress_every_ms: int = 0,
              cancelled: bool = False) -> None:
        """Act out one utterance in the background: progress reports if asked
        for, then the final message after duration_ms."""
        with self._lock:
            speaker = self._connection
        if not speaker:
            raise RuntimeError("No game client is connected")

        def run() -> None:
            end = time.monotonic() + duration_ms / 1000
            while progress_every_ms > 0 and time.monotonic() < end:
                if not self._speak_to(speaker, False, False):
                    return
                time.sleep(min(progress_every_ms / 1000,
                               max(0.0, end - time.monotonic())))
            time.sleep(max(0.0, end - time.monotonic()))
            self._speak_to(speaker, True, cancelled)

        threading.Thread(target=run, daemon=True).start()

    def _speak_to(self, connection: socket.socket, is_final: bool,
                  cancelled: bool) -> bool:
        # An utterance belongs to the connection it started on.
        with self._lock:
            if self._connection is not connection:
                return False
        try:
            self.speech_finished(is_final, cancelled,
                                 "interrupted" if cancelled else None)
        except (OSError, RuntimeError):
            return False
        return True

    def _drop_dead_force(self) -> None:
        """Drop a waiting force that has no registered action left, as gary does."""
        if self._forced_names is None or self._forced_action_id is not None:
            return
        if not any(self._actions.get(name, {}).get("active")
                   for name in self._forced_names):
            self._forced_names = None

    def actions(self) -> dict[str, Any]:
        """Current server-side view: which actions the game could actually call."""
        with self._lock:
            now = time.time()
            overdue = sorted(action_id for action_id, sent_at
                             in self._pending_actions.items()
                             if now - sent_at > ACTION_RESULT_LIMIT_S)
            notes = list(self._protocol_notes)
            for line_id, line in self._open_speech.items():
                expected = line["expected_duration_ms"]
                limit = (SPEECH_DEFAULT_LIMIT_MS if not isinstance(expected, int)
                         else expected + SPEECH_END_SLACK_MS)
                if now * 1000 - line["started_ms"] > limit:
                    notes.append(f"no speech/ended yet, the server has given up "
                                 f"on the line: {line_id}")
            for action_id in overdue:
                # Reported on every read rather than recorded once: the result
                # may still turn up, and the point is that right now it is owed.
                notes.append(
                    f"no action/result yet, past the ~{ACTION_RESULT_LIMIT_S:.0f}s "
                    f"limit: {action_id}")
            return {
                "active": sorted(name for name, entry in self._actions.items()
                                 if entry["active"]),
                "inactive": sorted(name for name, entry in self._actions.items()
                                   if not entry["active"]),
                "protocol_notes": notes,
            }

    def action_schemas(self) -> dict[str, Any]:
        """Schema of every currently callable action, by name.

        The registry already keeps each action's whole definition; this exposes
        the schema half so a test can derive its cases from what the game says
        it accepts, instead of from a list that has to be kept in step by hand.
        """
        with self._lock:
            return {name: (entry["action"].get("schema") or {})
                    for name, entry in self._actions.items()
                    if entry["active"]}

    def _record(self, direction: str, message: dict[str, Any]) -> None:
        with self._event_ready:
            self._events.append({
                "sequence": self._next_sequence,
                # Epoch milliseconds, so latency between a game-side change and
                # the resulting protocol message can be measured from the log
                # instead of guessed with a stopwatch.
                "timestamp_ms": int(time.time() * 1000),
                "direction": direction,
                "message": message,
            })
            self._next_sequence += 1
            self._event_ready.notify_all()

    def _accept_loop(self) -> None:
        while True:
            connection, _ = self._listener.accept()
            threading.Thread(target=self._serve, args=(connection,), daemon=True).start()

    def _serve(self, connection: socket.socket) -> None:
        try:
            request_data = bytearray()
            while b"\r\n\r\n" not in request_data:
                if len(request_data) >= 16 * 1024:
                    raise ValueError("HTTP Upgrade request is too large")
                chunk = connection.recv(4096)
                if not chunk:
                    raise ConnectionError("WebSocket closed during HTTP Upgrade")
                request_data.extend(chunk)
            request = request_data.decode("ascii")
            key = next(
                line.split(":", 1)[1].strip()
                for line in request.split("\r\n")
                if line.lower().startswith("sec-websocket-key:")
            )
            accept = base64.b64encode(
                hashlib.sha1((key + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11").encode()).digest()
            ).decode("ascii")
            connection.sendall(
                ("HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\n"
                 "Connection: Upgrade\r\nSec-WebSocket-Accept: " + accept + "\r\n\r\n").encode("ascii")
            )
            with self._lock:
                previous = self._connection
                self._connection = connection
                # A reconnect is a fresh game session on the server side, so the
                # action registry starts empty again.
                self._actions.clear()
                self._protocol_notes.clear()
                self._forget_speech()
            self._record("harness", {"event": "connected"})
            if previous:
                previous.close()
            while True:
                opcode, payload = _read_frame(connection)
                if opcode == 8:
                    return
                if opcode == 9:
                    _send_frame(connection, 10, payload)
                    continue
                if opcode != 1:
                    continue
                message = json.loads(payload.decode("utf-8"))
                with self._lock:
                    self._apply_action_registry(message)
                    self._apply_speech(message)
                    if message.get("command") == "action/result":
                        self._apply_action_timing(message)
                self._record("client_to_server", message)
                if message.get("command") == "startup":
                    self.send({"command": "startup", "data": {"session": {
                        "sessionId": "neuro-harness", "characterId": self._character, "displayName": "Harness"
                    }}})
                    # Gary and Randy both ask for the set again right after the
                    # connection is up, and the difference showed: a duplicate
                    # register on reconnect was invisible here for as long as
                    # this harness stayed silent about it.
                    self.send({"command": "actions/reregister_all"})
        except (ConnectionError, OSError, ValueError, json.JSONDecodeError) as error:
            with self._lock:
                server_closed = self._connection is None
            if not server_closed:
                self._record("harness", {"event": "connection_error", "error": str(error)})
        finally:
            with self._lock:
                if self._connection is connection:
                    self._connection = None
                    # Drop the action registry on disconnect, matching the
                    # reference server (gary removes the game entirely and
                    # emits api/registry/game_removed). Keeping it would report
                    # actions as callable while nothing is connected.
                    self._actions.clear()
                    self._protocol_notes.clear()
                    # A force and an owed result belong to the connection that
                    # carried them; gary clears its force queue and its
                    # pending actions in onclose for the same reason. Keeping
                    # them would blame the next session's first force for a
                    # dialog the previous one left open.
                    self._pending_actions.clear()
                    self._sent_action_ids.clear()
                    self._forced_names = None
                    self._forced_action_id = None
                    self._forget_speech()

    def send(self, message: dict[str, Any]) -> None:
        payload = json.dumps(message, separators=(",", ":")).encode("utf-8")
        with self._lock:
            if not self._connection:
                raise RuntimeError("No game client is connected")
            if message.get("command") == "action":
                action_id = (message.get("data") or {}).get("id")
                if action_id:
                    # The game keeps a window of the ids it has already handled
                    # and drops a repeat silently, so a reused id looks exactly
                    # like a hung action from here. Flagging it at send time is
                    # what turns that into an answer.
                    if action_id in self._sent_action_ids:
                        self._protocol_notes.append(
                            f"action id reused: {action_id}; the game drops a "
                            "repeated id without answering")
                    self._sent_action_ids.add(action_id)
                    self._pending_actions[action_id] = time.time()
                name = (message.get("data") or {}).get("name")
                if (self._forced_names is not None
                        and name in self._forced_names
                        and self._forced_action_id is None):
                    # Not retired here. gary sets forceActive in takeForce and
                    # clears it only in completeForce, so the force outlives the
                    # dispatch and lives until the result is in. Clearing at
                    # send time made this harness more permissive than the real
                    # server, and it missed a "Multiple actions/force at once"
                    # that gary caught.
                    self._forced_action_id = action_id
            _send_frame(self._connection, 1, payload)
        self._record("server_to_client", message)

    def status(self) -> dict[str, Any]:
        with self._lock:
            return {"host": HOST, "port": self._port, "connected": self._connection is not None,
                    "last_sequence": self._next_sequence - 1}

    def events(self, after: int) -> list[dict[str, Any]]:
        with self._lock:
            return [event for event in self._events if event["sequence"] > after]

    def context_messages(self, after: int = 0) -> list[dict[str, Any]]:
        """Only the game's `context` messages -- the payload Neuro actually reads.

        Separate from events() so inspecting the context stream does not mean
        paging through every register/result message alongside it.
        """
        with self._lock:
            return [
                {"sequence": event["sequence"],
                 "timestamp_ms": event["timestamp_ms"],
                 "silent": (event["message"].get("data") or {}).get("silent"),
                 "message": (event["message"].get("data") or {}).get("message")}
                for event in self._events
                if event["sequence"] > after
                and event["direction"] == "client_to_server"
                and event["message"].get("command") == "context"
            ]

    def force_action(self, query: str, action_names: list[str],
                     state: str | None = None, ephemeral_context: bool = False,
                     priority: str = "low", silent: bool = False) -> None:
        """Send actions/force, the server's 'you must act now' request."""
        data: dict[str, Any] = {
            "query": query,
            "action_names": action_names,
            "ephemeral_context": ephemeral_context,
            "priority": priority,
        }
        if state is not None:
            data["state"] = state
        if silent:
            data["silent"] = True
        self.send({"command": "actions/force", "data": data})

    def clear_events(self) -> None:
        """Drop recorded events without restarting; keeps the connection and the
        action registry, so a test can start from a clean log mid-session.

        context_messages() is a filtered view over this same log, so it is
        cleared by this call too -- there is no separate context store.
        """
        with self._lock:
            self._events.clear()

    def wait_for_result(self, action_id: str, after: int, timeout_ms: int) -> dict[str, Any]:
        deadline = time.monotonic() + timeout_ms / 1000
        with self._event_ready:
            while True:
                for event in self._events:
                    message = event["message"]
                    data = message.get("data", {})
                    if (event["sequence"] > after and message.get("command") == "action/result"
                            and data.get("id") == action_id):
                        return event
                remaining = deadline - time.monotonic()
                if remaining <= 0:
                    raise TimeoutError(f"No action/result for {action_id!r}")
                self._event_ready.wait(remaining)

    def disconnect(self) -> None:
        with self._lock:
            if self._connection:
                _send_frame(self._connection, 8)
                self._connection.close()
                self._connection = None

    def prepare_restart(self) -> None:
        """Close the listener and any active game connection ahead of a self re-exec."""
        with self._lock:
            if self._connection:
                try:
                    _send_frame(self._connection, 8)
                except OSError:
                    pass
                self._connection.close()
                self._connection = None
            self._listener.close()
