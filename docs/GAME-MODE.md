# Game Mode

Game Mode turns the computer into a console for a while. Fullscreen is always Game Mode:
the controller layout, opened on Home, with the same header on Home and the library. It
works with every source Omakade supports, not only Steam. It starts one of two ways.

- **Here.** F11, the controller Start button, the controller Home button with no game
  running, the **GAME MODE** button in the header, `omakade --couch`, a Moonlight stream
  and a fullscreen start Omakade remembers all open Game Mode on the display you are using. Sound and notifications are left alone, and the
  screen is kept awake only while a game runs, so a handheld can still sleep while you
  browse. If Game Mode cannot start, Omakade shows the library fullscreen without it and
  says why.
- **On your Game Mode display.** Super + Ctrl + G, holding the controller Home button,
  **Start Game Mode** in Settings, the desktop entry's **Game Mode** action and
  `omakade --game-mode` open it on the display you chose, send sound there, silence
  notifications and keep the screen awake.

Either way, leaving puts back everything it changed. The desktop window keeps opening on
the library.

[Watch the Game Mode demo](https://btsouth.github.io/omakade/assets/game-mode-demo.mp4).

## Use it

Open **Settings → Controls** and look under **Game Mode**.

These choices are for Game Mode on your Game Mode display. Game Mode started here does
not use them, so they stay open to change while it runs.

- **Display** is where Game Mode opens. **Current display** uses the display Omakade is
  already on. A display listed as **off until Game Mode** is turned on when Game Mode
  starts and turned off again when you return to the desktop or end the session.
- **Sound** is the output used while Game Mode is on. **Keep current sound output** leaves
  sound alone.
- **Notifications in Game Mode** silences Omarchy notifications for the session.
- **Start Steam in the background** starts Steam minimized when Game Mode starts or
  resumes, so a Steam game opens without waiting for Steam to load. It is off until you
  turn it on and is shown only when Steam is installed. A Steam that is already running is
  left alone, and Steam keeps running after you leave Game Mode. With **Hold launcher
  windows** on, the windows Steam opens as it starts, such as a sign-in, are held too and
  listed on the next **Starting** screen. They come back on their own if no game starts
  within 3 minutes, when you install a game, or when you turn holding off.
- **Hold launcher windows** keeps a launcher's own windows out of sight while a game
  starts: its client, updates, splash screens and sign-ins. Omakade stays in front with a
  **Starting** screen that lists them. Pick one to answer it, such as a sign-in; when it
  closes, Omakade comes back. When the game's window opens, it goes fullscreen and the
  launcher's windows stay out of sight until you leave Game Mode. B or **Show All
  Windows** stops holding and shows everything. Listed windows wait as long as the
  launcher takes, such as a first-run update or Steam's shader processing; a launch that
  leaves nothing listed ends after 90 seconds. It is off until you turn it on. See [Hold launcher windows](#hold-launcher-windows).
- **Keyboard shortcut** adds Super + Ctrl + G, which Omarchy leaves free. It starts Game
  Mode, returns to the desktop when active, and resumes the same session on the next
  press. If the key is already used for something else,
  Omakade says what and adds nothing.
- **Controller Home button** lets the Xbox, PlayStation or Home button on any controller
  open the in-game guide over a game, and do what Start does when no game is running.
  Holding it does what the keyboard shortcut does. It is off until you turn it on. See
  [Use a controller's Home button](#use-a-controllers-home-button).

Choose **Start Game Mode**, or run:

```bash
omakade --game-mode
```

That works whether or not Omakade is already open. The shortcut is one line in
`~/.config/hypr/bindings.lua`, so you can also add it yourself, on any key:

```lua
o.bind("SUPER + CTRL + G", "Game Mode", "omakade --game-mode-toggle")
```

`omakade --game-mode-toggle` starts Game Mode, returns to the desktop when active,
and resumes the retained session on the next press. It works with or without a running
game. Your details page, selection, navigation, expanded sections and scroll position
stay in memory. Returning never opens the controls or stops a game.

If Game Mode launched Omakade, returning hides its window while keeping the same
session and IPC owner. If Omakade was already open, it returns to its previous window,
layout, mode and page, and resuming goes back to the Game Mode page you left. Resuming
uses that same window and library. Reopening Omakade while parked resumes the session
too. Each completed return/resume cycle captures the current
desktop and the warm window's current home and compositor mode.

The desktop entry also carries a **Game Mode** action for launchers that show actions.

With the shell guide plugin enabled on Omarchy, these controls use the
[in-game guide](GAME-GUIDE.md). While a known game runs, the Guide button and
Super + Ctrl + G open or close it.

**LEAVE** in the header, Start on the controller and F11 on the keyboard leave Game Mode.
With no game running they end it at once and return to the desktop library, with your
selection kept. With a game running they open the compact Game Mode controls instead, so
one press cannot strand the game. **Back to Library** keeps the session active, and
**Back to Game** dismisses the overlay when it is over a game. Escape or the controller's
back button dismisses the controls too. While a game has focus, Start belongs to the
game. Bring Omakade to the foreground to use F11 or Start for its controls; the shortcut
continues to return and resume directly.

**Return to Desktop** always retains the complete session. Running games stay on their
own workspace with only attributable game audio muted. The same shortcut resumes and
focuses the game, or the retained library when no game is running. A game ending while
you are away releases its game/audio records and keeps your library available.
`omakade --game-mode-desktop` performs the same return action from a terminal.

To end the session explicitly, choose **Stop Games and Leave…** and confirm the named
running games. A failed stop keeps the session available. When no safe stop targets are
available, choose **End Game Mode**; this restores desktop effects and releases the
session without stopping untracked games. Settings offers **Resume Game Mode** and
**Game Mode Controls** while parked. Display, sound and notification choices stay locked
until a session on your Game Mode display ends; a session started here leaves them open. `omakade --game-mode-exit` ends it too, as does closing
Omakade. Ending closes an Omakade instance launched just for Game Mode; a previously
open instance remains open. Retention lasts only in the running process, so crash
recovery restores effects and clears the interrupted session rather than reopening its UI.

Games and emulators that pause when unfocused keep that behavior. Muting alone does
not pause gameplay. If Omakade cannot identify or silence game audio safely, it keeps
the game visible and explains why Return to Desktop could not complete.

## Use a controller's Home button

Turn on **Controller Home button** in **Settings → Controls**. A short press of the
Xbox, PlayStation or Home button on any connected controller then works like this:

- **Over a running game** it opens the [in-game guide](GAME-GUIDE.md), and pressing it
  again goes back to the game. That includes a game started from the desktop while Game
  Mode is parked.
- **With no game running** it does what Start does in Omakade: Game Mode starts on the
  display Omakade is on, and the next press ends it. Your Game Mode display, sound output
  and notification choices are not used. With Omakade closed, it opens Omakade fullscreen
  on the display you are using. A parked session comes back instead.

Holding the button for half a second always switches between Game Mode on your Game
Mode display and the desktop, as Super + Ctrl + G does, without the guide. It works
while a game has focus and when Omakade is closed.

To have a short press switch Game Mode and the desktop as before the guide, set
**Home button in games** to **Game Mode**.

Turning it on starts a small user service, `omakade-guide-button`, and adds it to your
desktop session's startup. Turning it off stops the service and removes it from startup.
From a terminal:

```bash
systemctl --user enable --now omakade-guide-button
systemctl --user disable --now omakade-guide-button
```

When OmaStore installed Omakade, it writes this service's unit itself, and that unit
starts with your user session rather than with the desktop. On Omarchy the user session
starts before Hyprland, so after each login the service usually starts too early, stops and
is not retried. Settings then says the service is not running: turn the button off and on
again in Settings > Controls after you log in. Turn it off before removing Omakade in
OmaStore, which will not remove a service it did not turn on itself.

The button-detection service only reads controllers. While the in-game guide is
open, Omakade separately grabs controller evdev nodes and can pause the game
process tree. Closing releases the grabs and resumes processes it paused.
Outside the guide, games and Steam Input receive ordinary input as before. It reads only
devices that report a Home button, asks the kernel for button events alone, and needs
no root access or extra permissions. The Steam Controller (2026) is the one exception: see
[below](#steam-controller-2026).

A press counts when it is short, alone and new:

- Holding the button counts once, as a hold, after half a second. Holding on to switch
  a controller off does nothing more.
- Pressing it together with another button, the D-pad or a trigger does nothing, whichever
  goes down first. Those are hotkeys for Steam or an emulator.
- The press that switches a wireless controller on, or a button already held when a
  controller connects, does not count.

One press counts once even when Linux reports it twice, such as from the controller and
from the pad Steam Input makes from it. Presses on several controllers within a second
count once. Presses while the screen is locked are ignored, as the keyboard shortcut is.

### With Steam open

Steam reads the controller too, so it sees every Home press, including the one that opens
the guide. With **Enable Guide Button Chords for controllers** on, as it is by default,
that press also opens Steam's overlay in a Steam game, and the overlay shows when you
resume. Omakade cannot take the press back from Steam, so the first time Home opens the
guide over a Steam game with chords on, a notification on resume says how to turn them off.

In Steam, open **Settings → Controller**, choose **Show Advanced Settings** and turn off:

- **Enable Guide Button Chords for controllers**
- **Guide button focuses Steam**

Steam Input can stay on. These are Steam's settings for every game: the button no longer
brings up Steam, and Guide button chords stop working. Omakade does not change Steam's
settings for you. A game or emulator that uses the Home button for its own menu still
gets the press as well. RetroArch started by Omakade is the exception: its menu moves
off Home for that run, and the guide opens it instead.

### Steam Controller (2026)

While Steam is open, it takes over this controller and the pad it makes for games has no
Steam button. Omakade reads the button from the controller's own reports instead. It does
this only while Steam has the controller open, never writes to it, and lets go when Steam
does. The Steam button then works as the Home button
described above, and Steam's own shortcuts that use it, such as Steam button and trackpad,
are left alone.

Steam still sees the press, so the two settings above matter here too.

Without Steam, the controller starts out as a mouse and keyboard, and the Steam button does
nothing. Hold the Menu button for half a second to switch it to a gamepad.

### If a controller does nothing

```bash
omakade-guide-button --list
journalctl --user -u omakade-guide-button
```

`--list` shows each controller the service watches. A controller that is missing does not
report a Home button to Linux, which happens with some generic controllers and some
controller modes. **no read access** means your session cannot read that controller.
The log shows each controller as it connects and each press that counted.

Turn the setting off before uninstalling Omakade, or systemd keeps a startup entry for
the removed service and warns about it at login.

## Keep a TV for games only

Hyprland turns on every connected display by default, so a TV becomes part of the
desktop. To keep it off except in Game Mode, disable it in `~/.config/hypr/monitors.lua`:

```lua
hl.monitor({ output = "HDMI-A-2", disabled = true })
```

Use the connector name shown in the **Display** choice. A mode, position or scale you
set for that output is kept; Game Mode only switches it on and off.

## What it changes and puts back

| While Game Mode is on | When you leave |
| --- | --- |
| A display that was off is turned on | It is turned off again |
| A display that was already on shows a Game Mode workspace | It shows the workspace it had before |
| Omakade moves to that workspace, fullscreen | It returns to the same spot in its workspace and its previous mode |
| The chosen sound output becomes the default | The previous default returns |
| Notifications are silenced | They are unsilenced |
| The screen is kept awake (started here: only while a game runs) | Idle behaviour returns to normal |

While a tiled Omakade window is away, a placeholder window holds its place in the
layout, so the windows beside it keep their size and position. Omakade already
fullscreen covers its workspace and returns fullscreen. Game Mode started here
always returns to the desktop window, even when Omakade opened fullscreen.

Game Mode only undoes its own changes. A display that was already on stays on. If you
switch to another sound output during the session, that choice is kept. Notifications
that were already silenced stay silenced. Windows on other displays and workspaces are
not touched.

Starting either completes or undoes itself. If the display does not turn on within ten
seconds, or the sound output is not available, nothing is left changed and Omakade says
what was missing.

## If something interrupts it

- **The display is unplugged or disabled while playing.** Game Mode ends and sound goes back to the
  previous output. Windows that were on the display move to another one, as Hyprland
  does for any display that goes away. A parked session stays quiet if its configured
  display cannot be restored; the shortcut reports the failure with a notification.
- **Omakade crashes or is killed.** The changes are recorded in
  `~/.local/state/omakade/game-mode.json`. The next time Omakade starts, or when you run
  `omakade --game-mode-exit`, the display is turned off again and sound and notifications
  are put back.
- **A parked game can no longer be kept quiet.** Omakade makes the game accessible,
  restores its audio, and reports the failure. Recovery state remains recorded until
  any pending desktop changes are restored.
- **A game is still running when you leave.** The controls name running games and offer
  **Stop Games and Leave…**. A failed stop keeps Game Mode active. If you choose
  **Return to Desktop**, the game stays on its own workspace with its audio muted. Your previous desktop
  and focused window return. Super + Ctrl + G resumes the same session and focuses
  the game, rather than opening a new library over it. Gameplay continues unless
  the game or emulator supports pausing while unfocused.

## Hold launcher windows

Omakade knows the game's window by its Steam app, by its install folder for Heroic,
Lutris, GOG, Faugus and Battle.net games, or as the process it started for emulators and
games you added yourself. Everything else that opens on the Game Mode display while the
game starts is held. A game started with `omakade --play`, as Sunshine does, while Game
Mode is open is held the same way as one started with Play.

Under Proton, every window a Steam game opens carries its Steam app name, including a
publisher launcher such as Rockstar's or EA's. Omakade tells them apart by the program
Wine runs: a launcher installed in the game's Proton prefix stays held, and a program
from the game's install folder is the game. Wine's own windows are never the game, such
as the untitled one explorer.exe opens while Rockstar's launcher starts. The setup Steam
runs on a game's first launch, such as its redistributables, and installers a game keeps in its own folder,
such as `_CommonRedist` or `__Installer`, are held too. Windows that open on another display or
workspace are never held. If Omakade quits while it holds windows, the next
start, **End Game Mode** or `omakade --game-mode-exit` brings them back.

If a Steam game closes before it opens a window, Omakade says so and goes back to the
library 10 seconds later, in case the game is restarting itself. Steam's windows stay out of
sight, as they do after a game has played. Other launchers don't report this, so a launch
through them waits as described above.

## If Steam signs out

When your Steam account signs in on another computer, or Steam ends its session for
another reason, Steam signs out here and opens **Refresh Sign In**, which asks for a
password or a QR code. While Game Mode is on and no game is running, the Game Mode
controls open in front of it with **Restart Steam**.

Restart Steam quits Steam and starts it again in the background. Steam's windows wait out
of sight first, so the one it brings forward as it quits cannot take the display from Game
Mode, even from another workspace. If Steam does not quit within a minute, they stay out
of sight until Game Mode ends and then go back where they were. Steam usually signs back
in from its saved login, and Omakade says when it has. Steam games that are running close.
If Steam does not sign in within about a minute and a half, Steam's window opens so you
can sign in there. A launch waiting on Steam ends; start the game again once Steam is
back. **Back to Library** leaves Steam's window as it is, such as to scan its QR code with
the Steam app.

The controls open on their own once each time Steam asks. While Steam's window is still
open, leaving Game Mode with Start or Home opens them again instead of leaving. With a
game running, they still offer Restart Steam, but Back to Game stays first, so A goes back
to the game as before.

## Limits

- Choosing a display and the dedicated workspace need Hyprland with a Lua configuration,
  which is what Omarchy 4 ships. On other setups Game Mode started here still goes
  fullscreen on the current display, and Game Mode on your display still handles sound, but Return to Desktop is refused when safe game discovery and
  desktop restoration are unavailable. Use End Game Mode or `--game-mode-exit` instead.
  Library-only parking does not require game audio controls; parking a running game does.
- Sound switching requires `pactl` (`libpulse` on Arch) and a running
  PulseAudio-compatible server, such as PipeWire with `pipewire-pulse`. Omarchy
  includes these. Without them, leave **Sound** at **Keep current sound output**.
- Sound is switched for the whole desktop, not only for the game. Music or a call that
  follows the default output moves to the Game Mode output until you leave.
- Games open where Hyprland places new windows, which is the Game Mode workspace while
  it has focus. A launcher that was already open on another workspace can still put a
  game there.
- Game Mode does not manage HDR, variable refresh rate or resolution scaling. Configure
  those in the game's launcher. A game Omakade starts can run in Gamescope from its Launch
  Setup; Gamescope then opens at the Game Mode display's size, and parking it mutes the
  game playing inside it. The optional
  [TV gaming skill](../skills/omakade-tv-gaming/SKILL.md) covers a Gamescope wrapper for
  people who want one.
- Turning the TV itself on or switching its input is not handled. Game Mode enables the
  computer's output; the TV has to be listening on it. Some displays remain visible
  to the computer while powered off or showing another input, so software cannot
  reliably detect whether the panel is showing the game.

## RetroArch picture cropped on a scaled display

If RetroArch's picture is enlarged or cut off, compare a direct launch with Game
Mode first. On some scaled Wayland displays, such as 125%, RetroArch's Vulkan
renderer crops the picture even with shaders off. Switching to OpenGL Core
(`glcore`) shows it correctly. This is known to work with the Snes9x core; other
cores may behave differently.

To limit the change to one game, use a RetroArch
[game override](https://docs.libretro.com/guides/overrides/) under
`~/.config/retroarch/config/<core-name>/<ROM-filename-without-extension>.cfg`:

```ini
video_driver = "glcore"
```

Preserve any existing settings in that file. Remove the added setting to undo it.
Omakade does not change RetroArch's renderer automatically.

If GLCore freezes while another window covers the game, also add
`video_vsync = "false"` to the same game override. Turning VSync off may cause
tearing. Remove the setting to undo it. Omakade does not apply either override
automatically.
