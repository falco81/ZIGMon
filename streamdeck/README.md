# ZIGMon for Stream Deck

Control your ZIGMon home from an Elgato **Stream Deck XL** (32 keys) or **Stream Deck +**
(8 keys, 4 dials and a touch strip), and see its state live: sockets, lights and dimmers,
heating, blinds, scenes, readings, the house's power, security, windows, batteries, rooms,
timers, SMS and ZIGMon's own health. Every key is drawn in ZIGMon's
dashboard colours and redraws the moment something changes in the house.

Nothing can be controlled unless ZIGMon allows it: Stream Deck control is switched on in
ZIGMon, each computer is paired and approved there, each Stream Deck on it is approved there,
and the administrator grants the functions one by one.

*Czech: [NAVOD.md](NAVOD.md).*

## What you need

- Windows 10 or 11 with the Stream Deck app **7.1 or newer**.
- ZIGMon **5.59 or newer**, reachable from that computer over **https** (plain http only when
  ZIGMon runs on the same computer). The graphs from ZIGMon's history and the heated rooms'
  target, mode and thermometer need a ZIGMon **newer than 5.59.0** (with 5.59.0 the rest works as in 1.0).
  The ten actions new in 1.3 need **ZIGMon 5.59.4** (the rest works with an older one as before).
- The other Stream Deck models work too (keys only, sized for their grid); the XL and + are
  the ones the plugin is designed for.

## 1. Download and install

1. In ZIGMon, as the administrator: **Settings → Messages → Stream Deck**.
2. Switch on **Allow Stream Deck control**.
3. Click **Download ZIGMon for Stream Deck 1.5.0**. Compare the SHA-256 shown there with the
   file if you like (`Get-FileHash ZIGMon.streamDeckPlugin` in PowerShell).
4. Double-click the downloaded `.streamDeckPlugin`. Stream Deck asks to install it; say yes.
   A **ZIGMon for Stream Deck** category appears in the actions list.

## 2. Pair this computer with ZIGMon

1. Drag any ZIGMon action onto a key (or a dial of the Stream Deck +) and click it to open its
   settings (the property inspector).
2. Type your dashboard address, for example `https://zigmon.example.net`, and press
   **Connect**.
3. A code like **K7Q-4PX** appears big in the settings **and on every ZIGMon key**.
4. In ZIGMon → **Settings → Messages → Stream Deck** the request appears with the computer's name, its
   Stream Decks (drawn to scale), the address it came from and the same code. Check the code
   matches, choose what this computer may do and **Approve** (with your PIN) - or **Deny**.
5. The keys come alive within a second or two. The settings now show the house, ZIGMon's
   version, your Stream Decks (approved or waiting) and a summary of what is allowed.

The code lives 15 minutes. One pairing covers every Stream Deck on this Windows account; a
Stream Deck plugged in later shows **Approve deck** on its keys until the administrator
approves it under the installation in ZIGMon.

### A self-signed certificate

If Windows does not trust ZIGMon's certificate, the settings show **Check the certificate**
with its SHA-256 fingerprint, who it is for and until when. Compare the fingerprint with the
one ZIGMon shows, then **Trust this certificate**. From then on the plugin accepts **only that
certificate** for that address - even one Windows would trust. If it ever changes, the plugin
stops and tells you (renewed certificate? compare and trust the new one; otherwise someone may
be in the way). Nothing - not even the pairing request - is sent before the certificate is
accepted.

## 3. The actions

All of them work on keys of any Stream Deck; the ones with a dial icon also work on the dials
of the Stream Deck +, where they draw their own touch-strip layout. In each one's settings
you pick the item from a searchable list grouped by room; items ZIGMon does not allow this
deck to control are shown with a lock, and a live preview shows the key.

