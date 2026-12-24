#!/usr/bin/env python3
"""Stand-in for the smollm2 language model, to try uqllmserver without one.

It repeats what you wrote, so it is not intelligent. It speaks the same
protocol as the real program: print a port number, then answer
POST /completion with JSON.

@ai Wrote Code
@ai Wrote Comments
@aitool Claude
@aidetails Claude wrote this file
"""
import json
import os
import re
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

USER_MESSAGE = re.compile(r"<\|im_start\|>user\n(.*?)<\|im_end\|>", re.DOTALL)


class Model(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"  # keeps the connection open
    wbufsize = -1  # sends headers and body together

    def do_POST(self):
        body = self.rfile.read(int(self.headers.get("Content-Length", 0)))
        try:
            prompt = json.loads(body)["prompt"]
            messages = USER_MESSAGE.findall(prompt)
            text = messages[-1].strip()
        except (ValueError, KeyError, TypeError, IndexError):
            self.reply(400, {"error": "invalid request"})
            return
        answer = f'You wrote: "{text}"'
        if len(messages) > 1:
            answer += f'\nBefore that: "{messages[-2].strip()}"'
        self.reply(200, {"content": answer,
                         "tokens_evaluated": len(prompt.split())})

    def reply(self, status, values):
        body = json.dumps(values).encode()
        self.send_response(status)
        self.send_header("Content-Type", "application/json; charset=utf-8")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *args):
        pass


def stop_with_parent():
    """End this program when uqllmserver is gone."""
    parent = os.getppid()
    while os.getppid() == parent:
        time.sleep(1)
    os._exit(0)


if __name__ == "__main__":
    server = ThreadingHTTPServer(("127.0.0.1", 0), Model)
    threading.Thread(target=stop_with_parent, daemon=True).start()
    print(server.server_port, flush=True)
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass
