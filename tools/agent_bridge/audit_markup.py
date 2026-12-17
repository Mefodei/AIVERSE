#!/usr/bin/env python3
"""Exercise the actual scoped Agent Bridge MCP stdio registry with synthetic data.
No device, public HTTP endpoint, project mutation, or real credential is used.
Run with the optional SDK pinned in requirements.txt already installed.
"""
import argparse
import base64
import contextlib
import importlib.metadata
import json
import os
from pathlib import Path
import queue
import subprocess
import sys
import tempfile
import threading
import time

from store import Store

HERE = Path(__file__).resolve().parent
REQUIRED = {"markup_list_feedback", "markup_wait_feedback", "markup_get_feedback",
            "markup_get_screenshot", "markup_history"}
# These operations must stay behind native local confirmation, not a second API.
FORBIDDEN = {"studio_game_markup", "studio_scene_markup", "studio_markup_history",
             "markup_object_accept", "markup_object_rollback", "markup_apply_patch",
             "livepatch_apply_patch", "historyAgentStart", "historyRecheckSave"}
IMAGE = base64.b64encode(bytes.fromhex(
    "89504e470d0a1a0a0000000d494844520000000100000001080600000000000000"
)).decode("ascii")


def require(ok, message):
    if not ok:
        raise RuntimeError(message)


class Client:
    def __init__(self, db, token):
        env = os.environ.copy()
        env["AIVERSE_BRIDGE_TOKEN"] = token
        self.proc = subprocess.Popen(
            [sys.executable, "-B", str(HERE / "server.py"), "--db", str(db), "serve"],
            stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL,
            text=True, encoding="utf-8", bufsize=1, env=env)
        self.messages = queue.Queue()
        self.next_id = 0

        def read():
            try:
                for line in self.proc.stdout:
                    try:
                        self.messages.put(json.loads(line))
                    except ValueError:
                        self.messages.put(None)
            finally:
                self.messages.put(None)

        self.reader = threading.Thread(target=read, daemon=True)
        self.reader.start()

    def send(self, message):
        self.proc.stdin.write(json.dumps({"jsonrpc": "2.0", **message}) + "\n")
        self.proc.stdin.flush()

    def call(self, method, params=None):
        self.next_id += 1
        ident = self.next_id
        self.send({"id": ident, "method": method, "params": params or {}})
        deadline = time.monotonic() + 20
        while True:
            remaining = deadline - time.monotonic()
            require(remaining > 0, "Bridge MCP response timed out")
            try:
                message = self.messages.get(timeout=remaining)
            except queue.Empty:
                raise RuntimeError("Bridge MCP response timed out") from None
            require(isinstance(message, dict), "Bridge MCP stream closed or malformed")
            if message.get("id") == ident:
                return message
            require("id" not in message, "Unexpected MCP response identity")

    def initialize(self):
        reply = self.call("initialize", {"protocolVersion": "2024-11-05",
            "capabilities": {}, "clientInfo": {"name": "markup-audit", "version": "1"}})
        require(isinstance(reply.get("result"), dict), "Bridge initialize failed")
        self.send({"method": "notifications/initialized"})

    def tool(self, name, arguments=None, denied=False):
        reply = self.call("tools/call", {"name": name, "arguments": arguments or {}})
        result = reply.get("result", {})
        if denied:
            require(result.get("isError") is True or "error" in reply,
                    "Unauthorized Bridge tool did not refuse: " + name)
            return
        require(isinstance(result, dict) and "error" not in reply and
                not result.get("isError"), "Bridge tool failed: " + name)
        return result

    def close(self):
        try:
            self.proc.stdin.close()
        finally:
            try:
                self.proc.wait(timeout=5)
            except subprocess.TimeoutExpired:
                self.proc.kill()
                self.proc.wait()
            self.reader.join(timeout=5)
            self.proc.stdout.close()
            require(self.proc.returncode == 0, "Bridge MCP exited unsuccessfully")


@contextlib.contextmanager
def connected(db, token):
    client = Client(db, token)
    try:
        client.initialize()
        yield client
    finally:
        client.close()


def payload(result):
    if "structuredContent" in result:
        value = result["structuredContent"]
        # MCP may wrap list results in a single result field.
        return value["result"] if isinstance(value, dict) and set(value) == {"result"} else value
    items = result.get("content", [])
    values = [json.loads(item["text"]) for item in items if item.get("type") == "text"]
    if len(values) == 1:
        return values[0]
    return values


