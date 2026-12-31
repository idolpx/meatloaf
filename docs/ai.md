# Talking to an AI server with ai://

A C64 program can hold a conversation with an AI server. It opens `AI://`, prints a question and
reads the answer. Meatloaf does the rest: it keeps the key, remembers the conversation, and turns
the answer into text the C64 can show.

It works with OpenAI and with any server that offers the same "chat completions" address, also one
on your own computer. For a ready program, see [apps/ai](../apps/ai/README.md).

Boards without PSRAM (`MIN_CONFIG` builds) do not have `AI://`.

## Setting it up

Type these on the Meatloaf console, not on the C64.

### OpenAI

You need an API key from OpenAI, and credit on that account. Then:

    ai key openai sk-...

That is all. `openai` is built in and is the default. Its model is `gpt-5.4-nano`. To use another
one:

    ai set openai model <name>

### A server on your own computer (Ollama)

1. Install Ollama and get a model, for example `ollama pull qwen2.5:0.5b`.
2. Ollama only listens to its own computer at first. Start it with `OLLAMA_HOST=0.0.0.0` set, and
   let port 11434 through the computer's firewall. Everyone on your network can then use it.
3. Tell Meatloaf the address of the computer and the model, and make it the default:

       ai set ollama url http://192.168.1.20:11434/v1/chat/completions
       ai set ollama model qwen2.5:0.5b
       ai default ollama

No key is needed. The name `ollama` is your choice. It can hold letters, digits, `-` and `_`.

Other servers work the same way. The url is always the complete address, up to and including
`/chat/completions`. The model name is the one the server uses.

### All console commands

| Command | What it does |
|---|---|
| `ai` | Lists the providers: name, url, model, and `key set` or `no key`. A `*` marks the default. |
| `ai key <name> <key>` | Saves a key. Meatloaf never shows it again. |
| `ai key <name>` | Deletes the key. |
| `ai set <name> url <address>` | Sets the address. This is also how you add a provider. |
| `ai set <name> model <model>` | Sets the model. |
| `ai set <name> system <text>` | Sets the instructions for the model. `""` brings the built-in ones back. |
| `ai default <name>` | Chooses the provider that `AI://` uses. |

The built-in instructions are: "Answer in plain text without Markdown. Be brief, the reader has a
40 column screen."

The providers are kept in `config.json`, without the keys. To remove one, delete its key with
`ai key <name>`, take its entry out of `config.json`, and type `config load`.

A channel that is already open keeps its settings. Changes apply at the next `OPEN`. A new key
applies to the next question.

A console line can hold 255 characters. A longer one is not run, and the console says so.

## Your key

- Keys are kept in Meatloaf's [secrets folder](secrets.md), never on the SD card.
- A key belongs to the server, not to the name. It is only sent to the address it was saved for. If
  you give a provider the url of another server, enter a key for that one.
- An address with `http://` sends the key and the conversation unencrypted. `ai key` warns you.
  Use a key only with `https://`, or on a network you trust.
- With `https://` the server needs a certificate from a known authority. A server that signed its own
  certificate can only be reached with `http://`.
- Meatloaf does not follow a server that sends it on to another address.

## From BASIC

    10 open 2,8,2,"ai://"
    20 q$="":input "question";q$:if q$="" then close 2:end
    30 print#2,q$
    40 get#2,a$:s=st:print a$;:if s=0 then 40
    50 print:goto 20

| Statement | Meaning |
|---|---|
| `OPEN 2,8,2,"AI://"` | Starts a conversation with the default provider. |
| `OPEN 2,8,2,"AI://OLLAMA"` | The same with the provider `ollama`. |
| `PRINT#2,Q$` | Asks. The question ends at the carriage return, so `PRINT#2,A$;` can build a long one. |
| `GET#2,A$` | Reads the answer, one character at a time. `ST` is 64 with the last one. |
| `CLOSE 2` | Ends the conversation. Meatloaf forgets it. |

