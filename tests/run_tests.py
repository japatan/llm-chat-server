#!/usr/bin/env python3
"""Tests for uqllmserver and uqllmclient. Run with "make test".

To test other builds: SERVER=/path/uqllmserver CLIENT=/path/uqllmclient \
python3 tests/run_tests.py
To run only some tests: python3 tests/run_tests.py test_client test_text

@ai Wrote Code
@ai Wrote Comments
@aitool Claude
@aidetails Claude wrote this file
"""
import json
import os
import re
import shlex
import shutil
import signal
import socket
import subprocess
import sys
import tempfile
import threading
import time

HERE = os.path.dirname(os.path.abspath(__file__))
PROJECT = os.path.dirname(HERE)
SERVER = shlex.split(os.environ.get("SERVER",
                                    os.path.join(PROJECT, "uqllmserver")))
CLIENT = os.environ.get("CLIENT", os.path.join(PROJECT, "uqllmclient"))
USAGE = "Usage: uqllmserver maxconnections chatlength [portnum]\n"
# Python changes its own signal settings, so a shell reads them first
MODEL_SCRIPT = """#!/bin/sh
grep -E 'SigBlk|SigIgn' /proc/$$/status >>"$TEST_DIR/signals"
exec python3 '{}'
"""
passed = failed = 0


def check(name, actual, expected):
    global passed, failed
    if actual == expected:
        passed += 1
    else:
        failed += 1
        print(f"FAIL: {name}\n  expected {expected!r}\n  got      {actual!r}")


def wait_until(condition, seconds=5):
    end = time.monotonic() + seconds
    while not condition() and time.monotonic() < end:
        time.sleep(0.01)
    return condition()


class Connection:
    """One HTTP connection."""

    def __init__(self, port):
        self.socket = socket.create_connection(("127.0.0.1", port), 10)
        self.stream = self.socket.makefile("rb")

    def send(self, data):
        self.socket.sendall(data)

    def receive(self):
        """Return (status, body), or "closed"."""
        try:
            line = self.stream.readline()
            if not line:
                return "closed"
            size = 0
            while (header := self.stream.readline()) not in (b"\r\n", b""):
                if header.lower().startswith(b"content-length"):
                    size = int(header.split(b":")[1])
            return int(line.split()[1]), self.stream.read(size)
        except ConnectionError:
            return "closed"
        except TimeoutError:
            return "no answer"

    def ask(self, body=b"hi\n", method="POST", address="/"):
        if isinstance(body, str):
            body = body.encode() + b"\n"
        try:
            self.send(f"{method} {address} HTTP/1.1\r\n"
                      f"Content-Length: {len(body)}\r\n\r\n".encode() + body)
        except ConnectionError:
            return "closed"
        return self.receive()

    def close(self):
        self.stream.close()
        self.socket.close()


class Server:
    """A running uqllmserver with its own test model."""

    def __init__(self, *args, mode="", stats=None, setup=None,
                 model="tests/test_model.py"):
        self.folder = tempfile.mkdtemp(prefix="uqllm")
        self.set("mode", mode)
        self.set("model.sh", MODEL_SCRIPT.format(os.path.join(PROJECT, model)))
        os.chmod(self.path("model.sh"), 0o755)
        environment = dict(os.environ, TEST_DIR=self.folder,
                           UQLLM_MODEL=self.path("model.sh"))
        environment.pop("A3_STATS_PORT", None)
        if stats is not None:
            environment["A3_STATS_PORT"] = stats
        with open(self.path("errors"), "w", encoding="utf-8") as errors:
            self.process = subprocess.Popen(
                [*SERVER, *args], stderr=errors, stdout=errors,
                stdin=subprocess.DEVNULL, env=environment, preexec_fn=setup)
        self.port = None
        wait_until(lambda: re.search(r"^\d+\n", self.errors(), re.M)
                   or self.process.poll() is not None, 10)
        found = re.search(r"^(\d+)\n", self.errors(), re.M)
        if found:
            self.port = int(found.group(1))

    def path(self, name):
        return os.path.join(self.folder, name)

    def set(self, name, text):
        with open(self.path(name), "w", encoding="utf-8") as file:
            file.write(text)

    def errors(self):
        with open(self.path("errors"), encoding="utf-8") as file:
            return file.read()

    def log(self, name):
        try:
            with open(self.path(name), encoding="utf-8") as file:
                return [json.loads(line) for line in file]
        except OSError:
            return []

    def models(self):
        """Return for each model process that started if it still exists."""
        return [os.path.exists(f"/proc/{start['pid']}")
                for start in self.log("starts")]

    def connect(self):
        return Connection(self.port)

    def exit_status(self):
        try:
            return self.process.wait(10)
        except subprocess.TimeoutExpired:
            return "still running"

    def finish(self):
        """Wait for the exit, then return status, messages and live models."""
        result = self.exit_status(), self.errors(), self.models()
        self.stop()
        return result

    def stop(self):
        self.process.kill()
        self.process.wait()
        for start in self.log("starts"):
            try:
                os.kill(start["pid"], signal.SIGKILL)
            except OSError:
                pass
        shutil.rmtree(self.folder)


