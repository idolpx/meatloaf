# Playing links on a Roku with cast://

A Roku plays YouTube links in its YouTube app. Every other link (a video, an audio stream, a
picture) plays in **Meatloaf Player**, a small Roku channel that Meatloaf carries inside its
firmware and installs on the Roku by itself.

## One-time setup on each Roku

Meatloaf can only install its channel on a Roku in Developer Mode, and a Roku will not let
anything but its own remote turn that on. The first time you play a link on a Roku that is not in
Developer Mode, the status line says:

    roku: turn on developer mode, password meatloaf

On the Roku remote:

1. Press **Home** three times, **Up** twice, then **Right, Left, Right, Left, Right**.
2. On the Developer Settings screen choose **Enable installer and restart** and agree to the licence.
3. Set the password to `meatloaf` and choose **Set password and reboot**.

Play the link again once the Roku is back. Meatloaf installs Meatloaf Player and plays it; from then
on links just play.

## A different password

If you chose another password, `play` answers:

    roku developer password rejected: install <password>

Send `install <password>` on the cast channel once (from BASIC: `PRINT#2,"install mypassword"`, or
in a link: `cast://<roku>#c=install%20mypassword`). Meatloaf installs the channel and remembers the
password for that Roku in its [secrets folder](secrets.md), as `/.sys/secrets/roku.json`.

## What works

- Video, audio streams and pictures. Meatloaf tells the channel which one a link is from its
  extension; for a link without a known extension the channel asks the server.
- `pause`, `resume`, `stop`, `seek <n>`, `seek +n` / `seek -n`, `ff [n]`, `rew [n]` while Meatloaf
  Player is playing. A picture answers `not supported for images` to pause and seek.
- Volume keys and mute, as before.

A Roku holds one developer channel at a time. If something else is sideloaded over Meatloaf Player,
the next `play` reinstalls it.
