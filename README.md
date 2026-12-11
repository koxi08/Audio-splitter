# Audio-splitter (EarSplit)

Play your game in one ear and your music in the other.
EarSplit lets you pick, app by app, whether sound plays in the **left ear**, **right ear**, or **both**.

| Platform | Folder | What it can split |
|---|---|---|
| Windows 10/11 | [`windows/`](windows) | Any app — games, Spotify, browsers, Discord… |
| Android 9+ | [`android/`](android) | Music/video apps that share their audio (Spotify, YouTube Music, most players). Most games can't be controlled on Android, so they stay in both ears. |

---

## Windows

**Download:** [`windows/EarSplit.exe`](windows/EarSplit.exe) — one small file, no install.

1. Run `EarSplit.exe`. If Windows shows *"Windows protected your PC"*, click **More info → Run anyway** (the app isn't code-signed).
2. Start your game and your music. Apps appear in the list once they make a sound.
3. Select an app → click **◀ Left ear**, **Both ears**, or **Right ear ▶**.
4. Closing the window keeps it running in the system tray. Right-click the tray icon for **Start with Windows** or **Exit** (exit puts sound back to normal).

- Choices are remembered per app (stored in `%APPDATA%\EarSplit\settings.ini`) and re-applied automatically whenever the app plays again.
- **Swap left / right** flips every app at once.

**How it works:** uses the Windows per-app audio session API (`IChannelAudioVolume`) to silence one channel of each app's stream. No virtual audio driver needed.

**Build from source:** `windows/build.sh` (MinGW-w64), or compile `main.cpp` with MSVC linking `ole32 comctl32 shell32`.

---

## Android

Kotlin + Jetpack Compose project.

1. Open the `android/` folder in Android Studio and let Gradle sync.
2. Plug in your phone (USB debugging on) and press **Run**, or **Build → Build APK(s)**.
3. Open EarSplit, allow notifications — it turns on and shows an *"EarSplit is on"* notification.
4. Play a song. If the app doesn't appear, pause and play again. Then pick **◀ Left / Both / Right ▶**.

- **Spotify:** if it doesn't appear, enable *Settings → Playback → Equalizer* once — that makes Spotify share its audio.
- Another equalizer app (e.g. Wavelet) may compete for control.

**How it works:** listens for `ACTION_OPEN_AUDIO_EFFECT_CONTROL_SESSION` broadcasts and attaches a `DynamicsProcessing` effect that mutes the left or right channel of that app's audio session.

---

## Limits

- One side is **muted**, not mixed down — songs with sounds panned hard to one side lose those parts.
- A game in one ear loses directional sound (footsteps etc.).
- Windows: a few games using exclusive-mode audio or anti-cheat may ignore it.
- Android: per-app control of games isn't possible without root.
