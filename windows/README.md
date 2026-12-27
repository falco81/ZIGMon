# ZIGMon Notifier 1.4.4 (Windows)

A small tray app for Windows 10 and 11. It sits next to the clock, watches the
ZIGMon sensors you choose, and when one of them triggers (motion, a door opened,
water, smoke, gas, CO, tamper, vibration, a button press - or a **condition**
an administrator set in ZIGMon on any device, such as "temperature ≥ 25 °C" or
"preset changed to eco") it puts an alert card on top of everything in the
bottom-right corner of the monitor you choose, with the sound you choose.

From 1.4.0 (with ZIGMon 5.59.4) it also does **SMS**: a card pops up when an
SMS comes in, with Reply; **Messages** lists the conversations and writes new
SMS to the contacts kept in ZIGMon; and a **Stream Deck** key can make it show
the latest SMS or open a new message. See "SMS and the Stream Deck" below.

From 1.4.2 (with ZIGMon 5.60) a **Contacts** window looks through ZIGMon's
contacts and - where an administrator allows it - adds, changes, deletes,
imports and exports them, as ZIGMon's own page does. See "Contacts" below.
And every window remembers its size, its position, whether it was maximised
and on which monitor (see "Windows remember where they were").

From 1.4.3 a **Settings** window is the one place for the app's settings, and
says what a click, double-click or middle click on the tray icon does (see
"Settings" below). From 1.4.4 nothing is set in two places: the tray menu is
quick actions and status only, and the Alert settings window became the
**Alerts** section of Settings (see "Where each setting lives").

From 1.4.4 (with ZIGMon 5.62) a **TV remote** controls the TVs ZIGMon knows and
the gateways' Bluetooth remotes from this computer - a round pad, the volume,
the channel, play, numbers, apps, typing on the TV, and the PC's own keyboard
sent to the TV - where an administrator allows it (see "TV remote" below).

From 1.4.7 (with ZIGMon 5.63 and ZIGMon for Stream Deck 1.3.6) a Stream Deck key on this computer can open a
**topic window** - network security, windows and doors, batteries, the Zigbee network, the house's power, the
heating - or **one TV's own remote**, and close it pressed again; only this computer can ask, never the network
(see "Stream Deck windows" below).

## Install