- Leave the channel open between questions. That is what makes it one conversation.
- Copy `ST` right after the `GET#`, before any other statement can change it.
- The channel number after the device must be 2 to 14. `LOAD"AI://",8` does not work.
- Two open channels are two separate conversations.
- An unknown provider gives `74,DRIVE NOT READY` on the command channel.
- **Read the answer to its end before you print to the channel again.** Any `PRINT#`, even an empty
  or unfinished line, throws away text that is still waiting. A new question or a command stops the
  answer that is running. When the server pauses, the C64 is still waiting in its `GET#`, for up to
  30 seconds, and your program can only print after that.
- The question is sent at the first `GET#` after it, not at the `PRINT#`. A second question before
  that `GET#` replaces the first.
- The answer comes in pieces. The last character of a piece only appears when the next piece has
  arrived, because the drive must know whether another one follows.
- Letters keep their case. Switch to lower case with `PRINT CHR$(14)` to see it. Curly quotes, long
  dashes and bullets become plain ones. A character the C64 does not have becomes `?`.

### Lines that start with /

These are for Meatloaf and are not sent to the server. Read the reply like an answer.

| Line | What it does | Reply |
|---|---|---|
| `/new` | Forgets the conversation. | `ok` |
| `/model <name>` | Uses another model on this channel. | `ok`, or `?model name missing` without a name |
| `/system <text>` | Uses other instructions on this channel. Without a text the provider's come back. | `ok` |
| `/status` | Tells how the last question went. | `0,"ok"` |

For a question that begins with a `/`, type two: `//` sends one. Any other word after `/` gives
`?unknown command`.

## Errors

An error is an answer that starts with `?`. When it happens in the middle of an answer, it comes on a
new line after the text.

| Error | What to do |
|---|---|
| `?no key for openai` | Type `ai key openai <key>` on the console. Nothing was sent. |
| `?key refused` | The server does not accept the key. Enter it again. |
| `?no credit or too many requests` | Wait a while, or check the credit of your account. |
| `?cannot connect` | Check the url, the network, and whether the server is running. |
| `?connection lost` | Ask again. Text that had already arrived is remembered. |
| `?no answer` | The server took too long, or sent no text. |
| `?server error <number>` | The server answered with this HTTP status and gave no reason. |
| `?question too long` | A question can be 4096 characters. |
| `?` and another text | The server's own message, for example about an unknown model. |

An answer can also start with `?` by itself. A program that must be sure asks for the status:

    print#2,"/status":input#2,c,t$

| Code | Meaning |
|---|---|
| 0 | It went well. |
| 1 | No connection, or it broke. |
| 2 | It took too long, or there was no text. |
| 3 | Meatloaf did not send the question: no key, or too long. |
| 200 | The server reported an error inside its answer. |
| other | The HTTP status of the server, for example 401. |

The commands with `/` do not change the status. An answer that you interrupt counts as 0. After a
question that gave no text at all, the conversation is as it was before.

## Waiting

| Wait | At most |
|---|---|
| Connecting | 10 seconds, plus the time to look up the server's name |
| The first text of an answer, connecting included | 60 seconds |
| The next text, once the answer has begun | 30 seconds |

A server at home may need most of the first minute to load a model. A model that thinks for a long
time without sending text ends in `?no answer`.

**While Meatloaf waits, its other drives do not answer.** That can be a minute. If you reset the C64
during the wait, Meatloaf notices only when the wait is over.

## What it remembers, and what it costs

The server does not remember anything. With each question Meatloaf sends the instructions and the
conversation so far. A paid server charges for that text **every time**, so a question late in a long
conversation costs more than the first one. Type `/new` when you change the subject.

Meatloaf remembers 16384 bytes of questions and answers. When that is full, it forgets the oldest
question and its answer first. You always get the whole answer, but only its first 8192 bytes are
remembered.