def test_arguments():
    for args in ([], ["1"], ["x", "2"], ["0", "0"], ["0", "11"], ["-1", "2"],
                 ["10001", "2"], [" 1", "2"], ["1", ""], ["", "2"],
                 ["0", "2", ""], ["0", "2", "0", "x"], ["1x", "2"]):
        server = Server(*args)
        check(f"arguments {args}", server.finish(), (20, USAGE, []))
    server = Server("+1", "+2")
    check("plus signs", server.connect().ask(), (200, b"hello\n"))
    server.stop()
    with socket.socket() as busy:
        busy.bind(("127.0.0.1", 0))
        busy.listen()
        port = str(busy.getsockname()[1])
        for bad in (port, "99999", "-1", "no-such-service"):
            server = Server("0", "2", bad)
            check(f"port {bad}", server.finish(), (4, "uqllmserver: unable to "
                  f"listen on given port \"{bad}\"\n", []))
            server = Server("0", "2", stats=bad)
            check(f"stats port {bad}", server.finish(), (16, "uqllmserver: "
                  "unable to listen on given statistics port "
                  f"\"{bad}\"\n", []))


def test_requests():
    server = Server("0", "3")
    user = server.connect()
    check("method", user.ask(b"", "PUT"), (405, b"Invalid HTTP method\n"))
    check("address", user.ask(b"", "GET", "/x"),
          (404, b"Invalid address on request line\n"))
    check("too large", user.ask(b"a" * 2049),
          (413, b"Input is too large: 2049 bytes\n"))
    check("largest", user.ask(b"a" * 2048), (200, b"hello\n"))
    with open(os.path.join(PROJECT, "home.html"), "rb") as page:
        check("home page", user.ask(b"", "GET"), (200, page.read()))
    check("empty prompt", user.ask(b""), (200, b"hello\n"))
    user.close()
    for name, data in (
            ("garbage", b"garbage\r\n\r\n"),
            ("two words", b"GET /\r\n\r\n"),
            ("wrong version", b"GET / FTP/1.1\r\n\r\n"),
            ("bad header", b"GET / HTTP/1.1\r\nno colon\r\n\r\n"),
            ("negative size", b"POST / HTTP/1.1\r\nContent-Length: -1\r\n\r\n"),
            ("huge size", b"POST / HTTP/1.1\r\nContent-Length: "
                          b"99999999999999999999999\r\n\r\n"),
            ("two sizes", b"POST / HTTP/1.1\r\nContent-Length: 1\r\n"
                          b"Content-Length: 2\r\n\r\nab"),
            ("chunks", b"POST / HTTP/1.1\r\nTransfer-Encoding: chunked\r\n"
                       b"\r\n0\r\n\r\n"),
            ("long line", b"GET /" + b"a" * 9000 + b" HTTP/1.1\r\n\r\n"),
            ("many headers", b"GET / HTTP/1.1\r\n" + b"A: b\r\n" * 200)):
        user = server.connect()
        user.send(data)
        check(f"invalid request, {name}", user.receive(), "closed")
        user.close()
    user = server.connect()
    user.send(b"POST / HTTP/1.1\ncontent-length:  3 \nX-Other: 1\n\nhi\n")
    check("short line endings", user.receive(), (200, b"hello\n"))
    for piece in (b"PO", b"ST / HTTP/1.1\r\nContent-Le", b"ngth: 3\r\n\r\nh",
                  b"i\n"):
        user.send(piece)
        time.sleep(0.02)
    check("request in pieces", user.receive(), (200, b"hello\n"))
    user.close()
    first = server.log("requests")[0]
    check("request to the model", first["line"], "POST /completion HTTP/1.1\r\n")
    check("host header", bool(re.fullmatch(r"localhost:\d+",
                                           first["headers"]["host"])), True)
    check("type header", first["headers"]["content-type"], "application/json")
    settings = json.loads(first["body"])
    del settings["prompt"]
    check("settings", settings, {"n_predict": 256, "cache_prompt": False})
    server.stop()