1. **Download it from your ZIGMon:** Settings -> Messages -> Desktop app ->
   **Download ZIGMon Notifier** (the file's SHA-256 is shown next to the button).
   Put `ZigmonNotifier.exe` in a folder you can write to, for example
   `%LOCALAPPDATA%\Programs\ZIGMon Notifier\` (not Program Files: the app
   replaces its own file when it updates).
2. It needs the **.NET 10 Desktop Runtime** (Microsoft, free, once per
   computer). If it is missing, Windows says so on the first start and offers
   the download; by hand: https://dotnet.microsoft.com/download/dotnet/10.0 ->
   ".NET Desktop Runtime 10", Windows x64.
3. Run `ZigmonNotifier.exe`. It is a single file: no installer, no
   administrator rights.
4. Windows SmartScreen may warn about an unsigned program the first time
   ("More info" -> "Run anyway").

## Updates

New versions come with ZIGMon's own updates, and the app **updates itself from
the ZIGMon server it is connected to** - after connecting (when the server says
it has a newer version) and then every 6 hours. Every update is checked first:
the manifest (`notifier.json`) must carry a valid Ed25519 signature by
**ZIGMon's release key** (the public keys from `deploy/release-keys` are built
into the app), its product, file name and version must be right and newer than
the running one, and the download must have exactly the signed size and
SHA-256. It never goes back to an older version and never runs anything that
failed a check. The running exe is renamed to `ZigmonNotifier.exe.old`, the new
one is moved into its place and started with `--updated <old version>`; it
takes over, deletes the `.old` and shows "Updated to 1.x.y". If any step fails,
the old exe is put back.

Settings -> **Start and updates** has **Update automatically** (on by default;
off: a new version is shown and installed when you click it), **Check now**,
the version and a status line ("Up to date", "Updating to 1.3.0…", "Update
failed: <reason>"). While an update waits (automatic updates off) or is being
installed, the tray menu shows it as one highlighted row at the top - "Update to
1.x.y ready - Install". Otherwise (1.4.5, as before 1.4.4) the tray menu has
**Check for updates**, above Settings..., with how the last check went at its
right end; with automatic updates on, what it finds installs. Since 1.4.6 the
menu stays open after the click, as before 1.4.4: the row's glyph turns while
ZIGMon is asked, then shows the result with a coloured dot (green up to date,
red failed) and the result in words under the row. A ZIGMon from before
updates (no `app` in hello) is asked only from "Check now", and its "not known"
answers count as "no updates".

To remove it: Exit from the tray menu, switch off "Start with Windows" (Settings) first if
it was on, delete the exe and `%APPDATA%\ZIGMon Notifier\`.

## Set up

1. In ZIGMon, an administrator makes a key: **Settings -> Messages -> Desktop app**.
   Choose a name (e.g. "Office PC") and, if you like, which sensors it may see.
   The key (`zmn_...`) is shown **once** - copy it.
2. The first start opens **Connection** (later: right-click the tray icon ->
   Connection...). Enter the dashboard address (`https://zigmon.example.net`)
   and paste the key, then **Test connection**. A green card shows the house,
   the ZIGMon version and the key's name. **Save and connect**.
3. Right-click -> **Watched sensors...** (or double-click the icon): switch on the
   sensors that should alert. "Also when it clears" also alerts when the sensor
   goes quiet again (door closed, dry, no motion) or a condition is no longer
   met. Each watched sensor can have **its own sound** (the drop-down under it,
   with a play button); "Default sound" uses the one from Settings -> Alerts.

   **(1.5.0) Options** under each watched sensor open everything it can do on its
   own, each starting at "Default" (= Settings -> Alerts): **Card** (off: no card,
   the sound alone, once), **Sound** (the default, **No sound**, a built-in one,
   an own .wav), **It plays** (once ... until dismissed), **Volume** (5-100 %),
   **The card closes** (after 10 s ... or stays), **Keyboard focus**, **It clears**
   (nothing / a card and its sound / a card without sound) and **Only on these
   days and hours** (the days, from - to in this computer's time, over midnight
   too; outside them nothing at all, or a card without sound). **Try it** shows a
   test card as the options make it; **Back to the defaults** undoes them; a blue
   dot on Options marks a sensor set apart. The line under the row says what its
   alerts do now ("Card · Siren · 30 s · 100 % · Mon-Fri 22:00-06:00 only").

   **(1.6.0) Windows ›** in the tray menu opens a panel beside the menu with every
   window of the app; **Zigbee map** draws the network (zoom with the wheel, drag
   the map, drag a device to put it there - kept for next time; Put back forgets),
   and **Gateways** shows each ESP32 gateway's health. A Stream Deck key opens
   them too: Gateway health its window, Zigbee network its list or (chosen) its map.

   **(1.9.1) Which alerts pop up.** ZIGMon's standing alerts come **switched
   off**: they still stand in the Alerts window, but nothing pops up or sounds
   until you switch a kind on in Watched sensors → **ZIGMon alerts**. Out of the
   box only SMS and the sensors you watch pop up. The kinds are under headings -
   Wi-Fi sniffers, **Zigbee & radio** (a device not seen before, one rejoining,
   the network open, a PAN ID conflict, interference, 2.4 GHz jamming) and the
   rest - each heading with **All on** and **All off**. In the Alerts window an
   acknowledged alert goes at once and the next moves up under the same button,
   so a row of them is acknowledged click after click.

   **(1.9.0) Zigbee & radio.** With a gateway whose EFR32 radio runs the Zigbee
   monitor or the Interference guard (ZIGMon 5.76), the overview has a **Zigbee &
   radio** group - jamming red, interference, the network open for joining or a
   device not known orange, else quiet - with the Zigbee devices heard and the
   channel's noise; it opens Gateways, where each gateway's card has a radio
   panel: its state, the noise against its usual level, traffic per minute and a
   quieter channel. Only names and numbers reach the app, never an address.

   The **ZIGMon alerts** tab does the same for ZIGMon's standing alerts by kind:
   Wi-Fi evil twins, Wi-Fi attacks on your network (deauthentication), Wi-Fi
   jamming, Wi-Fi floods and other, critical messages of your rules, other
   security alerts. Each kind can be switched off on this computer (no card, no
   sound - it still stands in the Alerts window) or given its own card, sound,
   volume and times. The key gets these alerts when an administrator grants it
   the tray overview in ZIGMon. Pause alerts and the master sound switch
   (Settings -> Alerts) still win over everything here.
4. Conditions (ZIGMon 5.58 and later) are made in ZIGMon, per key: Settings ->
   Messages -> Desktop app -> the key -> **Conditions** -> Add condition (any
   device, any attribute, > ≥ < ≤ = ≠, between, outside, contains, is on/off,
   changes, with hysteresis). They appear in Watched sensors with a gauge icon,
   the condition in words and the value now.

## Settings (1.4.3; 1.4.4: the only place)

Right-click -> **Settings...** opens the one place for the app's settings.
Everything is saved at once. A list on the left goes to each section (Tray icon,
Alerts with Sound / Pop-up window / SMS pop-ups, TV remote (1.4.4), Start and updates,
Connection, Windows) and marks the one at the top while the page scrolls. Settings
remembers its size and place like the other windows.

### Where each setting lives (1.4.4)

| Setting | Up to 1.4.3 | From 1.4.4 |
| --- | --- | --- |
| Tray icon clicks | Settings | Settings -> Tray icon |
| Sound on/off | tray menu, Settings, Alert settings | Settings -> Alerts -> Sound |
| Default sound, own .wav, how long, volume | Alert settings | Settings -> Alerts -> Sound |
| Bring to front and take focus | tray menu, Settings, Alert settings | Settings -> Alerts -> Pop-up window |
| Close by itself after, Show alerts on | Alert settings | Settings -> Alerts -> Pop-up window |
| SMS pop-ups, SMS sound, Stream Deck keys | Alert settings | Settings -> Alerts -> SMS pop-ups |
| Pause alerts (15 min, 1 h, until resumed) / Resume | tray menu, Settings | tray menu (a quick action); Settings shows "Alerts paused until 14:30 - Resume" only while paused |
| Start with Windows | tray menu, Settings | Settings -> Start and updates |
| Update automatically, Check now, the version | tray menu, Settings | Settings -> Start and updates (the switch); Check for updates is also in the tray menu (1.4.5, an action), with an update ready to install as one highlighted row |
| Address and key | Connection window (tray menu, Settings) | Connection window, from Settings -> Connection; the tray menu has Connection... only until the app is set up and connected |
| Reset window positions | Settings | Settings -> Windows |
| Each sensor: watched, its sound, also when it clears | Watched sensors | Watched sensors (per sensor, not a global setting); (1.5.0) also its card, length, volume, closing, focus, times - and the same per kind of ZIGMon's alerts (the ZIGMon alerts tab) |
| Contacts: cards or list | Contacts | Contacts (a view of that window) |
| TV remote: the shortcut, the mouse wheel, letters typed | - | Settings -> TV remote (1.4.4) |
| TV remote: the TV chosen, Enter after, Send as you type, Keep on top | - | the remote itself (1.4.4) |

The **tray menu** (right-click) is quick actions and status: the header (house,
connection), an update ready to install, Watched sensors..., Connection... (only
before set-up or while not connected), Write an SMS..., Messages... and
Contacts... (dimmed with the reason when ZIGMon does not allow them), **TV
remote...** (1.4.4; once ZIGMon knows it, dimmed the same way), **Pause
alerts** (15 min / 1 hour / until resumed, Resume), Test alert, Open ZIGMon,
**Check for updates** (1.4.5), **Settings...**, and Exit with the version. `settings.json` did not change: a
1.4.3 file loads as it was, and a click set to `alertSettings` opens Settings
at Alerts.

* **Tray icon** - what each mouse action on the icon does: **Click**,
  **Double-click**, **Middle click**, **Ctrl + click** and **Shift + click**.
  Each one can: show the tray menu, open Messages, Write an SMS, Contacts,
  the TV remote (1.4.4), Watched sensors, Open ZIGMon (in the browser), Settings: Alerts, pause / resume
  alerts (until resumed; a small card says which), show a Test alert, open
  Connection - or do nothing. **Right-click always opens the tray menu**, so the
  menu (and Settings) can never be lost.
  * The defaults are exactly what 1.4.2 did: a **double-click opens Watched
    sensors** (Connection while the app is not set up), the other clicks do
    nothing. **Restore defaults** puts them back.
  * **Click vs double-click.** When the double-click has an action, a click
    waits Windows' double-click time (Settings -> Bluetooth & devices -> Mouse;
    usually 500 ms) before it acts, so a double-click does only the double-click's
    action, never the click's too. Without a double-click action a click acts at
    once. Ctrl/Shift + click wait the same way; a middle click never waits.
  * **Locked actions.** Messages, Write an SMS and Contacts can be chosen even
    when ZIGMon does not allow them to this computer; the row then says
    "Locked now", and the click shows the same card as the locked tray rows -
    what to switch on in ZIGMon (Settings -> Messages -> Desktop app -> this
    computer's key). Before the app is set up they (and Watched sensors, Open
    ZIGMon) open Connection instead.
* **Alerts** - **Sound**, **Pop-up window** and **SMS pop-ups** (below), a **Test
  alert** button, and - only while alerts are paused - the line "Alerts paused
  until 14:30" with **Resume**. Pausing itself is in the tray menu.
* **Start and updates** - Start with Windows, Update automatically, the version,
  and **Check now** (or **Install x.y.z** when one is waiting) with the update status.
* **Connection** - the house and how the connection goes, and **Connection...**,
  which opens the Connection window (the set-up wizard: address, key, test,
  certificate, remove).
* **Windows** - how many windows remember their place, and **Reset window
  positions**: every window forgets its size and place and opens centred again
  the next time it opens (a window open now saves its place again only once it
  is moved or resized).

The app has no language or time-format setting: it speaks English, and times
follow Windows' own regional format.

Kept in `settings.json` under `trayClicks` (`click`, `doubleClick`, `middleClick`,
`ctrlClick`, `shiftClick`, each one of `menu`, `messages`, `compose`, `contacts`,
`remote`, `sensors`, `open`, `alertSettings`, `pause`, `test`, `connection`, `nothing`;
`alertSettings` opens Settings at Alerts); an unknown value is read as that
click's default. Settings itself remembers its place like the other windows
(`windows.settings`).

### Settings -> Alerts

Until 1.4.3 its own window (Alert settings); everything is saved at once and remembered:

* **Sound** - on/off; the default sound: Chime, Doorbell, Bell, Beeps, Pulse,
  Alarm, Siren, Klaxon, or **your own .wav file** (uncompressed PCM or float,
  up to 20 MB; when it cannot be read the default chime plays instead).
