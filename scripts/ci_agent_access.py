#!/usr/bin/env python3
"""Check AI agent access with the real program: connect to it as an agent does and use its tools.

Usage: ci_agent_access.py PROGRAM DOCUMENT
The document is a .ctdx or a .ctbx file: for an older extension CherryTree shows a message, and an agent can change nothing until it is closed.
It uses the settings folder of the user, so it stops when CherryTree has settings there already.
"""

import json
import os
import shutil
import subprocess
import sys
import tempfile
import threading
import time
import traceback

APP_NAME = "cherrytree-docmodel"
START_SECONDS = 60
REPLY_SECONDS = 30


class Agent:
    """An agent: starts the relay and exchanges one JSON message per line with it."""

    def __init__(self, program):
        self.process = subprocess.Popen(
            [program, "--mcp-stdio"], stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE
        )
        self.last_id = 0

    def send(self, method, params=None):
        self.last_id += 1
        message = {"jsonrpc": "2.0", "id": self.last_id, "method": method, "params": params or {}}
        self.process.stdin.write(json.dumps(message, ensure_ascii=False).encode("utf-8") + b"\n")
        self.process.stdin.flush()

    def request(self, method, params=None):
        # no answer: end the relay, so that the read below returns
        timer = threading.Timer(REPLY_SECONDS, self.process.kill)
        timer.start()
        try:
            self.send(method, params)
            line = self.process.stdout.readline()
        except OSError:
            line = b""
        finally:
            timer.cancel()
        if not line:
            raise ConnectionError(f"no reply to {method}: {self.process.stderr.read().decode('utf-8', 'replace')}")
        reply = json.loads(line)
        assert reply["id"] == self.last_id, reply
        return reply["result"]

    def tool(self, tool_name, **arguments):
        result = self.request("tools/call", {"name": tool_name, "arguments": arguments})
        text = result["content"][0]["text"]
        assert not result["isError"], f"{tool_name}: {text}"
        return json.loads(text)

    def wait_end(self):
        code = self.process.wait(timeout=10)
        self.process.stdin.close()
        self.process.stdout.close()
        self.process.stderr.close()
        return code

    def close(self):
        self.process.stdin.close()
        assert self.process.stdout.read() == b""
        assert self.process.wait(timeout=10) == 0, "the relay ended with an error"


def start_app(program, document):
    """Start CherryTree and wait until an agent can connect."""
    app = subprocess.Popen([program, document])
    end = time.monotonic() + START_SECONDS
    while True:
        assert app.poll() is None, f"CherryTree ended with exit code {app.returncode}"
        agent = Agent(program)
        try:
            agent.request("initialize", {"protocolVersion": "2025-06-18"})
            agent.tool("get_current_node")  # an error until the document is open
            return app, agent
        except (ConnectionError, AssertionError) as error:
            agent.process.kill()
            agent.wait_end()
            if time.monotonic() > end:
                app.kill()
                raise AssertionError(f"no agent access after {START_SECONDS} seconds: {error}") from error
            time.sleep(1)


def check_tools(program, agent):
    assert len(agent.request("tools/list")["tools"]) > 10
    guide = agent.tool("get_guide")
    assert "canvases" in guide["topics"], guide
    assert agent.tool("list_tree")["nodes"], "the document has no nodes"

    text = "Größe, данные, 日本語 and 🌳"
    node_id = agent.tool("add_node", name="Agent " + text, type="plain_text", content=text)["id"]
    assert text in agent.tool("read_node", id=node_id)["text"]

    # more than fits in the buffers of the connection, in both directions
    big = "".join(f"line {i} {text}\n" for i in range(20000))
    big_id = agent.tool("add_node", name="Big", type="plain_text", content=big)["id"]
    assert big.strip() in agent.tool("read_node", id=big_id)["text"]

    # another agent at the same time
    other = Agent(program)
    assert text in other.tool("read_node", id=node_id)["text"]
    other.close()

    # an agent that is killed in the middle of a reply leaves CherryTree running
    killed = Agent(program)
    killed.send("tools/call", {"name": "read_node", "arguments": {"id": big_id}})
    killed.process.stdout.read(1)
    killed.process.kill()
    killed.wait_end()
    agent.request("ping")

    times = []
    for _ in range(200):
        start = time.perf_counter()
        agent.request("ping")
        times.append(time.perf_counter() - start)
    times.sort()
    message = f"200 messages: median {times[100] * 1000:.1f} ms, longest {times[-1] * 1000:.1f} ms"
    print(f"::notice title=AI agent access::{message}")


def main(program, document):
    program = os.path.abspath(program)
    if os.name == "nt":
        config_dir = os.path.join(os.environ["LOCALAPPDATA"], APP_NAME)
    else:
        config_dir = os.path.join(os.environ.get("XDG_CONFIG_HOME") or os.path.expanduser("~/.config"), APP_NAME)
    config_path = os.path.join(config_dir, "config.cfg")
    if os.path.exists(config_path):
        sys.exit(f"{config_path} exists: this check would change the settings of CherryTree")
    os.makedirs(config_dir, exist_ok=True)
    with open(config_path, "w", encoding="utf-8") as config:
        config.write("[state]\nagent_access_enabled=true\n")

    # Python 3.9, the one of macOS, does not have this; it is needed on Windows only
    options = {"ignore_cleanup_errors": True} if sys.version_info >= (3, 10) else {}
    with tempfile.TemporaryDirectory(**options) as folder:
        document = shutil.copy(document, os.path.join(folder, "agent" + os.path.splitext(document)[1]))

        agent = Agent(program)
        code = agent.process.wait(timeout=10)
        message = agent.process.stderr.read().decode("utf-8", "replace")
        assert code == 1 and "Cannot reach CherryTree" in message, f"without CherryTree: {code} {message}"
        print("without CherryTree the agent gets an error")

        app, agent = start_app(program, document)
        try:
            check_tools(program, agent)
            agent.close()
            print("the tools work")
            agent = Agent(program)
            agent.request("ping")
        finally:
            app.kill()
            app.wait()
        agent.wait_end()
        print("the connection ends when CherryTree ends")

        # the killed program left its socket file behind
        app, agent = start_app(program, document)
        app.kill()
        app.wait()
        agent.wait_end()
        print("access works again after a crash")
    os.remove(config_path)


if __name__ == "__main__":
    try:
        main(*sys.argv[1:])
    except Exception:
        # one line, which GitHub shows on the page of the run
        print("::error title=AI agent access::" + traceback.format_exc().replace("%", "%25").replace("\n", "%0A"))
        sys.exit(1)