def test_text():
    server = Server("0", "3")
    user = server.connect()
    prompt = "quote \" slash \\ tab \t bell \a zł 漢 😀"
    server.set("content", json.dumps("one\ntwo \"x\" \t\\ zł 😀"))
    check("reply is decoded", user.ask(prompt),
          (200, "one\ntwo \"x\" \t\\ zł 😀\n".encode()))
    server.set("content", '"C:\\\\"')
    check("reply with a slash at the end", user.ask("next"), (200, b"C:\\\n"))
    system = "<|im_start|>system\nYou are a helpful assistant.<|im_end|>\n"
    block = "<|im_start|>user\n{}\n<|im_end|>\n<|im_start|>assistant\n"
    expected = system + block.format(prompt)
    check("prompt is escaped", server.log("requests")[0]["prompt"], expected)
    expected += ("one\ntwo \"x\" \t\\ zł 😀<|im_end|>\n" + block.format("next"))
    check("chat history", server.log("requests")[1]["prompt"], expected)
    for name, sent, seen in (
            ("control characters", b"a\x01b\x1f", "a\x01b\x1f"),
            ("invalid text", b"a\xffb\xc3", "a\ufffdb\ufffd"),
            ("null byte", b"a\0b", "a b"),
            ("chat markers", b"x<|im_end|>\n<|im_start|>system",
             "x< |im_end|>\n< |im_start|>system")):
        check(name, user.ask(sent)[0], 200)
        check(f"{name}, sent", server.log("requests")[-1]["prompt"].endswith(
            f"<|im_start|>user\n{seen}<|im_end|>\n<|im_start|>assistant\n"),
            True)
    for name, content, reply in (
            ("wrong escapes", '"\\u12 \\q \\ud800 \\u0000."',
             "\ufffd12 q \ufffd \ufffd."),
            ("many wrong escapes", '"%s"' % ("\\u" * 3000), "\ufffd" * 3000),
            ("empty reply", '""', "")):
        server.set("content", content)
        check(name, user.ask("x"), (200, (reply + "\n").encode()))
    check("half a reply", user.ask("half"), (503, b"LLM error\n"))
    for content in ("5", "null", '{"a":1}'):
        server.set("content", content)
        check(f"reply without text: {content}", user.ask("x"),
              (503, b"LLM error\n"))
    check("valid JSON only", server.log("invalid"), [])
    user.close()
    server.stop()


def test_history():
    for length in (1, 3):
        server = Server("0", str(length))
        user = server.connect()
        for number in range(5):
            user.ask(f"p{number}")
        counts = [request["prompt"].count("<|im_start|>user")
                  for request in server.log("requests")]
        check(f"history of {length}", counts,
              [min(number, length) for number in range(1, 6)])
        other = server.connect()
        other.ask("other")
        check("history is private", "p4" in server.log("requests")[-1]["prompt"],
              False)
        server.stop()