* **How long it plays** - once, 5 s, 15 s, 30 s, 1 min, 5 min, or until the
  alert is dismissed (it stops by itself after 30 minutes). Dismiss, Mute,
  Open ZIGMon or Esc stop it at once, and so does the last card closing.
* **Volume** - 0-100 % of the Windows volume, with a Test button.
* **Close by itself after** - never, 10 s, 30 s, 1 min, 5 min, 15 min (the time
  starts again when the sensor fires again, or another SMS joins an SMS card, or
  the mouse is over the card - it gets the whole time again once the mouse leaves).
* **Show alerts on** - the primary monitor, the monitor with the mouse pointer,
  or a particular monitor (by its Windows display number; when it is unplugged,
  the primary one is used until it is back). "Show me" puts a test alert there.
* **Bring to front and take focus** (Pop-up window).
* **SMS pop-ups** - a pop-up when an SMS comes in, the SMS sound (Chime,
  Doorbell, Bell or Beeps), and answering the Stream Deck's SMS keys.

The **SMS pop-ups follow these same three** (1.4.1; the SMS pop-ups section
says so): they close by themselves after the time chosen here - but never while
a reply is being written in them (the reply box open with text in it) or sent,
nor while their right-click menu is open - they show on the chosen monitor, and
they take the keyboard when "Bring to front" is on. In 1.4.0 an SMS card waited
at least 30 s whatever was chosen, and stayed for good once it had the keyboard.
There is deliberately no separate "SMS pop-up closes after": one setting for
every card in the stack is simpler, and is what was asked for.

## Use

* **Tray icon** - the dot says how it goes: green connected, grey connecting,
  red a problem (hover for the reason), amber alerts paused.
* **Right-click** (1.4.4) - status, an update ready to install, Watched sensors,
  Connection (until set up and connected), Write an SMS, Messages, Contacts,
  Pause alerts (15 min / 1 hour / until resumed, Resume), Test alert, Open
  ZIGMon, Settings..., Exit. No switches: they are all in Settings.
* **Click, double-click, middle click** (1.4.3) - as set in Settings; by
  default a double-click opens Watched sensors.
* **Alerts** - up to four stacked cards; a sensor that fires again updates its
  card (x2, x3 ...). Buttons: **Open ZIGMon**, **Mute 1 h** (this sensor only),
  **Dismiss** (or Esc). They show on top without taking your keyboard, and the
  taskbar button flashes; with "Bring to front and take focus" they also take
  the focus.
* Starting the exe a second time just opens the running one.
* **Windows remember where they were** (1.4.2): Messages, Contacts, Settings,
  Watched sensors and Connection open again with the size and at the
  place they were left, maximised if they were, on the same monitor - also
  across monitors of different scaling (125 %, 150 % ...). If that monitor is no
  longer connected, or the window would be mostly off-screen, it opens on the
  monitor under the mouse (else the main one), fully inside it, its size kept
  where it fits; never smaller than its minimum. Kept in `settings.json` under
  `windows`, a moment after a window is moved or resized and when it closes;
  a minimised window is never saved as minimised. The pop-up cards (alerts,
  SMS) are not: they follow the monitor chosen in Settings -> Alerts, and the small
  questions (Delete …?) open over the window they belong to.
* **Test alert from ZIGMon** (1.3.0): Settings → Messages → Desktop app has a
  **Test alert** button on each key. The computer holding that key shows a
  "Test alert" at once, whatever it watches, pauses or mutes (an event of kind
  `test`, device `zigmon-test`, sent to that key only).

## At a glance in the tray, and security alerts

Needs ZIGMon 5.63 or newer and the administrator's permission for this
computer's key: **Overview in the tray** in Settings → Messages → Desktop app
(the key's Edit, or the **Tray** switch on its row). It is **off** for every key
until it is switched on. Without it the menu has no such section at all.

* **The menu shows the house at a glance**, at the top: **Power now** (what the
  metered sockets and lights draw, how many of them are on, and a small line of
  the last hour), **Low batteries** (how many are at or below ZIGMon's battery
  warning line, *Battery warning* in its settings - 30 % as it comes - and the five
  lowest), **Offline** (how many devices ZIGMon calls offline - reported offline,
  silent for longer than its *stale* line, or never heard - and five of them,
  the longest gone first) and **Alerts** (the standing alerts, newest first, with
  their colour and age). A group with nothing to report says so in green ("All
  online"). **Each row opens a window of this app - never the browser:** Power
  now → **House power**, Low batteries → **Batteries**, Offline → **Offline
  devices**, Alerts → **Alerts** (a line under a row opens its window on that
  battery, device or alert). Clicked again while that window is in front, it
  closes; behind other windows or minimised, it comes to the front - as a Stream
  Deck key does. The windows are described under "The windows of the app" below;
  without **Topic windows** for this computer's key they still open and say
  exactly which permission the administrator switches on.
* **No extra traffic, no waiting.** The overview comes with the `hello` the app
  already asks when the menu opens and every two minutes - there is no request
  of its own and no faster poll. The menu opens at once with what the app holds
  ("Updated 2 min ago") and redraws when the fresh answer comes.
* **Security alerts as cards** - with the same permission, each new standing
  alert of ZIGMon's (an **evil twin** of your Wi-Fi seen by an ESP32 gateway's
  sniffer, a deauthentication attack, any critical alert) pops up as a red card
  with a **Show** button that opens the app's **Alerts** window on exactly that
  alert (scrolled to and marked) - not the browser. An
  evil twin is always shown as critical. Alerts paused: it waits on the dashboard.
  The same alert raised again while it stands does not pop up twice.
* **Names only.** No IP, MAC or Zigbee address is sent (ZIGMon scrubs the alert
  words too), and the Show link can only open the dashboard address set in
  Connection: a link from the server is kept only when it is a `#...` or `/...`
  place on it, never a whole address.

## TV remote (1.4.4)

Needs ZIGMon 5.62 or newer and the administrator's permission for this
computer's key: Settings -> Messages -> Desktop app -> the key -> **TV remote**
(the keys, the volume, the channel, power, apps) and, separately, **TV remote:
type text**. Both are **off** on every key until switched on, and ZIGMon checks
them on every press; the key's dialog can also narrow it to some TVs and remotes.
With an older ZIGMon (no `tv` in hello) the row stays hidden; with one that does
not allow it, the row is dimmed and says what to switch on.

Open it from the tray menu (**TV remote...**), a click on the tray icon set to
**TV remote** (Settings -> Tray icon), Settings -> TV remote -> **Open the
remote**, or - when switched on - a keyboard shortcut from anywhere.

* **Which TV** - the drop-down lists the TVs ZIGMon has (Samsung, LG, Apple TV)
  and the gateways' **Bluetooth remotes** that are no TV's (a PC, a streamer),
  each with a dot (on, standby/off, not known) and how it is now ("On ·
  Netflix · Bluetooth ready"). The line under it says how the keys go: over the
  network, over the gateway's Bluetooth remote, or over the network with
  Bluetooth as the fallback - as set for that TV in ZIGMon. The TV chosen last
  is chosen again next time. The list is asked again every few seconds.
* **The remote** - power (right-click: Turn on / Turn off), Source, Info,
  Menu; a round pad with the arrows round **OK**; Back, Home, Mute, Exit; the
  volume and the channel as rockers either side; previous / play-pause /
  (pause) / stop / next (on a TV that has play and pause apart, play-pause is
  Play and next / previous are fast forward / rewind). A key the chosen TV has
  not is dimmed. **Hold** an arrow, the volume, the channel or Backspace and it
  repeats (after 0.45 s, about six a second; a press still on its way is never
  queued up behind, and a hold ends by itself after 20 s). OK, power and apps
  never repeat.
* **Numbers** (switch them on) - 1-9, 0, the previous channel and the channel
  list where the TV has them, and the four colour keys.
* **Apps** (network TVs) - the TV's favourites as chips (as chosen in ZIGMon's
  Settings -> TVs), **All apps** for the rest; a click starts it.
* **Type on TV** - a box, **Paste** (the clipboard), **Send** (or Enter),
  **Enter after** (presses Enter on the TV after the text: a search starts),
  **Send as you type** (each letter goes as it is typed; taking letters back
  deletes them on the TV where it can - over Bluetooth), and the eye, which
  hides what is typed (for a password). Samsung and LG type any letters over
  the network; over a Bluetooth remote a US keyboard's letters, digits and
  punctuation only (the app says so before sending). A Samsung takes a whole
  text at a time, so "Send as you type" is offered for LG and Bluetooth only;
  an Apple TV is typed on only through a Bluetooth remote linked to it.
* **Use this keyboard on the TV** (Ctrl + Shift + K) - while the remote has
  the focus, the PC's keyboard goes to the TV; the window's edge lights up and
  a banner says so. Arrows and Enter move and OK; Esc and Backspace are Back
  (Backspace deletes while typing over Bluetooth); Home / End are Home / Exit;
  Page Up / Down the channel; Ctrl + up / down, + / - and the keyboard's volume
  keys the volume; Space and the media keys play / pause, previous, next,
  stop; the menu key, F1, F2 Menu, Info, Guide; letters and digits type on the
  TV (or the digits are the number keys - Settings -> TV remote); **Ctrl + V**
  pastes the clipboard as text. **Hold Esc** (about a second), or press
  Ctrl + Shift + K, to give the keyboard back. Alt and Windows-key combinations
  are never taken (Alt + Tab, Alt + F4 work), and when the window loses the
  focus nothing more is sent - it goes on once it has the focus again. The
  question-mark button lists the keys.
* **The mouse wheel** over the remote: the volume (or the channel, the up / down
  arrows, or nothing - Settings -> TV remote).
* **Keep on top** (the pin) keeps the remote above other windows.
* What ZIGMon says goes in a strip at the top: a TV in standby, a Bluetooth
  host that does not hold the gateway's link, too many keys at once (ZIGMon takes
  at most 12 keys a second and 600 a minute, 5 texts a second, 90 a minute and
  3000 characters a minute from one key), a permission taken away (the app asks
  ZIGMon again and dims what is no longer allowed). Screen readers hear each
  key's name, the state line and these messages.

