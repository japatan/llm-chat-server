#!/usr/bin/env python3
"""Language model for the tests. It fails on request and logs what it receives.

TEST_DIR/mode sets how the next process starts, and the last user message of a
prompt selects how one request is answered.

@ai Wrote Code
@ai Wrote Comments
@aitool Claude
@aidetails Claude wrote this file
"""
import json
import os
import re
import socket
import threading
import time

FOLDER = os.environ["TEST_DIR"]


def path(name):
    return os.path.join(FOLDER, name)


def log(name, value):
    with open(path(name), "a", encoding="utf-8") as file:
        file.write(json.dumps(value) + "\n")


def read(name):
    try:
        with open(path(name), encoding="utf-8") as file:
            return file.read()
    except OSError:
        return ""


def serve(connection):
    stream = connection.makefile("rb")
    while line := stream.readline():
        headers = {}
        while (header := stream.readline()) not in (b"\r\n", b""):
            name, value = header.decode().split(":", 1)
            headers[name.lower()] = value.strip()
        body = stream.read(int(headers.get("content-length", 0)))
        status = "200 OK"
        try:
            prompt = json.loads(body.decode("utf-8"))["prompt"]
        except ValueError:
            log("invalid", repr(body))
            prompt, status = "", "400 Bad Request"
        log("requests", {"line": line.decode(), "headers": headers,
                         "body": body.decode("utf-8", "replace"),
                         "prompt": prompt})
        users = re.findall(r"<\|im_start\|>user\n(.*?)<\|im_end\|>", prompt,
                           re.DOTALL)
        order = users[-1].strip() if users else ""
        if order == "crash" or (order == "crash once"
                                and not read("crashed")):
            log("crashed", True)
            os._exit(1)
        if order == "drop":
            break
        if order == "garbage":
            connection.sendall(b"what?\r\n\r\n")
            continue
        if order == "slow":
            time.sleep(0.5)
        if order == "reject":
            status = "500 Internal Server Error"
        content = read("content") or '"hello"'
        reply = ('{"index":0,"note":"\\"content\\":\\"wrong\\"","settings":'
                 '{"content":"wrong"},"content":%s,"tokens":[1,{"a":"]"}],'
                 '"tokens_evaluated":25}' % content).encode()
        if order == "no content":
            reply = b'{"tokens_evaluated":25}'
        if order == "half":
            reply = b'{"content":"no end'
        connection.sendall(b"HTTP/1.1 %s\r\nContent-Length: %d\r\n\r\n%s"
                           % (status.encode(), len(reply), reply))
        if order == "close":
            break
    connection.shutdown(socket.SHUT_RDWR)
    connection.close()


def main():
    log("starts", {
        "pid": os.getpid(),
        "files": [os.readlink(f"/proc/self/fd/{fd}") for fd in range(3, 64)
                  if os.path.exists(f"/proc/self/fd/{fd}")]})
    mode = read("mode")
    if mode == "no start":
        return
    listener = socket.socket()
    listener.bind(("127.0.0.1", 0))
    if mode == "no connection":  # a port where nothing listens
        print(listener.getsockname()[1], flush=True)
        time.sleep(60)
    listener.listen()
    print("nonsense" if mode == "bad port" else listener.getsockname()[1],
          flush=True)
    while True:
        connection, _ = listener.accept()
        threading.Thread(target=serve, args=[connection], daemon=True).start()


if __name__ == "__main__":
    main()
