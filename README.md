# LLM chat server

A chat server and a command line client in C. The server shares one language model between many users over HTTP. The programs are called `uqllmserver` and `uqllmclient`.

![Chat page of uqllmserver in a browser](docs/uqllm-chat.png)

**Contents**

- [Quick start](#quick-start)
- [How it works](#how-it-works)
- [Server options](#server-options)
- [Use your own model](#use-your-own-model)
- [Code and tests](#code-and-tests)
- [Limits](#limits)
- [Background and use of AI](#background-and-use-of-ai)

## Quick start

You need Linux (or WSL on Windows), `gcc`, `make`, and Python 3 for the demo and the tests. The included stand-in for a model only repeats what you write, so you can try the server without a real one:

```bash
make
UQLLM_MODEL=./tools/mock_model.py ./uqllmserver 0 5 8080
```

Then open <http://localhost:8080/>, or start the client in a second terminal:

```bash
./uqllmclient 8080
```

## How it works

```mermaid
flowchart LR
    B[Browser] -->|HTTP| S[uqllmserver<br>one thread per connection]
    C[uqllmclient] -->|HTTP| S
    S -->|JSON over HTTP,<br>one prompt at a time| M[Language model<br>separate process]
    S -->|starts and restarts| M
```

- **Threads:** each connection has its own thread. A mutex lets one prompt at a time reach the model, and a semaphore limits the number of connections.
- **Chat history:** each connection has its own history, which the server sends to the model again with every prompt.
- **Failures:** if the model stops, the server starts it again and repeats the prompt, up to three attempts. Other users stay connected.
- **No extra libraries:** the HTTP and JSON code is in this repository.

## Server options

```text
uqllmserver maxconnections chatlength [portnum]
```

| Setting | Meaning |
| --- | --- |
| `maxconnections` | Most users at once; `0` means no limit |
| `chatlength` | How many earlier prompts, with their replies, the model sees again (1 to 10) |
| `portnum` | Port of the server; without it, the system picks a free one. The server prints the port. |
| `UQLLM_MODEL` | Environment variable: the model program to start (default: `smollm2`) |
| `A3_STATS_PORT` | Environment variable: port for a statistics page at `/stats` |

The server also prints its statistics when it receives a `SIGHUP` signal.

## Use your own model

The program in `UQLLM_MODEL` starts without arguments. It must:

1. Print the port that it listens on, as one line.
2. Answer `POST /completion` on that port. The request is JSON with the text in `prompt`.
3. Reply with JSON that contains `content` (the answer) and `tokens_evaluated` (a number).

[`tools/mock_model.py`](tools/mock_model.py) is a short example.

## Code and tests

| File | Job |
| --- | --- |
| `uqllmserver.c` | Connections, chat history, statistics, model process |
| `uqllmclient.c` | Command line client |
| `http.c`, `json.c` | Read and write HTTP messages and JSON |
| `sockets.c`, `memory.c` | Small shared helpers |
| `home.html` | Chat page for the browser |

`make test` runs 132 checks: many users at once, model crashes, broken HTTP and JSON, and special characters. They pass on Ubuntu with `gcc`, also with AddressSanitizer, UndefinedBehaviorSanitizer and ThreadSanitizer, which look for memory and threading errors.

## Limits

- The server only accepts connections from the same computer. It has no sign-in and no encryption.
- A browser can keep its connection open, so the model may still remember a chat after you reload the page.
- This version was tested with the stand-in model, not with the real `smollm2` program from the course.

## Background and use of AI

This project started as an assignment for CSSE2310 at The University of Queensland in Semester 1, 2026. This is not the submitted version: bugs found later are fixed, and the course libraries are replaced.

The `@ai` tags in the code describe how AI was used in the original coursework. The later clean-up, bug fixes, tests and replacement code were made with Claude.

If you take this course, do your own work: copying from here is academic misconduct.

Related projects: [synonym-finder](https://github.com/japatan/synonym-finder) and [mini-build-tool](https://github.com/japatan/mini-build-tool).