**Settings -> TV remote**: what ZIGMon allows this computer; **A keyboard
shortcut opens the remote from anywhere** (off by default; Ctrl + Alt + R,
Ctrl + Shift + R, Ctrl + Alt + T or Ctrl + Alt + F12 - Windows' RegisterHotKey,
so only that one combination is seen, never the other keys; if another app has
it, Settings says so); the mouse wheel; whether letters and digits type on the
TV while the keyboard goes to it. Kept in `settings.json` under `remote`
(`lastDevice`, `hotkey`, `hotkeyId`, `wheel`, `typeLetters`, and the remote's own
`live`, `enter`, `onTop`). The keyboard capture always starts off.

**Security.** The app stays a client: it opens no port and listens for nothing;
every press is a request to ZIGMon with the key in its header, from the home
network only (the relay refuses anything else), and ZIGMon sends it to the TV.
What is typed may be a password: the app never logs it, never keeps it (the box
is emptied once it is sent, and when the window closes), and ZIGMon writes only
how many characters it had - never the text - into its log; its events name the
app for power and apps, never for keys or text.

## The windows of the app: House power, Batteries, Offline devices, Alerts

Everything the at-a-glance rows lead to is in the app itself, in the same dark design as Messages, Contacts and the
TV remote: a header (the topic, a summary, **Live**, refresh, and a small secondary icon that opens the same page
of ZIGMon in the browser for whoever wants it - nothing needs it), four figures, and the topic's own view. Each
window opens at once with what it showed last time, asks ZIGMon in the background only while it is open, remembers
its size and place, stacks its columns when narrow, and is driven by the keyboard (Tab through the rows' controls,
arrows inside a list, Ctrl+F the search, Esc clears the search and then closes, F5 asks again).

* **House power** - the total now, the last hour or the day as a chart (hover for the watts), today's kWh and its
  cost by ZIGMon's price per kWh, the **spot price now** when spot prices are on, and every metered socket and
  light sorted by its draw: watts, share, today's kWh, "by hand" when a hand took it over from the rules - and a
  **switch** on each one this computer may switch (**Switch from the app**). Right-click a row for "Switch on and
  keep it on (rules leave it alone)" and "Switch off and give it back to the rules". A switch is done exactly as a
  Stream Deck key's press: the rules hear a hand switched it, "off" calls its timer off, the events name this app.
  A socket ZIGMon only measures is never switched; one not on the key's list shows a lock (its tip says why).
* **Smoke detectors** (1.10.0, ZIGMon 5.79) - every smoke, gas and carbon monoxide detector, an alarm first, then
  one offline: its state (Clear, SMOKE, GAS, CARBON MONOXIDE, Self-test, Offline), its room and what it detects, its
  battery, when it last tested itself (a month or more is due a test, in amber), its power outages or the density
  during an alarm; beside it the alarms since ZIGMon started. It opens again by itself on an alarm. Like Gateways
  and Energy it needs a ZIGMon that offers it (5.79) and the key's Topic windows.
* **Batteries** - every battery device, lowest first, in colour bands, how long it will last (ZIGMon's 30-day
  trend), when it was last heard, its room and model; **All / Low** and a search (name, room, model; accents and
  case do not matter).
* **Offline devices** - every device offline or gone quiet (the same ones the tray counts), the longest gone
  first: how long it has been gone, when it was last heard, its room, through which router or gateway, its model
  and a kind icon; filter chips by kind (Zigbee, Bluetooth, Gateway, Socket, ...) and a search. A device that
  comes back while the window is open shows a green **Back online** row for a minute and a half.
* **Alerts** - the standing alerts (until someone saw them) and the security alerts of the last 24 hours (the
  gateways' Wi-Fi sniffers: severity, the gateway, the SSID and channel of an evil twin - the access point's
  address is never sent - and the intrusion detection's count), and a timeline of the security events.
  **Acknowledge** one standing alert (**Topic windows: acknowledge**); **Hush…** the alert notifications for an
  hour, four hours or until 07:00, and **Hear them again** (**Hush alerts**) - for everyone, as the Stream Deck's
  hush does.

**Permissions (ZIGMon, per key, all off by default)** - Settings → Messages → Desktop app → the key: **Topic
windows** (the windows themselves), **Topic windows: acknowledge**, **Switch from the app** (every socket and light,
or only the ones ticked) and **Hush alerts**. Each of the last three opens the windows too. ZIGMon checks them on
every request (403 otherwise); a window without the permission says which one to ask for, word for word.

## Stream Deck windows: topic overviews and a TV's own remote (1.4.7)

Needs ZIGMon 5.63 or newer and ZIGMon for Stream Deck 1.3.6 on the same computer. A Stream Deck key set to
**Open in ZIGMon app** (in the key's settings, "A press of the key") opens a window of this app; pressed again
while that window is in front, it closes it. Pressed while the window is open but behind other windows (or
minimised), it brings it to the front. A window closed with its own X opens again with the next press. The key
shows a small blue dot in its top-right corner while its window is open.

* **Topic windows** - Network security, Windows & doors, Batteries, Zigbee network, House power, Heating (the
  keys Network security, Windows & doors, Batteries, Zigbee network, House power and Heating everywhere open
  their own; Away / Home opens Heating; ZIGMon status, Room and SMS open the one chosen in the key's settings).
  Each has four figures at the top and an overview below:
  * **Network security** - the standing alerts, newest first, each with **Show** (that alert in ZIGMon, in the
    browser) and **Acknowledge** (only where allowed, see below); the last 24 hours hour by hour (critical over
    warnings, hover an hour for its count); where the events came from (Suricata, the gateways' Wi-Fi sniffer,
    ZIGMon); an evil twin of your Wi-Fi, when a sniffer saw one; the recent events.
  * **Windows & doors** - every opening by room, open first, with how long it has been open (red after 30 min,
    or at once when the heating is on in that room); the recent opens and closes.
  * **Batteries** - every battery device, lowest first, in colour bands (ZIGMon's battery warning and critical
    levels), when it was last heard, and how long it will last where ZIGMon's hourly figures show a trend.
  * **Zigbee network** - offline devices first, then the weakest link: the link quality as bars and a number,
    router or end device, which device it talks through, when it was last heard.
  * **House power** - the house now, today's kWh, the sockets and the lights; the last hour (minute by minute)
    or the day (hour by hour) as a chart, hover for the watts; every metered socket as a bar with its share.
  * **Heating** - a card per heated room: the temperature, the target, the mode, whether it calls for heat, an
    open window.
* **A TV's own remote** - a TV Remote or TV Power key set to "Open its remote in ZIGMon app" opens the
  [TV remote](#tv-remote-144) for that TV only: its name at the top instead of the choice of TVs, its own size and
  place (one window per TV), everything else as the TV remote has it (keyboard, hold to repeat, numbers, apps,
  keep on top). The TV must be one ZIGMon shares with this computer's key (**TV remote**, and the key's list of
  TVs if it has one): the app asks ZIGMon first and opens nothing for another id.
* **Fast and quiet.** A window costs nothing while it is closed. It opens with what it showed last time and asks
  ZIGMon in the background (never on the window's own thread); while it is open and not minimised it asks again
  every 5-30 s (power most often, batteries and Zigbee least), and at once when the app's own connection hears a
  window or a door. It stops asking when it closes. Each window remembers its size and place like the others
  (`windows.topicSecurity` ... and `windows.remoteTv<hash>` in `settings.json`). Narrow, the columns stack.
  Esc closes, F5 asks again.

**Permissions (ZIGMon, per key, off by default).** Settings -> Messages -> Desktop app -> the key ->
**Topic windows** (the overviews) and, separately, **Topic windows: acknowledge** (the Acknowledge button of the
Network security window; it implies Topic windows). ZIGMon checks them on every request. Without them a window
opens and says what to switch on. The TV's remote needs **TV remote**, as before.

**How the key reaches the app - this computer only.** No port is opened and nothing listens on the network:

1. While ZIGMon allows a topic window or the TV remote for this key, the app registers the URI scheme
   `zigmon-notifier:` for **this Windows user** (`HKCU\Software\Classes\zigmon-notifier`, command
   `"<the exe>" --deck "%1"`); when neither is allowed, it removes it again.
2. The Stream Deck plugin (1.3.7) reads that command back (`reg query`, no shell) and starts exactly that exe with
   `--deck zigmon-notifier://toggle/<topic>` or `--deck zigmon-notifier://toggle/tv?id=<tv id>` as an argument list
   (1.3.6 handed the URI to `explorer.exe`, which did not reliably start a custom scheme). Nothing registered: the
   key says "App not set up". The TV id is ZIGMon's own (`tv:<12 hex>`, `remote:...`), `:` written as `%3A`.
3. A second `ZigmonNotifier.exe` starts. It reads the URI strictly - one of the topic names, or `tv`
   with an id of the shape `tv:<12 hex>` / `remote:<12 hex>:<1-8 letters or digits>`; anything else (another
   word, a path, a query, `%` escapes other than `%3A`, spaces, quotes, more than 120 characters) is ignored.
   Nothing of the URI is ever run or opened. It signals the running copy through a named event of this Windows
   session (`Local\ZIGMonNotifier.Deck.<topic>.v1`, one per topic; for a TV the id goes first into
   `%LOCALAPPDATA%\ZIGMon Notifier\deck-tv.txt`, which the running copy checks again) and exits - asking again for
   a few seconds while the running copy is still starting. Not running at all: it starts and does it once connected.
4. The running copy toggles the window. For the key's dot it writes the open windows into
   `%LOCALAPPDATA%\ZIGMon Notifier\deck-open.json` (`{"v":1,"topics":[...],"tvs":[...]}` - names and TV ids only),
   which the plugin watches while such a key is shown - and what came of the last press (`"said"`: opened, or why
   not: `notallowed`, `notv`, `old`, `starting`), so the key says "Not allowed for this TV" or, with no answer
   within 3 s, "App not answering" instead of doing nothing.
5. **Settings → Windows → Stream Deck link** says whether the link is registered (and for which exe) and the last
   request: its time, what it asked for and how it went (or why it was refused).

Why not a pipe or a local HTTP port: a URI scheme per user plus named events of the session cannot be reached
from another computer at all, carries only a fixed word, and needs no listener running.

## SMS and the Stream Deck (1.4.0)

Needs ZIGMon 5.59.4 or newer, and the administrator's permission per key:
Settings → Messages → Desktop app → the key → **SMS** (read, send, contacts;
all off by default). The app asks for nothing more than the key allows, and
with an older ZIGMon (no `sms` in hello) every SMS feature stays hidden.

* **SMS pop-up.** An incoming SMS shows as a card in the alerts' stack, on the
  monitor chosen in Settings -> Alerts: the sender's avatar (initials), name or
  number, the time, and the text (it scrolls when long). **Reply** opens a box
  in the card with a counter of characters and SMS parts (160 / 153 a part; a
  text with accents or emoji is sent as Unicode, 70 / 67 a part - counted the
  way ZIGMon counts them); **Send** (or Ctrl+Enter), **Copy**, **Dismiss** (or
  Esc), and a button that opens the conversation in Messages. Further SMS from
  the same person join that card. Without the `send` permission there is no
  Reply. While alerts are paused, no card pops up (Messages still lists them).
  It follows the Pop-up window settings (see above). **Right-click** (1.4.1):
  Reply, Copy text, Open in Messages, Dismiss.
* **Messages** (tray menu → Messages…; since 1.4.1 always in the menu - dimmed when ZIGMon
  does not allow it, and a click says what to switch on: Settings → Messages → Desktop app →
  this computer's key → *SMS: read* / *SMS: send*):
  the conversations on the left, by contact or number, newest first, with a
  dot on new ones; the chosen one on the right as bubbles (yours on the right,
  a failed one in red); the box to write in, with the same counter. **New**
  (Ctrl+N, or tray menu → Write an SMS…) writes to anyone: a To box with chips
  and an autocomplete over the contacts' names, their numbers and groups (a
  contact with several numbers is offered once per number), the favourites as
  quick chips, and any typed number (+420 777 123 456, 777123456 ...). After
  Send the result is shown in words - ZIGMon's own, for example its daily
  limits. F5 reads the list again.
* **Right-click menus** (1.4.1), dark like the rest of the app; Shift+F10 or the
  Menu key open them too (on the conversation list, on a card that has the
  keyboard, in a text box):
  * on a **conversation**: Open, Write to …, Copy number, Copy name (a contact),
    Mark as read, **Delete conversation…** (or the Delete key);
  * on a **message**: Copy (the selected words), Copy text, Reply (an incoming
    one) or Send again (one that was not sent), Forward… (a new message with
    the text), Copy number, **Delete message…**;
  * in the **text boxes**: Cut, Copy, Paste, Select all;
  * on the list's empty part: New message, Read again from ZIGMon, Show deleted
    conversations.
* **Delete** (1.4.1) works in this app only: ZIGMon keeps its SMS log, and an
  administrator can clear it in ZIGMon. The question before it says so. A
  deleted conversation is hidden on this computer up to its newest message, so
  it comes back (with just the new messages) when the person writes again or you
  write to them; a deleted message is hidden by its id. **Show deleted
  conversations** (under the list, when something is deleted; also in the
  list's right-click menu) lists them again, dimmed, with Restore in their menu.
  What is deleted is remembered in `settings.json`: the conversations by a
  SHA-256 hash of their contact or number (not the number itself) and a time,
  the messages by ZIGMon's ids - at most 500 conversations and 2000 messages,
  the oldest going first. A message still being sent cannot be deleted alone.
* **Stream Deck.** A Stream Deck installation is linked in ZIGMon to one or
  more desktop apps (Settings → Messages → Stream Deck). Its latest-SMS key (`sms:last`)
  makes this app show the latest incoming SMS (even one already seen); its
  write-an-SMS key (`sms:compose`) opens a new message, addressed to the people the
  key names, with the cursor in the text and the window in front. Pressed again, a
  key closes what it opened: the latest-SMS card (one with an answer being typed only
  comes to the front, so nothing is lost), or the Messages window, without sending.
* **The switches** (Settings → Alerts → SMS pop-ups, kept on this computer):
  SMS pop-ups on/off, the SMS sound on/off (Chime, Doorbell, Bell or Beeps,
  once), and whether to answer the Stream Deck's SMS keys at all.
* The SMS text, the numbers and the contacts are only shown, never written to
  a file or a log; the app keeps them in memory while it runs. (What was deleted
  is kept as hashes and message ids only, see Delete above.)

## Contacts (1.4.2)

Tray menu → **Contacts…**, or in Messages the contacts button (Ctrl+K), or a
conversation's right-click → Open contact. Needs the key's **Contacts**
permission to look (ZIGMon 5.59.4), and **Contacts: edit** to change anything
(ZIGMon 5.60: Settings → Messages → Desktop app → the key → *Contacts: edit*,
off by default; switching it on switches *Contacts* on too). Without it the
window is read-only and says, dimmed at the top, what to switch on - as the SMS
rows of the tray menu do.

* **Find**: the search (Ctrl+F) ignores accents and case ("novakova" finds
  Nováková) and looks in the names, groups, notes and labels; three digits or
  more find a number however it is written (+420 777 …, 777123…). The chips
  under it filter by **Everybody**, **Favourites** and each **group**, each with
  how many it has. The names are in Czech order (Č after C, Ch after H).
* **Cards or a list** (the two buttons at the top; remembered): each contact
  with a round avatar of its initials, coloured by its name, the first number
  and its label, "+2 more", the group as a coloured tag, the note's first line
  and a star for a favourite. The list puts a letter over each run of names.
* **The editor** opens at the side (Enter, a double-click, or New contact /
  Ctrl+N): name (at most 80 characters), up to **5 numbers**, each with a label
  - typing one suggests mobile, home, work, work mobile, main, other and the
  labels the book already uses -, the **group** with the groups in use as
  one-click chips, a **note** with its counter (200), and **Favourite**. It
  checks what ZIGMon checks before it asks (a name, a phone number of 6-15
  digits, a name no other contact has, the lengths) and says a problem beside
  its field; ZIGMon's own answer is shown in its words. Save (Enter, Ctrl+S),
  **Write SMS** (a new message to the contact, in Messages), **Delete** (asked
  first: it deletes in ZIGMon, for everyone). Something written and not saved
  is never thrown away without asking.
* **Import** a `.vcf` or `.csv` file (from a phone, Google, Outlook, iCloud) by
  the Import button or by **dropping it on the window**. ZIGMon reads it first
  and nothing changes: the preview shows how many it would add, update, leave
  as they are and skip, and a table of every row with *new / update / same /
  skip* and why a row is skipped. **Merge** adds and brings up to date; nobody
  is removed. **Replace** makes the file the whole book: the preview says in red
  how many would be removed, and a question asks once more before it is done
  (ZIGMon keeps the book as it was as one backup). At most 2 MB.
* **Export** every contact to a file: vCard (.vcf) or CSV (Google's columns).
* **Right-click** a contact (dark menus; Shift+F10 too): Write SMS, Edit,
  Copy number (each number when it has several), Copy name, Favourite,
  Delete…; the empty part: New contact, Import, Export, cards or list, Read
  again (F5). **Del** deletes the chosen contact, **Enter** opens it.
* **Live**: what is saved here comes back from ZIGMon with the whole book, so
  the window, the To box of Messages and the names on the SMS follow at once;
  the window also reads the book again when it comes to the front and every
  2 minutes. If the permission is taken away meanwhile, the next change says
  so and the window turns read-only.
* Names and numbers are shown, never logged: ZIGMon writes only "contacts
  changed from the desktop app '<key>' (1 added)" into its events, and the app
  logs only that something was tried and how it ended.

## Raspberry Pi SD card (the gateway for the Pi Zero 2 W)

The tray menu's **Raspberry Pi SD card** (or ZIGMon's Devices page: Raspberry Pi SD card -> Open it in ZIGMon Notifier,
`zigmon-notifier://sdcard`, where the app's link is set up) writes the ZIGMon Gateway for Raspberry Pi onto a microSD
card in a USB card reader - **never onto one of this PC's own disks** (CLAUDE.md "Disk writer"):

1. **What goes on the card**: the newest image ZIGMon names (`GET /api/notifier/pi-image`: the `.img.gz` attached to the
   newest GitHub release, downloaded from GitHub and checked against its SHA-256 before anything is written), or a file
   on this computer (`.img`, `.img.gz`, a `.zip` with one `.img`; `.xz` is not read - take the `.img.gz` beside it). A
   backup to restore is such a file too. Or **back the card up** into a file.
2. **The card**: only a disk put in *while the window is open* is offered, and only when it passes every rule: USB, SD
   or MMC with removable media, 1-512 GB, not disk 0, no Windows, boot, EFI or recovery partition, no page or
   hibernation file, no BitLocker, dynamic or Storage Spaces volume, every volume lockable. Other new disks are listed
   with the reason they are not offered.
3. **Its first start**: the Wi-Fi, country, name, host name, admin password and SSH, written as `zigmon-gw.txt` onto the
   card's boot partition after the write - never sent anywhere, the passwords cleared from the window afterwards.
4. **Go**: type the card's size (as shown) or ERASE. Windows asks for administrator rights for the **helper** (this exe
   with `--sd-helper <folder>`, the folder in `%LOCALAPPDATA%\ZIGMonNotifier\sd`), which finds the disk again by
   itself, checks every rule once more (the same disk by number, serial, instance path and size), locks and dismounts
   its volumes, writes in 4 MB blocks and reads everything back to compare. No secret is in its request.

The rules are `ZigmonNotifier.Core/SdCard/DiskGuard.cs` (pure, tested refusal by refusal: SdCardGuardTests,
SdWriterTests, SdHelperTests, SdImageSourceTests); Windows' side is `ZigmonNotifier/SdCard/WindowsDisks.cs`.

## Security

* **The key is read-only.** It can list the sensors it was given and receive
  their trigger events - nothing else. The administrator can revoke it in ZIGMon
  at any time; the app then shows "Key not accepted" and stops.
* **Stored encrypted.** The key is kept in `%APPDATA%\ZIGMon Notifier\settings.json`
  only as a DPAPI blob (CurrentUser scope plus app-specific entropy): only your
  Windows account on this computer can decrypt it. The window never shows it
  again - only "saved key ...xQ".
* **It travels in one place only:** the `X-Zigmon-Notifier` request header over
  HTTPS. Never in a URL, never in a log, never in an error message (anything the
  server echoes back is scrubbed).
* **Rotated by itself (1.7.0, ZIGMon 5.67).** When ZIGMon's administrator sets
  *Key rotation* (Settings → Messages → Desktop app: never, 30, 90, 180 days or a
  year), the app makes itself a new key when its key is due - 30 random bytes on
  this computer, kept DPAPI-encrypted from the moment it is made - and gives it to
  ZIGMon in its own header (`X-Zigmon-Notifier-Next`) beside the key in use; ZIGMon
  keeps only its hash. The app then saves it as its key and uses it; the first
  request with it makes it the key in ZIGMon. Until then the old key goes on
  working, so a computer that was switched off for months carries on with what it
  has and changes it when it is back; a restart half-way loses nothing (the new key
  is tried again). Refused (a key ZIGMon already knows), the new one is dropped and
  the key in use carries on. The old key opens the door 14 days more after the
  change - a copy of the key on a second computer is shown to the administrator,
  not shut out at once. Nothing is typed and no alert is missed.
* **A change in ZIGMon is seen at once (1.7.0, ZIGMon 5.67).** Each wait carries a
  short mark of what the key may do; when an administrator changes a permission
  (SMS, the TV remote, the windows, switching, the overview, the sensors) the
  waiting request ends within a second and the app applies it - no restart, no
  waiting for its next look.
* **A device's details and its name (1.8.0, ZIGMon 5.68).** A click on a device in
  a window - or right-click › Details anywhere - shows its room, model, battery,
  link, last heard, readings, last events and a day of its main reading; Rename
  changes its name in ZIGMon (Zigbee2MQTT keeps its own). Each is a permission of
  its own in ZIGMon (*Device details*, *Rename devices*), off until an
  administrator switches it on; taken away, the open details close at once.
  Every window has a right-click menu; what is not allowed is greyed with where
  to allow it.
* **An SMS's codes and numbers to copy with a click (1.8.1).** The text of an SMS -
  in its pop-up and in Messages - can be selected and copied with Ctrl+C. A one-time
  code or PIN, a password, a phone number, a link, an e-mail, a VS or an amount in it
  is marked and copied with a click (a code without its spaces: "482 913" → 482913);
  "Copied" says so for a moment. How they are marked is chosen under Settings › SMS
  pop-ups › *Codes, numbers and links in an SMS*: **Link** (the default - the card's
  colour, a dashed line under it), **Chip**, **Highlighter + chips** (a row of chips
  under the message) or **Big code** (the code large under the message), with a
  made-up message there to try. Found here only, nothing is sent or kept; a link is
  copied, never opened. (1.8.2: chips on two lines no longer overlap. 1.8.3: a chip is a pill with its words in the middle, on the sentence's line, copied with a click anywhere on it. 1.8.4: its words no longer sink to the bottom of the pill and get cut.)
* **HTTPS only.** Plain `http://` is refused except for `localhost`,
  `127.0.0.1` and `::1`. TLS 1.2/1.3, Windows' own certificate validation.
* **Self-made certificates** are not accepted silently. The app shows the
  certificate's subject, validity and SHA-256 fingerprint and you can choose
  **Trust this certificate** after comparing the fingerprint with the server's
  (`openssl x509 -noout -fingerprint -sha256 -in cert.pem`). From then on that
  host:port accepts *only* that exact certificate - even a different one that
  Windows would trust. If the certificate changes, the app refuses it and says
  so (1.5.0: and tries again every minute - a VPN's certificate goes away with
  the VPN; a real change needs Trust this certificate again in Connection).
* **Redirects are never followed** (the key must not be carried to another
  host); a saved key is only ever sent to the host it was saved for.
* Answers are size-limited (2 MB), JSON is validated field by field, and every
  name from the server is cleaned (control and bidi characters removed) and
  shown as plain text only.
* "Open ZIGMon" opens only the validated dashboard address; the overview's rows
  and an alert's **Show** open only places on it (`#...`, `/...`), never an address
  the server names.
* SMS (1.4.0): with the administrator's permission the key may also read
  ZIGMon's SMS log, read the contacts and send SMS (ZIGMon's own limits and
  queue apply, and its log names the app). SMS text is cleaned like every
  other string (line breaks kept) and shown only as plain text.
* No telemetry, no other network traffic: the only server the app talks to is
  your ZIGMon - updates too (`do=update`, `do=download`, with the same key
  header, certificate rules, no redirects, and the download capped at the
  signed size). No log files are written.
* Start with Windows uses one value in
  `HKCU\Software\Microsoft\Windows\CurrentVersion\Run`; nothing is installed
  system-wide.

## Protocol (v1)

`GET {base}/index.php?api=notifier&do=hello|sensors|wait|update|download&after=N&boot=B` with
`X-Zigmon-Notifier: zmn_...` and `User-Agent: ZigmonNotifier/1.4.0 (Windows)`.
1.4.0 adds (see `PROTOCOL-SMS.md`): `hello.sms` {read, send, contacts, ready};
events of kind `sms` and of kind `deck` (key `sms`, what `last`|`compose`) in
the wait; `GET do=sms&limit=N` (→ `/api/notifier/sms`), `GET do=contacts`
(→ `/api/notifier/contacts`) and `POST do=sms-send` with
`{"to": [...], "text": "...", "reply_to": "..."}` (→ `/api/notifier/sms/send`).
1.4.2 adds (`PROTOCOL-SMS.md` section 2a, ZIGMon 5.60): `hello.sms.contacts_edit`;
`POST do=contacts-save` with `{"action": "save"|"delete"|"import", ...}`
(→ `POST /api/notifier/contacts`) and `GET do=contacts-export&format=vcf|csv`
(→ `/api/notifier/contacts/export`, a download).
1.4.4 adds (ZIGMon 5.62): `hello.tv` {control, text, ready}; `GET do=tv`
(→ `/api/notifier/tv`: `allowed` {control, text} and `devices`, each with `id`
`tv:<id>` or `remote:<gateway>:<host>`, `name`, `kind` tv|remote, `brand`, `power`,
`on`, `app`, `route` network|ble|fallback|bluetooth, `bluetooth` {name, connected,
present, via_word}, `caps` {keys, numbers, colours, channels, mute, volume,
volume_level, playpause, power, wake, can_wake, apps, text, text_ascii, text_live,
backspace, back_word, ok_word}, `apps`, `note`) and `POST do=tv-do` with
`{"id", "action": "key"|"media"|"power"|"volume"|"channel"|"app"|"text", "value", "enter"}`
(→ `/api/notifier/tv/do`; 403 without the permission, 404 for a TV the key may
not use, 409 with ZIGMon's words when the TV did not take it, 429 past the limits).
1.4.7 adds (ZIGMon 5.63): `hello.topics` {view, ack, list}; `GET do=topic&name=security|openings|batteries|zigbee|power|heating`
(→ `/api/notifier/topic/<name>`, 403 without `topics.view`) and `POST do=topic-ack` with `{"id": "<alert id>"}`
(→ `/api/notifier/topic/ack`, 403 without `topics.ack`, 404 for an alert no longer standing). The URI
`zigmon-notifier://toggle/...` and `deck-open.json` are this computer's only (see "Stream Deck windows").
1.4.7 adds (ZIGMon 5.63, a key granted "Overview in the tray"): `hello.overview`
{at, power: {w, on, metered, history: [[ts, w], ...]} | null, batteries: {count,
below, devices: [{name, pct}]}, offline: {count, devices: [{name, at}]}, alerts:
{count, items: [{text, level, at, link}]}} - at most five devices or alerts each,
names only; absent without the permission. Events of kind `alert` (device
`zigmon-alert`, key the alert's kind, e.g. `evil_twin`) carry `alert` {id, level,
kind, title, text, link}, `link` being `#alerts/<id>` (ZIGMon's `alert_link`).
An older app ignores both. 1.6.2 adds (ZIGMon 5.66): `alert.mine` true when a Wi-Fi sniffer's attack was aimed at
one of the house's own devices or access points (ZIGMon matched it against the UniFi controller) - its own kind of
alert here ("Wi-Fi: attacks on your devices", its own card and sound), always high; and the Network security topic's
`mine` [{at, kind, what: device|ap, name, ssid?, gateway?, severity}] (at most 20, names only), the window's
"Attacks on your devices" card. An older app ignores both.
The native windows add: `hello.controls` {switch, hush, topics: ["offline", "alerts"]} (absent from an older ZIGMon:
those two windows then say ZIGMon needs updating); `GET do=topic&name=offline|alerts`; House power's plugs carry
`id` (`p` and 12 hex, opaque), `switchable`, `can_switch`, `held` {by, until}, and the topic `cost_today`,
`price_per_kwh`, `currency`, `spot` {price, unit, until}, `can_switch`; batteries carry `model`;
`POST do=topic-switch` with `{"id", "on": true|false, "by_hand": bool}` (→ `/api/notifier/topic/switch`; 403
without `controls.switch` or for a socket not on the key's list, 404, 409 for one only measured or not answering,
429 past 4 a second / 60 a minute) and `POST do=topic-hush` with `{"minutes": 1-1440}` | `{"until": <unix>}` |
`{"off": true}` (→ `/api/notifier/topic/hush`; 403 without `controls.hush`).
1.7.0 adds (ZIGMon 5.67): every request carries `X-Zigmon-Rotate: 1`; `hello.rotate` {every_days, due} and
`hello.perms` (16 hex); `wait` takes `&perms=<mark>` and answers at once, with no events and the new mark, when it is
not the key's mark now - every answer carries `perms`; `POST do=rotate` (body `{}`) with the new key in
`X-Zigmon-Notifier-Next` (→ `/api/notifier/rotate`: 200 `{use_next: true}`; 400 a malformed key, 409 one already
known or asked with the key from before the last change). The new key becomes the key at its first use; the old one
answers 14 days more. An older app sends neither and keeps its key.
1.7.0 adds (ZIGMon 5.67): `hello.controls.topics` may name `energy`; `GET do=topic&name=energy` (→ `/api/notifier/topic/energy`, 403
without `topics.view`): {currency, price_per_kwh, standing, power_w, periods {today, yesterday, month, last_month, year,
last_year: {kwh, cost}}, forecast {a_day_kwh, today_kwh, today_cost, month_kwh, month_cost, year_kwh, year_cost,
vs_last_month, days_in, days_total}, devices [{name, room, kind socket|light, w, on, today_kwh, yesterday_kwh, month_kwh,
last_month_kwh, year_kwh, today_cost, month_cost, year_cost, share}] (at most 60), devices_total, days [{ts, kwh, cost}] (30),
months [{ts, kwh, cost}] (12), typical [24 x W], spot {unit, now, until, today/tomorrow [[start, end, price]], low, high, avg,
cheapest [{hours, start, end, price}]} | null}; names only. A gateway's row may carry `radio_mode` (another radio mode
running, in words).
1.8.0 adds (ZIGMon 5.68): `hello.controls` carries `details` and `configure` (both false until an administrator grants
them; `configure` brings `details`). The rows of batteries, offline and openings carry `ref` (an opaque `z` + 12 hex),
the zigbee rows their `id`, the sockets their `p...` id, the sensors their id. `POST do=topic-detail` with `{"id"}`
(→ `/api/notifier/topic/detail`; 403 without `controls.details`, 404 an id unknown or not this key's): {name, room,
source, kind, model, vendor, description, online, last_seen, first_seen, battery, linkquality, via, level, reasons[],
readings [{label, value}] (at most 16), events [{at, text, level}] (at most 12), trend {label, unit, points [[ts, value]]
(24 h, at most 48)} | null, can_rename} - names only. `POST do=topic-rename` with `{"id", "name"}` (→
`/api/notifier/topic/rename`; 403 without `controls.configure`, 404, 409 a socket, 400 a name that is not one, 429
past 10 a minute): the device's alias in ZIGMon ("" gives its own name back); answers {name, said}.
The app long-polls `wait` (the server holds it up to 25 s; the client gives up at
60 s), continues from each answer's `seq`, re-reads `sensors` on `reset` or a new
`boot`, backs off 1, 2, 4 ... 60 s on errors, waits at least a minute on 429, and
stops on 401 until you act. (1.5.0) A rejected certificate or a redirect is
shown in red and tried again every 60 s (the key is never sent: TLS fails, or
the redirect is not followed, before anything is asked); when Windows reports
the network changed (a VPN up or down, another Wi-Fi, back from sleep) the
request under way is dropped and the app connects again 2 s later, from the
same `seq`.

## Building

Needs the .NET 10 SDK (Linux, macOS or Windows):

```
./build.sh
```

writes `ZigmonNotifier.Core/ReleaseKeys.cs` from `../deploy/release-keys/*.pub`,
runs the tests (`ZigmonNotifier.Tests`, against an in-memory fake ZIGMon, a real
loopback HTTP listener and a real TLS server with a self-made certificate; RFC 8032
vectors and openssl-made signatures for Ed25519; the updater against a temp folder),
draws the icon (`tools/IconGen`), publishes the framework-dependent single-file
exe (deterministic: two builds give the same bytes), copies it to
`dist/ZigmonNotifier.exe` and writes `dist/notifier.json` (one line, the exact
bytes `tools/make-release.sh` signs into `dist/notifier.json.sig`), and zips
`out/ZigmonNotifier-1.4.0-win-x64.zip`. `dist/` is committed with each release.

Layout:

* `ZigmonNotifier.Core` - everything that does not need Windows: protocol
  client and long-poll loop, models and JSON validation, address and key rules,
  certificate pinning, alert filtering, settings, the icon painter and the chime,
  Ed25519 verification and the updater (verify, download, stage, swap, roll back).
* `ZigmonNotifier` - the WPF app (tray icon, menu, windows, alerts, DPAPI,
  autostart).
* `ZigmonNotifier.Tests` - xunit tests of the core.
* `tools/IconGen` - writes `ZigmonNotifier/Assets/app.ico`.
* `tools/Probe` - the core's client from the command line, for the end-to-end
  tests: `Probe <sensor>` follows the event stream; `Probe --update-check` asks
  `/update`, verifies it (embedded keys, or the `*.pub` in the folder named by
  `ZIGMON_PROBE_KEYS`) and prints `UPDATE <version> VERIFIED` and, after the
  download checked out, `DOWNLOADED <sha256>`. Both read the address and the key
  from standard input.
