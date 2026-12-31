#!/usr/bin/env python3
"""A stand-in for an OpenAI-compatible server, to try AI:// without one.

    python3 fake_ai_server.py [port]        (default 8080)
    ai set fake url http://<this computer>:8080/v1/chat/completions
    ai set fake model x

The question selects what happens; any other question is repeated in the answer.

    slow        a word every two seconds
    silent      no text at all, only signs of life
    401, 429    refused with that status
    drop        the connection breaks in the middle of the answer
    plain       one JSON reply instead of an event stream
    redirect    sends the client to another address, which must not be called
    utf8        special characters, cut in the middle
    closeafter  a whole answer, after which the connection is closed without notice
"""

import json
import sys
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

STARTED = time.time()


class Handler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, *_):
        pass

    def say(self, text):
        print(f"{time.time() - STARTED:7.1f} port {self.client_address[1]}: {text}", flush=True)

    def finish(self):
        super().finish()
        self.say("connection ended")

    def reply(self, status, body, **headers):
        data = json.dumps(body).encode()
        self.send_response(status)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(data)))
        for name, value in headers.items():
            self.send_header(name, value)
        self.end_headers()
        self.wfile.write(data)

    def chunk(self, data):
        self.wfile.write(b"%x\r\n%s\r\n" % (len(data), data))

    def text(self, text):
        # Not escaped, so that special characters travel as UTF-8.
        event = {"choices": [{"index": 0, "delta": {"content": text}}]}
        return f"data: {json.dumps(event, ensure_ascii=False)}\n\n".encode()

    def do_POST(self):
        body = self.rfile.read(int(self.headers.get("Content-Length", 0)))
        # Whether a key came is all that is ever shown of it.
        key = "with" if self.headers.get("Authorization") else "without"
        if self.path == "/elsewhere":
            self.say(f"WRONG: the redirect was followed, {key} Authorization")
            return self.reply(200, {})
        request = json.loads(body)
        question = request["messages"][-1]["content"]
        self.say(f"{key} Authorization, {len(request['messages'])} messages, question {question[:60]!r}")

        if question in ("401", "429"):
            return self.reply(int(question), {"error": {"message": "refused by the fake server"}})
        if question == "redirect":
            return self.reply(307, {}, Location="/elsewhere")
        if question == "plain":
            return self.reply(200, {"choices": [{"message": {"content": "A plain reply."}}]})

        self.send_response(200)
        self.send_header("Content-Type", "text/event-stream")
        self.send_header("Transfer-Encoding", "chunked")
        self.end_headers()
        if question == "utf8":
            data = self.text("“quotes” – dash… é ü €\r\nnext line")
            for i in range(0, len(data), 7):
                self.chunk(data[i:i + 7])
                time.sleep(0.05)
        elif question == "silent":
            while True:
                self.chunk(b": still here\n\n")
                time.sleep(5)
        else:
            words = "One two three four five six." if question in ("slow", "drop", "closeafter") \
                else f"You asked: {question}"
            for i, word in enumerate(words.split(" ")):
                if question == "drop" and i == 3:
                    self.close_connection = True
                    return
                self.chunk(self.text(word if i == 0 else " " + word))
                time.sleep(2 if question == "slow" else 0.1)
        self.chunk(b"data: [DONE]\n\n")
        self.wfile.write(b"0\r\n\r\n")
        self.close_connection = question == "closeafter"
        self.say("answered")


class Server(ThreadingHTTPServer):
    daemon_threads = True

    def handle_error(self, request, client_address):
        print(f"port {client_address[1]}: {sys.exc_info()[1]!r}", flush=True)


if __name__ == "__main__":
    port = int(sys.argv[1]) if len(sys.argv) > 1 else 8080
    print(f"listening on port {port}", flush=True)
    Server(("", port), Handler).serve_forever()
