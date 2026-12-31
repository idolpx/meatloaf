# ai:// example

`chat.bas` is a chat for the C64. You type a question, Meatloaf sends it to an AI server, and the
answer appears on the screen while the server writes it.

    Chat with AI
    /new starts over, q quits

    You> What is a SID chip?
    The SID is the C64's sound chip. It has
    three voices and a filter.

    You> Who designed it?

First give Meatloaf a key, or the address of a server of your own: see [docs/ai.md](../../docs/ai.md).

The program is plain BASIC V2 in petcat format:

    petcat -w2 -o chat.prg -- chat.bas

No line is longer than 80 characters, so it can also be typed in.

## Settings

| Line | Variable | Meaning |
|---|---|---|
| 20 | `dv` | Device number of Meatloaf, 8 as it comes. |
| 30 | `p$` | Name of the provider, for example `"ollama"`. Empty means the default one. |

## Using it

| Type | What happens |
|---|---|
| a question | It is sent when you press RETURN. A line can hold 200 characters. |
| `/new` | Starts over: the conversation so far is forgotten. |
| `/model <name>` | Another model, until you quit. |
| `/system <text>` | Other instructions, until you quit. Without a text the usual ones come back. |
| `/status` | `0,"ok"` when the last question went well, otherwise a code and the reason. |
| `q` | Quit. The conversation is forgotten. |

- INST/DEL deletes the last character. The cursor keys do nothing.
- A line that starts with `?` is usually an error, such as `?key refused`. They are listed in
  [docs/ai.md](../../docs/ai.md#errors).
- After a question the screen can stay still for up to a minute, until the first words arrive.
- `?cannot open ai://` with `74` means that Meatloaf does not know the provider in line 30.

## How it works

    60 open15,dv,15:open2,dv,2,"ai://"+p$
    140 print#2,l$
    220 get#2,a$:s=st
    250 ifs=0then220

Characters are collected in `w$` until a word is complete. Subroutine 1100 prints the word, on a new
line if it does not fit in the 40 columns. A word of more than 40 characters is cut.

`GET#` is used for the answer because `INPUT#` stops at commas and cannot take a long line.
Subroutine 3000 reads the keyboard, because `INPUT` stops at commas and colons.
