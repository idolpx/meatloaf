# Where Meatloaf keeps passwords and keys

Meatloaf keeps its passwords and private keys in one folder on internal flash: `/.sys/secrets`.
They are never written to the SD card.

| Secret | File in `/.sys/secrets` | Where it was in older firmware |
|---|---|---|
| Wi-Fi passwords, by network name | `wifi.json` | `/.sys/config.ini`, on flash and on the SD card |
| Apple TV pairings | `airplay.json` (a damaged one is kept as `airplay.json.bak`) | `/.sys/airplay.json` |
| Fire TV key | `adbkey` | `/.sys/adbkey` |
| Roku developer passwords, by serial number | `roku.json` | `/.sys/config.json` |
| SSH private keys and `known_hosts` | `ssh/` | `/.sys/ssh/` |
| Keys for `AI://`, by server address | `ai.json` | not in older firmware |

After an update, your secrets move there by themselves on the first boot. You do not have to enter
the Wi-Fi password or pair a TV again.

## Who can read them

- The web server and WebDAV answer 403 for the folder and everything in it.
- The console, a `LOAD` from the C64 and a drive cannot open or rename the files.
- A WebDAV copy of `/.sys` leaves the folder out. Moving, deleting or replacing `/.sys` is refused.
- The console can list the files (`ls /.sys/secrets`) and delete them (`rm`).

The files are not encrypted. Someone who has the board and a USB cable can read its flash.

**Not covered:**

- A password inside a mounted URL, such as `ftp://user:password@server/`, stays in
  `/.sys/devices.json`, and that file can be read.
- A program on the C64 can still ask for the password of the current Wi-Fi network, with the raw
  FujiNet command "get SSID".

## Erasing the flash

Uploading a filesystem image or erasing the flash deletes all secrets. The SD card does not bring
the Wi-Fi password back, because it no longer holds it: enter it again, pair the TVs again and copy
your SSH keys and AI keys again.

## Resetting a secret

Delete it on the console, then type `reboot`. The reboot matters: until then Meatloaf may still use
the copy it has in memory.

| To reset | Type | What happens next |
|---|---|---|
| One Wi-Fi network | `wifi forget <name>` | The network and its password are gone. No reboot is needed. |
| All Wi-Fi passwords | `rm /.sys/secrets/wifi.json` | Enter each password again. |
| All Apple TV pairings | `rm /.sys/secrets/airplay.json` | The next `play` on each TV shows a new PIN. |
| The Fire TV key | `rm /.sys/secrets/adbkey` | Meatloaf makes a new key, and every Fire TV asks **Allow debugging?** again. |
| All Roku passwords | `rm /.sys/secrets/roku.json` | Meatloaf tries `meatloaf` again. Send `install <password>` if yours is different. |
| One AI key | `ai key <name>` | The key is gone. No reboot is needed. See [ai.md](ai.md). |
| All AI keys | `rm /.sys/secrets/ai.json` | Enter each key again. |
| An SSH key | `rm /.sys/secrets/ssh/id_rsa` | Drop in a new one, see below. Its old `id_rsa.pub` is removed when the new key arrives. |
| The known SSH servers | `rm /.sys/secrets/ssh/known_hosts` | Drop in a new file if you want one, see below. |

## Typing a Wi-Fi password into config.ini

This still works. Write the name and the password into `/.sys/config.ini`, on flash or on the SD
card:

    [WiFi]
    enabled=1
    SSID=MyNetwork
    passphrase=my password

At the next boot Meatloaf saves the password in `wifi.json` and empties the `passphrase=` line, on
flash and on the card. A password you type here replaces the one saved for that network. Until that
reboot, anyone on your network can read it in `config.ini` through the web server.

- If the password cannot be saved, it stays in `config.ini` and Wi-Fi still connects. Meatloaf
  tries again at the next boot.
- If the card has a `config.ini`, Meatloaf reads that one and not the one on flash. From the one on
  flash it only takes passwords of networks that have none yet. An empty `config.ini` on the card
  is ignored.
- The option `encrypt_passphrase` is retired. A password that was saved with it on is still
  understood once, while it is moved. After that Meatloaf always writes the option as 0.

## Adding an SSH key for sftp://

1. Copy the private key to `/.sys/ssh/` on internal flash. The usual names work: `id_rsa`,
   `id_ecdsa`, `id_ed25519`.
2. Reboot. Meatloaf moves the key to `/.sys/secrets/ssh/`.

Until that reboot the key can still be read over the web server.

- A new key replaces a key of the same name. An old `.pub` file of that name is removed too, because
  it no longer matches.
- If `known_hosts` is in both folders, the one in `/.sys/secrets/ssh/` is kept.
  After a server's host key changed, delete that one, drop the corrected file in `/.sys/ssh/` and
  reboot. Meatloaf does not refuse a server because of its host key, so a login works without this.
- Empty files and files whose name starts with a dot stay in `/.sys/ssh/`.

## Moving an SD card to another board

The card carries the names of your networks but not their passwords. On the other board, enter the
password once, or type it into `config.ini` on the card as described above.

Cards that were last used with older firmware still hold the password. Meatloaf takes it off the
card the first time it boots with that card.

## Going back to older firmware

Older firmware does not know the folder. You have to enter the Wi-Fi password again, pair each
Apple TV again, press Allow on each Fire TV again and copy your SSH keys again. The web server of
older firmware does not protect the folder either, so delete the secrets first if that matters to
you.

When you update again later, the pairings and the Fire TV key already in `/.sys/secrets` are used.
The ones the older firmware made stay where they are, still protected, and the log says so:

    /.sys/adbkey is not used, a newer one is in /.sys/secrets/

If you then delete the file in `/.sys/secrets`, the old one is moved in at the next boot. To start
fresh, delete both.