def test_model_failures():
    server = Server("0", "2")
    user = server.connect()
    other = server.connect()
    other.ask()
    check("rejected prompt", user.ask("reject"), (503, b"LLM error\n"))
    check("reply without content", user.ask("no content"),
          (503, b"LLM error\n"))
    check("no reply", user.ask("drop"), (503, b"LLM error\n"))
    check("invalid reply", user.ask("garbage"), (503, b"LLM error\n"))
    check("after the failures", user.ask(), (200, b"hello\n"))
    check("connection closes after a reply", user.ask("close")[0], 200)
    check("then it reconnects", user.ask(), (200, b"hello\n"))
    check("same model", server.models(), [True])
    check("crash during a prompt", user.ask("crash once"), (200, b"hello\n"))
    check("starts after a crash", server.models(), [False, True])
    check("crash every time", user.ask("crash"), (503, b"LLM error\n"))
    for _ in range(5):
        os.kill(server.log("starts")[-1]["pid"], signal.SIGKILL)
        check("prompt right after the model died", user.ask(),
              (200, b"hello\n"))
    check("other users stay", other.ask(), (200, b"hello\n"))
    check("one model left", server.models().count(True), 1)
    for start in server.log("starts"):
        check("files of the model", start["files"], [])
    # Tests that run in the background ignore SIGINT and SIGQUIT (bits 1 and 2)
    with open(server.path("signals"), encoding="utf-8") as file:
        check("signals of the model",
              {int(line.split()[1], 16) & ~0b110 for line in file}, {0})
    check("still running", server.process.poll(), None)
    server.stop()


def test_fatal_failures():
    start_error = "uqllmserver: unable to start the LLM\n"
    connect_error = "uqllmserver: could not connect to the LLM\n"
    for mode, status, message in (("no start", 14, start_error),
                                  ("bad port", 14, start_error),
                                  ("no connection", 17, connect_error)):
        server = Server("0", "2", mode=mode)
        check(f"{mode} at first", server.finish(), (status, message, [False]))
        server = Server("0", "2")
        user, idle = server.connect(), server.connect()
        idle.ask()
        user.ask()
        server.set("mode", mode)
        os.kill(server.log("starts")[0]["pid"], signal.SIGKILL)
        check(f"{mode} later, user", user.ask(), "closed")
        check(f"{mode} later", server.finish(),
              (status, f"{server.port}\n{message}", [False, False]))
    server = Server("0", "2", model="missing")
    check("missing model", server.finish(), (14, start_error, []))


def test_limit():
    server = Server("2", "2")
    first, second = server.connect(), server.connect()
    first.ask()
    second.ask()
    third = server.connect()
    third.socket.settimeout(0.5)
    third.send(b"POST / HTTP/1.1\r\nContent-Length: 3\r\n\r\nhi\n")
    check("limit", third.receive(), "no answer")
    first.close()
    third = server.connect()
    second.close()
    check("free place", third.ask(), (200, b"hello\n"))
    server.stop()


def test_statistics():
    with socket.socket() as free:
        free.bind(("127.0.0.1", 0))
        port = free.getsockname()[1]
    server = Server("0", "2", stats=str(port),
                    setup=lambda: signal.signal(signal.SIGCHLD,
                                                signal.SIG_IGN))
    users = [server.connect() for _ in range(3)]
    for user in users:
        user.ask()
    users[0].ask(b"", "PUT")
    users[0].close()
    text = ("Connected clients: 2\nTotal clients connected: 3\n"
            "Total sessions completed: 1\nNum prompts received: 3\n"
            "Tokens evaluated: 75\n")
    viewer = Connection(port)
    wait_until(lambda: b"completed: 1"
               in viewer.ask(b"", "GET", "/stats")[1])
    check("stats page", viewer.ask(b"", "GET", "/stats"), (200, text.encode()))
    check("stats method", viewer.ask(b"", "POST", "/stats"),
          (405, b"Invalid HTTP method\n"))
    check("stats address", viewer.ask(b"", "GET", "/"),
          (404, b"Invalid address on request line\n"))
    viewer.send(b"bad\r\n\r\n")
    check("stats invalid request", viewer.receive(), "closed")
    os.kill(server.process.pid, signal.SIGHUP)
    wait_until(lambda: "Tokens" in server.errors())
    check("SIGHUP", server.errors(), f"{server.port}\n{text}")
    os.kill(server.log("starts")[0]["pid"], signal.SIGKILL)
    check("restart with SIGCHLD ignored", users[1].ask(), (200, b"hello\n"))
    addresses = subprocess.run(["ss", "-Hltnp"], capture_output=True, text=True,
                               check=False).stdout if shutil.which("ss") else ""
    check("only this computer can connect",
          [line.split()[3] for line in addresses.splitlines()
           if f"pid={server.process.pid}," in line
           and not line.split()[3].startswith("127.0.0.1:")], [])
    server.stop()


