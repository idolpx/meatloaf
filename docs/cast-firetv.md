# Playing links on a Fire TV with cast://

Meatloaf drives a Fire TV over **ADB**, the Android debug connection (TCP port 5555). It starts
the right app with the link and presses the remote's keys for the controls. Nothing is installed
on the TV, but ADB has to be switched on once and Meatloaf allowed once.

## One-time setup on each Fire TV

1. On the TV, open **Settings → My Fire TV → Developer options** and turn **ADB debugging** on.
   If there is no Developer options entry, open **My Fire TV → About** and click the device name
   seven times; Developer options then appears.
2. Play something from the C64. The TV shows **Allow USB debugging?** with Meatloaf's key
   fingerprint. Tick **Always allow from this computer** and press **Allow**.

Until Allow is pressed, the status line says:

    allow debugging on the tv

Meatloaf keeps the connection that raised the prompt open for 60 seconds so the prompt stays up.
Once you press Allow, play the link again. From then on links just play; the TV remembers the key.

### The key

Meatloaf uses one RSA key for every Fire TV. It is made once, on the first Fire TV command after
the firmware is installed, and kept on internal flash in the [secrets folder](secrets.md), as
`/.sys/secrets/adbkey` (not on the SD card, so swapping cards does not make every TV ask again).
Making it takes a second or two; that first command answers:

    generating adb key, try again

Delete `/.sys/secrets/adbkey` (and reboot) only if you want every TV to ask again.

## Apps

- **YouTube links** (`youtube.com/watch?v=…`, `youtu.be/…`) open in the Fire TV's YouTube app.
- **Other links** open in whatever app on the TV says it can play that type of media. Install
  **VLC** from the Amazon Appstore for videos and music; without a player app a link opens in the
  **Silk** browser. Pictures open in whatever app takes images (Silk on a stock TV).
- If nothing on the TV takes the link, `play` answers `no app can play this`.

## What works

- `play <link>`, `pause`, `resume`, `stop`.
- `ff` and `rew` press the remote's fast-forward and rewind keys; how far that jumps is up to the
  app, and a number after them is ignored.
- `next` and `prev` press the next and previous keys.
- `vol +n` / `vol -n` press volume up or down n times; `mute` and `unmute` both press the mute key,
  which is a toggle. The TV must control the volume itself (or pass it on over HDMI-CEC).
- The status line comes from Android's media sessions: state and position for apps that report
  them (YouTube, VLC). While Silk has the screen the status is `playing` with source `browser`.

Not supported: `seek` (any form) answers `seek not supported`, and an absolute volume (`vol 50`)
answers `fire tv can only step volume`.

YouTube ignores the remote's stop key, so `stop` closes the YouTube app (or the browser) when
something is still playing after the key.

## When it does not connect

- **Another ADB client blocks Meatloaf.** A Fire TV accepts only one debug connection that has not
  been allowed yet and resets every other one, and a computer that is already connected with `adb`
  can block it too. Run `adb disconnect` (or `adb kill-server`) on any PC or phone that talks to
  the TV, then try again. The status shows `no response` while this is happening.
- **The prompt is up but you pressed nothing.** While an Allow prompt is on screen the TV refuses
  every new debug connection, even after the one that raised it is gone. Answer the prompt.
- **ADB debugging turns itself off** after some Fire OS updates. Turn it back on (step 1).
