# Speaker groups and notification sounds in cast://

Date: 2026-12-19. Status: approved by the user 2026-12-19. Built after `feature/cast-airplay2` is merged.

## Why

On a Sonos system you play to a group, not to a speaker in it. Meatloaf lists only speakers, so the
user has to know which one leads the group; the others refuse. Google Cast groups are probably lost
from the list altogether, because the list keeps one entry per address and a group shares its
address with one of its speakers.

## What the user gets

House: a Sonos group of kitchen and den, an ungrouped Sonos in the office, a Google Home in the
bedroom, and a Google group "downstairs".

    "kitchen + den"      son   group
    "office"             son
    "bedroom speaker"    cca
    "downstairs"         cca   group

- `cast://kitchen + den` plays to the whole group.
- A Sonos speaker that is in a group is not listed; its group stands for it.
- A Google speaker stays listed, because it can still play on its own.
- Volume and mute on a group act on the whole group.
- `clip <link> [volume]` on a Sonos group plays on every speaker in it.
- `cast://all` sends a notification sound to every speaker on the network:
  `cast://all#c=clip <link> 30`.
- The type column keeps `son` and `cca`, so castmas works unchanged. The console listing shows
  `group` after the name.

## Not included

- Making, joining or leaving groups. Use the Sonos or Google Home app.
- AirPlay 2 groups. The sender has to keep the speakers in time itself.
- Volume of one speaker inside a Sonos group, since it has no entry.

## Approaches

1. **A group entry that replaces its Sonos members (chosen by the user).** Short list, and nothing
   in it refuses to play.
2. Group entries beside their members. Longer, and the members cannot play on their own.
3. No group entries; a member plays to its group. Does not show what is grouped, and has no group
   volume.

## How it works

### Sonos

- After SSDP, ask one speaker for `GetZoneGroupState` (UPnP `ZoneGroupTopology:1`,
  `/ZoneGroupTopology/Control`, port 1400). It returns every group of that system: the coordinator,
  and each member's UUID, room name and address.
- One entry per group, at the coordinator's address. A group with one visible room is an ordinary
  speaker.
- Members marked `Invisible="1"` are skipped: the second speaker of a stereo pair, surrounds and a
  sub.
- A speaker SSDP found that is not in the reply belongs to another system (S1 beside S2), so it is
  asked too.
- If the request fails, the speakers are listed as they are today.
- The reply is about 1.5 KB per speaker, so its limit is 64 KB instead of 8 KB. It runs inside the
  existing name-lookup budget and replaces the description request made for each speaker.
- Volume uses `GroupRenderingControl:1` at the coordinator (`SnapshotGroupVolume`, then
  `SetGroupVolume`, `SetRelativeGroupVolume` or `SetGroupMute`), so the balance between the rooms is
  kept.

### Google Cast

- A group announces itself over mDNS with `md=Google Cast Group` and a port other than 8009.
- It is never merged with another entry by address. Merging stays as it is for everything else.
- The driver already connects to the port it is given and keeps one session per address and port,
  so playing needs no change.

### Notification sounds (`clip`)

A clip is a short sound that should not stop what is playing.

- **Sonos group:** a clip is sent to a speaker, not to a group, over that speaker's own connection
  (`wss://<ip>:1443`). Meatloaf sends it to each visible member in turn, so the rooms may start a
  moment apart. Whether the leader can pass it on to the others is worth trying first.
- **`cast://all`** is a reserved name, shown in no list. It takes only `clip`; anything else answers
  `only clip works on all`. It searches for players if the last search is over a minute old, then
  sends the sound to each speaker. One that fails does not stop the rest.
- The status line says how it went: `idle,,,"clip sent to 3 of 4"`.
- The whole command is limited to 20 s. A speaker that does not answer costs 3 s of it.
- **Which players count:** every Sonos, and every Google Cast player that is a speaker. The mDNS
  `ca` number says whether a Cast player has a screen. TVs and streaming boxes are left out: a sound
  would turn the TV on or replace what someone is watching. A Google group is skipped, because its
  speakers are sent the sound one by one.
- **A busy Google speaker is skipped (user's decision).** No "play over the music" command is known to
  be open to other apps there, so a sound would replace what is playing and it would not come back.
  Meatloaf reads the speaker's status first and plays the sound only when it is idle. A skipped
  speaker counts as not reached: `clip sent to 3 of 4`.
- `clip` on a single Google speaker, refused today with `not supported`, follows the same rule and
  answers `speaker is busy` when it is skipped.

## Decisions made for you

- **Sonos group names:** two rooms are `kitchen + den`, leader first. Three or more are
  `kitchen + 2`, as in the Sonos app, because a long name does not fit a C64 screen.
- **A hidden speaker can still be opened by name.** `cast://den` plays to `kitchen + den`. The list
  stays short, and a program that names one room keeps working when the groups change.
- **If the group changed since the last search** and the leader refuses to play, Meatloaf asks once
  for the groups again and retries at the new leader.

## Testing

- **Native tests:** parsing the group list (one speaker, a group, a stereo pair, surrounds, two
  systems, an escaped room name, damaged or cut-off XML), naming, hiding, opening a hidden speaker,
  keeping a Cast group that shares an address, telling a Cast speaker from a TV, and choosing the
  players for `cast://all`. The one-speaker reply is captured from a real
  Play:1 with its ids replaced; the rest follow Sonos's documented format.
- **Hardware available:** one Sonos Play:1 and one Google Home. This covers a single Sonos, which
  has never been tried, and a Google group if the app allows one with a single speaker.
- **Not testable here:** a real Sonos group. That needs a second Sonos speaker, and the guide will
  say so until it has been tried.

## Risk

Searching for players used to leave only about 5 KB of internal RAM. That was fixed on 2026-12-19 by
moving the mDNS library's data to PSRAM; a search now leaves about 24 KB. Boards without PSRAM are
not helped by it.