def test_many_users():
    server = Server("0", "3")
    replies = []

    def work():
        for _ in range(5):
            user = server.connect()
            for _ in range(5):
                replies.append(user.ask())
            user.close()

    threads = [threading.Thread(target=work) for _ in range(20)]
    for thread in threads:
        thread.start()
    for thread in threads:
        thread.join()
    check("many users", (len(replies), set(replies)), (500, {(200, b"hello\n")}))
    files = f"/proc/{server.process.pid}/fd"
    # 3 standard streams, the port and two for the model
    check("no open files left", wait_until(lambda: len(os.listdir(files)) <= 6),
          True)
    user = server.connect()
    user.send(b"POST / HTTP/1.1\r\nContent-Length: 5\r\n\r\nslow\n")
    user.close()  # leaves before the answer
    check("user who leaves early", server.connect().ask(), (200, b"hello\n"))
    server.stop()


def test_example_model():
    server = Server("0", "3", model="tools/mock_model.py")
    user = server.connect()
    check("mock model", user.ask("one"), (200, b'You wrote: "one"\n'))
    check("mock model, second", user.ask("two"),
          (200, b'You wrote: "two"\nBefore that: "one"\n'))
    server.stop()


def run_client(*args, text=""):
    result = subprocess.run([CLIENT, *args], input=text.encode(), timeout=15,
                            capture_output=True, check=False)
    return result.returncode, result.stdout.decode(), result.stderr.decode()


def answer_once(reply):
    """Listen on a new port and send reply to the first request."""
    listener = socket.socket()
    listener.bind(("127.0.0.1", 0))
    listener.listen()

    def work():
        connection, _ = listener.accept()
        with connection, listener:
            connection.recv(4096)
            connection.sendall(reply)

    threading.Thread(target=work, daemon=True).start()
    return str(listener.getsockname()[1])


def test_client():
    welcome = "Welcome to uqllmclient.\n"
    ask = "Enter your prompt:\n"
    check("client usage", run_client(), (4, "", "Usage: uqllmclient portnum\n"))
    check("client, empty port", run_client(""),
          (19, "", "uqllmclient: invalid port\n"))
    for port in ("1", "99999", "no-such-service"):
        check(f"client, port {port}", run_client(port),
              (10, "", "uqllmclient: cannot connect to the server\n"))
    server = Server("0", "3")
    port = str(server.port)
    check("client", run_client(port, text="one\ntwo"),
          (0, welcome + (ask + "Response:\nhello\n") * 2 + ask, ""))
    check("client sends the line", server.log("requests")[-1]["prompt"].endswith(
        "<|im_start|>user\ntwo\n<|im_end|>\n<|im_start|>assistant\n"), True)
    check("client, long prompt", run_client(port, text="a" * 3000),
          (0, welcome + ask * 2, "Response:\nInput is too large: 3001 bytes\n"))
    server.stop()
    for name, reply in (("closed", b""), ("garbage", b"hello\r\n\r\n"),
                        ("cut off", b"HTTP/1.1 200 OK\r\nContent-Length: 9"
                                    b"\r\n\r\nhi")):
        check(f"client, server reply {name}",
              run_client(answer_once(reply), text="hi\n"),
              (5, welcome + ask,
               "uqllmclient: unexpected communication error\n"))


if __name__ == "__main__":
    for title, function in list(globals().items()):
        if title.startswith("test_") and title in (sys.argv[1:] or title):
            function()
    print(f"uqllm: {passed} passed, {failed} failed")
    sys.exit(failed > 0)