| Action | Key | Dial (Stream Deck +) |
|---|---|---|
| **Control** | Any item ZIGMon allows: socket, light, relay, valve, rule... Icon, name, room, On/Off with a glow in the item's colour, its value (e.g. 42 W). A press toggles it (or turns it on / off / runs / opens / closes - your choice). | Push = the press, turn = its main value (brightness, setpoint, position), strip: icon, name, value, slider or state pill. |
| **Reading** | A reading, big, with its unit, a trend arrow, a sparkline of the latest values, amber/red when outside the thresholds you set. A press refreshes. | Strip: the value over a full-width sparkline. |
| **Thermostat** | An arc gauge: the current temperature in the middle, the target on the arc, a flame while heating, mode and preset. A press: next mode, next preset, boost, **show the details** or **set one mode** (your choice). | Turn = setpoint (0.1 / 0.5 / 1 ° per click), push = next mode/preset, touch = boost. Strip: current, target, mode, the arc and the flame. |
| **Light** | Bulb glowing with the brightness, the percentage and a level bar. A press switches it. | Turn = brightness (1-20 % per click), push = on/off, strip: slider. |
| **Blinds** | A window with the blind drawn at its position, Open/Closed/percentage, Opening…/Closing…. A press: open/close (by where it is), stop, open or close. | Turn = position, push = stop/open/close, touch = stop. Strip: the window. |
| **Scene** | Runs a scene, sequence or group of actions. A green tick when done, a red cross when not. | Push or touch = run. |
| **ZIGMon status** | ZIGMon's own health: open alerts, blocked addresses, the proxy, the Zigbee gateway, health - green, amber or red. | Strip: the same with a state pill. |
| **House power** *(1.3)* | The house's watts now, today's kWh, a graph over 1 h / 6 h / 24 h / 7 d. | Turn = the span. |
| **Network security** *(1.3)* | Alerts standing and addresses blocked; a red shield on an alert. Held press = acknowledge the latest. | Push (held) = acknowledge. |
| **Heating everywhere** *(1.3)* | Rooms heating n/m, the common mode or Mixed, min–max °C. Press = next mode, or one mode, for every room. | Turn / push = the mode. |
| **Away / Home** *(1.3)* | Away or Home, lights on, rooms heating. Press = switch, and turn off the switches you chose. | Push = switch. |
| **Windows & doors** *(1.3)* | How many are open and which; red when one lets the heat out. | Strip: count, names, a bar of sensors. |
| **Batteries** *(1.3)* | How many are low, the lowest by name and %. | Strip: the same with its level. |
| **Zigbee network** *(1.3)* | Online / offline, the one that dropped off last. | Strip: the same with a bar. |
| **Timer** *(1.3)* | A switch on for N minutes with a live countdown; press again = off. | Turn = minutes, push = start / cancel. |
| **Room** *(1.3)* | Temperature, humidity, what is on, its heating. | Turn = through its items, push = switch the one shown. |
| **SMS** *(1.3)* | Show the latest / write a new one in the desktop app, or the SMS status with mute (held). | Push = the same. |
| **Computed** *(1.3)* | A value ZIGMon computes over the house - total power, lights on, the coldest room... - shown as a Reading; picked with a What / How / Where builder or one of the Popular ones. | Strip: as a Reading's. |
| **TV Power** *(1.3.2)* | A TV's power - a Samsung's or an LG's (Wake-on-LAN on, the power key off), an Apple TV's (wake / sleep, 1.3.3); On, Standby (an Apple TV: Asleep) or Off and the app in front on the key. Needs a ZIGMon with TVs and the `tv` permission. | Push: power. |
| **TV Key** *(1.3.2)* | One key of the TV's remote, picked from a searchable list with names and icons - **the keys that TV has** (1.3.3: an Apple TV's Select, Menu, the app switcher, Play / Pause, skip 10 s; an LG's Inputs, Recent); the volume, the channel and the arrows repeat while held. | Push: the key. |
| **TV App** *(1.3.2)* | Starts one of the TV's apps (its favourites first; an Apple TV's by bundle id); lit while the app is on screen. | Push: start it. |
| **Security alerts** | The open security alerts (the IDS on the server in front and the ESP32 gateways' Wi-Fi sniffers, last 24 h), coloured by the most serious: green none, blue low, orange medium, red high. Press = open that alert in ZIGMon; hold 1.5 s = mute the alert notifications for 1 h (again = unmute). | Push = the same, touch = open. |
| **Power & cost** | The house's power now with the last hour's graph; press = today's kWh and its cost, press again = back. | Push / touch = now / today. |
| **Gateway health** | Green / orange / red over the ESP32 gateways and their radios, **2/3** fine; press = each problem gateway by name and reason for ~5 s. | Push / touch = which one. |
| **Zigbee & radio** | Jammed / Noisy / Open / New / Quiet from the gateways' EFR32 radios, a noise meter and the channel; press = the quietest channel. | Push / touch = which channel. |
| **TV Remote** *(1.3.2)* | On keys, a place of a d-pad (five keys in a cross make one; the places the TV has); on a dial the TV's remote. | Turn: volume · push: mute / OK (Select) / Home / Play / Play-Pause (1.3.3; an Apple TV, which has no mute: Play / Pause unless chosen) · touch: power. |

**1.3.3 - Apple TV and LG.** ZIGMon 5.61 adds Apple TVs (tvOS 15+, paired with a PIN) and LG
TVs (webOS) beside the Samsungs. The four TV actions take each TV's own keys from ZIGMon (the
catalogue item's `tv.brand` and `tv.keys`): the key list, the pad's places and the dial's pushes
show only what the TV has, named its way (an Apple TV's OK is *Select*, Back is *Menu*). Every
look, colour and size option is kept. An older ZIGMon (no brand, no keys) is a Samsung, as before.

Turning a dial moves the value on the strip at once; the clicks are gathered and sent to
ZIGMon as one change (ZIGMon keeps it within the item's range and step).

### Heating by room (1.1)

**Thermostat** also takes a room of the Heating tab (*Heating in …*), as the dashboard shows it:
the **target**, the **measured** temperature from the room's own thermometer (the one set for
the room in ZIGMon), and the **mode** in the dashboard's words - Comfort, Eco, Night, Max, Off,
Plan, By hand, and **By hand until 14:30** while a hand-set temperature holds. A press can set
one mode outright or go round all of them (Plan and By hand included); turning the dial sets
the room by hand exactly as the dashboard's *Set … by hand* slider (the same road in ZIGMon,
under the *climate* permission and its hold). **Show details (3 s)** makes a press show the
mode, target, measured temperature and thermometer on the key for three seconds instead.

Since 1.2, going round with **Next mode** steps the key at once and sends ZIGMon only the mode
you stop on, 1.2 s after the last press. Before, every mode on the way was set, so going round
to Max passed through Off and shut the room's valves on the way. A key that needs a hold to
confirm still sends each confirmed press.

Since 1.3, **Go round only these** lets Next mode (and Next preset, and the heating-everywhere key)
go round a chosen few - say Comfort, Max and Off - in their usual order; with none ticked it goes
round all of them as before. The dial of the heating-everywhere key steps through the same few.

### Heating looks (1.4.3, ZIGMon 5.72)

A **Reading** or **Thermostat** key of a heated room (*Heating in …*, *Temperature in …*) or of a
radiator head can be drawn in one of twenty **heating looks** - the room's name readable at the
top, the mode on now (Plan's step: *eco*, *comfort*, *night*; *max*, *by hand*...) in its colour,
how far its valves are open in % and its temperature over the key's span drawn behind. Pick
one under **Look → Heating look**; each is drawn there with your room as it is now. The twenty:
Classic plus, Valve pill, Side bar, Valve ring, Header & footer, Big valve, Tinted, Columns, Arc
around, Radiator, Colour header, Minimal, Glass card, Half dial, Wanted line, Glyph tile, Flame
size, Edge frame, Two halves, Neon. Off by default (the key keeps its look); on a dial the strip
keeps its own. The valve is the mean of the room's heads that say how far they are open and are
online (ZIGMon 5.72 and later sends it; before, the looks say "—").

Since 1.4.4 a heating look takes everything else the key is set to, as every other look does:
**Sizes** (the mode is sized as the key's *Value*, the room's name as *Name*, the valve as the
second value - *Detail* - and the small words beside it as *Unit*; the icon, graph, gauge, level
bar and badges by their element rows), the **Show** switches (name, the state or mode, the second
value, icon, graph, the target as the dashed line in *Wanted line*), the **On / Off colours**,
**Icon**, and how a long name is laid (**cut**, **fit** or **wrap**). A locked key, one that needs a
hold, a low battery or a head taken by hand show their badges in a small chip at the top right,
and the name keeps clear of it. A Thermostat key keeps the look's graph unless it is turned off.

### Graphs (1.1)

**Reading** and **Thermostat** draw a graph of **ZIGMon's own history** (what its History tab
draws), sent ready and thinned to about 48 points for the span you choose - **1 h, 6 h, 24 h or
7 d** - so it is there at once. The plugin appends the live values and asks again every few
minutes and when the span changes. Optional: min / max labels, and a thermostat's target as a
dashed line. ZIGMon 5.59.0 sends no history; then the graph grows from what the plugin sees.

### Looks (1.1)

Every action's settings have a **Look** section with live thumbnails of the item as it is now:
**Classic** (1.0's key - keys set up before 1.1 look exactly as they did), **Minimal**,
**Big value**, **Solid fill**, **Neon**, **Ring gauge**, **Two-tone**, **Glass**, **Bold label**,
**Status dot**, **Light** and **High contrast** - and ten clear ones that say one thing big
with at most one small line: **Huge**, **Pill**, **Orb**, **Tile**, **Gauge**, **Bars**,
**Wave**, **Aurora**, **Outline** and **Mono** - and twenty more as clear, each with its own
shape: **Diagonal** (a coloured corner), **Hex** (a hexagon plate), **Stripe** (a side stripe
that fills), **Switch** (a toggle switch), **LCD** (a retro screen), **Dial** (a knob in a ring
of ticks), **Ticket** (a coloured stub), **Bubble** (a speech bubble), **Frame** (corner
brackets), **Shadow** (a card with a coloured shadow), **Line** (the value on one line),
**Tube** (a thermometer tube), **Stamp** (a giant faint icon), **Pastel** (soft colour, dark
type), **Carbon** (carbon weave and a light strip), **Grid** (a grid of lamps), **Tab** (a
folder with the name on its tab), **Rise** (a rising sun), **Spot** (a spotlight) and
**Button** (a real key, pressed when on) - and eighteen name-first ones, which put the name
first, big and whole (on two lines and smaller rather than cut, as the name's fit says), with the
status right with it - On / Off, the temperature with its unit, the watts, the brightness, the
position, the mode, the countdown or the count - so both read at once even on an XL's small keys:
**Name bar** (the name on a coloured band, the status under it), **Caption** (the name centred,
the status in a pill), **LED** (the name, a lit lamp and the status), **Two rows** (the name and
the status split by a hairline), **Plate** (an engraved nameplate with a status window),
**Ticker** (the name over a status strip), **Card** (the name over an icon tile and the status),
**Halves** (the name on top, the status on a coloured half), **Stacked** (the name, the status, a
tiny icon), **Corner** (the name big, the status in a corner badge), **Lined** (the name
underlined in the accent when on), **Terminal** (a console: the name, then `> status`),
**Marquee** (the name in a ring of bulbs), **Widget** (a phone widget, the name at its foot),
**Sign** (a road sign with the name on it), **Note** (an index card, the status highlighted),
**Pass** (a lanyard pass, the name big) and **Glow** (the name itself glows when on) - 60 looks in
all, with an On / Off pair above them. Then the
**colours**, in two tabs: the **On colour** (Auto by kind) and the **Off colour** (Auto keeps the
look's own grey). Each is one of 24 named colours (the first ten as in 1.1, plus indigo, sky,
cyan, mint, lime, gold, peach, coral, rose, magenta, lavender, brown, slate and white) or a colour
of your own: the *Custom* swatch opens a picker - a saturation / brightness square, a hue bar and a
`#RRGGBB` field checked as you type - and the key, the On / Off pair and the thumbnails follow as
you drag. An off key is drawn in the Off colour where its look would be grey (border, icon, state,
tile - as fits each look, Classic and the touch strip too); items that are never on or off (a
reading, a scene, a status) take the On colour as their colour and the Off colour while idle. The
settings keep a colour's name or exactly `#RRGGBB`; anything else is dropped, and no colour ever
comes from ZIGMon. Then a **label** for every action (40 characters),
how **long names** are laid out (shrink to fit, two lines breaking at hyphens, or one line cut as
in 1.0), and **what the key shows**, each on its own: icon, name, room, state / value, the second
value (W, brightness, target, movement, trend), mode / preset, graph (history, level bar, the
blind's window) and battery - with *Everything* and *Icon only* shortcuts. Every look honours
them; offline, the lock, the hand and the hold ring stay readable in all of them. On the
Stream Deck + the look, accent and choices reach the touch strip as far as its layout allows
(its paper, the ink of its words, the icon's tile; a hidden part is left empty).

### Icon (1.3.5)

The look and the icon are two choices. Under the looks, **Icon** says which glyph the key is
drawn with: **Automatic** (the default, and what every key set up before 1.3.5 keeps) is the
kind's own - a scene's clapperboard, a light's bulb, a socket's plug, a lock's padlock - and
*Change…* opens a grid of all the plugin's icons by group (Lights, Power, Scenes & rooms,
Security, Climate, Media, Other: bulb, table lamp, ceiling light, LED strip, plug, socket strip,
scene, home, night, star, lock, door, garage, blinds, alarm, thermostat, fan, TV and more), with
a search, the one set marked, and the key drawn in its own look, lit and unlit, with the icon you
point at. The icon chosen is drawn by every look, Classic and the touch strip, for any kind of
key - a scene "Loznice-TV" may show a TV or a plug. An icon that has a lit form (a bulb glows, a
lamp shines, a window opens) uses it while the key is lit; any other keeps its shape and only its
colours tell the state. A scene's tick or cross right after a run stays as it was.

### A scene's total power (1.3.5)

A **Scene** key's settings have **Show in the middle**: *Scene name / state* (the default, as
before) or *Total power of its devices* - the watts the sockets and lights the scene switches
draw together, big in the middle as a socket's key shows them ("4.3 W", "1.23 kW"), with the
scene's name under them and its state in the corner. ZIGMon adds them up (`power_w` in the
scene's state) over the devices this deck may see; "—" when none of them reports power (or
ZIGMon is older than this). It follows the scene's state as it comes, with no polling of its own.

### A scene's state (1.3.6)

Under **The scene's state** a Scene key is drawn one of three ways: *Run / done* (the default, as
before: a tick after a run, a cross when it failed, a small tick while the scene is on), *On / off,
like a Control key* (lit with a full frame while the scene is on - one that only runs is lit for a
moment after each run - and "On" / "Off" big in the middle; with *Total power* the watts stay in
the middle and the frame tells the state), or *Hidden* (nothing of the state). A key whose
"Run / done" was switched off under *Shown on the key* before 1.3.6 is *Hidden*.

### Watts (1.3.6)

Every key that says watts - a socket's or light's Control key, a Reading of power, a Computed
value of power, a Scene key's total power, House power - says them the same way, chosen under
**Watts**: *Decimals* - Auto (one below 10 W, none from there: 4.2 W, 87 W, 262 W; never "0.0"),
None (4 W) or One (4.2 W, 87.4 W); *Unit* - W small and grey right after the number (the default;
in every look and wherever the key puts the number - beside On / off, or big with the state hidden), W the same size, or
hidden; *Kilowatts* - from 1000 W (1.23 kW, 12.3 kW; the default) or always W (1234 W). Each
choice is "As every key" until the key chooses its own; **Use for every key** makes this key's the
choice of every key. A key whose number would not fit shrinks it, as every value does.

### Switch-off countdown (1.3.6, ZIGMon 5.63)

With **Show switch-off countdowns on keys** switched on in ZIGMon (Settings - Stream Deck; off as
it comes), a light or socket that will switch itself off tells its keys when: a sensor rule's
"then wait" running (the light goes off 15 s after the hall is empty), an "on for N minutes"
timer, the socket's own auto-off. The key's frame then drains as a countdown - the part still to
go in the key's colour, swept away clockwise from the top centre - and a small tab at the top says
the time left ("0:12"). A light a rule will switch off once its sensor clears (somebody is still
there) has the whole frame with a small hourglass on the tab, and the rule's wait beside it. It
works on every look and on the Control, Reading, Computed, Light and Scene keys (a scene: the
earliest countdown among what it switched on); the Timer has its own ring. **Switch-off countdown**
in a key's settings has *Countdown frame* and *Time left*, each on or off for the key, or for every
key (**Use for every key**); the time's size is *Countdown time* under Sizes. The plugin counts down
by itself from the time ZIGMon gave - nothing is asked more often - and redraws the key once a
second only while a countdown runs.

*(after ZIGMon 5.63)* A light a motion sensor's rule switches off as the sensor clears by itself
("occupancy = 0 -> off") counts down too: ZIGMon knows the sensor's hold time - from the sensor
when it reports it (`keep_time` and the like), else learned from what it does - and sends when it
should clear after the last motion, plus the rule's own wait. The frame drains the same way and
the time says it is an estimate: **≈0:42**. New motion starts it full again. If the sensor is
late (somebody still moving), the key goes back to the hourglass. A held light whose rule has no
wait of its own shows the hourglass alone (no "0:00" that never moves). The dashboard's rule line
says what is known: "clears after 60 s, from the sensor" or "clears after ~58 s, learned".

### Long press: on for N minutes (1.3.6, ZIGMon 5.59.4)

A Control key on a socket or light may have **Long press: on for N minutes** (off as it comes;
5 min to 2 h, or any 1-720): held for ¾ s, it switches the socket on and ZIGMon switches it off
after the minutes - ZIGMon keeps the timer, so it runs on while this PC sleeps and over a restart
of ZIGMon. Held again while it runs, the timer stops and the socket stays on. A short press does
what it always did (an "off" ends the timer too). With the option on, the short press is sent when
the key is let go rather than when it goes down; a key that must be held to confirm has no long
press.

### Sizes (1.3)

The Look section's **Sizes** group sets the size of each kind of text and of each graphic element
on the key by itself, 50-200 % in steps of 5, under two headings:

- **Text**: the **value** (the big state or number), the **name** (or the label), the **room**, the
  **detail** (the W under a light, a thermostat's target, the trend, "1/3 as set"), the **mode** (a
  thermostat's mode or preset, a room's heating), the **unit** beside the value and the **badge**
  (an unread count).
- **Elements**: the **icon** (the item's glyph with the tile, disc or ring it sits on), the
  **badges** (lock, offline, low battery, the hold hand, taken over by hand, the unread pill), the
  **graph** (a sparkline's or the columns' height), the **gauge / ring** (the stroke of a ring, an
  arc or a dial's ticks; the width of a tube or the size of a blind's window) and the **level bar**
  (the thin bars and lines that fill with a level). Only the elements the key's look actually
  draws are listed: a Classic light has no graph row, a Ring gauge has a gauge row.

Each row has a slider, - / + and *Reset*; *Reset all* clears every one of them, and the key beside
them redraws as you drag. Unset, everything is 100 % and every key draws exactly as before. Bigger
text still has to fit: it shrinks back or is cut with "…" where its place on the key is too small.
A bigger element takes room from what is beside it - the words next to an icon move over or get
smaller, the value over taller bars rises - and where there is no more room it grows only as far
as it fits: nothing leaves the key and no element runs into the words, in any look. On the
Stream Deck + the strip follows (the texts, the icon in its square, the graph, the arc), as far as
each place there allows.

**Use for every <action> key** stores all the sizes - text and elements - as the default of that
action type (in the plugin's global settings; the text sizes kept by earlier 1.3 builds are read
too): every key of the type without sizes of its own then draws with them - on every page and
profile - and *Clear the default* removes it. A key's own size wins over the default; 100 % is
never stored, so a key follows the default for a size it has not changed.

### Hold to confirm

When the administrator ticks **Hold to confirm** for a function (system actions always have
it), a short press does nothing but say **Hold to confirm**. Keep the key (or the dial) pressed:
a ring fills, and after 1.5 s the action runs - you can let go once it says *Confirmed*.

Since 1.1 any key or dial that does something can ask for it too: the **Hold to confirm
(1.5 s)** switch (the hand) in its settings. A key press, a dial push and a touch then need the
same hold with the same ring; turning a dial stays free. Where ZIGMon requires the hold the
switch shows on and locked (*ZIGMon requires it for this item*). The hand is on the key
whenever a hold applies.

### By hand (1.2, ZIGMon 5.59.3)

A **Control** key on a socket, a light or a relay has a **By hand** switch, as ZIGMon's own
buttons do. Switched on from this key, the thing is taken over: rules and schedules leave it
alone. Switched off from it, they take over again. A small figure on the key shows it is taken
over, whether by this key, another key or a button. An older ZIGMon ignores the switch.

### Lights: white and colour (1.3.3, ZIGMon 5.61)

The **Light** action does more than on/off and brightness, for every light alike - a Zigbee bulb,
or a lamp of an ESP32 gateway's Light remotes module:

- **A press of the key** (as chosen in its settings): on / off, turn on, turn off, **brighter**,
  **dimmer**, **full**, **warmer**, **cooler**, **night light**, **white**, or one **brightness**,
  one **white** (2700-6500 K) or one **colour**. Only what the light has is offered.
- **On a Stream Deck +**: turning the dial changes the brightness, the **colour temperature** (right
  is cooler) or the **colour** (its hue), as chosen; a push switches it on or off, goes to the next of
  brightness → white → colour, gives the night light or full brightness, as chosen; a touch of the
  strip switches it. The strip shows the value and its scale: a level bar for the brightness, the
  warm-to-cold whites or the colour wheel for the others, each within the light's own range.
- A lamp that does not report (a Light remotes lamp: ZIGMon only knows what it sent and what the
  lamp's own remote was heard to send) shows its level as **~47%**, where the look shows the level.
  Brighter and dimmer move that assumed value.

A Zigbee bulb's colour needs ZIGMon 5.61 (it offers the hue); an older ZIGMon simply offers none.
Brightness, white and colour steps are counted as a light's own `set`, under **dim lights and set
their colour** for a Zigbee bulb's brightness and colour, and under **switch** for the light itself.

### The ten new actions (1.3, ZIGMon 5.59.4)

Ten more actions show what ZIGMon 5.59.4 sums up for the whole house, and act on it. Each works
on keys and on the Stream Deck + dials (with a touch strip of its own), has its own Classic drawing
and every one of the 60 looks, the On / Off colours, the label, long names and the choice of what
the key shows - exactly like the actions above. Their settings show a **Now** card with what the
key has no room for (every window open, the whole latest alert, a room's items...).

They need **ZIGMon 5.59.4 or newer**: only a ZIGMon that offers them is asked for them, and with an
older one the keys say **Needs ZIGMon 5.59.4 or newer** and do nothing. The house's own summaries
need no picking: put the action on a key and it shows them (if ZIGMon lets this deck see them).

#### House power (1.3, ZIGMon 5.59.4)

The house's power now, big (**452 W**, **1.84 kW**), today's **kWh** under it and a graph over
**1 h, 6 h, 24 h or 7 d** (ZIGMon's own: the minute peaks for 1 h, hourly averages of the metered
sockets for the longer ones). Lit while anything draws power. A press refreshes it. On a dial,
**turn = the span**; the strip shows the figure over the graph. The **Now** card splits it into
sockets and lights.

#### Network security (1.3, ZIGMon 5.59.4)

The alerts standing (**2 alerts**, a dot for each) and the addresses kept out (**14 blocked ·
37 in 24 h**); the shield turns **red** on an alert, and says **Quiet** in green when there is
none. The **Now** card shows the **latest alert's text** (addresses and numbers hidden by ZIGMon)
and when it came. A press **held 1.5 s acknowledges the latest alert** - the dashboard's *seen*;
older ones stay. That needs the **System** permission for this deck (for everything, or for
*Network security* by name) and is **always held**; without it the key still shows everything
and says *needs System in ZIGMon* when pressed. With nothing standing it says *All clear*.

#### Heating everywhere (1.3, ZIGMon 5.59.4)

How many heated rooms are calling for heat (**1/4**, with a segment per room), their **common
mode** - or **Mixed** - and the lowest and highest room temperature (**18.5–21.0°**). A press:
**Next mode** for every room (shown at once and sent 1.2 s after the last press, as a
thermostat's Next mode; from Mixed it starts at Plan) or **one mode for all** (Plan, Comfort, Eco,
Night, Max, Off or By hand). On a dial, turning steps the mode the same way. Under the *climate*
permission and its hold.

#### Away / Home (1.3, ZIGMon 5.59.4)

**Away** or **Home** (the heating's away switch; *by the dates* when the away dates are in force),
with the **lights on** and the **rooms heating**. A press switches it. In the settings you can also
tick **switches and lights to turn off when going Away**: they are sent after the away switch,
each as its own command under its own permission - one this deck may not switch is skipped (the
key says how many were), and one that needs a hold makes the Away key need one when going away.
Coming home turns nothing back on.

#### Windows & doors (1.3, ZIGMon 5.59.4)

How many are **open** and which - the first one or two on the key, all of them in the **Now**
card - or **Closed** in green. A segment per contact sensor. **Red, with a flame on the tile,
when an open one is in a room that is heating** (the heat is going out of the window). A press
refreshes.

#### Batteries (1.3, ZIGMon 5.59.4)

How many batteries are **low** (below 20 %), and the lowest one by name with its per cent and a
battery drawn at its level - amber, red when one is below 10 %; **All OK** in green otherwise.

#### Zigbee network (1.3, ZIGMon 5.59.4)

The Zigbee devices **online**, or how many are **offline** (amber), with the one that **dropped
off** last and when, and a bar of online against offline.

#### Timer (1.3, ZIGMon 5.59.4)

On a switch (a socket, a light, a relay): a press turns it **on for 5, 10, 15, 30, 60 or 120
minutes** - or any number from 1 to 720 you type - and ZIGMon turns it **off** after them (even if
this computer sleeps; it is ZIGMon's own timer, kept over a restart). While it runs the key shows a
**live countdown** in a ring that drains; **a press again turns it off**, which cancels the timer.
On a dial, **turn = the minutes** (5, 10, 15, 20... up to 12 h), **push = start** (or cancel).
By hand and hold work as on Control. **Control** keys on a switch get a **Timer** press as well,
with the same minutes, and show the countdown by the state.

#### Room (1.3, ZIGMon 5.59.4)

A room at a glance: its **temperature** big, the **humidity**, how many of its switches are on
(**1/3**), and its **heating** mode and target (*Comfort → 21°*, in orange while it calls for heat).
A key press refreshes. On a Stream Deck + dial, **turn = scroll through the room's items** (the ones
ZIGMon lets this deck see, in ZIGMon's order); the strip shows the one chosen with its state and a
row of dots, and **a push switches it or runs it** with that item's own rules - its own permission,
its own hold.

#### SMS (1.3, ZIGMon 5.59.4)

One action, three modes (the chips **Latest**, **Write** and **Status**):

- **Show latest** - texts received today, who sent the latest (a contact's name or `…123`) and
  when, with an **unread** badge. A press shows the latest SMS, with Reply, in the **ZIGMon
  desktop app linked to this Stream Deck**.
- **Write new** - a press opens a new message in that desktop app, addressed to the numbers and
  contact groups you add in the settings (`+420 777 123 456` or `group:Family`, at most 20), or to
  nobody. The deck has no list of contacts: ZIGMon finds the numbers of a group itself.
- **Status** - the latest SMS's sender (masked) and today's count, *modem offline* in red when the
  gateway is down, and **Muted until 15:47** while the alerts are hushed. A press **held 1.5 s
  mutes all alerts** for 15 min - 4 h (your choice) and, while muted, unmutes. Under **System**,
  always held.

*Show latest* and *Write new* need the **sms** permission, and ZIGMon hands them to a desktop app
linked to this Stream Deck installation (ZIGMon → Settings → Messages → Stream Deck). When none is
running the key says **No desktop app running** - *link one in ZIGMon*.

### The house's own health: Security alerts, Power & cost, Gateway health

Three keys that need a ZIGMon whose hello says `house-status` (an older one: *Needs ZIGMon - a
newer version*), each under a Stream Deck permission of its own in ZIGMon (Settings → Messages →
Stream Deck → Permissions), **off until the administrator grants it** - except the alert count,
which follows *ZIGMon's health* like the other status keys.

#### Security alerts

The **open security alerts**: what the intrusion detection on the server in front (Suricata, with
the Snort rules) counted in the last 24 hours, and the alerts of the ESP32 gateways' **Wi-Fi
sniffers** (an evil twin of your network, a weaker twin, a deauthentication flood...). ZIGMon keeps
no acknowledgement of these, so *open* means *raised in the last 24 hours*. The key is coloured by
the most serious: **green** none (*Quiet*), **blue** low, **orange** medium, **red** high - an evil
twin, a weak twin or a deauthentication / disassociation flood is always high, and turns the key red
the moment the gateway reports it (ZIGMon pushes it to the deck at once). Three bars beside the
shield show the severity, the line under the count where they came from (*1 Wi-Fi · 2 IDS*).

- **A quick press** opens the newest of the most serious alerts in ZIGMon, in the browser
  (`#alerts/<id>`: the dashboard opens the list of open alerts, that one scrolled to and marked;
  Suricata's: *Public API → Blocked addresses*). Only the dashboard's own address with such a
  link is ever opened.
- **A long press** (1.5 s; a ring fills once the key is clearly held) **mutes the alert
  notifications for an hour** - the texts, the push and Telegram messages; every alert is still
  recorded. A struck bell on the tile and *Muted · 52 min* show it; a long press while muted
  unmutes. It needs the **Hush the alerts** permission (`alerts_mute`) for this deck; without it
  the key says **Not allowed** for a moment and sends nothing.

#### Power & cost

The house's power now (the metered sockets and lights ZIGMon adds up) with the **last hour's
graph**, a point a minute. **A press** shows **today**: the kWh since midnight from the plugs' energy
counters and **what it cost** at the price per kWh and currency set in ZIGMon (Settings → Energy & charts) -
*no price set* when there is none. A press again goes back. Needs the **Power & cost** permission
(`energy`).

#### Gateway health

**Green, orange or red** over the ESP32 gateways and their radios, with how many are fine (**2/3**):

- **red** - a gateway offline, its certificate not the one paired, its EFR32 radio not answering
  or stuck in its bootloader;
- **orange** - not reached yet, stale (no answer for 5 minutes), dropped off 3 times in an hour, a
  firmware or radio update that failed or was rolled back, a radio update going on or waiting, low
  memory, weak Wi-Fi (below -80 dBm);
- **green** - none of these. A gateway switched off in ZIGMon is not counted.

**A press** shows each problem gateway on the key in turn - its **name** big, the **reason** under it,
*1 of 2* - for about 5 seconds, then the count again (a press meanwhile goes back at once); with
all fine it says *All fine*. Only names, never an address. Needs the **Gateway health**
permission (`gateways`).

#### Zigbee & radio (1.5.0, ZIGMon 5.76)

What the ESP32 gateways' **EFR32 radios** hear, from their *Zigbee monitor* and *Interference
guard* submodules (switch them on in the gateway, under ZIGMon radio). The worst of them, big:

- **Jammed** (red) - strong noise over the whole band, what a jammer does;
- **Noisy** (orange) - interference on the Zigbee channel, with its noise and how far above its
  usual level it is (*-72 dBm · +21 dB*);
- **Open** (orange) - the Zigbee network is open for joining;
- **New** (orange) - a device the monitor does not know talks on the network;
- **Quiet** (green) - none of these, with how many Zigbee devices are heard.

Beside the icon a **noise meter** - five bars lit up to the channel's noise, the ones above its usual
level in the state's colour - and the **channel**. **A press** shows the quietest channel and how
many dB quieter it is, or that the one in use is the quietest; it changes nothing. Under the
**Gateway health** permission (`gateways`). Only words and numbers, never an address.

### Computed (1.3, ZIGMon 5.59.4)

A value **ZIGMon computes over the house**, shown exactly like a Reading: the big value with its
unit, the trend, the graph over 1 h / 6 h / 24 h / 7 d, your amber and red thresholds, the
decimals and your label, in every look and colour, with the same honest scales. For example the
total power of everything, the power of the lights only, how many lights are on, the average
temperature inside, the coldest room, the windows open, the devices offline, the low batteries or
today's energy.

Instead of a list of hundreds of items, the settings have a **builder**:

1. **What** - Power, Energy today, Energy total, Temperature, Rooms' temperature (one per room, inside:
   the coldest or warmest room), Humidity, Pressure, Light level, CO₂, Battery, Low battery (at or
   below ZIGMon's battery warning), Signal, On / off, Open or Online.
2. **How** - Sum, Average, Min, Max, Count, On, Off, % on or Spread (the highest minus the lowest),
   only those that make sense for it: there is no sum of temperatures.
3. **Where** - All, Inside or Outside; or one kind (lights, sockets, switches, dimmers,
   thermostats, sensors, blinds) and/or one room.

Only what ZIGMon really computes in your house can be picked; the rest is greyed out (no
"Pressure" without a barometer, no "coldest outside" with one thermometer outside). Each choice
moves the others to the nearest value there is, and the settings show its name and the value now.
**Popular** above it picks one in one click: total power, power of lights, power of sockets, lights
on, average inside, coldest room, windows open, devices offline, low batteries, energy today.
*Now* names the room or device at the extreme (the coldest room's name, the lowest battery's
device) and how many of the members had a value.

A press refreshes. The values need **ZIGMon 5.59.4** with computed values (its hello says `calc`);
an older one makes the key say **Needs ZIGMon 5.59.4 or newer**. The administrator grants them under
**view**: with *every thing*, all of them; with *only these*, each one by name (listed under
*Computed*). A granted value is always computed over all its members, even those this deck may not
see one by one.

### Open in ZIGMon app (1.3.6, ZIGMon Notifier 1.4.7, ZIGMon 5.63)

Network security, Windows & doors, Batteries, Zigbee network, House power, Heating everywhere, Away / Home,
ZIGMon status, Room and SMS keys, the house keys Security alerts, Power & cost and Gateway health (they open Network
security, House power and Zigbee network) - and TV Remote and TV Power - have **A press of the key**: *As it always did*
(the default: every key you have keeps doing what it did) or **Open in ZIGMon app**. Then a press opens the
key's window in ZIGMon Notifier, the desktop app on this computer - an overview of that topic (Away / Home opens
Heating; ZIGMon status, Room and SMS open the one chosen under "The window it opens"), or for a TV key that TV's
own remote - and pressed again while the window is in front, it closes it. A window behind others comes to the
front; one closed with its X opens again. While it is open the key has a small blue dot in its top-right corner.
Nothing is sent to ZIGMon by such a press (no hold, no acknowledgement - the window has its own buttons).

The plugin launches the app's URI `zigmon-notifier://toggle/<topic>` (or `.../tv?id=<tv id>`, only a well-formed
id) with `explorer.exe` - no browser, no console window. The app registers that URI for this Windows user only
while ZIGMon allows its key **Topic windows** (or **TV remote**), reads nothing of it but the fixed name and the
id, and opens nothing on its own: see `windows/README.md`, "Stream Deck windows". For the dot the plugin watches
one small file of the app, `%LOCALAPPDATA%\ZIGMon Notifier\deck-open.json`, only while such a key is shown.
Nothing is opened on the network for any of it. Without the app (or not on Windows) the key shows its alert.

### Light Dial (1.3.6)

A Stream Deck + dial over **one light, a room's lights or a scene's lights**:

- **turn** - the brightness (the step per click is 1, 2, 5, 10 or 20 %);
- **push and turn** - the colour temperature (warm to cold). Set the dial to *Colour temperature*
  and it is the other way round: a plain turn changes the colour temperature, push + turn the brightness;
- **push** or **touch** - on / off (a push that also turned something does not switch).

The strip moves at every click at once; ZIGMon is sent the value you stop at - after a short pause,
during a long turn at most about three times a second, one command at a time - never every click.
It shows the name, the brightness, and for a scene the power its sockets and lights draw together,
for a room how many of its lights are on. A light that cannot be dimmed says *Not dimmable*; a push
still switches it. A room's or a scene's lights are each done by **their own permission** in ZIGMon:
*Dim* for brightness and colour temperature, *Switch* for on and off; the lights this deck may not
touch are left alone. Rooms and scenes need an up-to-date ZIGMon (its hello says `group-dim`).

### Room pages (1.3.6)

The Stream Deck SDK does not let a plugin make pages or move keys; the only page it may switch to is a
profile bundled with it, drawn beforehand in the Stream Deck app for one model of deck. So a room page
is a page of **Room Page** keys that you lay out once, and the plugin fills them:

1. Make a new page (or profile) for the deck in Stream Deck.
2. Fill it with **Room Page** keys - drag one, then copy it and paste it onto the others.
3. In the key settings give a few of them a role: **Room title** (the room's name, temperature and
   lights on; a press goes to the next page), **Previous room**, **Next room**, **Previous page**,
   **Next page**. Leave the rest as **Slot**.
4. Optionally pick the room the page starts on (else the first one).

The slots are filled row by row, left to right, with the room's devices - one key per light, socket,
relay, lock, blind or thermostat, and for a device that only reports, its best reading (temperature
before humidity before the rest). A slot is that device's own key: a press switches it, a socket says
its watts, the glyph follows its kind, a lock asks for two presses to unlock. More devices than slots:
the title shows page dots, and a press on it (or *Next page*) shows the next ones. It works on any
deck - an XL's 32 keys, a Stream Deck's 15, a Mini's 6, a +'s 8. Rooms and what is in them are
ZIGMon's **Rooms & heating**; a deck sees only what *See the house* allows. Going room to room asks
ZIGMon nothing new: everything is in the catalogue already, and the new keys' states come down the
one long poll every key shares.

### Locks: state, battery and two presses to unlock (1.3.6)

A Control key on a gateway's lock (a Yeelock) says **Locked**, **Unlocked**, **Jammed** (in red,
when the lock says so) or **Unknown**, and its battery at the top right (red at 20 % or less).
**Unlock** and **Open** take **two presses within 1.5 s**: the first shows *Press again to unlock*
for the window, the second unlocks. ZIGMon checks it too - it unlocks only on the second press of
the same deck within 2.5 s - and an older ZIGMon is sent nothing until the second press. **Lock**
is one press. Unlocking needs the permission **Unlock locks** in ZIGMon (Settings → Messages →
Stream Deck), on top of *Locks*, which then only locks; it is off until an administrator grants it (an installation that had *Locks* before 1.3.6 was granted it once, automatically, so its keys keep unlocking),
lock by lock or every lock. Every unlock is written into the events with the deck's name.

### What the keys tell you

| Key says | Meaning |
|---|---|
| **Connect** | Not paired yet - open the key's settings. |
| the code, big | Pairing: approve it in ZIGMon. |
| **Approve deck** | This Stream Deck is not approved in ZIGMon yet. |
| **Switched off** | Stream Deck control is switched off in ZIGMon. |
| **ZIGMon offline** | No answer; the plugin tries again (1 s, 2 s, ... up to a minute). |
| **Certificate** | The server's certificate needs a decision - see above. |
| **Disconnected** | The installation was revoked in ZIGMon - pair again. |
| a lock | The item is visible but not allowed for this deck. |
| a hand | Hold to confirm. |
| **Needs ZIGMon 5.59.4 or newer** | One of the 1.3 actions on an older ZIGMon. |
| **No desktop app running** | An SMS key: no ZIGMon desktop app linked to this Stream Deck is running. |
| a number in a pill | Unread SMS. |
| a small blue dot, top right | (1.3.6) Its window is open in ZIGMon Notifier; a press closes it. |

## Security

- **Nothing without ZIGMon's say-so**: ZIGMon checks every command - switched on, the key,
  the installation, the deck approved, the item allowed for its capability, the hold, the value.
  The plugin only draws what ZIGMon reports and asks; it never decides on its own.
- **The key** (`zsd_...`) is given once on approval and stored only encrypted with Windows
  **DPAPI** for the current user (through PowerShell's ProtectedData; the key is passed on
  stdin, never on a command line). ZIGMon itself keeps only its SHA-256. It is sent only in a
  header, never in an address, and never written to a log - the plugin logs at "info", never
  "trace".
- **https only** (http only to `localhost`), **no redirects** followed, answers size-capped
  and checked field by field; everything shown on a key is escaped.
- **Certificates**: what Windows trusts (and the name must match), or exactly the one you
  pinned.
- **Revoking** in ZIGMon stops this computer at its next request; **Disconnect** in the
  settings forgets the key here.

* **The token rotated by itself (1.4, ZIGMon 5.67).** When ZIGMon's administrator sets *Key rotation* (Settings →
  Messages → Stream Deck: never, 30, 90, 180 days or a year), the plugin makes itself a new token when its token is due
  - 30 random bytes on this computer, kept DPAPI-encrypted from the moment it is made - and gives it to ZIGMon in its
  own header (`X-Zigmon-Deck-Next`) beside the token in use; ZIGMon keeps only its hash. The plugin then saves it as
  its token and uses it; the first request with it makes it the token. Until then the old token goes on working, so a
  computer that was off for months carries on and changes it when it is back; a restart half-way loses nothing.
  Refused, the new one is dropped and the token in use carries on. The old token works 14 days more after the change.
  A ZIGMon that changes a permission tells a waiting plugin at once, as before.

## Updates

When ZIGMon has a newer plugin, every action's settings show **Update to x.y.z**. Clicking it
downloads the package from ZIGMon, checks that its manifest is **signed with ZIGMon's
release key** (Ed25519; the keys are built into the plugin) and that the file's size and
SHA-256 match the signed manifest, saves it as `%TEMP%\ZIGMon-x.y.z.streamDeckPlugin` and
opens it - Stream Deck then asks you to install it. Anything that does not check out is not
opened.

## Troubleshooting

- *There is no deck API at that address*: ZIGMon is older than 5.59, or the address is not
  the dashboard's.
- *Too many requests*: pairing is limited to 10 tries an hour per address and commands to
  10 a second; wait a moment.
- *The saved key could not be read*: the settings were copied from another Windows account
  or computer - pair again.
- The plugin's log: `%APPDATA%\Elgato\StreamDeck\Plugins\com.zigmon.streamdeck.sdPlugin\logs`.

## Building (developers)

`streamdeck/build.sh` on Linux (Node.js 20+, python3): installs the exact dependencies,
embeds the release keys from `deploy/release-keys/`, draws the layouts and icons, runs the
tests (unit, rendering, end to end against a fake ZIGMon, TLS pinning with real
certificates), bundles with rollup, smoke-tests the bundle with the real SDK against a fake
Stream Deck app, then `streamdeck validate` and `streamdeck pack`, and writes
`dist/com.zigmon.streamdeck.streamDeckPlugin` and `dist/plugin.json` (signed by
`tools/make-release.sh`). The package is rewritten with fixed timestamps, so the same sources
give the same bytes. `node out/scripts/shots.js <dir>` renders the keys, the touch strip and
every property inspector to PNG (needs Playwright).
