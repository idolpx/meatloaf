![Merry CASTmas Meatloaf Maniacs!](media/merrycastmas-idolpx.png)

🎄📺 **Merry CASTmas from Meatloaf! 2026** 📺🎄

Your Commodore 64 can now run your living room TV.

**What is `cast://`?**
`cast://` turns the media players on your network into something your C64 can see and control. Do a `LOAD"CAST://"` and Meatloaf lists the players it finds on your network: Rokus, Chromecasts and Google speakers, Fire TVs, Sonos speakers and older Apple TVs. Open one with `OPEN 2,8,2,"cast://roku ultra"` and you get a command channel. `PRINT#2` a command like `play <link>`, `pause`, `stop`, `ff 30` or `vol +5`. `INPUT#2` reads back a status line: `playing`, `0:42 / 3:23`, and what's on. Your C64 picks the movie, and the TV does the heavy lifting.

You can even do it in one line: `OPEN 2,8,2,"cast://roku ultra#https://www.youtube.com/watch?v=…"` opens the player and starts playing.

**Meet castmas** 🎅
castmas is a festive BASIC program that shows it all off.

1. pick a player on your network,
2. pick **Movies, Music, Radio, Pictures or YouTube**,
3. pick a title from our Christmas lists.

You get classic holiday movies, vintage Christmas music, Christmas radio stations, holiday pictures, and 18 YouTube favourites from Mariah to Run DMC to the Trans-Siberian Orchestra. Then you control it from the keyboard: **P** pause, **R** resume, **S** stop, **F/B** skip ±30 s, **+/−** volume. **M** changes the kind and **C** changes the player.

The lists come from api.meatloaf.cc, so there's new stuff without updating anything.

---

**📺 Setting up a Roku (once per Roku)**

YouTube links open in the Roku's YouTube app. Everything else plays in **Meatloaf Player**, a small Roku channel that Meatloaf carries inside its firmware and installs on the Roku by itself. A Roku only lets it do that in Developer Mode:

1. On the Roku remote press **Home ×3, Up ×2, Right, Left, Right, Left, Right**.
2. Choose **Enable installer and restart** and accept the licence.
3. Set the password to **`meatloaf`**, then **Set password and reboot**.
4. In **Settings → System → Advanced system settings → Control by mobile apps**, set network access to **Permissive**, so Meatloaf can control the Roku.

Then just play something. Meatloaf installs Meatloaf Player on the first play, and after that links just play.
💡 Used a different password? Send `install yourpassword` on the cast channel once. Meatloaf remembers it.

---

**🔥 Setting up a Fire TV (once per Fire TV)**

Meatloaf drives a Fire TV over ADB, the Android debug connection:

1. **Settings → My Fire TV → Developer options → ADB debugging: ON.** If you don't see Developer options, go to **My Fire TV → About** and click the device name 7 times.
2. Play something from your C64. The TV asks **"Allow USB debugging?"** Tick **Always allow from this computer** and press **Allow**. That's a one-time step.
3. For videos and music, install **VLC** from the Amazon Appstore. Without a player app, links open in the Silk browser. YouTube links open in the YouTube app.

⚠️ A Fire TV accepts only one debug connection that hasn't been allowed yet. If a PC or phone is also trying to `adb connect` to it, close that first.

---

**Also works with:**
- **Chromecast and Google TV / Google Home:** nothing to set up, YouTube included.
- **Sonos:** music and radio.
- **Apple TV (2nd/3rd gen):** plain `http://` MP4 links.

---

**⚡ First: update your Meatloaf**
`cast://` is brand new, so you'll need the **latest Meatloaf firmware**. Update at 👉 **https://flash.meatloaf.cc** before trying castmas; older firmware won't find any players.

**Get castmas right now** 🎁
On your C64 with Meatloaf, type:

```
LOAD"ML:CASTMAS",8
RUN
```

Thanks to [CodeMonkeyATL](https://github.com/CodeMonkeyATL) for the VIC20 version:
```
LOAD"ML:CASTMAS20",8
RUN
```

Point it at your TV and have a very retro Christmas. 🎄🕹️

*#MeatloafManiacs #Commodore64 #C64 #RetroComputing*