def main():
    pinned = (HERE / "requirements.txt").read_text(encoding="utf-8").splitlines()
    expected = next(line.split("==", 1)[1] for line in pinned if line.startswith("mcp=="))
    require(importlib.metadata.version("mcp") == expected, "Agent Bridge MCP SDK version differs from pin")
    with tempfile.TemporaryDirectory(prefix="markup-mcp-audit-") as tmp:
        db = Path(tmp) / "bridge.sqlite"
        store = Store(db)
        one = store.create_session("a" * 40, "b" * 64)
        two = store.create_session("c" * 40, "d" * 64)
        feedback = "1" * 32
        store.submit_feedback(one["device_token"], feedback, 1, 7, 42, 0,
                              "Synthetic audit task", IMAGE, IMAGE)
        with connected(db, one["agent_token"]) as client:
            response = client.call("tools/list")
            result = response.get("result", {})
            tools = result.get("tools")
            require("error" not in response and isinstance(tools, list) and
                    result.get("nextCursor") is None and
                    all(isinstance(tool, dict) and isinstance(tool.get("name"), str)
                        and tool["name"].strip() for tool in tools),
                    "Incomplete or malformed Bridge tools/list")
            names = [tool["name"] for tool in tools]
            require(len(names) == len(set(names)) and REQUIRED <= set(names),
                    "Missing or duplicate MARKUP Bridge tools")
            require(not FORBIDDEN & set(names), "Native-only MARKUP operation exposed")
            listed = payload(client.tool("markup_list_feedback"))
            if isinstance(listed, dict) and listed.get("id") == feedback:
                listed = [listed]
            require(isinstance(listed, list) and len(listed) == 1 and
                    listed[0].get("id") == feedback, "Feedback listing mismatch")
            waited = payload(client.tool("markup_wait_feedback", {"after": 0, "timeout_s": 1}))
            require(waited["feedback"][0]["id"] == feedback and waited["cursor"] > 0,
                    "Feedback wait cursor mismatch")
            info = payload(client.tool("markup_get_feedback", {"feedback_id": feedback}))
            require(info["serial"] == 7 and info["tick"] == 42 and
                    info["task"] == "Synthetic audit task", "Feedback frame mismatch")
            image = client.tool("markup_get_screenshot", {"feedback_id": feedback})
            require(any(item.get("type") == "image" and item.get("mimeType") == "image/png" and
                        base64.b64decode(item["data"]) == base64.b64decode(IMAGE)
                        for item in image.get("content", [])), "Screenshot mismatch")
            history = payload(client.tool("markup_history", {"feedback_id": feedback}))
            require(history["feedback_id"] == feedback and history["patches"] == [],
                    "Feedback history mismatch")
            client.tool("device_submit_feedback", {"feedback_id": "2" * 32, "epoch": 1,
                "serial": 8, "tick": 43, "revision": 0, "task": "unauthorized",
                "original_png_base64": IMAGE, "marked_png_base64": IMAGE}, denied=True)
        with connected(db, two["agent_token"]) as client:
            other = payload(client.tool("markup_list_feedback"))
            require(other == [], "Cross-session feedback listing leaked")
            for name in ("markup_get_feedback", "markup_get_screenshot", "markup_history"):
                client.tool(name, {"feedback_id": feedback}, denied=True)
        with connected(db, one["device_token"]) as client:
            client.tool("markup_list_feedback", denied=True)
        # Only the names observed on the wire, after all isolation checks pass.
        return sorted(names)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--registry-json", action="store_true",
                        help="Return the verified tools/list names as a JSON array")
    args = parser.parse_args()
    try:
        names = main()
        if args.registry_json:
            print(json.dumps(names))
        else:
            print("PASS Agent Bridge MCP: five MARKUP tools, synthetic roundtrip, session isolation and role refusal")
    except Exception as exc:
        # Do not print SDK subprocess stderr, protocol bodies, credentials or paths.
        print("FAIL Agent Bridge MCP audit:", type(exc).__name__, file=sys.stderr)
        if isinstance(exc, RuntimeError):
            print(str(exc), file=sys.stderr)
        sys.exit(1)
