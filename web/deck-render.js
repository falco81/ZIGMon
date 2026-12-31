var ZigmonDeckRender = (function (exports) {
    'use strict';

    /**
     * (1.3) A colour the user typed or picked: exactly "#RRGGBB", kept uppercased. Shared by the
     * settings (which accept nothing else) and the property inspector's picker (which sends nothing
     * else). Only the user's own settings ever give one; nothing from the server becomes a colour.
     */
    const HEX_RE = /^#[0-9a-fA-F]{6}$/;
    /** "#RRGGBB" uppercased, or null for anything else. */
    function cleanHex(v) {
        return typeof v === "string" && HEX_RE.test(v) ? v.toUpperCase() : null;
    }

    /** ZIGMon's dashboard palette (web/index.php :root), so the deck looks like part of ZIGMon. */
    const P = {
        bg: "#0D1117",
        panel: "#161B22",
        panel2: "#1C222B",
        line: "#262C37",
        text: "#E6E9EF",
        dim: "#8B94A3",
        muted: "#5B6472",
        ok: "#3FB950",
        warn: "#D29922",
        crit: "#F85149",
        info: "#58A6FF",
        purple: "#A371F7",
        orange: "#F0883E",
        water: "#39C5CF",
        pink: "#DB61A2",
    };
    /** The font the keys are drawn in: Segoe UI is on every Windows the plugin runs on. */
    const FONT = "Segoe UI, Inter, Arial, sans-serif";
    /** (1.1) The few colours the looks use beyond the dashboard's: the blinds' sky, a warm yellow,
     * the Light look's paper and ink, the High contrast look's black and white. */
    const X = {
        sky1: "#1F3A5F",
        sky2: "#2D4F6E",
        yellow: "#F2CC60",
        silver: "#C9D1D9",
        white: "#FFFFFF",
        black: "#000000",
        night: "#05070B",
        paper: "#F6F8FA",
        paper2: "#EAEEF2",
        paperLine: "#D0D7DE",
        ink: "#1F2328",
        inkDim: "#59636E",
        inkMuted: "#8C959F",
        inkCrit: "#CF222E",
        inkWarn: "#9A6700",
        hcYellow: "#FFD33D",
        hcRed: "#FF5C5C",
        hcGrey: "#BDBDBD",
    };
    /** (1.3) The named colours added to 1.1's ten, chosen to read well on the dark keys. */
    const A = {
        indigo: "#7C8CF8",
        sky: "#7DD3FC",
        cyan: "#22D3EE",
        mint: "#6EE7B7",
        lime: "#A3E635",
        gold: "#E3B341",
        peach: "#FDBA74",
        coral: "#FF8A65",
        rose: "#FB7185",
        magenta: "#E879F9",
        lavender: "#C4B5FD",
        brown: "#B08968",
        slate: "#94A3B8",
    };
    /**
     * The accent colours a key may be given by name (besides Auto, the item's own, and since 1.3
     * a colour of the user's own, "#RRGGBB"). Settings keep the name, never the colour. The first
     * ten are 1.1's, unchanged, so keys set up then look the same.
     */
    const ACCENTS = {
        blue: { name: "Blue", colour: P.info },
        green: { name: "Green", colour: P.ok },
        amber: { name: "Amber", colour: P.warn },
        red: { name: "Red", colour: P.crit },
        purple: { name: "Purple", colour: P.purple },
        orange: { name: "Orange", colour: P.orange },
        teal: { name: "Teal", colour: P.water },
        pink: { name: "Pink", colour: P.pink },
        yellow: { name: "Yellow", colour: X.yellow },
        silver: { name: "Silver", colour: X.silver },
        indigo: { name: "Indigo", colour: A.indigo },
        sky: { name: "Sky", colour: A.sky },
        cyan: { name: "Cyan", colour: A.cyan },
        mint: { name: "Mint", colour: A.mint },
        lime: { name: "Lime", colour: A.lime },
        gold: { name: "Gold", colour: A.gold },
        peach: { name: "Peach", colour: A.peach },
        coral: { name: "Coral", colour: A.coral },
        rose: { name: "Rose", colour: A.rose },
        magenta: { name: "Magenta", colour: A.magenta },
        lavender: { name: "Lavender", colour: A.lavender },
        brown: { name: "Brown", colour: A.brown },
        slate: { name: "Slate", colour: A.slate },
        white: { name: "White", colour: X.white },
    };
    /** (1.3) The colour a key's setting names: one of ACCENTS by name, or the user's own "#RRGGBB" (uppercased); else none. */
    function colourOf(setting) {
        if (typeof setting !== "string")
            return undefined;
        if (Object.prototype.hasOwnProperty.call(ACCENTS, setting))
            return ACCENTS[setting].colour;
        return cleanHex(setting) ?? undefined;
    }
    /**
     * Every colour that may appear in what the plugin draws: our own tables, nothing from the server.
     * (1.3) Besides these, only a "#RRGGBB" the user put in a key's own settings (see colourOf).
     */
    new Set([...Object.values(P), ...Object.values(X), ...Object.values(A)].map((c) => c.toUpperCase()));

    /**
     * (1.3, ZIGMon 5.59.4) Computed values (PROTOCOL-CALC.md): the functions, metrics and scopes of
     * `calc:<fn>:<metric>:<scope>`, read strictly, and the inspector's builder - What, How and Where
     * mapped onto an item the catalogue really has, the impossible choices disabled, and the Popular
     * presets. Shared by the plugin and the property inspector (no Node, no SDK here).
     */
    const CALC_FNS = ["sum", "avg", "min", "max", "count", "on", "off", "pct_on", "spread"];
    const CALC_METRICS = [
        "power", "energy_today", "energy_total", "temperature", "room_temperature", "humidity", "pressure", "illuminance", "co2",
        "battery", "battery_low", "linkquality", "state", "open", "online",
    ];
    const CALC_KINDS = ["light", "socket", "switch", "dimmer", "thermostat", "sensor", "cover"];
    /** The yes/no metrics and the functions each of them has. */
    const ON_OFF = {
        state: ["on", "off", "pct_on", "count"],
        open: ["count", "on"],
        online: ["count", "on", "off"],
        // (the server side) devices with a battery, on = at or below ZIGMon's battery warning
        battery_low: ["on", "pct_on"],
    };
    /** The rooms' temperatures (one per room, inside only): their extremes, mean and spread, nothing else. */
    const ROOM_FNS = ["min", "max", "avg", "spread"];
    /** Whether a function makes sense of a metric at all: on / off / % on only of what is on or off, and that only so. */
    function fnFits(fn, metric) {
        const only = ON_OFF[metric] ?? (metric === "room_temperature" ? ROOM_FNS : undefined);
        if (only)
            return only.includes(fn);
        return fn !== "on" && fn !== "off" && fn !== "pct_on";
    }
    const ROOM_ID = "[A-Za-z0-9_.-]{1,60}";
    const SCOPE_RE = new RegExp(`^(?:(all|inside|outside)|kind=(${CALC_KINDS.join("|")})|room=(${ROOM_ID})(?:,kind=(${CALC_KINDS.join("|")}))?)$`);
    /** A scope as ZIGMon writes it, or null for anything else. */
    function parseScope(s) {
        if (typeof s !== "string" || s.length > 90)
            return null;
        const m = SCOPE_RE.exec(s);
        if (!m)
            return null;
        if (m[1])
            return { place: m[1], kind: null, room: null };
        if (m[2])
            return { place: "all", kind: m[2], room: null };
        return { place: "all", kind: m[4] ?? null, room: m[3] };
    }
    /** The scope back as ZIGMon writes it. */
    function scopeText(sc) {
        if (sc.room)
            return "room=" + sc.room + (sc.kind ? ",kind=" + sc.kind : "");
        if (sc.kind)
            return "kind=" + sc.kind;
        return sc.place;
    }
    /** An id `calc:<fn>:<metric>:<scope>`, read strictly; null for anything else. */
    function parseCalcId(id) {
        if (typeof id !== "string" || !id.startsWith("calc:") || id.length > 160)
            return null;
        const [, fn, metric, ...rest] = id.split(":");
        const scope = parseScope(rest.join(":"));
        if (!scope || !CALC_FNS.includes(fn ?? "") || !CALC_METRICS.includes(metric ?? ""))
            return null;
        if (!fnFits(fn, metric))
            return null;
        return { fn: fn, metric: metric, scope };
    }
    /**
     * The item's `calc` block, strictly: a function and a metric this plugin knows and that go
     * together, a scope as the contract has them, the same three as the item's id, a whole count of
     * members (at most 100 000) and a short unit. Anything else: null, and the item is not offered.
     */
    function parseCalc(v, id) {
        if (v === null || typeof v !== "object" || Array.isArray(v))
            return null;
        const o = v;
        const fn = o.fn, metric = o.metric, scope = o.scope;
        if (typeof fn !== "string" || typeof metric !== "string" || typeof scope !== "string")
            return null;
        const fromId = parseCalcId(id);
        const sc = parseScope(scope);
        if (!fromId || !sc || fromId.fn !== fn || fromId.metric !== metric || scopeText(fromId.scope) !== scopeText(sc))
            return null;
        const members = typeof o.members === "number" && Number.isSafeInteger(o.members) && o.members >= 0 ? Math.min(o.members, 100_000) : 0;
        const unit = typeof o.unit === "string" ? o.unit.replace(/[\u0000-\u001f\u007f-\u009f​-‏‪-‮⁠-⁩﻿]/g, "").trim().slice(0, 8) : "";
        return { fn: fromId.fn, metric: fromId.metric, scope: scopeText(sc), members, unit };
    }
    // ------------------------------------------------------------------ words and looks
    const METRIC_WORDS = {
        power: { word: "Power", icon: "bolt", accent: P.warn },
        energy_today: { word: "Energy today", icon: "sun", accent: P.warn },
        energy_total: { word: "Energy total", icon: "energy", accent: P.orange },
        temperature: { word: "Temperature", icon: "thermo", accent: P.orange },
        room_temperature: { word: "Rooms' temperature", icon: "sofa", accent: P.orange },
        humidity: { word: "Humidity", icon: "drop", accent: P.water },
        pressure: { word: "Pressure", icon: "gauge", accent: P.info },
        illuminance: { word: "Light level", icon: "sun", accent: P.warn },
        co2: { word: "CO₂", icon: "leaf", accent: P.ok },
        battery: { word: "Battery", icon: "battery", accent: P.purple },
        battery_low: { word: "Low battery", icon: "batteryLow", accent: P.purple },
        linkquality: { word: "Signal", icon: "wifi", accent: P.info },
        state: { word: "On / off", icon: "power", accent: P.ok },
        open: { word: "Open", icon: "windowOpen", accent: P.water },
        online: { word: "Online", icon: "mesh", accent: P.info },
    };
    const FN_WORDS = {
        sum: { word: "Sum", icon: "sigma" },
        avg: { word: "Average", icon: "trendFlat" },
        min: { word: "Min", icon: "down" },
        max: { word: "Max", icon: "up" },
        count: { word: "Count", icon: "grid" },
        on: { word: "On", icon: "power" },
        off: { word: "Off", icon: "power" },
        pct_on: { word: "% on", icon: "dial" },
        spread: { word: "Spread", icon: "layers" },
    };
    /** A function's word for a metric: of a contact, On is Open; of a device, On is Online. */
    function fnWord(fn, metric) {
        if (metric === "open" && fn === "on")
            return "Open";
        if (metric === "online" && fn === "on")
            return "Online";
        if (metric === "online" && fn === "off")
            return "Offline";
        if (metric === "battery_low" && fn === "on")
            return "Low";
        if (metric === "battery_low" && fn === "pct_on")
            return "% low";
        return FN_WORDS[fn].word;
    }
    const KIND_WORDS = {
        light: { word: "Lights", icon: "bulbOn" },
        socket: { word: "Sockets", icon: "socket" },
        switch: { word: "Switches", icon: "switch" },
        dimmer: { word: "Dimmers", icon: "dimmer" },
        thermostat: { word: "Thermostats", icon: "thermostat" },
        sensor: { word: "Sensors", icon: "sensor" },
        cover: { word: "Blinds", icon: "blinds" },
    };
    /**
     * The key's icon and colour: the metric's, so a Computed key looks like the Reading of the same
     * thing. A count of things that are on or open is lit in the metric's colour too.
     */
    function calcLook(c) {
        if (!c)
            return { accent: P.info, icon: "sigma" };
        const m = METRIC_WORDS[c.metric];
        return { accent: m.accent, icon: c.metric === "state" && c.fn !== "count" ? "bulbOn" : m.icon };
    }
    /** What hello's features must say for a Computed key. */
    const CALC_NEEDS = ["extended", "calc"];
    /** "Lights · Obývák", "Inside", "The whole house": where a computed value is taken. */
    function scopeWords(sc, roomName) {
        const parts = [];
        if (sc.kind)
            parts.push(KIND_WORDS[sc.kind].word);
        if (sc.room)
            parts.push(roomName || sc.room);
        if (parts.length)
            return parts.join(" · ");
        return sc.place === "inside" ? "Inside" : sc.place === "outside" ? "Outside" : "The whole house";
    }
    /** The inspector's "Now" of a Computed key: the value, what it is of, how many had one, and the extremes by name. */
    function calcFacts(it, st) {
        const c = it.calc;
        const p = parseCalcId(it.id);
        if (!c || !p)
            return [];
        const n = (k) => {
            const x = st.attrs[k];
            return typeof x === "number" && Number.isFinite(x) ? Math.round(x) : null;
        };
        const s = (k) => {
            const x = st.attrs[k];
            return typeof x === "string" ? x.slice(0, 60) : "";
        };
        const rows = [
            ["Now", st.online ? st.valueText || (st.value !== null ? String(st.value) : "—") : "no value yet"],
            ["Computes", fnWord(p.fn, p.metric) + " · " + METRIC_WORDS[p.metric].word],
            ["Over", scopeWords(p.scope, it.room)],
        ];
        const members = n("members") ?? c.members;
        const known = n("known");
        rows.push(["Members", known !== null && known !== members ? `${known} of ${members} with a value` : String(members)]);
        if (s("min_of"))
            rows.push(["Lowest", s("min_of")]);
        if (s("max_of"))
            rows.push(["Highest", s("max_of")]);
        return rows;
    }

    /**
     * (1.3, windows/PROTOCOL-SMS.md 3) ZIGMon's address book as the deck sees it - `sms_contacts`
     * (id, name, group, favourite; never a number) and `sms_groups` of the extended catalogue - parsed
     * strictly, and the few pure pieces of the SMS key's recipient picker (what a chosen entry is
     * called, the search, the typed number). Imports nothing: the plugin and the inspector share it.
     */
    /** A contact's id as ZIGMon makes it; anything else is not a contact. */
    const CONTACT_ID_RE = /^c_[0-9a-f]{6,12}$/;
    const GROUP_MOST = 40;
    /** A phone number as typed into the fallback: + at the start and digits (spaces, dots, dashes and brackets ignored), 3-20 digits. */
    function typedNumber(v) {
        if (typeof v !== "string")
            return null;
        const n = v.replace(/[\s().-]/g, "");
        return /^\+?[0-9]{3,20}$/.test(n) ? n : null;
    }

    /**
     * (1.3.2) The TVs of ZIGMon (1.3.3: a Samsung, an Apple TV or an LG): the four TV actions, the remote's keys as a person picks them
     * (their codes, friendly names and icons), the TV block of a catalogue item parsed strictly, and
     * what each key or pad place sends. Shared by the plugin and the property inspector (no Node, no
     * SDK here). ZIGMon talks to the TV; the plugin only ever names a key, an app or a power.
     */
    const TV_KINDS = ["tvpower", "tvkey", "tvapp", "tvremote"];
    function isTvKind(k) {
        return TV_KINDS.includes(k);
    }
    /** What hello's features must say for the TV actions: a ZIGMon with TVs (and the extended catalogue they come in). */
    const TV_NEEDS = ["extended", "tv"];
    /** The keys of a Samsung remote that the inspector offers, in its order. Any other KEY_* is still sent as it is. */
    const TV_KEYS = [
        { code: "KEY_POWER", name: "Power", short: "Power", icon: "power", group: "power" },
        { code: "KEY_VOLUP", name: "Volume up", short: "Vol +", icon: "volUp", group: "sound", repeat: true },
        { code: "KEY_VOLDOWN", name: "Volume down", short: "Vol −", icon: "volDown", group: "sound", repeat: true },
        { code: "KEY_MUTE", name: "Mute", short: "Mute", icon: "mute", group: "sound" },
        { code: "KEY_UP", name: "Up", short: "Up", icon: "up", group: "pad", repeat: true },
        { code: "KEY_DOWN", name: "Down", short: "Down", icon: "down", group: "pad", repeat: true },
        { code: "KEY_LEFT", name: "Left", short: "Left", icon: "left", group: "pad", repeat: true },
        { code: "KEY_RIGHT", name: "Right", short: "Right", icon: "right", group: "pad", repeat: true },
        { code: "KEY_ENTER", name: "OK / Enter", short: "OK", icon: "okKey", group: "pad" },
        { code: "KEY_RETURN", name: "Back", short: "Back", icon: "back", group: "nav" },
        { code: "KEY_HOME", name: "Home", short: "Home", icon: "home", group: "nav" },
        { code: "KEY_SOURCE", name: "Source / input", short: "Source", icon: "source", group: "nav" },
        { code: "KEY_MENU", name: "Menu", short: "Menu", icon: "menu", group: "nav" },
        { code: "KEY_EXIT", name: "Exit", short: "Exit", icon: "close", group: "nav" },
        { code: "KEY_INFO", name: "Info", short: "Info", icon: "info", group: "nav" },
        { code: "KEY_TOOLS", name: "Tools", short: "Tools", icon: "gear", group: "nav" },
        { code: "KEY_CHUP", name: "Channel up", short: "CH +", icon: "chUp", group: "channel", repeat: true },
        { code: "KEY_CHDOWN", name: "Channel down", short: "CH −", icon: "chDown", group: "channel", repeat: true },
        { code: "KEY_PRECH", name: "Previous channel", short: "Pre-CH", icon: "back", group: "channel" },
        { code: "KEY_CH_LIST", name: "Channel list", short: "List", icon: "menu", group: "channel" },
        { code: "KEY_GUIDE", name: "Guide", short: "Guide", icon: "calendar", group: "channel" },
        { code: "KEY_PLAY", name: "Play", short: "Play", icon: "play", group: "media" },
        { code: "KEY_PAUSE", name: "Pause", short: "Pause", icon: "pause", group: "media" },
        { code: "KEY_STOP", name: "Stop", short: "Stop", icon: "stopMedia", group: "media" },
        { code: "KEY_REWIND", name: "Rewind", short: "Rew", icon: "rewind", group: "media", repeat: true },
        { code: "KEY_FF", name: "Fast forward", short: "FF", icon: "forward", group: "media", repeat: true },
        { code: "KEY_REC", name: "Record", short: "Rec", icon: "rec", group: "media" },
        { code: "KEY_SUB_TITLE", name: "Subtitles", short: "Subs", icon: "message", group: "media" },
        { code: "KEY_RED", name: "Red", short: "Red", icon: "dotKey", group: "colour" },
        { code: "KEY_GREEN", name: "Green", short: "Green", icon: "dotKey", group: "colour" },
        { code: "KEY_YELLOW", name: "Yellow", short: "Yellow", icon: "dotKey", group: "colour" },
        { code: "KEY_CYAN", name: "Blue", short: "Blue", icon: "dotKey", group: "colour" },
        { code: "KEY_HDMI", name: "HDMI (next)", short: "HDMI", icon: "source", group: "input" },
        { code: "KEY_HDMI1", name: "HDMI 1", short: "HDMI 1", icon: "source", group: "input" },
        { code: "KEY_HDMI2", name: "HDMI 2", short: "HDMI 2", icon: "source", group: "input" },
        { code: "KEY_HDMI3", name: "HDMI 3", short: "HDMI 3", icon: "source", group: "input" },
        { code: "KEY_HDMI4", name: "HDMI 4", short: "HDMI 4", icon: "source", group: "input" },
        { code: "KEY_TV", name: "Live TV", short: "TV", icon: "tv", group: "input" },
        { code: "KEY_PICTURE_SIZE", name: "Picture size", short: "Size", icon: "grid", group: "picture" },
        { code: "KEY_SLEEP", name: "Sleep timer", short: "Sleep", icon: "moon", group: "picture" },
        // (1.3.3) an Apple TV's own, and an LG's: ZIGMon names them in the same KEY_ way
        { code: "KEY_PLAYPAUSE", name: "Play / Pause", short: "Play ‖", icon: "play", group: "media" },
        { code: "KEY_SKIP_BACK", name: "Skip back 10 s", short: "−10 s", icon: "rewind", group: "media" },
        { code: "KEY_SKIP_FWD", name: "Skip forward 10 s", short: "+10 s", icon: "forward", group: "media" },
        { code: "KEY_PREV", name: "Previous", short: "Prev", icon: "rewind", group: "media" },
        { code: "KEY_NEXT", name: "Next", short: "Next", icon: "forward", group: "media" },
        { code: "KEY_APP_SWITCHER", name: "App switcher", short: "Apps", icon: "grid", group: "nav" },
        { code: "KEY_SCREENSAVER", name: "Screensaver", short: "Saver", icon: "moon", group: "nav" },
        { code: "KEY_PAGEUP", name: "Page up", short: "Page ↑", icon: "up", group: "nav" },
        { code: "KEY_PAGEDOWN", name: "Page down", short: "Page ↓", icon: "down", group: "nav" },
        { code: "KEY_RECENT", name: "Recent apps", short: "Recent", icon: "apps", group: "nav" },
        { code: "KEY_AD", name: "Audio description", short: "AD", icon: "message", group: "media" },
        ...[1, 2, 3, 4, 5, 6, 7, 8, 9, 0].map((i) => ({ code: "KEY_" + i, name: "Number " + i, short: String(i), icon: "remote", group: "number" })),
    ];
    /** The colour keys' own colours (the palette's, so they pass the colour checks). */
    const KEY_COLOUR = { KEY_RED: "#F85149", KEY_GREEN: "#3FB950", KEY_YELLOW: "#D29922", KEY_CYAN: "#58A6FF" };
    const KEY_RE = /^KEY_[A-Z0-9_]{1,30}$/;
    const APP_RE = /^[A-Za-z0-9._-]{1,64}$/;
    function isKeyCode(v) {
        return typeof v === "string" && KEY_RE.test(v);
    }
    function isAppId(v) {
        return typeof v === "string" && APP_RE.test(v);
    }
    /** A key by its code: from the list, else a plain one named by its code. */
    function tvKeyOf(code) {
        const k = TV_KEYS.find((x) => x.code === code);
        if (k)
            return k;
        const c = isKeyCode(code) ? code : "KEY_ENTER";
        const word = c.slice(4).replace(/_/g, " ").toLowerCase();
        return { code: c, name: word.charAt(0).toUpperCase() + word.slice(1), short: word.slice(0, 8), icon: "remote", group: "nav" };
    }
    /** (1.3.3) The TV brands ZIGMon has, and what a brand calls a key its own way (an Apple TV's OK is Select). */
    const TV_BRANDS = ["samsung", "apple", "lg"];
    const BRAND_NAMES = {
        samsung: {},
        apple: {
            KEY_ENTER: ["Select", "Select"], KEY_MENU: ["Menu (Back)", "Menu"], KEY_RETURN: ["Back (Menu)", "Back"], KEY_HOME: ["Home (TV)", "Home"],
            KEY_POWER: ["Power (wake / sleep)", "Power"], KEY_TV: ["TV app (Home)", "TV"],
            KEY_REWIND: ["Rewind (back 10 s)", "Rew"], KEY_FF: ["Fast forward (on 10 s)", "FF"],
        },
        lg: { KEY_SOURCE: ["Inputs", "Inputs"], KEY_MENU: ["Settings menu", "Menu"], KEY_PICTURE_SIZE: ["Aspect ratio", "Aspect"] },
    };
    /** A key as a brand's TV calls it. */
    function brandKey(k, brand) {
        const w = brand ? BRAND_NAMES[brand][k.code] : undefined;
        return w ? { ...k, name: w[0], short: w[1] } : k;
    }
    /** A key by its code, as this TV calls it. */
    function tvKeyFor(code, tv) {
        return brandKey(tvKeyOf(code), tv?.brand);
    }
    /** (1.3.2) TV Remote on keys: the place of a d-pad (or a remote's key beside it) each key is. */
    const PAD_PLACES = ["up", "left", "ok", "right", "down", "back", "home", "volup", "voldown", "mute", "chup", "chdown", "power", "source"];
    const PAD_KEY = {
        up: "KEY_UP", down: "KEY_DOWN", left: "KEY_LEFT", right: "KEY_RIGHT", ok: "KEY_ENTER", back: "KEY_RETURN", home: "KEY_HOME",
        volup: "KEY_VOLUP", voldown: "KEY_VOLDOWN", mute: "KEY_MUTE", chup: "KEY_CHUP", chdown: "KEY_CHDOWN", power: "KEY_POWER", source: "KEY_SOURCE",
    };
    /** The places that are the pad itself (drawn as its ring, the place lit). */
    const PAD_RING = new Set(["up", "down", "left", "right", "ok"]);
    /** What a TV Remote dial's push does (1.3.3: play / pause too - an Apple TV's, which has no mute). */
    const DIAL_PUSH = ["mute", "ok", "home", "play", "playpause"];
    const DIAL_PUSH_KEY = {
        mute: "KEY_MUTE", ok: "KEY_ENTER", home: "KEY_HOME", play: "KEY_PLAY", playpause: "KEY_PLAYPAUSE",
    };
    /** (1.3.3) The key a dial's push sends: the one chosen, or - a TV without it (an Apple TV has no mute) - play / pause, else OK. */
    function dialPushKey(push, tv) {
        const want = DIAL_PUSH_KEY[(push ?? "mute")] ?? "KEY_MUTE";
        if (!tv?.keys)
            return want;
        if (tv.keys.includes(want) || (want === "KEY_PLAYPAUSE" && tv.brand !== "apple"))
            return want;
        return tv.keys.includes("KEY_PLAYPAUSE") ? "KEY_PLAYPAUSE" : "KEY_ENTER";
    }
    const TV_POWERS = ["toggle", "on", "off"];
    function clean(v, max) {
        if (typeof v !== "string")
            return "";
        let s = v.replace(/[\u0000-\u001f\u007f-\u009f​-‏‪-‮⁠-⁩﻿￹-￻]/g, " ").replace(/\s+/g, " ").trim();
        if ([...s].length > max)
            s = [...s].slice(0, Math.max(0, max - 1)).join("").trimEnd() + "…";
        return s;
    }
    /**
     * An item's `tv` block, strictly: at most 200 apps, each an id as ZIGMon makes them (letters,
     * digits, . _ -, 64 at most) with a name (cleaned, 40 at most) and whether it is a favourite;
     * repeats and anything else left out. None (an older ZIGMon, or not a TV): undefined.
     */
    function parseTv(v) {
        if (v === null || typeof v !== "object" || Array.isArray(v))
            return undefined;
        const raw = v.apps;
        const apps = [];
        const seen = new Set();
        if (Array.isArray(raw)) {
            for (const a of raw.slice(0, 400)) {
                if (apps.length >= 200)
                    break;
                if (a === null || typeof a !== "object" || Array.isArray(a))
                    continue;
                const o = a;
                if (!isAppId(o.id) || seen.has(o.id))
                    continue;
                seen.add(o.id);
                apps.push({ id: o.id, name: clean(o.name, 40) || o.id, fav: o.fav === true });
            }
        }
        const out = { apps };
        const o = v;
        if (typeof o.brand === "string" && TV_BRANDS.includes(o.brand))
            out.brand = o.brand;
        if (Array.isArray(o.keys)) {
            const keys = [];
            for (const k of o.keys.slice(0, 200))
                if (isKeyCode(k) && !keys.includes(k))
                    keys.push(k);
            out.keys = keys;
        }
        return out;
    }
    /** "On", "Standby", "Off" - the TV's power as the keys say it (an Apple TV is "Asleep", or "Away" when not reachable). */
    function powerWord(p, brand) {
        if (brand === "apple")
            return p === "on" ? "On" : p === "standby" ? "Asleep" : p === "off" ? "Away" : "—";
        return p === "on" ? "On" : p === "standby" ? "Standby" : p === "off" ? "Off" : "—";
    }

    /**
     * The deck API of ZIGMon (contract v1), parsed strictly: every answer is checked field by
     * field, text is cleaned and shortened, and anything unexpected becomes a ProtocolError.
     * Nothing the server sends is trusted to be well-formed; the renderers escape it again.
     */
    class ProtocolError extends Error {
        constructor(message) {
            super(message);
            this.name = "ProtocolError";
        }
    }
    const CAPS = ["view", "switch", "dim", "climate", "cover", "scenes", "automations", "messages", "system", "status",
        // (1.3, ZIGMon 5.59.4) the deck's SMS keys that ask the desktop app (windows/PROTOCOL-SMS.md section 3)
        "sms",
        // (1.3, ZIGMon 5.59.4) the locks of an ESP32 gateway (esp32/PROTOCOL.md): held to confirm by default
        "locks",
        // (1.3.2) the Samsung TVs: power, the remote's keys, apps, the volume - off until granted
        "tv",
        // Power & cost, Gateway health, and hushing the alerts from the Security alerts key - each off until granted
        "energy", "gateways", "alerts_mute",
        // (1.3.6) a lock's unlock and open, on top of "locks": off until granted, two presses on the key
        "unlock"];
    const KINDS = [
        "socket", "light", "switch", "dimmer", "thermostat", "cover", "scene", "sequence", "group",
        "rule", "schedule", "message", "system", "sensor", "reading", "status",
        // (1.3, ZIGMon 5.59.4) the summaries (PROTOCOL-5.59.4.md sections 1-7, 9 and 10)
        "power", "security", "heatgroup", "away", "openings", "batteries", "zigbee", "room", "sms",
        // Security alerts, Power & cost, Gateway health (house-status.ts)
        "alerts", "energy", "gateways",
        // (1.5.0, ZIGMon 5.76) Zigbee & radio: the gateways' EFR32 radios
        "radio",
        // (1.6.0, ZIGMon 5.79) the smoke, gas and carbon monoxide detectors
        "smoke",
        // (1.3) an ESP32 gateway's lock
        "lock",
        // (1.3, ZIGMon 5.59.4) a value computed over the house (PROTOCOL-CALC.md)
        "calc",
        // (1.3.2) a Samsung TV
        "tv",
    ];
    const ACTIONS = ["toggle", "on", "off", "run", "set", "open", "close", "stop", "step",
        // (1.3, ZIGMon 5.59.4) a switch's timer; a status item's acknowledge, mute and unmute (granted under system)
        "timer", "ack", "mute", "unmute",
        // (1.3) an ESP32 gateway's lock and button
        "unlock", "lock", "refresh", "press",
        // (1.3.2) a Samsung TV: a key (value: KEY_...), an app (value: its id), power and volume (value: a word), the channel
        "key", "app", "power", "volume", "channel",
        // (1.3.6) a room's or a scene's lights: dimmed (brightness % / colour temperature K) and switched together
        "dim", "lights"];
    // ---------------------------------------------------------------- text
    /** Printable text only: control characters, bidi overrides and other invisibles removed, trimmed, cut at max. */
    function cleanText(v, max) {
        if (typeof v !== "string" && typeof v !== "number")
            return "";
        let s = String(v)
            .replace(/[\u0000-\u001f\u007f-\u009f\u200b-\u200f\u202a-\u202e\u2060-\u2069\ufeff\ufff9-\ufffb]/g, " ")
            .replace(/\s+/g, " ")
            .trim();
        if ([...s].length > max)
            s = [...s].slice(0, Math.max(0, max - 1)).join("").trimEnd() + "…";
        return s;
    }
    const ID_RE = /^[^\u0000-\u001f\u007f]{1,160}$/;
    function obj(v, what) {
        if (v === null || typeof v !== "object" || Array.isArray(v))
            throw new ProtocolError(what + " is not an object");
        return v;
    }
    function arr(v, what, max) {
        if (v === undefined || v === null)
            return [];
        if (!Array.isArray(v))
            throw new ProtocolError(what + " is not a list");
        return v.slice(0, max);
    }
    function num$2(v) {
        return typeof v === "number" && Number.isFinite(v) ? v : null;
    }
    function bool(v) {
        return v === true;
    }
    function str(v, max) {
        return cleanText(v, max);
    }
    function parseId(v) {
        if (typeof v !== "string" || !ID_RE.test(v))
            throw new ProtocolError("an item has no id");
        return v;
    }
    /** (1.3) The few state texts longer than a word: the latest alert, the latest SMS. */
    const LONG_TEXT = { latest: 120, last_text: 80 };
    function parseAttrValue(v, key = "") {
        if (typeof v === "number")
            return Number.isFinite(v) ? v : null;
        if (typeof v === "boolean")
            return v;
        if (typeof v === "string")
            return cleanText(v, LONG_TEXT[key] ?? 60);
        // (1.3) a short list of names (the windows open): at most 6, each at most 40 characters, words only
        if (Array.isArray(v))
            return v.slice(0, 6).filter((x) => typeof x === "string").map((x) => cleanText(x, 40)).filter(Boolean);
        return null;
    }
    function parseState(v) {
        const o = v === null || typeof v !== "object" || Array.isArray(v) ? {} : v;
        const attrs = {};
        if (o.attrs && typeof o.attrs === "object" && !Array.isArray(o.attrs)) {
            let n = 0;
            for (const [k, val] of Object.entries(o.attrs)) {
                if (n++ >= 40)
                    break;
                if (!/^[A-Za-z0-9_.:-]{1,64}$/.test(k))
                    continue;
                attrs[k] = parseAttrValue(val, k);
            }
        }
        const battery = num$2(o.battery);
        return {
            on: o.on === true ? true : o.on === false ? false : null,
            value: num$2(o.value),
            valueText: str(o.value_text, 40),
            attrs,
            online: o.online !== false,
            battery: battery === null ? null : Math.max(0, Math.min(100, Math.round(battery))),
            at: num$2(o.at),
            held: o.held === true,
        };
    }
    function parseAttr(v) {
        if (v === null || typeof v !== "object" || Array.isArray(v))
            return null;
        const o = v;
        if (typeof o.key !== "string" || !/^[A-Za-z0-9_.:-]{1,64}$/.test(o.key))
            return null;
        const type = o.type === "number" || o.type === "enum" || o.type === "bool" ? o.type : "text";
        const values = arr(o.values, "values", 40).filter((x) => typeof x === "string").map((x) => cleanText(x, 40)).filter(Boolean);
        let min = num$2(o.min), max = num$2(o.max);
        if (min !== null && max !== null && min > max)
            [min, max] = [max, min];
        const step = num$2(o.step);
        return {
            key: o.key,
            label: str(o.label, 40) || o.key,
            type,
            unit: str(o.unit, 8),
            min,
            max,
            step: step !== null && step > 0 ? step : null,
            values,
        };
    }
    function parseItem(v) {
        const o = obj(v, "an item");
        const id = parseId(o.id);
        const kind = KINDS.includes(o.kind) ? o.kind : "other";
        const cap = CAPS.includes(o.cap) ? o.cap : "view";
        const actions = arr(o.actions, "actions", 12).filter((a) => ACTIONS.includes(a));
        const attrs = arr(o.attrs, "attrs", 24).map(parseAttr).filter((a) => a !== null);
        const act = parseAct(o.act);
        const members = o.members === undefined || o.members === null ? undefined : parseMembers(o.members);
        // (1.3.6) a room's page: item ids, as strictly as its members
        const page = kind === "room" && Array.isArray(o.page) ? parseMembers(o.page) : undefined;
        // (1.3) a computed value's block, strictly: it must agree with the id, else the item is not one
        const calc = kind === "calc" ? parseCalc(o.calc, id) : null;
        // (1.3.2) a TV's apps, strictly - only on an item that is a TV
        const tv = kind === "tv" ? parseTv(o.tv) ?? { apps: [] } : undefined;
        return {
            id,
            name: str(o.name, 80) || id,
            room: o.room === null || o.room === undefined ? null : str(o.room, 60) || null,
            kind,
            icon: typeof o.icon === "string" ? o.icon.slice(0, 40) : "",
            cap,
            actions: [...new Set(actions)],
            attrs,
            allowed: bool(o.allowed),
            hold: bool(o.hold),
            state: parseState(o.state),
            ...(act ? { act } : {}),
            ...(members ? { members } : {}),
            ...(page ? { page } : {}),
            ...(calc ? { calc } : {}),
            ...(tv ? { tv } : {}),
        };
    }
    /** (1.3) `act`: {action: {cap, allowed, hold}}, for the actions this plugin knows under a capability it knows. */
    function parseAct(v) {
        if (v === null || typeof v !== "object" || Array.isArray(v))
            return undefined;
        const out = {};
        let n = 0;
        for (const [a, g] of Object.entries(v)) {
            if (n++ >= 12)
                break;
            if (!ACTIONS.includes(a) || g === null || typeof g !== "object" || Array.isArray(g))
                continue;
            const gg = g;
            if (!CAPS.includes(gg.cap))
                continue;
            out[a] = gg.once === true
                ? { cap: gg.cap, allowed: bool(gg.allowed), hold: bool(gg.hold), once: true }
                : { cap: gg.cap, allowed: bool(gg.allowed), hold: bool(gg.hold) };
        }
        return Object.keys(out).length ? out : undefined;
    }
    /** (1.3) A room's `members`: item ids, at most 200, each a valid id, no repeats. */
    function parseMembers(v) {
        const out = [];
        const seen = new Set();
        for (const m of arr(v, "members", 200)) {
            if (typeof m !== "string" || !ID_RE.test(m) || seen.has(m))
                continue;
            seen.add(m);
            out.push(m);
        }
        return out;
    }

    /** How long a key or dial must be held when ZIGMon asks for a confirmation (`hold`). */
    const HOLD_MS = 1500;
    /** (1.3.4) Ignore repeated presses: the wait after a press taken, its default and its bounds, in ms. */
    const DEBOUNCE_DEFAULT = 800;
    const DEBOUNCE_MIN = 100;
    const DEBOUNCE_MAX = 10_000;
    /**
     * One press of a key or dial. Without hold it fires at once on the way down; with hold it
     * draws a filling ring and fires the moment HOLD_MS has passed (no need to let go first),
     * reporting the real time held. Letting go earlier cancels it.
     */
    class HoldPress {
        needsHold;
        h;
        now;
        frameMs;
        startedAt = 0;
        timer = null;
        fired = false;
        active = false;
        constructor(needsHold, h, now = Date.now, frameMs = 60) {
            this.needsHold = needsHold;
            this.h = h;
            this.now = now;
            this.frameMs = frameMs;
        }
        get running() {
            return this.active;
        }
        down() {
            if (this.active)
                return;
            this.active = true;
            this.fired = false;
            this.startedAt = this.now();
            if (!this.needsHold) {
                this.fired = true;
                this.h.fire(undefined);
                return;
            }
            this.h.progress(0);
            this.timer = setInterval(() => this.tick(), this.frameMs);
        }
        /** Also called by tests with a fake clock. */
        tick() {
            if (!this.active || this.fired)
                return;
            const held = this.now() - this.startedAt;
            if (held >= HOLD_MS) {
                this.stop();
                this.fired = true;
                this.h.progress(1);
                this.h.fire(held);
                return;
            }
            this.h.progress(held / HOLD_MS);
        }
        up() {
            if (!this.active)
                return;
            if (this.needsHold && !this.fired) {
                const held = this.now() - this.startedAt;
                if (held >= HOLD_MS) {
                    this.tick();
                }
                else {
                    this.stop();
                    this.h.tooShort();
                }
            }
            this.stop();
            this.active = false;
        }
        cancel() {
            this.stop();
            this.active = false;
        }
        stop() {
            if (this.timer)
                clearInterval(this.timer);
            this.timer = null;
        }
    }

    /**
     * Stroke icons on a 24x24 grid, drawn like ZIGMon's dashboard (web/index.php ICONS and
     * windows/ZigmonNotifier.Core/KindStyle.cs Icons): stroke 1.7, round caps and joins, no fill.
     * Each is the inner markup of an <svg viewBox="0 0 24 24">; the caller sets the stroke.
     * Only plain path/circle/rect/line elements, which every SVG renderer (Stream Deck's too) draws.
     */
    const ICONS = {
        // ZIGMon's own mark: a sensor sending out its waves (the notifier's Radar)
        zigmon: '<circle cx="7" cy="17" r="1.6"/><path d="M7 11a6 6 0 0 1 6 6"/><path d="M7 6a11 11 0 0 1 11 11"/>',
        bulb: '<path d="M9 18h6"/><path d="M10 21h4"/><path d="M12 3a6 6 0 0 0-3.6 10.8c.7.6 1.1 1.4 1.1 2.2v.5h5v-.5c0-.8.4-1.6 1.1-2.2A6 6 0 0 0 12 3z"/>',
        bulbOn: '<path d="M9 18h6"/><path d="M10 21h4"/><path d="M12 6a4.5 4.5 0 0 0-2.7 8.1c.5.4.9 1.1.9 1.7v.2h3.6v-.2c0-.6.4-1.3.9-1.7A4.5 4.5 0 0 0 12 6z"/><path d="M12 1.8v1.4M4.6 4.6l1 1M19.4 4.6l-1 1M2.5 11h1.4M20.1 11h1.4"/>',
        plug: '<path d="M9 3v6M15 3v6"/><path d="M6 9h12v3a6 6 0 0 1-12 0z"/><path d="M12 18v3"/>',
        socket: '<rect x="3.5" y="3.5" width="17" height="17" rx="4"/><circle cx="12" cy="12" r="5"/><path d="M10 11.2v1.6M14 11.2v1.6"/>',
        switch: '<rect x="3" y="7" width="18" height="10" rx="5"/><circle cx="16" cy="12" r="2.6"/>',
        power: '<path d="M12 3v9"/><path d="M6.3 6.3a8 8 0 1 0 11.4 0"/>',
        dimmer: '<circle cx="12" cy="12" r="4"/><path d="M12 3v2M12 19v2M3 12h2M19 12h2M5.6 5.6l1.4 1.4M17 17l1.4 1.4M5.6 18.4 7 17M17 7l1.4-1.4"/>',
        sun: '<circle cx="12" cy="12" r="4"/><path d="M12 2.5v2M12 19.5v2M2.5 12h2M19.5 12h2M5.3 5.3l1.4 1.4M17.3 17.3l1.4 1.4M5.3 18.7l1.4-1.4M17.3 6.7l1.4-1.4"/>',
        thermo: '<path d="M10 14V5a2 2 0 0 1 4 0v9a4 4 0 1 1-4 0z"/><path d="M12 9v7"/>',
        thermostat: '<circle cx="12" cy="12" r="8.5"/><path d="M12 12l3.2-3.2"/><circle cx="12" cy="12" r="1.2"/><path d="M7.5 16.5h9"/>',
        flame: '<path d="M12 3c1 3.5 5 5.5 5 10.5a5 5 0 0 1-10 0c0-2.5 1.5-4 2.5-5 .3 1.8 1.2 2.8 2.5 3 0-3-1-5.5 0-8.5z"/>',
        snow: '<path d="M12 3v18M4.2 7.5l15.6 9M4.2 16.5l15.6-9"/><path d="M9.5 4.5 12 6l2.5-1.5M9.5 19.5 12 18l2.5 1.5"/>',
        blinds: '<path d="M4 4h16"/><path d="M5 4v11h14V4"/><path d="M5 7.5h14M5 11h14"/><path d="M12 15v3"/><circle cx="12" cy="19.4" r="1.2"/>',
        blindsUp: '<path d="M4 4h16"/><path d="M5 4v4h14V4"/><path d="M12 20v-8"/><path d="M8.5 15.5 12 12l3.5 3.5"/>',
        blindsDown: '<path d="M4 4h16"/><path d="M5 4v4h14V4"/><path d="M12 11v9"/><path d="M8.5 16.5 12 20l3.5-3.5"/>',
        stop: '<rect x="6" y="6" width="12" height="12" rx="2"/>',
        scene: '<path d="M4 9h16v10a1.5 1.5 0 0 1-1.5 1.5h-13A1.5 1.5 0 0 1 4 19z"/><path d="M4 9 3.2 5.6 18.8 2l.8 3.4z"/><path d="M8.6 4.6l2.2 3M13.3 3.5l2.2 3"/>',
        sparkle: '<path d="M12 3l1.8 5.2L19 10l-5.2 1.8L12 17l-1.8-5.2L5 10l5.2-1.8z"/><path d="M18.5 16v4M16.5 18h4"/>',
        sequence: '<path d="M4 7h11"/><path d="M12 4l3 3-3 3"/><path d="M20 17H9"/><path d="M12 14l-3 3 3 3"/>',
        layers: '<path d="M12 3l9 5-9 5-9-5z"/><path d="M3 13l9 5 9-5"/>',
        rule: '<path d="M4.5 17a8 8 0 1 1 15 0"/><path d="M12 14l3.5-5"/><circle cx="12" cy="14.5" r="1.2"/><path d="M6.8 10.2l1.1.7M12 6.5v1.3M17.2 10.2l-1.1.7"/>',
        clock: '<circle cx="12" cy="12" r="9"/><path d="M12 7v5l3 2"/>',
        message: '<path d="M4 5h16v11H9l-5 4z"/><path d="M8 10h8"/>',
        bell: '<path d="M6 16V11a6 6 0 0 1 12 0v5l2 2H4z"/><path d="M10 20a2 2 0 0 0 4 0"/>',
        gear: '<circle cx="12" cy="12" r="3"/><path d="M12 2v3M12 19v3M4.2 4.2l2.1 2.1M17.7 17.7l2.1 2.1M2 12h3M19 12h3M4.2 19.8l2.1-2.1M17.7 6.3l2.1-2.1"/>',
        terminal: '<rect x="3" y="4" width="18" height="16" rx="2"/><path d="M7 9l3 3-3 3"/><path d="M12.5 15H17"/>',
        pulse: '<path d="M3 12h4l3-7 4 14 3-7h4"/>',
        gauge: '<path d="M4.5 17a8 8 0 1 1 15 0"/><path d="M12 14l-3.5-4"/><circle cx="12" cy="14.5" r="1.2"/>',
        drop: '<path d="M12 3.5c3.5 4.2 6 7.6 6 10.5a6 6 0 0 1-12 0c0-2.9 2.5-6.3 6-10.5z"/><path d="M9.5 14.5a2.5 2.5 0 0 0 2.5 2.5"/>',
        bolt: '<path d="M13 2 4 14h7l-1 8 9-12h-7z"/>',
        battery: '<rect x="3" y="7" width="16" height="10" rx="2"/><path d="M21 10.5v3"/><path d="M6.5 10v4M9.5 10v4"/>',
        leaf: '<path d="M5 19c0-8 5-13 15-14-1 10-6 15-14 15"/><path d="M5 19l7-7"/>',
        wind: '<path d="M3 9h11a3 3 0 1 0-3-3"/><path d="M3 15h15a3 3 0 1 1-3 3"/>',
        motion: '<circle cx="8.5" cy="5" r="2"/><path d="M8.5 8 7.5 13l2.5 2.5.5 4.5M7.5 13l-2 7M5 11l3.2-2.5L11 11"/><path d="M15 9a4 4 0 0 1 0 6M18 6.5a7.5 7.5 0 0 1 0 11"/>',
        door: '<path d="M14 3H6v18h8"/><path d="M14 3l4 2v14l-4 2z"/><circle cx="15.5" cy="12" r="1"/>',
        shield: '<path d="M12 3l8 3v6c0 5-3.5 8-8 9-4.5-1-8-4-8-9V6z"/>',
        shieldOk: '<path d="M12 3l8 3v6c0 5-3.5 8-8 9-4.5-1-8-4-8-9V6z"/><path d="M8.6 12.2l2.4 2.4 4.4-4.8"/>',
        shieldAlert: '<path d="M12 3l8 3v6c0 5-3.5 8-8 9-4.5-1-8-4-8-9V6z"/><path d="M12 8.5v4"/><path d="M12 15.8h.01"/>',
        wall: '<rect x="3" y="4" width="18" height="16" rx="2"/><path d="M3 9.3h18M3 14.7h18"/><path d="M9 4v5.3M15 9.3v5.4M9 14.7V20"/>',
        globe: '<circle cx="12" cy="12" r="9"/><path d="M3 12h18"/><path d="M12 3a15 15 0 0 1 0 18a15 15 0 0 1 0-18z"/>',
        // (1.6.0) a smoke detector seen from below: its rim, its chamber, its vents
        detector: '<circle cx="12" cy="12" r="8.6"/><circle cx="12" cy="12" r="4"/><path d="M12 12h.01M12 3.4v1.5M12 19.1v1.5M3.4 12h1.5M19.1 12h1.5"/>',
        radar: '<circle cx="12" cy="13" r="1.6"/><path d="M8.6 9.6a4.8 4.8 0 0 0 0 6.8M15.4 9.6a4.8 4.8 0 0 1 0 6.8"/><path d="M5.6 6.6a9 9 0 0 0 0 12.8M18.4 6.6a9 9 0 0 1 0 12.8"/>',
        router: '<rect x="3" y="13" width="18" height="7" rx="2"/><path d="M7 16.5h.01M11 16.5h.01"/><path d="M8 7l3 3 5-6"/>',
        heart: '<path d="M12 20s-7.5-4.6-7.5-10A4.3 4.3 0 0 1 12 7.3 4.3 4.3 0 0 1 19.5 10c0 5.4-7.5 10-7.5 10z"/><path d="M7 12.5h2.5l1.2-2 2 4 1.3-2H17"/>',
        alert: '<path d="M12 3.5 2.5 20h19z"/><path d="M12 10v4.5"/><path d="M12 17.2h.01"/>',
        lock: '<rect x="5" y="11" width="14" height="10" rx="2"/><path d="M8 11V7a4 4 0 0 1 8 0v4"/>',
        unlock: '<rect x="5" y="11" width="14" height="10" rx="2"/><path d="M8 11V7a4 4 0 0 1 7.5-2"/>',
        key: '<circle cx="8" cy="12" r="3.2"/><path d="M11.2 12H21"/><path d="M17 12v3"/><path d="M20 12v2.4"/>',
        link: '<path d="M10 13a5 5 0 0 0 7 0l3-3a5 5 0 0 0-7-7l-1 1"/><path d="M14 11a5 5 0 0 0-7 0l-3 3a5 5 0 0 0 7 7l1-1"/>',
        unlink: '<path d="M10 13a5 5 0 0 0 7 0l3-3a5 5 0 0 0-7-7l-1 1"/><path d="M14 11a5 5 0 0 0-7 0l-3 3a5 5 0 0 0 7 7l1-1"/><path d="M3 3l18 18"/>',
        wifi: '<path d="M2 8.5a16 16 0 0 1 20 0"/><path d="M5 12a11 11 0 0 1 14 0"/><path d="M8.5 15.5a6 6 0 0 1 7 0"/><circle cx="12" cy="19" r="1"/>',
        wifiOff: '<path d="M5 12a11 11 0 0 1 6-2.9M15.5 10a11 11 0 0 1 3.5 2"/><path d="M8.5 15.5a6 6 0 0 1 7 0"/><circle cx="12" cy="19" r="1"/><path d="M3 3l18 18"/>',
        edit: '<path d="M4 20h4L19 9l-4-4L4 16z"/><path d="M13.5 6.5l4 4"/>',
        trash: '<path d="M4 7h16"/><path d="M9 7V5a1 1 0 0 1 1-1h4a1 1 0 0 1 1 1v2"/><path d="M6 7l1 13a1 1 0 0 0 1 1h8a1 1 0 0 0 1-1l1-13"/><path d="M10 11v6M14 11v6"/>',
        check: '<path d="M20 6 9 17l-5-5"/>',
        close: '<path d="M6 6l12 12M18 6 6 18"/>',
        play: '<path d="M7 5v14l11-7z"/>',
        hand: '<path d="M9 11V5.5a1.5 1.5 0 0 1 3 0V11"/><path d="M12 11V4.5a1.5 1.5 0 0 1 3 0V11"/><path d="M15 11V6.5a1.5 1.5 0 0 1 3 0V13c0 4-2.5 7-6 7s-6-2.5-6-6v-3a1.5 1.5 0 0 1 3 0"/>',
        hourglass: '<path d="M7 3h10M7 21h10"/><path d="M8 3c0 5 8 5 8 9s-8 4-8 9"/><path d="M16 3c0 5-8 5-8 9s8 4 8 9"/>',
        refresh: '<path d="M21 12a9 9 0 1 1-2.6-6.4"/><path d="M21 3v5h-5"/>',
        download: '<path d="M12 4v12"/><path d="M7 11l5 5 5-5"/><path d="M4 20h16"/>',
        up: '<path d="M12 19V5"/><path d="M5 12l7-7 7 7"/>',
        down: '<path d="M12 5v14"/><path d="M19 12l-7 7-7-7"/>',
        trendUp: '<path d="M3 17l6-6 4 4 8-8"/><path d="M15 7h6v6"/>',
        trendDown: '<path d="M3 7l6 6 4-4 8 8"/><path d="M15 17h6v-6"/>',
        trendFlat: '<path d="M3 12h16"/><path d="M15 8l4 4-4 4"/>',
        search: '<circle cx="11" cy="11" r="7"/><path d="M20 20l-3.5-3.5"/>',
        grid: '<rect x="4" y="4" width="7" height="7" rx="1.5"/><rect x="13" y="4" width="7" height="7" rx="1.5"/><rect x="4" y="13" width="7" height="7" rx="1.5"/><rect x="13" y="13" width="7" height="7" rx="1.5"/>',
        home: '<path d="M3.5 11 12 4l8.5 7"/><path d="M5.5 9.5V20h13V9.5"/><path d="M10 20v-5h4v5"/>',
        person: '<circle cx="12" cy="8" r="3.5"/><path d="M5 20c0-3.6 3.1-5.5 7-5.5s7 1.9 7 5.5"/>',
        // (1.3) a favourite contact in the SMS picker
        star: '<path d="M12 3.6l2.55 5.2 5.7.83-4.13 4.02.98 5.68L12 16.65l-5.1 2.68.98-5.68-4.13-4.02 5.7-.83z"/>',
        people: '<circle cx="9" cy="8.5" r="3"/><path d="M3.5 19c0-3.1 2.4-4.8 5.5-4.8s5.5 1.7 5.5 4.8"/><path d="M15.5 5.8a3 3 0 0 1 0 5.4"/><path d="M17 14.4c2.1.5 3.5 2 3.5 4.6"/>',
        deck: '<rect x="2.5" y="5" width="19" height="14" rx="2.5"/><path d="M6 9h2M11 9h2M16 9h2M6 12.5h2M11 12.5h2M16 12.5h2"/><path d="M7 16h10"/>',
        dial: '<circle cx="12" cy="12" r="8.5"/><circle cx="12" cy="12" r="4.5"/><path d="M12 3.5v3"/>',
        fan: '<circle cx="12" cy="12" r="1.6"/><path d="M12 10.4C11 7 12 3.5 15 3.5c2.5 0 2.5 3.5-1.6 7"/><path d="M13.6 12.6c3.4-.6 6.9 1 6.4 3.9-.4 2.4-3.7 1.8-6.6-1.5"/><path d="M10.6 13c-1.9 2.9-5.3 4.6-6.9 2.1-1.3-2.1 1.7-3.8 5.9-3.6"/>',
        window: '<rect x="4" y="3" width="16" height="18" rx="1.5"/><path d="M12 3v18M4 12h16"/>',
        info: '<circle cx="12" cy="12" r="9"/><path d="M12 11v6"/><path d="M12 7.5h.01"/>',
        moon: '<path d="M20 14.5A8 8 0 1 1 9.5 4a6.5 6.5 0 0 0 10.5 10.5z"/>',
        calendar: '<rect x="3.5" y="5" width="17" height="15.5" rx="2"/><path d="M3.5 10h17M8 3v4M16 3v4"/>',
        sensor: '<circle cx="12" cy="12" r="2.2"/><path d="M8 8a5.6 5.6 0 0 0 0 8M16 8a5.6 5.6 0 0 1 0 8M5 5a9.9 9.9 0 0 0 0 14M19 5a9.9 9.9 0 0 1 0 14"/>',
        // (1.3) the new actions
        stopwatch: '<circle cx="12" cy="13.5" r="7.5"/><path d="M12 13.5V9.5"/><path d="M9.5 2.5h5"/><path d="M12 2.5V6"/><path d="M18.2 6.3l1.6-1.6"/>',
        suitcase: '<rect x="3.5" y="7.5" width="17" height="12" rx="2.2"/><path d="M9 7.5V5.6A1.6 1.6 0 0 1 10.6 4h2.8A1.6 1.6 0 0 1 15 5.6v1.9"/><path d="M3.5 12.5h17"/><path d="M10.5 11v3h3v-3"/>',
        mesh: '<circle cx="12" cy="4.8" r="2"/><circle cx="4.8" cy="18" r="2"/><circle cx="19.2" cy="18" r="2"/><circle cx="12" cy="13" r="1.7"/><path d="M12 6.8v4.5M10.6 14l-4 2.8M13.4 14l4 2.8M6.8 18h10.4"/>',
        bellOff: '<path d="M8.6 5.3A6 6 0 0 1 18 11v4.2"/><path d="M6 10.5V16l-2 2h13.5"/><path d="M10 20a2 2 0 0 0 4 0"/><path d="M3 3l18 18"/>',
        send: '<path d="M21 3 10.5 13.5"/><path d="M21 3l-6.4 18-4.1-7.5L3 9.4z"/>',
        windowOpen: '<rect x="4" y="3" width="16" height="18" rx="1.5"/><path d="M4 3l8.5 3.2v15.6L4 21"/><path d="M10 13.5v1.5"/>',
        batteryLow: '<rect x="3" y="7" width="16" height="10" rx="2"/><path d="M21 10.5v3"/><path d="M6.5 10v4"/>',
        sofa: '<path d="M5 11V8.2A2.2 2.2 0 0 1 7.2 6h9.6A2.2 2.2 0 0 1 19 8.2V11"/><path d="M3.8 11.2A1.6 1.6 0 0 1 5.4 12.8v1.7h13.2v-1.7a1.6 1.6 0 0 1 3.2 0V18H2.2v-5.2a1.6 1.6 0 0 1 1.6-1.6z"/><path d="M5 18v2M19 18v2"/>',
        // (1.3) Computed: a sum sign
        sigma: '<path d="M17.5 6.5V4h-11l6.2 8-6.2 8h11v-2.5"/>',
        inbox: '<path d="M3.5 13.5 6 5h12l2.5 8.5V19a1.5 1.5 0 0 1-1.5 1.5H5A1.5 1.5 0 0 1 3.5 19z"/><path d="M3.5 13.5h5l1.2 2.2h4.6l1.2-2.2h5"/>',
        // (1.3.2) the TVs: the set, its remote, its apps, and the remote's keys
        tv: '<rect x="2.5" y="4.5" width="19" height="12.5" rx="2"/><path d="M8.5 20.5h7"/><path d="M12 17v3.5"/>',
        remote: '<rect x="7.5" y="2.5" width="9" height="19" rx="3"/><circle cx="12" cy="8.5" r="2.2"/><path d="M10 13.5h.01M14 13.5h.01M10 16.5h.01M14 16.5h.01"/>',
        apps: '<rect x="4" y="4" width="6.5" height="6.5" rx="1.6"/><rect x="13.5" y="4" width="6.5" height="6.5" rx="1.6"/><rect x="4" y="13.5" width="6.5" height="6.5" rx="1.6"/><rect x="13.5" y="13.5" width="6.5" height="6.5" rx="1.6"/>',
        volUp: '<path d="M3.5 9.5h3l4.5-4v13l-4.5-4h-3z"/><path d="M15 12h6M18 9v6"/>',
        volDown: '<path d="M3.5 9.5h3l4.5-4v13l-4.5-4h-3z"/><path d="M15 12h6"/>',
        mute: '<path d="M3.5 9.5h3l4.5-4v13l-4.5-4h-3z"/><path d="M15.5 9.5l5 5M20.5 9.5l-5 5"/>',
        chUp: '<path d="M7 14.5l5-5 5 5"/><path d="M4 4.5h16"/>',
        chDown: '<path d="M7 9.5l5 5 5-5"/><path d="M4 19.5h16"/>',
        left: '<path d="M19 12H5"/><path d="M12 5l-7 7 7 7"/>',
        right: '<path d="M5 12h14"/><path d="M12 5l7 7-7 7"/>',
        back: '<path d="M9 6.5 4.5 11 9 15.5"/><path d="M5 11h9.5a5 5 0 0 1 0 10H12"/>',
        source: '<rect x="3" y="4.5" width="18" height="11.5" rx="1.8"/><path d="M12 9v11M8.5 16.5 12 20l3.5-3.5"/>',
        menu: '<path d="M5 7h14M5 12h14M5 17h14"/>',
        okKey: '<circle cx="12" cy="12" r="8"/><path d="M8.6 12.2l2.3 2.3 4.6-4.8"/>',
        pause: '<path d="M8.5 5.5v13M15.5 5.5v13"/>',
        stopMedia: '<rect x="6.5" y="6.5" width="11" height="11" rx="1.5"/>',
        rewind: '<path d="M11.5 6.5 5 12l6.5 5.5zM19.5 6.5 13 12l6.5 5.5z"/>',
        forward: '<path d="M12.5 6.5 19 12l-6.5 5.5zM4.5 6.5 11 12l-6.5 5.5z"/>',
        rec: '<circle cx="12" cy="12" r="7"/><circle cx="12" cy="12" r="3"/>',
        dotKey: '<rect x="4" y="8" width="16" height="8" rx="4"/>',
        // (1.3.5) more icons a key may be given (glyphs.ts): lamps, a socket strip, a garage, an alarm
        tableLamp: '<path d="M8.5 3h7l3.5 8.5H5z"/><path d="M12 11.5V19"/><path d="M8 21h8"/>',
        tableLampOn: '<path d="M8.5 3h7l3.5 8.5H5z"/><path d="M12 11.5V19"/><path d="M8 21h8"/><path d="M7.2 14.2 5.6 16M16.8 14.2l1.6 1.8"/>',
        ceiling: '<path d="M12 2.5v4"/><path d="M4.5 13.5a7.5 7.5 0 0 1 15 0z"/><path d="M10 16a2 2 0 0 0 4 0"/>',
        ceilingOn: '<path d="M12 2.5v4"/><path d="M4.5 13.5a7.5 7.5 0 0 1 15 0z"/><path d="M10 16a2 2 0 0 0 4 0"/><path d="M12 19.5v2M6.3 17.2l-1.4 1.7M17.7 17.2l1.4 1.7"/>',
        ledstrip: '<path d="M2.5 9.5c3.2-3 6.3 3 9.5 0s6.3-3 9.5 0v5c-3.2-3-6.3 3-9.5 0s-6.3-3-9.5 0z"/><path d="M6.8 12h.01M12 12h.01M17.2 12h.01"/>',
        powerstrip: '<rect x="2" y="8.5" width="17" height="7" rx="2.2"/><circle cx="6.2" cy="12" r="1.3"/><circle cx="10.5" cy="12" r="1.3"/><circle cx="14.8" cy="12" r="1.3"/><path d="M19 12h3"/>',
        garage: '<path d="M3 20.5V9l9-5 9 5v11.5"/><path d="M7 20.5V12h10v8.5"/><path d="M7 15h10M7 17.8h10"/>',
        alarm: '<path d="M6.5 17.5V13a5.5 5.5 0 0 1 11 0v4.5"/><path d="M4.5 17.5h15v3h-15z"/><path d="M12 2.5v2.2M4.6 5.6l1.5 1.5M19.4 5.6l-1.5 1.5"/>',
    };
    /** The dashboard's icon names (and a few others ZIGMon may send) mapped onto ours. */
    const ALIASES = {
        light: "bulb", lamp: "bulb", lightbulb: "bulb", led: "bulb",
        outlet: "socket", relay: "switch", toggle: "switch",
        heat: "thermostat", heating: "thermostat", trv: "thermostat", climate: "thermostat",
        temp: "thermo", temperature: "thermo",
        cover: "blinds", shutter: "blinds", curtain: "blinds", blind: "blinds",
        seq: "sequence", group: "layers", agroup: "layers", sgroup: "layers", binding: "link",
        schedule: "clock", sched: "clock", timer: "clock",
        sms: "message", notify: "bell", tell: "message", mail: "message",
        system: "gear", sys: "gear", settings: "gear", reboot: "refresh", reset: "refresh",
        reading: "gauge", meter: "gauge", humidity: "drop", water: "drop", leak: "drop",
        calc: "sigma", sum: "sigma", computed: "sigma",
        energy: "bolt", power_meter: "bolt", zb: "bolt",
        contact: "door", smoke: "detector", gas: "flame", co: "alert", vibration: "pulse",
        button: "hand", status: "heart", health: "heart", alerts: "bell", blocked: "wall",
        proxy: "globe", sslproxy: "shield", gateway: "router", net: "router", selinux: "shieldOk",
        house: "home", room: "door", people: "person", presence: "person", warn: "alert", crit: "alert",
    };
    /** The markup of an icon by any name ZIGMon or the plugin uses; an unknown name is the fallback. */
    function iconMarkup(name, fallback = "sensor") {
        const n = String(name ?? "").trim();
        if (Object.prototype.hasOwnProperty.call(ICONS, n))
            return ICONS[n];
        const lower = n.toLowerCase();
        if (Object.prototype.hasOwnProperty.call(ICONS, lower))
            return ICONS[lower];
        const alias = ALIASES[lower];
        if (alias && ICONS[alias])
            return ICONS[alias];
        return ICONS[fallback] ?? ICONS.sensor;
    }

    /**
     * (1.3.5) A key's icon, apart from its look: the look (themes.ts) says how a key is drawn, the
     * icon which glyph it is drawn with. "Automatic" - no setting, as every key had before - is the
     * glyph its kind has always had (a scene's clapperboard, a light's bulb, a lock's padlock...);
     * any other is one of GLYPHS, and every look, Classic and the dial's strip draw that one.
     *
     * One resolver decides it: resolveGlyph(choice, auto, lit). Where a glyph has a lit variant
     * (a bulb glowing, a window open, a lock open) the lit key draws that; any other is the same lit
     * or not and only its colours tell the state. While a key is being drawn, withGlyph() holds the
     * key's choice and keyGlyph() asks the resolver - the renderers that pick a glyph by state
     * (a thermostat's flame, a dimmer's bulb) ask it there.
     */
    const GLYPH_GROUPS = [
        { id: "lights", name: "Lights" },
        { id: "power", name: "Power" },
        { id: "scenes", name: "Scenes & rooms" },
        { id: "security", name: "Security" },
        { id: "climate", name: "Climate" },
        { id: "media", name: "Media" },
        { id: "other", name: "Other" },
    ];
    /** Every icon a key may be given, in the picker's order. */
    const GLYPHS = [
        // Lights
        { id: "bulb", name: "Bulb", group: "lights", words: "light lamp", lit: "bulbOn" },
        { id: "tableLamp", name: "Table lamp", group: "lights", words: "lamp light floor desk", lit: "tableLampOn" },
        { id: "ceiling", name: "Ceiling light", group: "lights", words: "pendant chandelier", lit: "ceilingOn" },
        { id: "ledstrip", name: "LED strip", group: "lights", words: "led tape ambient" },
        { id: "dimmer", name: "Dimmer", group: "lights", words: "brightness" },
        { id: "sun", name: "Sun", group: "lights", words: "day bright lux" },
        { id: "sparkle", name: "Sparkle", group: "lights", words: "mood magic" },
        // Power
        { id: "plug", name: "Plug", group: "power", words: "socket outlet" },
        { id: "socket", name: "Socket", group: "power", words: "outlet wall" },
        { id: "powerstrip", name: "Socket strip", group: "power", words: "extension power bar multi" },
        { id: "switch", name: "Switch", group: "power", words: "toggle relay" },
        { id: "power", name: "Power button", group: "power", words: "on off" },
        { id: "bolt", name: "Bolt", group: "power", words: "energy electricity watts" },
        { id: "battery", name: "Battery", group: "power", words: "charge" },
        // Scenes & rooms
        { id: "scene", name: "Scene", group: "scenes", words: "clapperboard movie" },
        { id: "home", name: "Home", group: "scenes", words: "house" },
        { id: "sofa", name: "Living room", group: "scenes", words: "sofa couch lounge" },
        { id: "moon", name: "Night", group: "scenes", words: "moon sleep bedroom" },
        { id: "star", name: "Star", group: "scenes", words: "favourite favorite" },
        { id: "layers", name: "Group", group: "scenes", words: "layers stack" },
        { id: "sequence", name: "Sequence", group: "scenes", words: "steps arrows" },
        { id: "rule", name: "Rule", group: "scenes", words: "automation" },
        { id: "clock", name: "Clock", group: "scenes", words: "schedule time" },
        { id: "calendar", name: "Calendar", group: "scenes", words: "date" },
        { id: "suitcase", name: "Away", group: "scenes", words: "suitcase travel holiday" },
        { id: "person", name: "Person", group: "scenes", words: "presence user" },
        { id: "people", name: "People", group: "scenes", words: "family guests" },
        // Security
        { id: "lock", name: "Lock", group: "security", words: "padlock locked", lit: "unlock" },
        { id: "key", name: "Key", group: "security" },
        { id: "door", name: "Door", group: "security", words: "entrance" },
        { id: "window", name: "Window", group: "security", lit: "windowOpen" },
        { id: "garage", name: "Garage", group: "security", words: "gate" },
        { id: "blinds", name: "Blinds", group: "security", words: "cover shutter curtain" },
        { id: "alarm", name: "Alarm", group: "security", words: "siren" },
        { id: "shield", name: "Shield", group: "security", words: "secure protect" },
        { id: "motion", name: "Motion", group: "security", words: "movement pir" },
        { id: "bell", name: "Bell", group: "security", words: "doorbell notify" },
        // Climate
        { id: "thermostat", name: "Thermostat", group: "climate", words: "heating radiator" },
        { id: "thermo", name: "Thermometer", group: "climate", words: "temperature heating" },
        { id: "flame", name: "Flame", group: "climate", words: "heating fire boiler" },
        { id: "snow", name: "Snowflake", group: "climate", words: "cooling cold air conditioner" },
        { id: "fan", name: "Fan", group: "climate", words: "ventilation" },
        { id: "drop", name: "Drop", group: "climate", words: "water humidity leak" },
        { id: "wind", name: "Wind", group: "climate", words: "air" },
        { id: "leaf", name: "Leaf", group: "climate", words: "eco air quality garden" },
        // Media
        { id: "tv", name: "TV", group: "media", words: "television screen" },
        { id: "remote", name: "Remote", group: "media", words: "controller" },
        { id: "apps", name: "Apps", group: "media" },
        { id: "play", name: "Play", group: "media", words: "start" },
        { id: "volUp", name: "Volume", group: "media", words: "sound speaker audio" },
        { id: "mute", name: "Mute", group: "media", words: "silent sound" },
        // Other
        { id: "message", name: "Message", group: "other", words: "sms text" },
        { id: "send", name: "Send", group: "other" },
        { id: "inbox", name: "Inbox", group: "other" },
        { id: "gear", name: "Gear", group: "other", words: "settings system" },
        { id: "sensor", name: "Sensor", group: "other", words: "signal" },
        { id: "gauge", name: "Gauge", group: "other", words: "meter reading" },
        { id: "pulse", name: "Pulse", group: "other", words: "activity" },
        { id: "heart", name: "Heart", group: "other", words: "health" },
        { id: "mesh", name: "Zigbee", group: "other", words: "mesh network" },
        { id: "router", name: "Router", group: "other", words: "gateway network" },
        { id: "globe", name: "Globe", group: "other", words: "internet web" },
        { id: "stopwatch", name: "Timer", group: "other", words: "stopwatch" },
        { id: "sigma", name: "Sum", group: "other", words: "computed total" },
        { id: "terminal", name: "Terminal", group: "other", words: "script" },
        { id: "info", name: "Info", group: "other" },
        { id: "alert", name: "Warning", group: "other", words: "alert" },
        { id: "zigmon", name: "ZIGMon", group: "other" },
    ];
    const BY_ID = new Map(GLYPHS.map((g) => [g.id, g]));
    /** A glyph's definition, or none (an icon not offered, or "Automatic"). */
    function glyphDef(id) {
        return typeof id === "string" ? BY_ID.get(id) : undefined;
    }
    /** The setting as kept: one of GLYPHS by id; anything else (none, "auto", a stray name) is Automatic. */
    function cleanGlyph(v) {
        return glyphDef(v)?.id;
    }
    /**
     * THE resolver: the glyph a key draws. No choice (Automatic): `auto`, exactly what the key drew
     * before 1.3.5. A choice: that glyph - its lit variant while the key is lit, if it has one.
     */
    function resolveGlyph(choice, auto, lit = false) {
        const g = glyphDef(choice);
        if (!g)
            return auto;
        return lit && g.lit ? g.lit : g.id;
    }
    // ------------------------------------------------------------------ the key being drawn
    let current;
    /** Draws with this key's icon choice known to keyGlyph(); nested calls keep the outer one's. */
    function withGlyph(choice, draw) {
        const was = current;
        current = cleanGlyph(choice);
        try {
            return draw();
        }
        finally {
            current = was;
        }
    }
    /** The glyph for the key being drawn, given the one its kind draws (`auto`) and whether it is lit. */
    function keyGlyph(auto, lit = false) {
        return resolveGlyph(current, auto, lit);
    }

    /**
     * (1.3.6) A key that opens a window of ZIGMon Notifier, the desktop app on this computer - a topic overview
     * (Network security, Windows & doors, Batteries, the Zigbee network, House power, Heating) or one TV's remote -
     * and closes it when pressed again. Local only, and nothing listens anywhere:
     *
     *   * the key launches zigmon-notifier://toggle/<topic> or zigmon-notifier://toggle/tv?id=<tv id>, a URI the app
     *     registers for this Windows user (HKCU\Software\Classes) while ZIGMon allows it; the app takes only these fixed
     *     names and a TV id of a fixed shape from it (windows/README.md, "Stream Deck windows");
     *   * (1.3.7) it is handed straight to the app's own exe - the one the app registered under
     *     HKCU\Software\Classes\zigmon-notifier\shell\open\command (read with `reg query`, no shell) - as
     *     `"<exe>" --deck <uri>`: an argument list, no shell and no protocol handler in between (explorer.exe with a custom
     *     scheme proved unreliable); no key registered: the app does not allow it (or is not set up), and the key says so;
     *   * (1.3.7) the app answers in its open file within a moment - the window opened or closed, or why not ("said"); no
     *     answer within APP_ANSWER_MS, the key says "App not answering";
     *   * the app writes which of its windows are open into %LOCALAPPDATA%\ZIGMon Notifier\deck-open.json; the plugin
     *     watches that one file (only while a key is set to open a window) and marks those keys - read strictly, at most
     *     4 KB, only the known names and well-formed ids.
     *
     * No Node, no SDK here: the plugin wires the launcher and the file watch (plugin.ts), the tests fakes of both.
     */
    /** The topic windows of the app (windows/ZigmonNotifier.Core/Topics.cs TopicNames). */
    const APP_TOPICS = ["security", "openings", "batteries", "zigbee", "power", "heating", "zigbeemap", "gateways", "energy", "smoke"];
    /** The informational keys that may open a topic window instead, and the window each opens unless chosen. */
    const APP_DEFAULT_TOPIC = {
        security: "security", openings: "openings", batteries: "batteries", zigbee: "zigbee", power: "power",
        heatgroup: "heating", away: "heating", status: "security", room: "heating", sms: "security",
        // the house keys: Security alerts, Power & cost, Gateway health
        // (1.3.9) Gateway health opens the gateways' own window (1.3.8 opened the Zigbee network's)
        alerts: "security", energy: "power", gateways: "gateways", radio: "gateways", smoke: "smoke",
    };
    /** The keys whose window may be chosen (the others always open their own). */
    const APP_TOPIC_CHOOSABLE = new Set(["status", "room", "sms", "zigbee", "energy"]);
    /**
     * (1.3.9) What each choosable key may open: the Zigbee network its list or its map; (1.4.1) Power & cost the house's
     * power now (as before) or the Energy & prices window; the rest any of the six overviews.
     */
    const APP_TOPIC_CHOICES = {
        zigbee: ["zigbee", "zigbeemap"],
        energy: ["power", "energy"],
    };
    function topicChoices(kind) {
        return APP_TOPIC_CHOICES[kind] ?? ["security", "openings", "batteries", "zigbee", "power", "heating"];
    }
    /** The TV keys that may open the TV's own remote in the app. */
    const APP_TV_KINDS = new Set(["tvremote", "tvpower"]);
    const URI_PREFIX = "zigmon-notifier://toggle/";
    /** A TV's id as ZIGMon gives it to the app and the deck: tv:<12 hex> or remote:<12 hex>:<1-8 of a-z 0-9>. */
    const TV_ID_RE = /^(?:tv:[0-9a-f]{12}|remote:[0-9a-f]{12}:[a-z0-9]{1,8})$/;
    function isAppTopic(s) {
        return typeof s === "string" && APP_TOPICS.includes(s);
    }
    /** Whether this kind of key may open a window of the app at all. */
    function opensApp(kind) {
        return kind in APP_DEFAULT_TOPIC || APP_TV_KINDS.has(kind);
    }
    /** The topic a key opens: its own, or (status, room, sms) the one chosen. */
    function topicFor(kind, chosen) {
        const own = APP_DEFAULT_TOPIC[kind];
        if (!own)
            return null;
        return APP_TOPIC_CHOOSABLE.has(kind) && isAppTopic(chosen) && topicChoices(kind).includes(chosen) ? chosen : own;
    }
    function topicUri(topic) {
        if (!isAppTopic(topic))
            throw new Error("not a topic");
        return URI_PREFIX + topic;
    }
    function tvUri(id) {
        return TV_ID_RE.test(id) ? URI_PREFIX + "tv?id=" + id.replace(/:/g, "%3A") : null;
    }
    /** What a press of this key launches, or null when it does what it always did (the default). */
    function appPressUri(kind, settings, itemId) {
        if (settings.onPress !== "app")
            return null;
        if (APP_TV_KINDS.has(kind))
            return itemId ? tvUri(itemId) : null;
        const t = topicFor(kind, settings.appTopic);
        return t ? topicUri(t) : null;
    }
    /** The key's mark: its window is open now (by the app's file). */
    function appOpenNow(kind, settings, itemId, open) {
        if (settings.onPress !== "app")
            return false;
        if (APP_TV_KINDS.has(kind))
            return !!itemId && open.tvs.has(itemId);
        const t = topicFor(kind, settings.appTopic);
        return !!t && open.topics.has(t);
    }
    const NONE_OPEN = { topics: new Set(), tvs: new Set(), said: null };
    /**
     * (1.3.7) How long a press waits for the app's answer before the key says "App not answering". (1.3.8) 8 s, not 3: the
     * press starts a second copy of the app's single-file exe only to hand the request over, and on a real Windows (a cold
     * cache, the virus scanner looking at the exe) that copy alone can take longer than 3 s - the window opened or closed
     * all the same, and the key said the app was not answering.
     */
    const APP_ANSWER_MS = 8000;
    let openNow = NONE_OPEN;
    const listeners = new Set();
    let watching = null;
    /**
     * Launches the URI; false when there is no launcher (not on Windows) or it is not one of ours. (1.3.7) `answer` hears
     * once what came of it: "ok" when the app's file says the window opened or closed (or answers this URI), the app's
     * reason when it refused, "notregistered" when it is not registered, "noanswer" after APP_ANSWER_MS of silence.
     */
    function launchApp(uri, answer, waitMs = APP_ANSWER_MS) {
        return false;
    }
    /** A key set to open a window listens for the marks (the watch starts with the first such key, stops with the last). */
    function listenOpen(fn) {
        listeners.add(fn);
        return () => {
            listeners.delete(fn);
            if (listeners.size === 0 && watching) ;
        };
    }
    function openWindows() {
        return openNow;
    }
    /** The mark drawn over a key whose window is open: a small dot with a ring, top right, in the info blue. */
    function openMark(svg, colour = "#58A6FF") {
        const i = svg.lastIndexOf("</svg>");
        if (i < 0)
            return svg;
        const mark = `<g><circle cx="128" cy="16" r="9" fill="#0D1117" opacity="0.85"/><circle cx="128" cy="16" r="5.5" fill="${colour}"/>` +
            `<circle cx="128" cy="16" r="8" fill="none" stroke="${colour}" stroke-opacity="0.45" stroke-width="1.5"/></g>`;
        return svg.slice(0, i) + mark + svg.slice(i);
    }

    /**
     * (1.3, ZIGMon 5.59.4) The ten new actions: their names, the item each one shows, and what they
     * need of ZIGMon. Shared by the plugin and the property inspector (no Node, no SDK here).
     */
    const NEW_KINDS = ["power", "security", "heatgroup", "away", "openings", "batteries", "zigbee", "timer", "room", "sms",
        // the house's own health: Security alerts, Power & cost, Gateway health (house-status.ts)
        "alerts", "energy", "gateways",
        // (1.5.0, ZIGMon 5.76) the ESP32 gateways' EFR32 radios: their Zigbee monitor and Interference guard
        "radio",
        // (1.6.0, ZIGMon 5.79) the smoke, gas and carbon monoxide detectors
        "smoke"];
    function isNewKind(k) {
        return NEW_KINDS.includes(k);
    }
    function isExtraKind(k) {
        return isNewKind(k) || isTvKind(k);
    }
    /** The house's own summaries: one each, so the key needs no item picked. */
    const FIXED_ITEM = {
        power: "house:power",
        security: "status:security",
        heatgroup: "heat:group:all",
        away: "house:away",
        openings: "house:openings",
        batteries: "house:batteries",
        zigbee: "status:zigbee",
        alerts: "security:alerts",
        energy: "house:energy",
        gateways: "status:gateways",
        radio: "status:radio",
        smoke: "house:smoke",
    };
    /** Security alerts, Power & cost and Gateway health: hello says "house-status" on a ZIGMon that has them. */
    const HOUSE_KINDS = ["alerts", "energy", "gateways", "radio", "smoke"];
    function isHouseKind(k) {
        return HOUSE_KINDS.includes(k);
    }
    /** The SMS key's three modes and the item each one is (PROTOCOL-5.59.4.md 10, windows/PROTOCOL-SMS.md 3). */
    const SMS_ITEM = { last: "sms:last", compose: "sms:compose", status: "status:sms" };
    /** The item a new action shows: its fixed summary, the SMS mode's item, else the one picked. */
    function itemFor(kind, settings) {
        const fixed = FIXED_ITEM[kind];
        if (fixed)
            return fixed;
        if (kind === "sms")
            return SMS_ITEM[typeof settings.smsMode === "string" && settings.smsMode in SMS_ITEM ? settings.smsMode : "last"];
        return typeof settings.item === "string" && settings.item ? settings.item : undefined;
    }
    /** What hello's features must say for each: the summaries ask for "extended"; the Timer sends `timer`. */
    function needs(kind) {
        if (isTvKind(kind))
            return [...TV_NEEDS];
        if (kind === "smoke")
            return ["extended", "smoke"]; // (1.6.0) a ZIGMon with the detectors (5.79)
        if (isHouseKind(kind))
            return ["extended", "house-status"];
        return kind === "timer" ? ["extended", "timer"] : ["extended"];
    }
    /** (1.3.2) The line under "Needs ZIGMon" on a key whose ZIGMon is too old. */
    function needsWords(kind) {
        return isTvKind(kind) ? "with TVs" : isHouseKind(kind) ? "a newer version" : NEEDS_ZIGMON + " or newer";
    }
    /** The version that brought them, as the keys and the inspector say it. */
    const NEEDS_ZIGMON = "5.59.4";
    /** The dial's span steps on House power (seconds), as the graphs elsewhere have them. */
    const POWER_SPANS = [3600, 21600, 86400, 604800];
    function spanWord(s) {
        return s === 3600 ? "1 h" : s === 21600 ? "6 h" : s === 604800 ? "7 d" : "24 h";
    }
    /** The Timer dial's ladder of minutes. */
    const MINUTE_LADDER = [1, 2, 3, 5, 10, 15, 20, 25, 30, 40, 45, 60, 75, 90, 120, 150, 180, 240, 300, 360, 480, 600, 720];
    /** One step along the ladder from `m` (a minute count off the ladder snaps to the next one that way). */
    function stepMinutes(m, ticks) {
        const L = MINUTE_LADDER;
        if (ticks === 0)
            return m;
        if (ticks > 0) {
            const up = L.filter((x) => x > m);
            return up.length ? up[Math.min(up.length, ticks) - 1] : L[L.length - 1];
        }
        const down = L.filter((x) => x < m);
        return down.length ? down[Math.max(0, down.length + ticks)] : L[0];
    }
    /** "12:34", "1:02:03" - a countdown, from seconds. */
    function countdown(sec) {
        const s = Math.max(0, Math.ceil(sec));
        const h = Math.floor(s / 3600), m = Math.floor((s % 3600) / 60), r = s % 60;
        return h > 0 ? `${h}:${String(m).padStart(2, "0")}:${String(r).padStart(2, "0")}` : `${m}:${String(r).padStart(2, "0")}`;
    }
    /** "45 min", "2 h", "1 h 30" - a length of time, from minutes. */
    function minutesWord(m) {
        if (m < 60)
            return m + " min";
        const h = Math.floor(m / 60), r = m % 60;
        return r ? `${h} h ${r}` : `${h} h`;
    }
    /**
     * (1.3) One recipient as the picker stores it (or the user typed it): `contact:<id>` with an id as
     * ZIGMon makes them (c_ and 6-12 lowercase hex), `group:<name>` up to 40 characters, or a phone
     * number (+ and digits); else null.
     */
    function cleanRecipient(v) {
        if (typeof v !== "string")
            return null;
        const t = v.replace(/[\u0000-\u001f\u007f-\u009f​-‏‪-‮⁠-⁩﻿]/g, " ").replace(/\s+/g, " ").trim();
        if (t.startsWith("contact:"))
            return CONTACT_ID_RE.test(t.slice(8)) ? t : null;
        const g = /^group:\s*(.+)$/i.exec(t);
        if (g) {
            const name = g[1].trim();
            return name && [...name].length <= GROUP_MOST && !/[,;<>"]/.test(name) ? "group:" + name : null;
        }
        return typedNumber(t);
    }

    /**
     * (1.3.3, ZIGMon 5.61) Lights beyond on/off and brightness, for every light alike - a Zigbee bulb, a
     * gateway's lamp of the Light remotes module: its colour temperature (mired, as ZIGMon and Zigbee
     * keep it; shown in kelvin) and its colour (a hue 0-359, or #rrggbb where the light takes that), its
     * night and white modes, and what a key press, a dial turn and a dial push do with them.
     * A light whose state is assumed (the lamp does not report: attrs.assumed) moves its assumed value
     * with each relative step, as ZIGMon does.
     */
    /** What the dial of a Light turns. */
    const LIGHT_DIALS = ["brightness", "ct", "hue"];
    /** What a push of a Light's dial does: switch it, switch what the dial turns, its night light, full. */
    const LIGHT_PUSHES = ["toggle", "cycle", "night", "full"];
    /** What a press of a Light key does, beyond toggle / on / off. */
    const LIGHT_PRESSES = ["brighter", "dimmer", "warmer", "cooler", "full", "night", "white", "setbright", "setct", "setcolor"];
    const KELVIN_MIN = 2000, KELVIN_MAX = 6500;
    const isNum = (a) => a.type === "number";
    function lightAttrs(it) {
        const at = it?.attrs ?? [];
        return {
            bright: at.find((a) => isNum(a) && /^brightness$/i.test(a.key)) ?? at.find((a) => isNum(a) && /bright|level|dim/i.test(a.key)) ?? null,
            ct: at.find((a) => isNum(a) && /^colou?r_?temp/i.test(a.key)) ?? null,
            hue: at.find((a) => isNum(a) && /^hue$/i.test(a.key)) ?? null,
            color: at.find((a) => /^colou?r$/i.test(a.key) && a.type !== "number") ?? null,
            mode: at.find((a) => a.type === "enum" && /^mode$/i.test(a.key)) ?? null,
        };
    }
    /** The dials a light has, in order: brightness first. */
    function lightDials(it) {
        const a = lightAttrs(it);
        const out = [];
        if (a.bright)
            out.push("brightness");
        if (a.ct)
            out.push("ct");
        if (a.hue)
            out.push("hue");
        return out;
    }
    /** The attribute a dial turns: the one asked for when the light has it, else its brightness (or the first there is). */
    function dialTarget(it, want) {
        const a = lightAttrs(it);
        const by = { brightness: a.bright, ct: a.ct, hue: a.hue };
        if (want && LIGHT_DIALS.includes(want) && by[want])
            return { dial: want, attr: by[want] };
        for (const d of LIGHT_DIALS)
            if (by[d])
                return { dial: d, attr: by[d] };
        return null;
    }
    /** The next dial (a push set to "cycle"): brightness → colour temperature → colour → brightness. */
    function nextDial(it, cur) {
        const all = lightDials(it);
        if (!all.length)
            return "brightness";
        const i = all.indexOf(cur);
        return all[(i + 1) % all.length];
    }
    const kelvinOf = (mired) => Math.round(1e6 / Math.max(1, mired));
    const miredOf = (kelvin) => Math.round(1e6 / Math.max(1, kelvin));
    /** The hue (0-359) of #rrggbb, or null. */
    function hueOfHex(hex) {
        const m = /^#?([0-9a-f]{2})([0-9a-f]{2})([0-9a-f]{2})$/i.exec(hex.trim());
        if (!m)
            return null;
        const [r, g, b] = [m[1], m[2], m[3]].map((x) => parseInt(x, 16) / 255);
        const mx = Math.max(r, g, b), mn = Math.min(r, g, b), d = mx - mn;
        if (d < 1e-9)
            return 0;
        let h = mx === r ? ((g - b) / d) % 6 : mx === g ? (b - r) / d + 2 : (r - g) / d + 4;
        h *= 60;
        return Math.round(h < 0 ? h + 360 : h) % 360;
    }
    /** #rrggbb of a hue at full saturation and value. */
    function hexOfHue(hue) {
        const h = (((hue % 360) + 360) % 360) / 60, x = 1 - Math.abs((h % 2) - 1);
        const [r, g, b] = h < 1 ? [1, x, 0] : h < 2 ? [x, 1, 0] : h < 3 ? [0, 1, x] : h < 4 ? [0, x, 1] : h < 5 ? [x, 0, 1] : [1, 0, x];
        const hx = (v) => Math.round(v * 255).toString(16).padStart(2, "0");
        return "#" + hx(r) + hx(g) + hx(b);
    }
    const num$1 = (v) => (typeof v === "number" && Number.isFinite(v) ? v : null);
    const clamp$1 = (v, a) => Math.max(a.min ?? -Infinity, Math.min(a.max ?? Infinity, v));
    /**
     * What a press of a Light key does, set to `press` (one of LIGHT_PRESSES): the command, or null when this
     * light cannot (a colour on a white-only lamp). `step` is the brightness step (%, of its range), `value`
     * the brightness (%) / kelvin / #rrggbb a "set…" press sets.
     */
    function lightPressCommand(it, st, press, opts) {
        const a = lightAttrs(it);
        const set = (attr, value) => ({ id: it.id, action: "set", attr: attr.key, value });
        const pctOf = (attr, pct) => Math.round((attr.min ?? 0) + ((attr.max ?? 100) - (attr.min ?? 0)) * Math.max(0, Math.min(100, pct)) / 100);
        const can = it.actions.includes("set") || it.actions.includes("step");
        switch (press) {
            case "brighter":
            case "dimmer": {
                if (!a.bright || !can)
                    return null;
                const span = (a.bright.max ?? 100) - (a.bright.min ?? 0);
                const d = Math.max(a.bright.step ?? 1, Math.round(span * (opts.step ?? 10) / 100));
                return { id: it.id, action: it.actions.includes("step") ? "step" : "set", attr: a.bright.key, delta: press === "brighter" ? d : -d };
            }
            case "warmer":
            case "cooler": {
                if (!a.ct || !can)
                    return null;
                // warmer is more mired; a step of about a tenth of its range
                const span = (a.ct.max ?? 370) - (a.ct.min ?? 153);
                const d = Math.max(a.ct.step ?? 1, Math.round(span / 10));
                return { id: it.id, action: it.actions.includes("step") ? "step" : "set", attr: a.ct.key, delta: press === "warmer" ? d : -d };
            }
            case "full":
                return a.bright && can ? set(a.bright, a.bright.max ?? 100) : null;
            case "setbright":
                return a.bright && can ? set(a.bright, pctOf(a.bright, opts.bright ?? 50)) : null;
            case "setct": {
                if (!a.ct || !can)
                    return null;
                return set(a.ct, clamp$1(miredOf(opts.kelvin ?? 3000), a.ct));
            }
            case "setcolor": {
                const hex = (opts.color ?? "").toLowerCase();
                if (!/^#[0-9a-f]{6}$/.test(hex) || !can)
                    return null;
                if (a.color)
                    return set(a.color, hex);
                const h = hueOfHex(hex);
                return a.hue && h !== null ? set(a.hue, h) : null;
            }
            case "night":
            case "white": {
                if (a.mode && a.mode.values.includes(press))
                    return set(a.mode, press);
                if (press === "white" && a.ct && can)
                    return set(a.ct, num$1(st.attrs[a.ct.key]) ?? clamp$1(miredOf(4000), a.ct));
                return null;
            }
        }
    }
    /** The words of a dial's value: "3300 K", "200°", "47%". */
    function dialWords(dial, v, attr) {
        if (v === null)
            return "—";
        if (dial === "ct")
            return kelvinOf(v) + " K";
        if (dial === "hue")
            return Math.round(v) + "°";
        const lo = attr?.min ?? 0, hi = attr?.max ?? 100;
        return Math.round(((v - lo) / (hi > lo ? hi - lo : 100)) * 100) + "%";
    }
    /** Where the dial's value stands for its bar (0..1): the colour temperature from warm (0) to cold (1). */
    function dialLevel(dial, v, attr) {
        if (v === null || !attr)
            return null;
        const lo = attr.min ?? (dial === "hue" ? 0 : dial === "ct" ? 153 : 0), hi = attr.max ?? (dial === "hue" ? 359 : dial === "ct" ? 500 : 100);
        if (!(hi > lo))
            return null;
        const f = Math.max(0, Math.min(1, (v - lo) / (hi - lo)));
        return dial === "ct" ? 1 - f : f;
    }
    /** Whether the state is assumed (the lamp does not report). */
    const isAssumed = (st) => st?.attrs?.assumed === true;

    /**
     * (1.3.6) A small unit after a number: "4.3" + UNIT_MARK + "W" is drawn as "4.3" and then a smaller, grey
     * "W" on the same baseline (the watts' "W small, grey"). Every text a key draws goes through text() and
     * mixLine() here, so a value that carries the mark is drawn so in every look, wherever the look puts it;
     * textWidth and fit measure it as drawn. Anything that is not SVG takes plainUnit() of it ("4.3 W").
     */
    const UNIT_MARK = "\uE0A0";
    /** The unit's size beside a number `size` px big: three quarters in a line of small text (never under 8.5 px, still legible), from there on not under 0.42 (as a reading's unit). */
    const unitSizeBy = (size) => Math.max(Math.min(size * 0.74, 11), size * 0.42, Math.min(size, 8.5));
    /** The gap before a small unit: a hair, not a space. */
    const unitGap = (size) => Math.max(1, size * 0.07);
    /** The text with its small unit said plainly ("4.3 W"), for what is not drawn here. */
    function plainUnit(t) {
        return t.includes(UNIT_MARK) ? t.split(UNIT_MARK).join(" ") : t;
    }
    /** A text that carries a small unit: what is before it, the unit (to the next space), what follows it ("" mostly); null without. */
    function splitUnit(t) {
        const i = t.indexOf(UNIT_MARK);
        if (i < 0)
            return null;
        const sp = t.indexOf(" ", i);
        const end = sp < 0 ? t.length : sp;
        return { head: t.slice(0, i), unit: t.slice(i + 1, end), rest: t.slice(end) };
    }
    /** How bright a colour is (0..1); null for one that is not #RRGGBB. */
    function brightness(c) {
        const m = /^#([0-9a-f]{2})([0-9a-f]{2})([0-9a-f]{2})$/i.exec(c);
        if (!m)
            return null;
        return (0.299 * parseInt(m[1], 16) + 0.587 * parseInt(m[2], 16) + 0.114 * parseInt(m[3], 16)) / 255;
    }
    /**
     * The small unit as a tspan after its number, at `size` (the number's): grey beside light words (on the dark
     * keys), the words' own colour, fainter, beside dark ones (on the paper and lit keys) - muted either way.
     * It says the role of its words (tests): it is sized with them, by their size row.
     */
    function unitTspan(unit, size, fill, role) {
        const b = brightness(fill);
        const paint = b === null || b < 0.3 ? `fill="${fill}" fill-opacity="0.62"` : b < 0.45 ? `fill="${fill}" fill-opacity="0.85"` : `fill="${P.dim}"`;
        return `<tspan dx="${n(unitGap(size))}" font-size="${n(unitSizeBy(size))}" ${paint}${roleAttr()}>${esc(unit)}</tspan>`;
    }
    /** Text content, its small unit (if it carries one) a tspan of its own. */
    function content(t, size, fill, role) {
        const u = splitUnit(t);
        return u ? esc(u.head) + (u.unit ? unitTspan(u.unit, size, fill) : "") + content(u.rest, size, fill) : esc(t);
    }
    /** Escapes text for SVG/XML text and attribute values. Everything from the server goes through it. */
    function esc(v) {
        return String(v ?? "")
            .split(UNIT_MARK).join(" ")
            .replace(/[\u0000-\u0008\u000b\u000c\u000e-\u001f\u007f\u200e\u200f\u202a-\u202e\u2066-\u2069\ufffe\uffff]/g, "")
            .replace(/&/g, "&amp;")
            .replace(/</g, "&lt;")
            .replace(/>/g, "&gt;")
            .replace(/"/g, "&quot;")
            .replace(/'/g, "&#39;");
    }
    /** A number for an SVG attribute: finite, at most 2 decimals. */
    function n(v) {
        if (!Number.isFinite(v))
            return "0";
        return String(Math.round(v * 100) / 100);
    }
    const NARROW = new Set([..."iljI.,:;'!|`"]);
    const SEMI = new Set([..."frt()[]{}-/\\ °"]);
    const WIDE = new Set([..."mwMW@%"]);
    /** Roughly how wide text is in Segoe UI / Inter, in px. Good enough to keep text inside a key. */
    function textWidth(text, size, weight = 600) {
        let w = 0;
        // (1.3.6) after a unit mark: the small unit, at its size, after its gap
        let k = 1;
        for (const ch of text) {
            if (ch === UNIT_MARK) {
                k = unitSizeBy(size) / size;
                w += unitGap(size) / size;
                continue;
            }
            if (ch === " ")
                k = 1;
            const base = ch.normalize("NFD")[0] ?? ch;
            let c;
            if (NARROW.has(base))
                c = 0.27;
            else if (SEMI.has(base))
                c = 0.36;
            else if (WIDE.has(base))
                c = 0.86;
            else if (/[A-Z]/.test(base))
                c = 0.66;
            else if (/[0-9]/.test(base))
                c = 0.6;
            else if (/[a-z]/.test(base))
                c = 0.55;
            else
                c = 0.62;
            w += c * k;
        }
        return w * size * (weight >= 650 ? 1.06 : weight >= 550 ? 1.02 : 1);
    }
    /** Text cut with an ellipsis to fit maxWidth. */
    function fit(text, size, maxWidth, weight = 600) {
        if (textWidth(text, size, weight) <= maxWidth)
            return text;
        // (1.3.6) a number and its small unit: the number alone where both do not fit - never a number cut short before its unit
        const u = splitUnit(text);
        if (u)
            return fit(u.head + u.rest, size, maxWidth, weight);
        const chars = [...text];
        while (chars.length > 1 && textWidth(chars.join("") + "…", size, weight) > maxWidth)
            chars.pop();
        return chars.join("").trimEnd() + "…";
    }
    /** The largest size from `sizes` at which text fits, else the smallest with an ellipsis. */
    function fitSize(text, sizes, maxWidth, weight = 700) {
        for (const s of sizes)
            if (textWidth(text, s, weight) <= maxWidth)
                return { text, size: s };
        const s = sizes[sizes.length - 1];
        return { text: fit(text, s, maxWidth, weight), size: s };
    }
    /** Up to two lines: words wrapped at maxWidth, the second ellipsized. */
    function wrap2(text, size, maxWidth, weight = 600) {
        if (textWidth(text, size, weight) <= maxWidth)
            return [text];
        const words = text.split(" ");
        let first = "";
        let i = 0;
        for (; i < words.length; i++) {
            const t = first ? first + " " + words[i] : words[i];
            if (textWidth(t, size, weight) > maxWidth)
                break;
            first = t;
        }
        if (!first)
            return [fit(text, size, maxWidth, weight)];
        const rest = words.slice(i).join(" ");
        return rest ? [first, fit(rest, size, maxWidth, weight)] : [first];
    }
    /**
     * Two lines that break where a name breaks: after a space, a hyphen, an underscore, a dot or a
     * slash ("Light-Loznice-Main" -> "Light-Loznice-" / "Main"); a word too long for a line is cut
     * between letters. The second line ends with an ellipsis only when even that does not fit.
     */
    function smartWrap(text, size, maxWidth, weight = 600) {
        if (textWidth(text, size, weight) <= maxWidth)
            return [text];
        const tokens = text.split(/(?<=[\s\-_./])/);
        let first = "";
        let i = 0;
        for (; i < tokens.length; i++) {
            const t = first + tokens[i];
            if (textWidth(t.trimEnd(), size, weight) > maxWidth)
                break;
            first = t;
        }
        let rest;
        if (!first) {
            // one long word: as many letters as fit
            const chars = [...text];
            let k = 1;
            while (k < chars.length && textWidth(chars.slice(0, k + 1).join(""), size, weight) <= maxWidth)
                k++;
            first = chars.slice(0, k).join("");
            rest = chars.slice(k).join("");
        }
        else
            rest = tokens.slice(i).join("");
        first = first.trimEnd();
        rest = rest.trim();
        return rest ? [first, fit(rest, size, maxWidth, weight)] : [first];
    }
    /**
     * A name laid out for `maxWidth`: cut = one line with an ellipsis; wrap = up to two lines at
     * `size`; fit = one line at the largest of a few smaller sizes, else two lines, smaller still if need be.
     */
    function nameLines(text, mode, size, maxWidth, weight = 650, maxLines = 2) {
        if (mode === "cut")
            return { lines: [fit(text, size, maxWidth, weight)], size };
        if (maxLines < 2) {
            // one line only: smaller before it is cut
            for (const f of [1, 0.9, 0.8, 0.72])
                if (textWidth(text, size * f, weight) <= maxWidth)
                    return { lines: [text], size: size * f };
            return { lines: [fit(text, size * 0.72, maxWidth, weight)], size: size * 0.72 };
        }
        if (mode === "wrap")
            return { lines: smartWrap(text, size, maxWidth, weight), size };
        for (const f of [1, 0.9, 0.8])
            if (textWidth(text, size * f, weight) <= maxWidth)
                return { lines: [text], size: size * f };
        for (const f of [1, 0.9, 0.8, 0.72]) {
            const l = smartWrap(text, size * f, maxWidth, weight);
            if (!l[1] || !l[1].endsWith("…"))
                return { lines: l, size: size * f };
        }
        return { lines: smartWrap(text, size * 0.72, maxWidth, weight), size: size * 0.72 };
    }
    /**
     * (1.3) What a piece of text on a key is, for its size: the big state or value, the name (or the
     * label), the room, the second value (the W under a light, the target, the trend, "1/3 as set"),
     * a mode or preset, the unit beside the value, and the small words of a badge (an unread count).
     */
    const TEXT_ROLES = ["value", "name", "room", "detail", "mode", "unit", "badge"];
    const ONE = Object.freeze({ value: 1, name: 1, room: 1, detail: 1, mode: 1, unit: 1, badge: 1 });
    /** Every factor is 1: nothing is drawn any differently. */
    function unscaled(t) {
        return !t || TEXT_ROLES.every((r) => t[r] === 1);
    }
    /** The role attribute of a text or tspan, when tagging. */
    function roleAttr(role) {
        return "";
    }
    /**
     * A size scaled by its role's factor `k`. Bigger is held to `cap` (the room the layout has for it,
     * never below the size itself); a factor of 1 gives the very same number.
     */
    function grow(size, k, cap) {
        if (k === 1)
            return size;
        const s = size * k;
        return k > 1 && cap !== undefined ? Math.min(s, Math.max(size, cap)) : s;
    }
    /** The candidate sizes of a fitSize scaled alike, each held to `cap(size)` (the same array when k is 1). */
    function growAll(sizes, k, cap) {
        if (k === 1)
            return sizes;
        const g = sizes.map((s) => grow(s, k, cap?.(s)));
        // bigger: the sizes at 100 % stay among the candidates, so a long text is never drawn smaller than it was
        return k > 1 ? [...new Set([...g, ...sizes])].sort((a, b) => b - a) : g;
    }
    /**
     * (1.3) fitSize over the candidates scaled by `k`. Smaller, the text is never bigger than `k` times
     * what it is at 100 % (a long text held back by its width at 100 % does not grow back at 50 %).
     */
    function fitSizeK(text, sizes, k, maxWidth, weight = 700, cap) {
        if (k >= 1)
            return fitSize(text, growAll(sizes, k, cap), maxWidth, weight);
        return fitSize(text, smallerThan(growAll(sizes, k), fitSize(text, sizes, maxWidth, weight).size * k), maxWidth, weight);
    }
    /** Candidates no bigger than `most` (the smallest of them, if none is). */
    function smallerThan(sizes, most) {
        const l = sizes.filter((z) => z <= most + 1e-9);
        return l.length ? l : [Math.min(...sizes)];
    }
    /**
     * (1.3) A line made of pieces of different roles - a detail and a mode ("→ 22.0 °C · Comfort"), a
     * value and its unit ("23.6 °C"). While their factors agree it is one text, fitted exactly as it was
     * (the largest of `cands` that fits, else the smallest with an ellipsis), tagged with the first
     * piece's role. Else each later piece is a tspan of its own size; the line goes a little smaller,
     * then the last piece is cut (or dropped) to keep it within maxWidth. `cap(size)` holds a bigger size.
     * Returns the svg and the size of the first piece.
     */
    function mixLine(x, y, parts, cands, maxWidth, o, t, cap) {
        // nothing but empty pieces: an empty text, as the line was drawn before (none at all without pieces)
        const ps = parts.some((p) => p[0]) ? parts.filter((p) => p[0]) : parts.slice(0, 1);
        if (!ps.length)
            return { svg: "", size: 0 };
        const weight = o.weight ?? 600;
        const k0 = t[ps[0][1]];
        if (ps.every((p) => t[p[1]] === k0)) {
            const f = fitSizeK(ps.map((p) => p[0]).join(""), cands, k0, maxWidth, weight, cap);
            let svg = text(x, y, f.text, { ...o, size: f.size, role: ps[0][1] });
            // (tests) one text that holds several roles says so
            [...new Set(ps.map((p) => p[1]))];
            return { svg, size: f.size };
        }
        // each candidate size in turn, every piece at its own factor of it; then smaller still
        const at = (c) => ps.map((p) => grow(c, t[p[1]], cap?.(c)));
        let words = ps.map((p) => p[0]);
        let z = at(cands[0]);
        const width = (ts) => ts.reduce((a, s, i) => a + textWidth(s, z[i], weight), 0);
        for (const c of cands.slice(1)) {
            if (width(words) <= maxWidth)
                break;
            z = at(c);
        }
        const last0 = at(cands[cands.length - 1]);
        for (const f of [0.9, 0.8, 0.72]) {
            if (width(words) <= maxWidth)
                break;
            z = last0.map((b) => b * f);
        }
        // a first piece asked to be no smaller is never smaller than the whole line was at 100 %
        const b0 = fitSize(words.join(""), cands, maxWidth, weight).size;
        if (t[ps[0][1]] >= 1 && z[0] < b0)
            z = ps.map((p) => b0 * Math.min(1, t[p[1]]));
        while (words.length > 1 && width(words) > maxWidth) {
            const last = words.length - 1;
            const left = maxWidth - width(words.slice(0, last));
            if (left >= textWidth(" W…", z[last], weight))
                words[last] = fit(words[last], z[last], left, weight);
            else
                words = words.slice(0, last);
        }
        if (words.length === 1)
            words[0] = fit(words[0], z[0], maxWidth, weight);
        const head = text(x, y, words[0], { ...o, size: z[0], role: ps[0][1] });
        const tail = words.slice(1).map((w, i) => `<tspan font-size="${n(z[i + 1])}"${roleAttr(ps[i + 1][1])}>${content(w, z[i + 1], o.fill, ps[i + 1][1])}</tspan>`).join("");
        return { svg: tail ? head.slice(0, -7) + tail + "</text>" : head, size: z[0] };
    }
    /** The detail and the mode as the pieces of one line. */
    function pairParts(d, m) {
        return d && m ? [[d, "detail"], [" · " + m, "mode"]] : d ? [[d, "detail"]] : m ? [[m, "mode"]] : [];
    }
    function text(x, y, body, o) {
        return `<text x="${n(x)}" y="${n(y)}" font-family="${esc(o.family ?? FONT)}" font-size="${n(o.size)}" font-weight="${o.weight ?? 600}" fill="${o.fill}"`
            + (o.anchor && o.anchor !== "start" ? ` text-anchor="${o.anchor}"` : "")
            + (o.opacity !== undefined ? ` fill-opacity="${n(o.opacity)}"` : "")
            + (o.spacing ? ` letter-spacing="${n(o.spacing)}"` : "")
            + roleAttr(o.role)
            + `>${content(body, o.size, o.fill, o.role)}</text>`;
    }
    /** A 24x24 stroke icon placed at x,y with the given size. */
    function icon$1(name, x, y, size, stroke, width = 1.7, fallback) {
        const s = size / 24;
        return `<g transform="translate(${n(x)} ${n(y)}) scale(${String(Math.round(s * 10000) / 10000)})" fill="none" stroke="${stroke}" stroke-width="${n(width)}" stroke-linecap="round" stroke-linejoin="round">${iconMarkup(name, fallback)}</g>`;
    }
    /** An arc of a circle from a0 to a1 (degrees, 0 = up, clockwise). */
    function arcPath(cx, cy, r, a0, a1) {
        const sweep = Math.max(0, Math.min(359.99, a1 - a0));
        const p = (a) => {
            const rad = ((a - 90) * Math.PI) / 180;
            return [cx + r * Math.cos(rad), cy + r * Math.sin(rad)];
        };
        const [x0, y0] = p(a0);
        const [x1, y1] = p(a0 + sweep);
        return `M ${n(x0)} ${n(y0)} A ${n(r)} ${n(r)} 0 ${sweep > 180 ? 1 : 0} 1 ${n(x1)} ${n(y1)}`;
    }
    function svgDoc(w, h, body, defs = "") {
        return `<svg xmlns="http://www.w3.org/2000/svg" width="${w}" height="${h}" viewBox="0 0 ${w} ${h}">`
            + (defs ? `<defs>${defs}</defs>` : "") + body + `</svg>`;
    }
    function dataUri(svg) {
        const B = globalThis.Buffer;
        if (B)
            return "data:image/svg+xml;base64," + B.from(svg, "utf8").toString("base64");
        return "data:image/svg+xml;charset=utf8," + encodeURIComponent(svg);
    }
    /** A colour with alpha as #RRGGBBAA would not survive every renderer: use opacity attributes instead. */
    function rect(x, y, w, h, r, fill, extra = "") {
        return `<rect x="${n(x)}" y="${n(y)}" width="${n(w)}" height="${n(h)}" rx="${n(r)}" fill="${fill}" ${extra}/>`;
    }
    // ------------------------------------------------------------------ (1.3) element sizes
    /**
     * (1.3) The graphic elements of a key that have a size of their own: the item's icon (the glyph and
     * the tile or disc it sits on), the small badges at the top right (lock, offline, battery, hold,
     * taken, the unread pill), the graph (a sparkline's or the columns' height), the gauge (a ring's or
     * an arc's stroke) and the level bar (a thin bar or line that fills).
     */
    const ELEM_ROLES = ["icon", "badges", "graph", "meter", "bar"];
    const EONE = Object.freeze({ icon: 1, badges: 1, graph: 1, meter: 1, bar: 1 });
    /** Every factor is 1: nothing is drawn any differently. */
    function elemsUnscaled(e) {
        return !e || ELEM_ROLES.every((r) => e[r] === 1);
    }
    /** The factors of the key being drawn (withElems sets them; drawing is synchronous). */
    let ES = EONE;
    /** The elements of the key being drawn, while withElems places them; null: drawn at once, as before. */
    let pending = null;
    /** The roles drawn, while elemsDrawn() listens. */
    let heard = null;
    /** The factor an element of this role is asked to be drawn at, on the key being drawn (1 outside withElems). */
    function ek(role) {
        return ES[role];
    }
    /** The elements are being sized (some factor is not 1): a look may lay out round the asked sizes. */
    function elemsOn() {
        return ES !== EONE;
    }
    /**
     * (1.3) An element of the key, drawn by `draw(k)` at a factor k of its size. Outside withElems (every
     * factor 1, not tagged) it is draw(1) at once - the very same svg as before. Inside, it is placed once
     * the rest of the key is drawn: at its factor, else - bigger - at the largest factor down to 1 at
     * which it stays on the key and runs into no more of the words or the other elements than at 1.
     */
    function element(role, draw, o = {}) {
        heard?.add(role);
        if (!pending)
            return draw(1).svg;
        pending.push({ role, draw, o });
        return `\u0001${pending.length - 1}\u0001`;
    }
    /** Where an element grows from: an edge it is near (it grows into the key), else its middle. */
    function anchorOf(at, size) {
        const mid = at + size / 2;
        return mid < 44 ? at : mid > 100 ? at + size : mid;
    }
    /**
     * (1.3) An element scaled as a whole about an anchor (by default the key edge it is near, else its
     * middle): an icon with its tile, the badges. `box` is where it is at 1.
     */
    function scaled(role, svg, box, o = {}) {
        if (!svg)
            return svg;
        const ax = o.ax ?? anchorOf(box.x, box.w), ay = o.ay ?? anchorOf(box.y, box.h);
        return element(role, (k0) => {
            // (no bigger than `max`, where the layout has room for no more)
            const k = o.max !== undefined && k0 > o.max ? Math.max(1, o.max) : k0;
            return k === 1 ? { svg, box }
                : {
                    svg: `<g transform="matrix(${n(k)} 0 0 ${n(k)} ${n(ax * (1 - k))} ${n(ay * (1 - k))})">${svg}</g>`,
                    box: { x: ax + (box.x - ax) * k, y: ay + (box.y - ay) * k, w: box.w * k, h: box.h * k },
                };
        }, o);
    }
    /** An icon as an element: the glyph (and what is drawn behind it, inside `box`), scaled about its anchor. */
    function iconEl(name, x, y, size, stroke, width = 1.7, o = {}) {
        return scaled("icon", (o.under ?? "") + icon$1(name, x, y, size, stroke, width), o.box ?? { x, y, w: size, h: size }, o);
    }
    /**
     * (1.3) A ring or an arc as the gauge element: its stroke `sw` thicker or thinner at the gauge's size,
     * the inner edge kept where it was (what is inside stays clear), drawn by `draw(r, sw)`.
     */
    function ringEl(cx, cy, r, sw, draw, behind = false, a0 = 0, a1 = 360) {
        return element("meter", (k) => {
            const swk = k === 1 ? sw : sw * k, rk = k === 1 ? r : r - sw / 2 + swk / 2;
            return { svg: draw(rk, swk), box: arcBox(cx, cy, rk, swk, a0, a1) };
        }, { behind });
    }
    /** The box an arc from a0 to a1 (degrees, 0 = up, clockwise) of stroke `sw` takes (a whole ring: its square). */
    function arcBox(cx, cy, r, sw, a0 = 0, a1 = 360) {
        let x0 = Infinity, y0 = Infinity, x1 = -Infinity, y1 = -Infinity;
        for (let a = a0; a <= a1 + 1e-9; a += Math.min(5, a1 - a0 || 5)) {
            const rad = ((a - 90) * Math.PI) / 180, x = cx + r * Math.cos(rad), y = cy + r * Math.sin(rad);
            x0 = Math.min(x0, x), y0 = Math.min(y0, y), x1 = Math.max(x1, x), y1 = Math.max(y1, y);
        }
        const m = sw / 2;
        return { x: x0 - m, y: y0 - m, w: x1 - x0 + sw, h: y1 - y0 + sw };
    }
    /** (1.3) A bar as the level-bar element: thicker or thinner about its middle line, drawn by `draw(y, h)`. */
    function barEl(x, y, w, h, draw, role = "bar", at = "mid") {
        return element(role, (k) => {
            const hk = k === 1 ? h : h * k, yk = k === 1 ? y : at === "top" ? y : at === "foot" ? y + h - hk : y + (h - hk) / 2;
            return { svg: draw(yk, hk), box: { x, y: yk, w, h: hk } };
        });
    }
    const area$1 = (a, b) => Math.max(0, Math.min(a.x + a.w, b.x + b.w) - Math.max(a.x, b.x)) * Math.max(0, Math.min(a.y + a.h, b.y + b.h) - Math.max(a.y, b.y));
    /** How far a box runs off the 144 px key. */
    function boxOff(b) {
        return Math.max(-b.x, b.x + b.w - 144, -b.y, b.y + b.h - 144, 0);
    }
    /**
     * (1.3) Draws a key with its elements at the factors `e`: the drawing in `draw` puts its elements in
     * with element() / scaled(), and they are placed here, the badges first, then the icon, the gauge, the
     * graph and the level bar. With every factor 1 (and not tagged) it is just draw().
     */
    function withElems(e, draw) {
        if (pending)
            return draw();
        const sized = !!e && !elemsUnscaled(e);
        if (!sized && true)
            return draw();
        const was = ES;
        ES = sized ? e : EONE;
        pending = [];
        const list = pending;
        try {
            return place(draw(), list);
        }
        finally {
            ES = was;
            pending = null;
        }
    }
    /**
     * (1.3) Draws with the elements' factors known (ek) but nothing placed: the Stream Deck + strip, whose
     * pictures are drawn at their sizes straight away, each within its own place on the strip.
     */
    function withFactors(e, draw) {
        if (!e || elemsUnscaled(e) || pending)
            return draw();
        const was = ES;
        ES = e;
        try {
            return draw();
        }
        finally {
            ES = was;
        }
    }
    /** Which elements a drawing puts on the key (for the inspector's rows). */
    /** (1.4.4) An element drawn by a look that sizes it itself (the heating looks): its size row is offered. */
    function elemHeard(role) {
        heard?.add(role);
    }
    function elemsDrawn(draw) {
        const was = heard;
        heard = new Set();
        try {
            draw();
            return ELEM_ROLES.filter((r) => heard.has(r));
        }
        finally {
            heard = was;
        }
    }
    const ORDER = { badges: 0, icon: 1, meter: 2, graph: 3, bar: 4 };
    function place(svg, list) {
        const bare = svg.replace(/\u0001\d+\u0001/g, "");
        const words = textBoxesOf(bare).map((t) => ({ x: t.left, y: t.top, w: t.right - t.left, h: t.bottom - t.top }));
        const placed = [];
        const out = [];
        const order = list.map((_, i) => i).sort((a, b) => ORDER[list[a].role] - ORDER[list[b].role] || a - b);
        for (const i of order) {
            const p = list[i];
            const base = p.draw(1);
            const want = ES[p.role];
            let d = base;
            if (want < 1)
                d = p.draw(want);
            else if (want > 1) {
                const ok = (c) => boxOff(c.box) <= boxOff(base.box) + 0.5
                    && (p.o.behind || words.every((w) => area$1(c.box, w) <= area$1(base.box, w) + 3))
                    && placed.every((q) => area$1(c.box, q) <= area$1(base.box, q) + 3);
                for (let k = want; k > 1.001; k = Math.round((k - 0.05) * 100) / 100) {
                    const c = p.draw(k);
                    if (ok(c)) {
                        d = c;
                        break;
                    }
                }
            }
            if (!p.o.behind)
                placed.push(d.box);
            out[i] = d.svg;
        }
        return svg.replace(/\u0001(\d+)\u0001/g, (_, i) => out[Number(i)] ?? "");
    }
    const unesc = (s) => s.replace(/<[^>]+>/g, "").replace(/&amp;/g, "&").replace(/&lt;/g, "<").replace(/&gt;/g, ">").replace(/&quot;/g, '"').replace(/&#39;/g, "'");
    /** Every <text> outside a transformed group (those are placed by the transform), with its box. */
    function textBoxesOf(svg) {
        const flat = svg.replace(/<g [^>]*transform="[^"]*"[^>]*>(?:(?!<\/g>).)*?<text[\s\S]*?<\/g>/g, "");
        const out = [];
        for (const m of flat.matchAll(/<text ([^>]*)>(.*?)<\/text>/gs)) {
            const a = m[1];
            const num = (k) => Number(new RegExp(`(?:^| )${k}="([\\d.-]+)"`).exec(a)?.[1] ?? NaN);
            const x = num("x"), y = num("y"), size = num("font-size"), weight = num("font-weight") || 600;
            if (!Number.isFinite(x) || !Number.isFinite(size) || !Number.isFinite(y))
                continue;
            const anchor = /text-anchor="(\w+)"/.exec(a)?.[1] ?? "start";
            const body = m[2];
            const main = unesc(body.replace(/<tspan[\s\S]*$/, ""));
            let w = textWidth(main, size, weight);
            let big = size;
            for (const t of body.matchAll(/<tspan([^>]*)>(.*?)<\/tspan>/g)) {
                const ts = Number(/font-size="([\d.]+)"/.exec(t[1])?.[1] ?? size);
                const dx = Number(/dx="([\d.-]+)"/.exec(t[1])?.[1] ?? 0);
                w += textWidth(unesc(t[2]), ts, 600) + dx;
                big = Math.max(big, ts);
            }
            const spacing = Number(/letter-spacing="([\d.-]+)"/.exec(a)?.[1] ?? 0);
            w += spacing * [...main].length;
            const left = anchor === "middle" ? x - w / 2 : anchor === "end" ? x - w : x;
            const roles = (/data-role="([^"]*)"/.exec(a)?.[1] ?? "").split(" ").filter(Boolean);
            // below the baseline only what has a tail (g, j, p, q, y, commas, brackets)
            const tail = /[gjpqyQ,;()[\]{}]/.test(unesc(body)) ? 0.22 : 0.04;
            out.push({ left, right: left + w, top: y - big * 0.74, bottom: y + big * tail, text: main, size, roles });
        }
        return out;
    }

    /**
     * (1.3) Sizes: each kind of text on a key (svg.ts TEXT_ROLES) and each graphic element (svg.ts
     * ELEM_ROLES: the icon, the badges, the graph, the gauge, the level bar) has a setting of its own,
     * a percentage 50-200 in steps of 5; none is 100 %. Shared by the plugin and the property inspector.
     */
    /** (1.3) The setting of each text role's size. */
    const TEXT_KEYS = {
        value: "textValue", name: "textName", room: "textRoom", detail: "textDetail", mode: "textMode", unit: "textUnit", badge: "textBadge",
    };
    /** (1.3) The setting of each element's size. */
    const ELEM_KEYS = {
        icon: "sizeIcon", badges: "sizeBadges", graph: "sizeGraph", meter: "sizeMeter", bar: "sizeBar",
    };
    /** Every size setting: the texts', then the elements'. */
    const SIZE_KEYS = [...Object.values(TEXT_KEYS), ...Object.values(ELEM_KEYS)];
    const TEXT_MIN = 50;
    const TEXT_MAX = 200;
    const TEXT_STEP = 5;
    /** (1.3) A size as stored: a whole multiple of 5 from 50 to 200, but 100 (the default) - else nothing. */
    function cleanTextSize(v) {
        if (typeof v !== "number" || !Number.isInteger(v) || v < TEXT_MIN || v > TEXT_MAX || v % TEXT_STEP !== 0 || v === 100)
            return undefined;
        return v;
    }
    /** The same rule for the elements' sizes. */
    const cleanSize = cleanTextSize;
    /** (1.3) Every size among some settings - the texts' and the elements' - by their keys (valid ones only, 100 left out). */
    function sizesOf(o) {
        const out = {};
        for (const k of SIZE_KEYS) {
            const v = cleanSize(o[k]);
            if (v !== undefined)
                out[k] = v;
        }
        return out;
    }
    /** (1.3) The factors a key draws its text at: its own sizes, else its action type's defaults, else 100 %. */
    function textScaleOf(own, defaults) {
        const k = {};
        for (const r of TEXT_ROLES) {
            const key = TEXT_KEYS[r];
            const v = cleanTextSize(own[key]) ?? cleanTextSize(defaults?.[key]) ?? 100;
            k[r] = v === 100 ? 1 : v / 100;
        }
        return k;
    }
    /** (1.3) The factors a key draws its elements at: its own sizes, else its action type's defaults, else 100 %. */
    function elemScaleOf(own, defaults) {
        const k = {};
        for (const r of ELEM_ROLES) {
            const key = ELEM_KEYS[r];
            const v = cleanSize(own[key]) ?? cleanSize(defaults?.[key]) ?? 100;
            k[r] = v === 100 ? 1 : v / 100;
        }
        return k;
    }

    /**
     * (1.4.3) Heating looks: a heated room (or a radiator head) on one key - its name readable at the top, the mode
     * it is on now ("eco", "max"), how far its valves are open and its temperature drawn behind - in twenty ways to
     * choose from (Reading and Thermostat keys, "Heating look"). Drawn only from the model; nothing here asks anything.
     */
    /** The looks by number (1..20), as the property inspector lists them. */
    const HEAT_LOOKS = [
        "Classic plus", "Valve pill", "Side bar", "Valve ring", "Header & footer", "Big valve", "Tinted", "Columns", "Arc around", "Radiator",
        "Colour header", "Minimal", "Glass card", "Half dial", "Wanted line", "Glyph tile", "Flame size", "Edge frame", "Two halves", "Neon",
    ];
    const HEAT_LOOK_MAX = HEAT_LOOKS.length;
    const GLYPH = { plan: "calendar", comfort: "sun", eco: "leaf", night: "moon", max: "flame", off: "power", manual: "hand", "by hand": "hand" };
    const COLOUR = { plan: P.info, comfort: P.warn, eco: P.ok, night: P.purple, max: P.orange, off: P.dim, manual: P.water, "by hand": P.water };
    /** A heating look's number from a setting: 1..20, else 0 (the key's usual look). */
    function heatLookOf(v) {
        const k = typeof v === "string" && v.trim() !== "" ? Number(v) : v;
        return typeof k === "number" && Number.isInteger(k) && k >= 1 && k <= HEAT_LOOK_MAX ? k : 0;
    }
    const VALVE = P.water;
    function points(h, x, y, w, ht0) {
        // (1.4.4) the graph at its size: taller or lower, its bottom where it was
        elemHeard("graph");
        const ht = Math.max(6, Math.min(ht0 * K.graph, y + ht0 - 4));
        y += ht0 - ht;
        const lo = Math.min(...h) - 0.3, hi = Math.max(...h) + 0.3;
        return h.map((v, i) => [x + (i / (h.length - 1)) * w, y + ht - ((v - lo) / (hi - lo)) * ht]);
    }
    function smooth(p) {
        let d = `M${n(p[0][0])} ${n(p[0][1])}`;
        for (let i = 1; i < p.length; i++) {
            const [x0, y0] = p[i - 1], [x1, y1] = p[i], mx = (x0 + x1) / 2;
            d += ` C${n(mx)} ${n(y0)} ${n(mx)} ${n(y1)} ${n(x1)} ${n(y1)}`;
        }
        return d;
    }
    const area = (p, bottom) => smooth(p) + ` L${n(p[p.length - 1][0])} ${n(bottom)} L${n(p[0][0])} ${n(bottom)} Z`;
    const grad$1 = (id, c, a1, a2) => `<linearGradient id="${id}" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="${c}" stop-opacity="${a1}"/><stop offset="1" stop-color="${c}" stop-opacity="${a2}"/></linearGradient>`;
    /** An arc in radians (0 = right, clockwise on screen). */
    function arc(cx, cy, r, a0, a1) {
        const p = (a) => [cx + r * Math.cos(a), cy + r * Math.sin(a)];
        const [x0, y0] = p(a0), [x1, y1] = p(a1);
        return `M${n(x0)} ${n(y0)} A${r} ${r} 0 ${a1 - a0 > Math.PI ? 1 : 0} 1 ${n(x1)} ${n(y1)}`;
    }
    function T$1(x, y, s, size, fill, weight = 600, anchor = "start", extra = "") {
        const t = text(x, y, s, { size, fill, weight, anchor });
        return extra ? t.replace("<text ", `<text ${extra} `) : t;
    }
    /** The biggest of `sizes` the word fits `w` at. */
    function sized$1(word, sizes, w, weight = 750) {
        const k = K.value;
        // (1.4.4) at the key's Value size; bigger, the usual sizes stay below as the fallbacks
        const all = k === 1 ? sizes : k > 1 ? [...new Set([...sizes.map((z) => z * k), ...sizes])].sort((a, b) => b - a) : sizes.map((z) => Math.max(6, z * k));
        for (const s of all)
            if (textWidth(word, s, weight) <= w)
                return s;
        return all[all.length - 1];
    }
    const K1 = { name: 1, value: 1, detail: 1, unit: 1, icon: 1, graph: 1, meter: 1, bar: 1, badges: 1 };
    let K = K1;
    let O = {};
    /** The width the badges chip takes from the top right (0: none), the names keep clear of it. */
    let CHIP = 0;
    const shown = (k) => O.info?.[k] ?? true;
    /** What shows the valve (a bar, a ring, a pill): drawn with its number, hidden with it. */
    const V = (svg) => (shown("detail") ? svg : "");
    /** The looks whose valve is a gauge (ring, arc, half dial, frame) or a level bar: their size rows. */
    const METER = [4, 9, 14, 18], BAR = [3, 5, 10, 12];
    /** Where a text may reach: the key's inner edges about its anchor. */
    function room$1(x, anchor) {
        return anchor === "start" ? 136 - x : anchor === "end" ? x - 8 : 2 * Math.min(x - 8, 136 - x);
    }
    /** A size times k; bigger, held to what still fits `w` (never below the size itself). */
    function grown(s, size, k, w, weight) {
        if (k === 1)
            return size;
        if (k < 1)
            return Math.max(6, size * k);
        for (let z = size * k; z > size; z -= 1)
            if (textWidth(s, z, weight) <= w)
                return z;
        return size;
    }
    /** A text of a role, its size scaled by that role's factor. */
    function TR(k, x, y, s, size, fill, weight = 600, anchor = "start", extra = "", w) {
        return T$1(x, y, s, grown(s, size, k, Math.min(room$1(x, anchor), w ?? 999), weight), fill, weight, anchor, extra);
    }
    /** The name at the top, fitted to `w` at its size (bigger only as far as it still fits whole). */
    function TN(x, px, py, size, w, fill, weight = 650, anchor = "start") {
        if (!shown("name") || !x.m.name)
            return "";
        // at the top, clear of the badges chip
        // (a centred name moves to the left edge: it keeps the most of its width)
        if (CHIP && py < 50 && anchor === "middle") {
            anchor = "start";
            px = Math.max(12, px - w / 2);
        }
        if (CHIP && py < 50 && anchor === "start")
            w = Math.min(w, 136 - CHIP - px);
        const z = grown(x.m.name, size, K.name, w, weight), how = O.fit ?? "cut";
        if (how === "fit") {
            const f = fitSize(x.m.name, [z, z * 0.9, z * 0.8, z * 0.7, z * 0.6, z * 0.5], w, weight);
            return T$1(px, py, f.text, f.size, fill, weight, anchor);
        }
        if (how === "wrap") {
            const l = nameLines(x.m.name, "wrap", z, w, weight, 2);
            if (l.lines.length > 1) {
                // two lines: the second where the one was, the first above it (kept on the key)
                const lh = l.size * 1.05, y1 = Math.max(l.size * 0.8 + 3, py - lh);
                return T$1(px, y1, l.lines[0], l.size, fill, weight, anchor) + T$1(px, y1 + lh, l.lines[1], l.size, fill, weight, anchor);
            }
            return T$1(px, py, l.lines[0] ?? x.m.name, l.size, fill, weight, anchor);
        }
        return T$1(px, py, fit(x.m.name, z, w, weight), z, fill, weight, anchor);
    }
    /** The mode's word (hidden when the key hides its state or its mode). */
    function TW(x, y, s, size, fill, weight = 600, anchor = "start", extra = "") {
        return shown("state") && shown("mode") ? T$1(x, y, s, size, fill, weight, anchor, extra) : "";
    }
    /** The valve's number (the key's second value: Detail), hidden with it. */
    function TV(x, y, s, size, fill, weight = 600, anchor = "start", extra = "", w) {
        return shown("detail") ? TR(K.detail, x, y, s, size, fill, weight, anchor, extra, w) : "";
    }
    /** The small word beside the valve ("valve", "%"): the key's Unit size. */
    function TU(x, y, s, size, fill, weight = 600, anchor = "start", extra = "", w) {
        return shown("detail") ? TR(K.unit, x, y, s, size, fill, weight, anchor, extra, w) : "";
    }
    /** An icon at the icon size, grown about its middle. */
    function icon(name, x, y, size, stroke, width) {
        if (!shown("icon"))
            return "";
        elemHeard("icon");
        if (K.icon === 1)
            return icon$1(name, x, y, size, stroke, width);
        const z = size * K.icon;
        return icon$1(name, x + (size - z) / 2, y + (size - z) / 2, z, stroke, width);
    }
    /** One of the twenty looks (1..20) for this model. */
    function renderHeatLook(look, m, sz = {}) {
        const t = sz.ts, e = sz.es;
        // the mode is the key's value (and its mode / preset); as in Classic, a text grows only so far
        K = {
            name: t?.name ?? 1, value: Math.min(1.8, (t?.value ?? 1) * (t?.mode ?? 1)), detail: Math.min(1.5, t?.detail ?? 1), unit: Math.min(1.6, t?.unit ?? 1),
            icon: Math.min(1.4, e?.icon ?? 1), graph: e?.graph ?? 1, meter: e?.meter ?? 1, bar: e?.bar ?? 1, badges: Math.min(1.5, e?.badges ?? 1),
        };
        O = sz;
        CHIP = chipWidth(m);
        try {
            return drawLook(look, m);
        }
        finally {
            K = K1;
            O = {};
            CHIP = 0;
        }
    }
    function drawLook(look, m) {
        const k = heatLookOf(look) || 1;
        if (shown("detail")) {
            if (METER.includes(k))
                elemHeard("meter");
            if (BAR.includes(k))
                elemHeard("bar");
        }
        const mode = m.mode.trim().toLowerCase();
        const word = !m.online ? "offline" : mode || "—";
        const c = !m.online ? P.crit : (mode === "off" ? O.offAccent : O.accent) ?? COLOUR[mode] ?? P.info;
        const v = m.online && m.valve !== null && Number.isFinite(m.valve) ? Math.max(0, Math.min(100, Math.round(m.valve))) : null;
        const h = m.history.filter((x) => Number.isFinite(x)).slice(-40);
        const ctx = {
            m, c, word, Word: word.charAt(0).toUpperCase() + word.slice(1), glyph: m.online ? keyGlyph(GLYPH[mode] ?? "thermo") : "wifiOff",
            v: v ?? 0, vs: v === null ? "—" : `${v} %`, vn: v === null ? "—" : String(v), h: h.length >= 2 && shown("graph") ? h : null,
        };
        const [body, defs, bg] = LOOKS$1[k - 1](ctx);
        return svgDoc(144, 144, `<rect width="144" height="144" fill="${bg ?? P.bg}"/>` + body + marks(m), defs);
    }
    /** (1.4.4) The key's badges in a small chip in the top right corner, over the look (the Badges size). */
    function markList(m) {
        const list = [];
        if (m.allowed === false)
            list.push(["lock", P.crit]);
        if (shown("battery") && typeof m.battery === "number" && m.battery <= 20)
            list.push(["battery", m.battery <= 10 ? P.crit : P.warn]);
        if (m.hold)
            list.push(["hand", P.dim]);
        if (m.taken)
            list.push(["person", P.warn]);
        return list;
    }
    const S0 = 14, GAP = 4, PAD = 4;
    function chipWidth(m) {
        const l = markList(m).length;
        return l ? (l * S0 + (l - 1) * GAP + 2 * PAD) * Math.min(1.5, O.es?.badges ?? 1) + 4 : 0;
    }
    function marks(m) {
        const list = markList(m);
        if (!list.length)
            return "";
        const k = K.badges, s0 = S0, gap = GAP, pad = PAD, w = list.length * s0 + (list.length - 1) * gap + 2 * pad, h = s0 + 2 * pad;
        let g = `<rect x="${n(140 - w)}" y="4" width="${n(w)}" height="${n(h)}" rx="${n(h / 2)}" fill="${P.bg}" fill-opacity=".88" stroke="${P.line}"/>`;
        list.forEach(([name, c], i) => (g += icon$1(name, 140 - w + pad + i * (s0 + gap), 4 + pad, s0, c, 2)));
        return k === 1 ? g : `<g transform="matrix(${n(k)} 0 0 ${n(k)} ${n(140 * (1 - k))} ${n(4 * (1 - k))})">${g}</g>`;
    }
    const graphArea = (x, y, ht, bottom = 144, a1 = 0.28, a2 = 0.02, line = 0, w = 144, x0 = 0) => {
        if (!x.h)
            return ["", ""];
        const p = points(x.h, x0, y, w, ht);
        return [`<path d="${area(p, bottom)}" fill="url(#hg)"/>` + (line ? `<path d="${smooth(p)}" stroke="${x.c}" stroke-opacity="${line}" stroke-width="2" fill="none"/>` : ""), grad$1("hg", x.c, a1, a2)];
    };
    const graphLine = (x, y, ht, stroke, op, extra = "", w = 144, x0 = 0) => x.h ? `<path d="${smooth(points(x.h, x0, y, w, ht))}" stroke="${stroke}" stroke-opacity="${op}" stroke-width="2" fill="none" ${extra}/>` : "";
    const LOOKS$1 = [
        // 1 Classic plus
        (x) => {
            const [g, d] = graphArea(x, 70, 60, 144, 0.28, 0.02, 0.45);
            return [g + icon(x.glyph, 12, 12, 18, x.c, 2) + TN(x, 36, 27, 16, 96, P.text, 650)
                    + TW(12, 84, x.word, sized$1(x.word, [42, 36, 30, 24, 19], 122), x.c, 750, "start", 'letter-spacing="-0.5"')
                    + V(icon("drop", 12, 112, 16, VALVE, 2)) + TV(32, 126, x.vs, 18, P.text, 700), d];
        },
        // 2 Valve pill
        (x) => {
            const [g, d] = graphArea(x, 86, 50, 144, 0.32, 0, 0.7);
            return [g + TN(x, 12, 28, 17, 120, P.text, 650)
                    + V(`<rect x="80" y="38" width="54" height="22" rx="11" fill="${VALVE}" fill-opacity=".16" stroke="${VALVE}" stroke-opacity=".5"/>`) + TV(107, 54, x.vs.replace(" ", ""), 14, VALVE, 700, "middle", "", 46)
                    + TW(12, 94, x.Word, sized$1(x.Word, [36, 30, 25, 20], 122), x.c, 750), d];
        },
        // 3 Side bar
        (x) => {
            const [g, d] = graphArea(x, 80, 56, 144, 0.3, 0.02, 0, 124), hh = 112 * x.v / 100;
            const bw = Math.min(16, 8 * K.bar), bx = 136 - bw;
            return [g + V(`<rect x="${n(bx)}" y="16" width="${n(bw)}" height="112" rx="${n(bw / 2)}" fill="${P.line}"/>` + (hh > 0 ? `<rect x="${n(bx)}" y="${n(16 + 112 - hh)}" width="${n(bw)}" height="${n(Math.max(bw, hh))}" rx="${n(bw / 2)}" fill="${VALVE}"/>` : ""))
                    + TN(x, 12, 28, 16, 110, P.text, 650) + TW(12, 78, x.word, sized$1(x.word, [40, 34, 28, 22, 18], 110), x.c, 750) + TV(12, 124, x.vs === "—" ? "—" : x.vs + " open", 14, P.dim, 650), d];
        },
        // 4 Valve ring
        (x) => {
            const [g, d] = graphArea(x, 88, 48);
            const a0 = -Math.PI / 2, a1 = a0 + (x.v / 100) * Math.PI * 2 - (x.v >= 100 ? 0.001 : 0);
            return [g + TN(x, 12, 28, 16, 120, P.text, 650) + TW(12, 76, x.word, sized$1(x.word, [34, 29, 24, 20], 122), x.c, 750)
                    + V(`<circle cx="112" cy="110" r="20" stroke="${P.line}" stroke-width="${n(Math.min(12, 5 * K.meter))}" fill="${P.bg}" fill-opacity=".7"/>` + (x.v > 0 ? `<path d="${arc(112, 110, 20, a0, a1)}" stroke="${VALVE}" stroke-width="${n(Math.min(12, 5 * K.meter))}" fill="none" stroke-linecap="round"/>` : ""))
                    + TV(112, 115, x.vn, x.vn.length > 2 ? 13 : 14, P.text, 700, "middle", "", 30), d];
        },
        // 5 Header & footer
        (x) => {
            const [g, d] = x.h ? graphArea(x, 40, 60, 112, 0.25, 0.02, 0.5) : ["", ""], fb = Math.min(20, 8 * K.bar);
            return [g + `<rect width="144" height="38" fill="${P.panel2}"/>` + TN(x, 72, 25, 17, 128, P.text, 650, "middle")
                    + TW(72, 86, x.word, sized$1(x.word, [38, 32, 27, 22], 128), x.c, 750, "middle")
                    + `<rect y="112" width="144" height="32" fill="${P.panel2}"/>` + V(`<rect x="12" y="${n(128 - fb / 2)}" width="68" height="${n(fb)}" rx="${n(fb / 2)}" fill="${P.line}"/>`
                    + (x.v > 0 ? `<rect x="12" y="${n(128 - fb / 2)}" width="${n(Math.max(fb, 68 * x.v / 100))}" height="${n(fb)}" rx="${n(fb / 2)}" fill="${VALVE}"/>` : ""))
                    + TV(132, 133, x.vs.replace(" ", ""), 15, P.text, 700, "end", "", 44), d];
        },
        // 6 Big valve
        (x) => {
            // the mode in its pill at the Value size (the pill grows with it, to 20 px)
            const ws = K.value < 1 ? 14 * K.value : grown(x.word, 14, K.value, 92, 700), wz = Math.min(20, ws), ph = Math.max(16, wz + 8);
            const cw = textWidth(x.word, wz, 700);
            const big = x.vn, bs = big.length > 2 ? 40 : 44;
            return [graphLine(x, 92, 44, x.c, 0.55) + TN(x, 12, 28, 16, 120, P.text, 650)
                    + (shown("state") && shown("mode") ? `<rect x="12" y="${n(49 - ph / 2)}" width="${n(Math.min(120, cw + 30))}" height="${n(ph)}" rx="${n(ph / 2)}" fill="${x.c}" fill-opacity=".18"/>` + icon(x.glyph, 17, 42, 14, x.c, 2) : "") + TW(34, 49 + wz * 0.36, fit(x.word, wz, 92, 700), wz, x.c, 700)
                    + TV(12, 112, big, bs, P.text, 750, "start", "", 96) + (big !== "—" ? TU(16 + textWidth(big, grown(big, bs, K.detail, 96, 750), 750), 112, "%", 20, P.dim, 650) : ""), ""];
        },
        // 7 Tinted
        (x) => [`<rect width="144" height="144" fill="url(#hg)"/>` + graphLine(x, 82, 50, X.white, 0.35)
                + TN(x, 12, 28, 17, 120, P.text, 650) + TW(12, 80, x.Word, sized$1(x.Word, [36, 30, 25, 20], 122), X.white, 750)
                + TV(12, 128, x.vs, 18, X.white, 700, "start", "", 58) + TU(132, 128, "valve", 13, X.white, 600, "end", 'fill-opacity=".7"', 54), grad$1("hg", x.c, 0.55, 0.12)],
        // 8 Columns
        (x) => {
            let bars = "";
            if (x.h) {
                elemHeard("graph");
                const h = x.h.filter((_, i) => i % 2 === 0), lo = Math.min(...h) - 0.4, hi = Math.max(...h, lo + 0.5);
                bars = h.map((v, i) => { const bh = 8 + Math.min(120, 46 * K.graph) * (v - lo) / (hi - lo); return `<rect x="${n(2 + i * (140 / h.length))}" y="${n(140 - bh)}" width="${n(Math.max(2, 140 / h.length - 2))}" height="${n(bh)}" rx="1.5" fill="${x.c}" fill-opacity="${n(0.12 + 0.25 * i / h.length)}"/>`; }).join("");
            }
            const vt = x.vs.replace(" ", ""), ve = 132 - CHIP, vz = shown("detail") ? grown(vt, 14, K.detail, 40, 700) : 0;
            const ix = shown("detail") ? ve - textWidth(vt, vz, 700) - 17 : 132;
            return [bars + TN(x, 12, 28, 16, ix - 18, P.text, 650) + TW(12, 76, x.word, sized$1(x.word, [38, 32, 27, 22], 122), x.c, 750)
                    + V(icon("drop", ix, 14, 14, VALVE, 2)) + TV(ve, 26, vt, 14, VALVE, 700, "end", "", 40), ""];
        },
        // 9 Arc around
        (x) => {
            const a0 = Math.PI * 0.75, a1 = a0 + Math.PI * 1.5 * x.v / 100;
            const sw = n(Math.min(14, 6 * K.meter));
            return [V(`<path d="${arc(72, 76, 60, Math.PI * 0.75, Math.PI * 2.25)}" stroke="${P.line}" stroke-width="${sw}" fill="none" stroke-linecap="round"/>`
                    + (x.v > 0 ? `<path d="${arc(72, 76, 60, a0, Math.max(a0 + 0.01, a1))}" stroke="${VALVE}" stroke-width="${sw}" fill="none" stroke-linecap="round"/>` : ""))
                    + graphLine(x, 84, 30, x.c, 0.5, "", 88, 28)
                    + TN(x, 72, 48, 15, 84, P.text, 650, "middle") + TW(72, 84, x.word, sized$1(x.word, [30, 25, 21, 17], 96), x.c, 750, "middle") + TV(72, 136, x.vs, 15, VALVE, 700, "middle"), ""];
        },
        // 10 Radiator
        (x) => {
            const [g, d] = graphArea(x, 30, 40, 76, 0.22, 0), lit = Math.round(5 * x.v / 100);
            let r = "";
            const fw = Math.min(10, 8 * K.bar), fh = Math.min(48, 40 * K.bar);
            for (let i = 0; i < 5; i++)
                r += `<rect x="${n(78 + i * 11 + (8 - fw) / 2)}" y="${n(128 - fh)}" width="${n(fw)}" height="${n(fh)}" rx="${n(fw / 2)}" fill="${i < lit ? x.c : P.line}" fill-opacity="${i < lit ? 0.9 : 1}"/>`;
            return [g + TN(x, 12, 28, 16, 120, P.text, 650) + TW(12, 74, x.word, sized$1(x.word, [34, 29, 24, 20], 122), x.c, 750)
                    + V(r) + TV(12, 126, x.vs.replace(" ", ""), x.vs.length > 4 ? 19 : 22, P.text, 700, "start", "", 60), d];
        },
        // 11 Colour header
        (x) => {
            const [g, d] = graphArea(x, 82, 52, 144, 0.22, 0);
            return [`<rect width="144" height="40" fill="${x.c}"/>` + TN(x, 12, 27, 17, 94, P.bg, 700) + icon(x.glyph, 112, 11, 18, P.bg, 2.2)
                    + g + TW(12, 84, x.Word, sized$1(x.Word, [32, 27, 22, 18], 122), x.c, 750) + TV(132, 128, x.vs.replace(" ", ""), 18, P.text, 700, "end", "", 60) + TU(12, 128, "valve", 13, P.dim, 600, "start", "", 54), d];
        },
        // 12 Minimal
        (x) => [graphLine(x, 40, 70, x.c, 0.22, 'stroke-dasharray="1 4" stroke-linecap="round"')
                + TN(x, 72, 26, 16, 128, P.dim, 650, "middle") + TW(72, 94, x.word, sized$1(x.word, [48, 40, 33, 27, 22], 130, 800), x.c, 800, "middle", 'letter-spacing="-1"')
                + V(`<rect x="0" y="${n(144 - Math.min(14, 6 * K.bar))}" width="144" height="${n(Math.min(14, 6 * K.bar))}" fill="${P.line}"/><rect x="0" y="${n(144 - Math.min(14, 6 * K.bar))}" width="${n(144 * x.v / 100)}" height="${n(Math.min(14, 6 * K.bar))}" fill="${VALVE}"/>`) + TV(72, 128, x.vs === "—" ? "—" : x.vs + " open", 13, P.text, 650, "middle"), ""],
        // 13 Glass card
        (x) => {
            const [g, d] = graphArea(x, 20, 110, 144, 0.45, 0.05, 0.8);
            return [g + `<rect x="10" y="44" width="124" height="60" rx="14" fill="${P.panel}" fill-opacity=".82" stroke="${X.white}" stroke-opacity=".08"/>`
                    + TN(x, 72, 28, 16, 128, P.text, 650, "middle") + TW(72, 84, x.word, sized$1(x.word, [30, 25, 21, 17], 112), x.c, 750, "middle") + TV(72, 130, x.vs, 16, P.text, 700, "middle"), d];
        },
        // 14 Half dial
        (x) => {
            const [g, d] = graphArea(x, 36, 36, 76, 0.22, 0), a0 = Math.PI, a1 = Math.PI + Math.PI * x.v / 100;
            return [g + TN(x, 12, 26, 16, 120, P.text, 650) + TW(12, 66, x.word, sized$1(x.word, [28, 24, 20, 17], 122), x.c, 750)
                    + V(`<path d="${arc(72, 134, 40, Math.PI, Math.PI * 2)}" stroke="${P.line}" stroke-width="${n(Math.min(16, 8 * K.meter))}" fill="none" stroke-linecap="round"/>`
                        + (x.v > 0 ? `<path d="${arc(72, 134, 40, a0, Math.max(a0 + 0.01, a1))}" stroke="${VALVE}" stroke-width="${n(Math.min(16, 8 * K.meter))}" fill="none" stroke-linecap="round"/>` : ""))
                    + TV(72, 132, x.vs.replace(" ", ""), 18, P.text, 700, "middle", "", 56), d];
        },
        // 15 Wanted line
        (x) => {
            let g = "", d = "";
            if (x.h) {
                const w = shown("target") && x.m.wanted !== null && Number.isFinite(x.m.wanted) ? x.m.wanted : null;
                const lo = Math.min(...x.h) - 0.5, hi = Math.max(...x.h, w !== null ? Math.min(w, Math.max(...x.h) + 2) : -Infinity) + 0.5;
                const yy = (v) => 132 - (Math.max(lo, Math.min(v, hi)) - lo) / (hi - lo) * 64;
                const p = x.h.map((v, i) => [i * 144 / (x.h.length - 1), yy(v)]), last = p[p.length - 1];
                g = `<path d="${area(p, 144)}" fill="url(#hg)"/>` + (w !== null ? `<line x1="0" x2="144" y1="${n(yy(w))}" y2="${n(yy(w))}" stroke="${x.c}" stroke-dasharray="4 4" stroke-opacity=".7"/>` : "")
                    + `<path d="${smooth(p)}" stroke="${P.text}" stroke-opacity=".6" stroke-width="1.8" fill="none"/><circle cx="${n(last[0] - 3)}" cy="${n(last[1])}" r="3.5" fill="${P.text}"/>`;
                d = grad$1("hg", x.c, 0.2, 0);
            }
            const vt = x.vs.replace(" ", ""), ve = 132 - CHIP, vw = shown("detail") ? textWidth(vt, grown(vt, 15, K.detail, 44, 700), 700) + 10 : 0;
            return [g + TN(x, 12, 26, 16, Math.min(122, ve - vw - 12), P.text, 650) + TW(12, 60, x.word, sized$1(x.word, [28, 24, 20, 17], 122), x.c, 750) + TV(ve, 26, vt, 15, VALVE, 700, "end", "", 44), d];
        },
        // 16 Glyph tile
        (x) => {
            const [g, d] = graphArea(x, 96, 40, 144, 0.25, 0);
            return [g + TN(x, 12, 28, 17, 120, P.text, 650)
                    + `<rect x="12" y="42" width="44" height="44" rx="12" fill="${x.c}" fill-opacity=".18"/>` + icon(x.glyph, 21, 51, 26, x.c, 2.2)
                    + TV(132, 74, x.vn, x.vn.length > 2 ? 30 : 34, P.text, 750, "end", "", 66) + TU(132, 90, "% valve", 11, P.dim, 600, "end", "", 66) + TW(12, 112, fit(x.Word, Math.min(30, K.value < 1 ? 20 * K.value : grown(x.Word, 20, K.value, 120, 700)), 120, 700), Math.min(30, K.value < 1 ? 20 * K.value : grown(x.Word, 20, K.value, 120, 700)), x.c, 700), d];
        },
        // 17 Flame size
        (x) => {
            const [g, d] = graphArea(x, 92, 44, 144, 0.2, 0), s = 18 + 26 * x.v / 100;
            return [g + TN(x, 12, 28, 16, 120, P.text, 650) + TW(12, 72, x.word, sized$1(x.word, [34, 29, 24, 20], 122), x.c, 750)
                    + V(icon("flame", 126 - s, 134 - s, s, x.v > 0 ? P.orange : P.muted, 2.2)) + TV(12, 126, x.vs.replace(" ", ""), 18, P.text, 700, "start", "", 76), d];
        },
        // 18 Edge frame
        (x) => {
            const [g, d] = graphArea(x, 84, 46, 138, 0.22, 0, 0, 132, 6);
            const fw = Math.min(10, 5 * K.meter), fo = 1.5 + fw / 2, fs = 144 - 2 * fo;
            return [g + V(`<rect x="${n(fo)}" y="${n(fo)}" width="${n(fs)}" height="${n(fs)}" rx="22" fill="none" stroke="${P.line}" stroke-width="${n(fw)}"/>`
                    + (x.v > 0 ? `<rect x="${n(fo)}" y="${n(fo)}" width="${n(fs)}" height="${n(fs)}" rx="22" fill="none" stroke="${VALVE}" stroke-width="${n(fw)}" pathLength="100" stroke-dasharray="${x.v} 100"/>` : ""))
                    + TN(x, 72, 34, 16, 116, P.text, 650, "middle") + TW(72, 80, x.word, sized$1(x.word, [34, 29, 24, 20], 116), x.c, 750, "middle") + TV(72, 122, x.vs, 16, P.text, 700, "middle"), d];
        },
        // 19 Two halves
        (x) => {
            const [g, d] = graphArea(x, 92, 44, 144, 0.25, 0, 0.6);
            return [g + TN(x, 72, 26, 17, 128, P.text, 650, "middle") + `<line x1="72" x2="72" y1="40" y2="86" stroke="${P.line}" stroke-width="2"/>`
                    + icon(x.glyph, 27, 40, 18, x.c, 2) + TW(36, 80, x.word, sized$1(x.word, [19, 16, 13, 11], 62), x.c, 750, "middle")
                    + V(icon("drop", 99, 40, 18, VALVE, 2)) + TV(108, 80, x.vs.replace(" ", ""), 19, P.text, 750, "middle", "", 60), d];
        },
        // 20 Neon
        (x) => [graphLine(x, 112, 26, x.c, 1, 'filter="url(#hglow)"')
                + TN(x, 72, 28, 16, 128, P.text, 650, "middle") + TW(72, 74, x.word, sized$1(x.word, [38, 32, 27, 22], 130, 800), x.c, 800, "middle", 'filter="url(#hglow)"')
                + TV(72, 104, x.vs, 15, VALVE, 700, "middle", 'filter="url(#hglow)"'),
            `<filter id="hglow" x="-30%" y="-30%" width="160%" height="160%"><feGaussianBlur stdDeviation="2.2" result="b"/><feMerge><feMergeNode in="b"/><feMergeNode in="SourceGraphic"/></feMerge></filter>`, X.night],
    ];

    /**
     * (1.3.6) Watts, said one way on every key: a socket's, a light's, a scene's devices' together, the
     * house's, a computed value of power. One formatter; the user picks how it says them, for every key
     * (the plugin's global settings) and per key (its own choice wins):
     *  - decimals: "auto" - one below 10 W, none from there ("4.2 W", "87 W", "262 W"; "0 W", never
     *    "0.0"); "none" - whole watts ("4 W"); "one" - always one ("4.2 W", "87.4 W", "1.8 kW"); kilowatts
     *    otherwise keep three figures ("1.84 kW", "12.3 kW") - "2 kW" for 1840 W would say too little;
     *  - unit: "small" - the W after the number, smaller and grey (where a key draws a big number;
     *    in a line of small text it is that text's size); "same" - "4.2 W" all one size; "hidden" -
     *    the number alone;
     *  - kW: "auto" - from 1000 W in kW ("1.23 kW", "12.3 kW", "123 kW"); "never" - always W ("1234 W").
     * Other parts of the plugin call formatWatts / wattsParts / wattsText and nothing else.
     */
    const POWER_DECIMALS = ["auto", "none", "one"];
    const POWER_UNITS = ["small", "same", "hidden"];
    const POWER_KWS = ["auto", "never"];
    /** As every key says watts unless the user chose otherwise: the look most keys had. */
    const POWER_STYLE_DEFAULT = Object.freeze({ decimals: "auto", unit: "small", kw: "auto" });
    /** The style a key draws with: its own choices over every key's, over the default. */
    function powerStyleOf(own, global) {
        return { ...POWER_STYLE_DEFAULT, ...(global ?? {}), ...(own ?? {}) };
    }
    /** A number with `d` decimals, never "-0". */
    function fixed(v, d) {
        const r = Number(v.toFixed(d));
        return (Object.is(r, -0) ? 0 : r).toFixed(d);
    }
    /** The number and its unit word ("W" / "kW"); null watts: "—" and no unit. */
    function formatWatts(w, style = POWER_STYLE_DEFAULT) {
        if (w === null || w === undefined || !Number.isFinite(w))
            return { num: "—", unit: "" };
        // the watts as they would be shown: rounded first, so 999.6 W is 1000 W - and so 1.00 kW
        const wd = style.decimals === "one" ? 1 : style.decimals === "none" ? 0 : Math.abs(w) < 9.95 ? 1 : 0;
        const shown = Number(fixed(w, wd));
        if (style.kw === "auto" && Math.abs(shown) >= 1000) {
            const k = w / 1000;
            // kilowatts keep three figures ("1.84 kW", "12.3 kW", "123 kW") - "None" is whole watts, and "2 kW" for
            // 1840 W would say less than the key knows; "One" is one decimal in kW as in W
            let d = style.decimals === "one" ? 1 : Math.abs(k) < 9.995 ? 2 : Math.abs(k) < 99.95 ? 1 : 0;
            // 9.999 kW is "10.0 kW", not "10.00 kW": the band of the rounded value
            if (style.decimals !== "one" && d > 0 && Math.abs(Number(fixed(k, d))) >= (d === 2 ? 10 : 100))
                d -= 1;
            return { num: fixed(k, d), unit: "kW" };
        }
        if (style.decimals === "auto" && shown === 0)
            return { num: "0", unit: "W" };
        return { num: fixed(w, wd), unit: "W" };
    }
    /**
     * The words a key draws as its big value and its unit: "small" - the two apart (the unit drawn
     * smaller and grey); "same" - one string, the unit in it; "hidden" - the number alone.
     */
    function wattsParts(w, style = POWER_STYLE_DEFAULT) {
        const f = formatWatts(w, style);
        if (!f.unit || style.unit === "hidden")
            return { value: f.num, unit: "" };
        if (style.unit === "same")
            return { value: f.num + " " + f.unit, unit: "" };
        return { value: f.num, unit: f.unit };
    }
    /** The watts as one line of text ("4.2 W", or "4.2" with the unit hidden). */
    function wattsText(w, style = POWER_STYLE_DEFAULT) {
        const f = formatWatts(w, style);
        return f.unit && style.unit !== "hidden" ? f.num + " " + f.unit : f.num;
    }
    /**
     * The watts as one value a key draws wherever it puts it: with "W small, grey" the number, the unit mark
     * and the unit (svg.ts draws the unit smaller and grey, right after the number, in every look); with "W
     * same size" "4.2 W"; hidden, "4.2".
     */
    function wattsLabel(w, style = POWER_STYLE_DEFAULT) {
        const f = formatWatts(w, style);
        if (!f.unit || style.unit === "hidden")
            return f.num;
        return f.num + (style.unit === "same" ? " " : UNIT_MARK) + f.unit;
    }
    const WATTS_RE = /^([-+]?\d[\d.,]*)\s?(k?)W$/;
    /** Whether a value text says watts: "42 W", "1.2 kW" (what ZIGMon writes for a socket's or light's power). */
    function saysWatts(t) {
        return typeof t === "string" && WATTS_RE.test(t.trim());
    }
    /** The watts a value text says ("4.3 W" 4.3, "4,3 W" 4.3, "1.2 kW" 1200); null for anything else (a temperature, "on", "47 %"). */
    function wattsIn(t) {
        const m = typeof t === "string" ? WATTS_RE.exec(t.trim()) : null;
        if (!m)
            return null;
        let num = m[1];
        // "1,234.5" - thousands; "4,3" - a decimal comma
        num = num.includes(".") ? num.replace(/,/g, "") : num.replace(",", ".");
        const v = Number(num);
        return Number.isFinite(v) ? (m[2] ? v * 1000 : v) : null;
    }

    /** (1.3) The action types (as the views name them) that may have default sizes. */
    const ACTION_KINDS = ["control", "reading", "thermostat", "dimmer", "blinds", "scene", "status", ...NEW_KINDS, "computed", ...TV_KINDS];
    /** (1.3.6) A Scene key's state, as the inspector offers it. */
    const SCENE_STATES = ["run", "control", "hidden"];
    /** (1.3.5) What a Scene key may show in its middle besides its own picture. */
    const SCENE_SHOWS = ["power"];
    /** (1.3) The SMS key's modes, and the item each one is. */
    const SMS_MODES = ["last", "compose", "status"];
    const TIMER_MOST = 720;
    /** (1.3) The hush a held SMS status key sets. */
    const MUTE_MINUTES = [15, 30, 60, 120, 240];
    const AWAY_MOST = 20;
    /** (1.3.4) The wait after a press taken during which another is ignored; null when switched off (the default). */
    function debounceOf(s) {
        return s.debounce === true ? s.debounceMs ?? DEBOUNCE_DEFAULT : null;
    }
    const SMS_TO_MOST = 20;
    /** (1.4.2) Pick, hold to set: the seconds the mode offered stays (default, bounds), and how long a hold sets it. */
    const PICK_SECONDS = 5;
    const PICK_SECONDS_MIN = 2;
    const PICK_SECONDS_MAX = 30;
    const PICK_HOLD_MS = 900;
    /** The modes of a heated room, as the dashboard names them; a press may set one outright. */
    const ROOM_MODES = ["plan", "comfort", "eco", "night", "max", "off", "manual"];
    const PRESS = ["toggle", "on", "off", "run", "open", "close", "stop", "unlock", "lock", "refresh", "press", "cycle", "mode", "preset", "boost", "openclose", "details",
        // (1.4.2) Thermostat: a press offers the next mode over the key, a hold sets it
        "pick",
        ...ROOM_MODES.map((m) => "set:" + m),
        // (1.3) a Control key on a switch: on for `minutes`, a press again cancels it
        "timer",
        // (1.3.3) a Light key: brighter, dimmer, warmer, cooler, full, night, white, or one brightness / colour temperature / colour
        ...LIGHT_PRESSES];
    const THEME_IDS = ["classic", "minimal", "bigvalue", "fill", "neon", "ring", "split", "glass", "label", "dot", "light", "contrast",
        "huge", "pill", "orb", "tile", "gauge", "bars", "wave", "aurora", "outline", "mono",
        "diagonal", "hex", "stripe", "switch", "lcd", "dial", "ticket", "bubble", "frame", "shadow", "line", "tube", "stamp", "pastel", "carbon", "grid", "tab", "rise", "spot", "button",
        // (1.3) the name-first looks
        "namebar", "caption", "led", "tworows", "plate", "ticker", "card", "halves", "stacked", "corner", "lined", "terminal", "marquee", "widget", "sign", "note", "pass", "glow"];
    const ACCENT_IDS = ["blue", "green", "amber", "red", "purple", "orange", "teal", "pink", "yellow", "silver",
        "indigo", "sky", "cyan", "mint", "lime", "gold", "peach", "coral", "rose", "magenta", "lavender", "brown", "slate", "white"];
    /** (1.3) A colour setting: one of ACCENT_IDS, or exactly "#RRGGBB" (uppercased); anything else is dropped. */
    function cleanColourSetting(v) {
        if (typeof v !== "string")
            return undefined;
        if (ACCENT_IDS.includes(v))
            return v;
        return cleanHex(v) ?? undefined;
    }
    const NAME_FITS = ["cut", "fit", "wrap"];
    const SPANS = [3600, 6 * 3600, 24 * 3600, 7 * 86400];
    const LABEL_MOST = 40;
    const SHOW$1 = ["showIcon", "showName", "showState", "showDetail", "showMode", "showGraph", "showBattery", "showScale", "showTarget", "hold", "byHand",
        "countdownFrame", "countdownText"];
    /** (1.3) The values Next mode / Next preset goes round: at most 16 distinct words of the item's own values. */
    function cleanCycleOnly(v) {
        if (typeof v !== "string" || v.length > 400)
            return "";
        const out = [];
        for (const t of v.split(",")) {
            const w = t.trim();
            if (/^[A-Za-z0-9_+-]{1,24}$/.test(w) && !out.includes(w) && out.length < 16)
                out.push(w);
        }
        return out.join(",");
    }
    /** A label as the user typed it: no control or direction characters, spaces folded, at most LABEL_MOST characters. */
    function cleanLabel(v) {
        if (typeof v !== "string")
            return "";
        const t = v.replace(/[\u0000-\u001f\u007f-\u009f​-‏‪-‮⁦-⁩﻿￾￿]/g, " ").replace(/\s+/g, " ").trim();
        return [...t].slice(0, LABEL_MOST).join("").trim();
    }
    function finiteOrNull(v) {
        if (v === "" || v === null || v === undefined)
            return null;
        const n = typeof v === "number" ? v : Number(v);
        return Number.isFinite(n) ? n : null;
    }
    function normalizeAction(raw) {
        const o = raw && typeof raw === "object" && !Array.isArray(raw) ? raw : {};
        const s = {};
        if (typeof o.item === "string" && o.item.length > 0 && o.item.length <= 160)
            s.item = o.item;
        if (typeof o.press === "string" && PRESS.includes(o.press))
            s.press = o.press;
        const step = finiteOrNull(o.step);
        if (step !== null && step > 0 && step <= 1000)
            s.step = step;
        const ps = finiteOrNull(o.pickSeconds);
        if (ps !== null && Number.isInteger(ps) && ps >= PICK_SECONDS_MIN && ps <= PICK_SECONDS_MAX)
            s.pickSeconds = ps;
        if (o.thermoShow === "mode")
            s.thermoShow = "mode";
        {
            const k = heatLookOf(o.heatLook);
            if (k)
                s.heatLook = k;
        }
        const only = cleanCycleOnly(o.cycleOnly);
        if (only)
            s.cycleOnly = only;
        const label = cleanLabel(o.label);
        if (label)
            s.label = label;
        for (const k of ["warnBelow", "warnAbove", "critBelow", "critAbove"]) {
            const n = finiteOrNull(o[k]);
            if (n !== null)
                s[k] = n;
        }
        const d = finiteOrNull(o.decimals);
        if (d !== null && d >= -1 && d <= 3)
            s.decimals = Math.round(d);
        if (typeof o.showRoom === "boolean")
            s.showRoom = o.showRoom;
        if (typeof o.theme === "string" && THEME_IDS.includes(o.theme) && o.theme !== "classic")
            s.theme = o.theme;
        const accent = cleanColourSetting(o.accent);
        if (accent)
            s.accent = accent;
        const accentOff = cleanColourSetting(o.accentOff);
        if (accentOff)
            s.accentOff = accentOff;
        const accentBusy = cleanColourSetting(o.accentBusy);
        if (accentBusy)
            s.accentBusy = accentBusy;
        // (1.3.4) Ignore repeated presses: off unless switched on; its wait only as a whole number of ms in range
        if (o.debounce === true)
            s.debounce = true;
        const dms = finiteOrNull(o.debounceMs);
        if (dms !== null && Number.isInteger(dms) && dms >= DEBOUNCE_MIN && dms <= DEBOUNCE_MAX)
            s.debounceMs = dms;
        if (typeof o.nameFit === "string" && NAME_FITS.includes(o.nameFit))
            s.nameFit = o.nameFit;
        for (const k of SHOW$1)
            if (typeof o[k] === "boolean")
                s[k] = o[k];
        const span = finiteOrNull(o.span);
        if (span !== null && SPANS.includes(span))
            s.span = span;
        // (1.3) the new actions' own choices
        const min = finiteOrNull(o.minutes);
        if (min !== null && Number.isInteger(min) && min >= 1 && min <= TIMER_MOST)
            s.minutes = min;
        const lm = finiteOrNull(o.longMinutes);
        if (lm !== null && Number.isInteger(lm) && lm >= 1 && lm <= TIMER_MOST)
            s.longMinutes = lm;
        if (Array.isArray(o.awayOff)) {
            const ids = [...new Set(o.awayOff.filter((x) => typeof x === "string" && x.length > 0 && x.length <= 160 && !/[\u0000-\u001f\u007f]/.test(x)))];
            if (ids.length)
                s.awayOff = ids.slice(0, AWAY_MOST);
        }
        if (typeof o.smsMode === "string" && SMS_MODES.includes(o.smsMode))
            s.smsMode = o.smsMode;
        if (Array.isArray(o.smsTo)) {
            const to = [...new Set(o.smsTo.map(cleanRecipient).filter((x) => x !== null))];
            if (to.length)
                s.smsTo = to.slice(0, SMS_TO_MOST);
        }
        const mute = finiteOrNull(o.muteMinutes);
        if (mute !== null && MUTE_MINUTES.includes(mute))
            s.muteMinutes = mute;
        // (1.3.2) the TV actions' own choices, each from its own list or shape
        if (typeof o.tvPower === "string" && TV_POWERS.includes(o.tvPower))
            s.tvPower = o.tvPower;
        if (isKeyCode(o.tvKey))
            s.tvKey = o.tvKey;
        if (typeof o.tvRepeat === "boolean")
            s.tvRepeat = o.tvRepeat;
        if (isAppId(o.tvApp)) {
            s.tvApp = o.tvApp;
            const an = cleanLabel(o.tvAppName);
            if (an)
                s.tvAppName = an;
        }
        if (typeof o.tvPad === "string" && PAD_PLACES.includes(o.tvPad))
            s.tvPad = o.tvPad;
        if (typeof o.tvPush === "string" && DIAL_PUSH.includes(o.tvPush))
            s.tvPush = o.tvPush;
        // (1.3.3) the Light's dial and its presses that set a value
        if (typeof o.lightDial === "string" && LIGHT_DIALS.includes(o.lightDial))
            s.lightDial = o.lightDial;
        if (typeof o.lightPush === "string" && LIGHT_PUSHES.includes(o.lightPush))
            s.lightPush = o.lightPush;
        const lb = finiteOrNull(o.lightBright);
        if (lb !== null && lb >= 1 && lb <= 100)
            s.lightBright = Math.round(lb);
        const lk = finiteOrNull(o.lightKelvin);
        if (lk !== null && lk >= KELVIN_MIN && lk <= KELVIN_MAX)
            s.lightKelvin = Math.round(lk);
        const lc = cleanHex(o.lightColor);
        if (lc)
            s.lightColor = lc;
        // (1.3.5) the icon, and what a scene shows: only known values; none (an older key) = Automatic, the scene's own
        const glyph = cleanGlyph(o.glyph);
        if (glyph)
            s.glyph = glyph;
        if (typeof o.sceneShow === "string" && SCENE_SHOWS.includes(o.sceneShow))
            s.sceneShow = o.sceneShow;
        // (1.3.6) a press opens the key's window in the desktop app: only "app" is kept, only a known topic
        if (o.onPress === "app")
            s.onPress = "app";
        if (isAppTopic(o.appTopic))
            s.appTopic = o.appTopic;
        if (typeof o.sceneState === "string" && SCENE_STATES.includes(o.sceneState))
            s.sceneState = o.sceneState;
        // (1.3.6) the watts: only known values; none = every key's choice
        if (POWER_DECIMALS.includes(o.powerDecimals))
            s.powerDecimals = o.powerDecimals;
        if (POWER_UNITS.includes(o.powerUnit))
            s.powerUnit = o.powerUnit;
        if (POWER_KWS.includes(o.powerKw))
            s.powerKw = o.powerKw;
        // (1.3) the sizes of the texts and the elements: 50-200 in steps of 5; 100, the default, is not kept
        Object.assign(s, sizesOf(o));
        return s;
    }

    /** Which number attribute a dial turns, by what the action is about. */
    const PREFER = {
        dimmer: [/^brightness$/i, /bright/i, /level/i, /dim/i],
        thermostat: [/^(current_heating_setpoint|occupied_heating_setpoint|setpoint|target)$/i, /setpoint/i, /target/i, /temp/i],
        blinds: [/^position$/i, /position/i, /^(level|tilt)$/i],
        control: [/bright/i, /setpoint/i, /position/i, /level/i],
    };
    function dialAttr(item, purpose) {
        if (!item)
            return null;
        const nums = item.attrs.filter((a) => a.type === "number");
        if (nums.length === 0)
            return null;
        for (const re of PREFER[purpose] ?? []) {
            const hit = nums.find((a) => re.test(a.key));
            if (hit)
                return hit;
        }
        return nums[0];
    }
    function enumAttr(item, re) {
        if (!item)
            return null;
        return item.attrs.find((a) => a.type === "enum" && re.test(a.key) && a.values.length > 0) ?? null;
    }
    function boolAttr(item, re) {
        if (!item)
            return null;
        return item.attrs.find((a) => a.type === "bool" && re.test(a.key)) ?? null;
    }
    /** Decimals a step implies: 0.5 -> 1, 1 -> 0, 0.25 -> 2. */
    function decimalsOf(step) {
        const s = String(step);
        const i = s.indexOf(".");
        return i < 0 ? 0 : Math.min(4, s.length - i - 1);
    }
    function roundTo(v, step, base = 0) {
        if (!(step > 0))
            return v;
        const r = Math.round((v - base) / step) * step + base;
        return Number(r.toFixed(decimalsOf(step)));
    }
    function clamp(v, min, max) {
        let x = v;
        if (min !== null && x < min)
            x = min;
        if (max !== null && x > max)
            x = max;
        return x;
    }
    /**
     * One turn of a dial: `ticks` clicks of `step` each from `current`, kept within the
     * attribute's min..max and on its own step grid. delta is what ZIGMon gets: the change
     * actually made (0 when already at the end).
     */
    function stepValue(current, ticks, step, attr) {
        const grid = attr.step ?? step;
        const target = clamp(current + ticks * step, attr.min, attr.max);
        let value = roundTo(target, grid, attr.min ?? 0);
        value = clamp(value, attr.min, attr.max);
        const delta = Number((value - current).toFixed(Math.max(decimalsOf(grid), decimalsOf(step))));
        return { value, delta };
    }
    /** The share of min..max a value is (0..1), for bars. */
    function fraction(v, min, max) {
        if (v === null)
            return 0;
        const lo = min ?? 0, hi = max ?? 100;
        if (hi <= lo)
            return 0;
        return Math.max(0, Math.min(1, (v - lo) / (hi - lo)));
    }
    /**
     * Turns of a dial, gathered: each tick moves the shown value at once; the sum goes to
     * ZIGMon after a short pause, one request at a time, so a quick spin is one command.
     */
    class DialAccumulator {
        send;
        settleMs;
        pendingTicks = 0;
        optimistic = null;
        timer = null;
        inFlight = false;
        constructor(send, settleMs = 140) {
            this.send = send;
            this.settleMs = settleMs;
        }
        /** The value to show now, or null when nothing is pending. */
        get shown() {
            return this.optimistic;
        }
        get busy() {
            return this.pendingTicks !== 0 || this.inFlight || this.timer !== null;
        }
        /** @returns the new value to draw at once */
        turn(ticks, current, step, attr) {
            const from = this.optimistic ?? current;
            const { value } = stepValue(from, ticks, step, attr);
            this.optimistic = value;
            this.pendingTicks += ticks;
            if (this.timer)
                clearTimeout(this.timer);
            this.timer = setTimeout(() => void this.flush(current, attr), this.settleMs);
            return value;
        }
        base = null;
        async flush(current, _attr) {
            this.timer = null;
            if (this.inFlight) {
                this.timer = setTimeout(() => void this.flush(current, _attr), this.settleMs);
                return;
            }
            const target = this.optimistic;
            if (target === null)
                return;
            const from = this.base ?? current;
            const delta = Number((target - from).toFixed(4));
            this.pendingTicks = 0;
            if (delta === 0) {
                this.optimistic = null;
                return;
            }
            this.inFlight = true;
            this.base = target;
            try {
                await this.send(delta, target);
            }
            finally {
                this.inFlight = false;
                if (this.timer === null && this.pendingTicks === 0) {
                    this.optimistic = null;
                    this.base = null;
                }
            }
        }
        cancel() {
            if (this.timer)
                clearTimeout(this.timer);
            this.timer = null;
            this.pendingTicks = 0;
            this.optimistic = null;
            this.base = null;
        }
    }

    /**
     * The Stream Deck + touch-strip layouts (200x100 per dial), one per dial action. Written to
     * com.zigmon.streamdeck.sdPlugin/layouts/*.json by scripts/gen-assets.mjs; a test checks the
     * files match these and validates them against @elgato/schemas' layout schema.
     * Text is drawn by Stream Deck itself (crisp at any scale); the pictures - bars, sliders, the
     * thermostat's arc, the window and its blind, sparklines, the hold ring - are our SVG pixmaps.
     */
    const SCHEMA = "https://schemas.elgato.com/streamdeck/plugins/layout.json";
    const t = (key, rect, size, weight, color, z = 1, alignment = "left") => ({
        key, type: "text", rect, zOrder: z, value: "", font: { size, weight }, color, alignment, "text-overflow": "ellipsis",
    });
    const px = (key, rect, z = 0) => ({ key, type: "pixmap", rect, zOrder: z, value: "" });
    // (1.1) every layout has a picture behind everything ("bg", the look's paper), so the others moved up one
    const bg = () => px("bg", [0, 0, 200, 100], 0);
    const LAYOUTS = {
        control: {
            $schema: SCHEMA, id: "zigmon-control", controller: "Encoder",
            items: [
                bg(),
                px("icon", [12, 12, 40, 40], 2),
                t("name", [60, 10, 132, 18], 13, 600, P.dim, 2),
                t("value", [60, 28, 132, 28], 22, 700, P.text, 2),
                px("art", [12, 62, 176, 30], 2),
            ],
        },
        reading: {
            $schema: SCHEMA, id: "zigmon-reading", controller: "Encoder",
            items: [
                bg(),
                px("art", [0, 0, 200, 100], 1),
                px("icon", [12, 10, 22, 22], 2),
                t("name", [40, 10, 120, 22], 13, 600, P.dim, 3),
                t("value", [12, 34, 176, 38], 30, 700, P.text, 3),
            ],
        },
        thermostat: {
            $schema: SCHEMA, id: "zigmon-thermostat", controller: "Encoder",
            items: [
                bg(),
                px("art", [0, 0, 200, 100], 1),
                t("name", [12, 6, 112, 18], 12, 600, P.dim, 2),
                t("value", [12, 24, 112, 34], 28, 700, P.text, 2),
                t("target", [12, 58, 112, 20], 15, 700, P.orange, 2),
                t("mode", [12, 78, 112, 18], 12, 600, P.dim, 2),
            ],
        },
        dimmer: {
            $schema: SCHEMA, id: "zigmon-dimmer", controller: "Encoder",
            items: [
                bg(),
                px("icon", [12, 12, 36, 36], 2),
                t("name", [56, 10, 136, 18], 13, 600, P.dim, 2),
                t("value", [56, 28, 136, 28], 22, 700, P.text, 2),
                px("art", [12, 60, 176, 32], 2),
            ],
        },
        blinds: {
            $schema: SCHEMA, id: "zigmon-blinds", controller: "Encoder",
            items: [
                bg(),
                px("art", [138, 8, 52, 84], 1),
                t("name", [12, 10, 122, 18], 13, 600, P.dim, 2),
                t("value", [12, 30, 122, 30], 24, 700, P.text, 2),
                t("sub", [12, 66, 122, 20], 13, 600, P.purple, 2),
            ],
        },
        // (1.3, ZIGMon 5.59.4) the new actions' own strips
        power: {
            $schema: SCHEMA, id: "zigmon-power", controller: "Encoder",
            items: [
                bg(),
                px("art", [0, 0, 200, 100], 1),
                px("icon", [12, 10, 22, 22], 2),
                t("name", [40, 10, 104, 22], 13, 600, P.dim, 3),
                t("span", [146, 10, 44, 22], 12, 700, P.warn, 3, "right"),
                t("value", [12, 32, 176, 32], 28, 700, P.text, 3),
                t("sub", [12, 64, 176, 14], 12, 600, P.dim, 3),
            ],
        },
        summary: {
            $schema: SCHEMA, id: "zigmon-summary", controller: "Encoder",
            items: [
                bg(),
                px("icon", [12, 12, 40, 40], 2),
                t("name", [60, 8, 132, 18], 13, 600, P.dim, 2),
                t("value", [60, 26, 132, 30], 24, 700, P.text, 2),
                t("sub", [60, 56, 132, 16], 12, 600, P.dim, 2),
                px("art", [12, 76, 176, 16], 2),
            ],
        },
        timer: {
            $schema: SCHEMA, id: "zigmon-timer", controller: "Encoder",
            items: [
                bg(),
                px("art", [0, 0, 200, 100], 1),
                t("name", [12, 8, 112, 18], 13, 600, P.dim, 2),
                t("value", [12, 26, 112, 34], 28, 700, P.text, 2),
                t("sub", [12, 62, 112, 16], 12, 600, P.dim, 2),
                t("mode", [12, 78, 112, 16], 11, 600, P.dim, 2),
            ],
        },
        room: {
            $schema: SCHEMA, id: "zigmon-room", controller: "Encoder",
            items: [
                bg(),
                t("top", [12, 4, 176, 18], 12, 600, P.dim, 2),
                px("icon", [12, 28, 36, 36], 2),
                t("name", [56, 26, 132, 18], 14, 650, P.text, 2),
                t("value", [56, 44, 132, 24], 20, 700, P.text, 2),
                px("art", [12, 76, 176, 16], 2),
            ],
        },
        // (1.3.6) the Light dial: a light, a room's lights or a scene's - the value big, beside it the
        // scene's power, the room's lights on or the colour temperature, the bar under them
        lightdial: {
            $schema: SCHEMA, id: "zigmon-lightdial", controller: "Encoder",
            items: [
                bg(),
                px("icon", [12, 12, 36, 36], 2),
                t("name", [56, 9, 132, 18], 13, 600, P.dim, 2),
                t("value", [56, 27, 132, 28], 22, 700, P.text, 2),
                t("sub", [124, 31, 64, 22], 13, 700, P.warn, 3, "right"),
                px("art", [12, 62, 176, 30], 2),
            ],
        },
    };

    /**
     * (1.3) Honest scales. Every graphic on a key that implies a magnitude - a level bar, an arc, a
     * fill, columns, a sparkline - is drawn against a real scale, never stretched from the lowest to
     * the highest value seen (which made a wobble of 0.03 °C fill the whole height):
     *   - a level (0..1) only from a real range: an attribute's min / max, a percentage, a battery;
     *   - a series against the attribute's min / max when known, else from 0 for what counts up from
     *     0 (W, kWh, lux, ppm, counts...), else at least a sensible span for the unit (4 °C, 10 %RH,
     *     10 hPa...) centred on the data - so a flat line looks flat and a real change looks its size.
     */
    /** The smallest span a graph of these units shows, centred on the data. */
    const MIN_SPAN = {
        "°C": 4, "°F": 8, "K": 4, "%RH": 10, "hPa": 10, "mbar": 10, "kPa": 1, "mmHg": 8, "V": 10, "Hz": 1,
        "dB": 10, "dBA": 10, "dBm": 10, "pH": 1, "°": 30, "m/s": 2, "km/h": 5,
    };
    /** Units of what starts at 0: a graph of them stands on 0. */
    const FROM_ZERO = new Set([
        "W", "kW", "MW", "Wh", "kWh", "MWh", "VA", "var", "A", "mA", "lx", "lux", "ppm", "ppb", "µg/m³", "μg/m³", "ug/m3", "mg/m³",
        "l", "L", "m³", "l/h", "l/min", "L/min", "m³/h", "mm", "mm/h", "s", "min", "h", "B", "kB", "MB", "GB", "",
    ]);
    /** The scale (lo..hi) a series is drawn against, with `also` (a target) kept inside it. */
    function seriesScale(values, q, also = []) {
        const v = [...values, ...also].filter((a) => Number.isFinite(a));
        if (!v.length)
            return { lo: 0, hi: 1 };
        let lo = Math.min(...v), hi = Math.max(...v);
        const unit = q?.unit ?? "";
        const min = q?.min ?? null, max = q?.max ?? (unit === "%" ? 100 : null);
        const from = min ?? (unit === "%" ? 0 : null);
        if (from !== null && max !== null && max > from)
            return { lo: Math.min(from, lo), hi: Math.max(max, hi) };
        if (from !== null || (FROM_ZERO.has(unit) && lo >= 0) || (!(unit in MIN_SPAN) && lo >= 0)) {
            // from 0 (or the attribute's own minimum) up to the highest value
            const base = from ?? Math.min(0, lo);
            lo = Math.min(base, lo);
            if (hi - lo < 1e-9)
                hi = lo + 1;
            return { lo, hi };
        }
        const need = MIN_SPAN[unit] ?? Math.max(1, (Math.abs(lo) + Math.abs(hi)) * 0.05);
        if (hi - lo < need) {
            const mid = (lo + hi) / 2;
            lo = mid - need / 2;
            hi = mid + need / 2;
        }
        return { lo, hi };
    }
    /** Where `v` stands in min..max (0..1), or null with no real range. */
    function levelIn(v, min, max) {
        if (v === null || !Number.isFinite(v) || min === null || min === undefined || max === null || max === undefined || !(max > min))
            return null;
        return Math.max(0, Math.min(1, (v - min) / (max - min)));
    }
    /** The true level of a reading: within its attribute's range, else as a percentage; null without either. */
    function readingLevel(v, q) {
        const own = levelIn(v, q.min, q.max);
        if (own !== null)
            return own;
        return q.unit === "%" || q.unit === "%RH" ? levelIn(v, q.min ?? 0, q.max ?? 100) : null;
    }
    /**
     * The quantity a reading measures, from its attribute: humidity as "%RH" so its graph keeps a 10 %
     * span; the attribute's min / max only when `ranged` (the value shown is that attribute's).
     */
    function quantityOf(attr, ranged = true) {
        const unit = attr?.unit ?? "";
        const humid = unit === "%" && !!attr && /humid/i.test(attr.key);
        return { unit: humid ? "%RH" : unit, min: ranged ? attr?.min ?? null : null, max: ranged ? attr?.max ?? null : null };
    }

    /**
     * (1.1) The looks a key can be given. Classic is the 1.0 drawing (render.ts, unchanged); every
     * other look draws a Face - what any action has to say, in the same words - in its own style.
     * Every look honours the same choices of what is shown (Info), the accent colour, the label and
     * how long names are laid out, and keeps offline, locked and hold readable.
     * Colours come only from palette.ts; every piece of text goes through esc() (svg.ts text()).
     */
    const THEMES = [
        { id: "classic", name: "Classic", hint: "ZIGMon's dashboard tile" },
        { id: "minimal", name: "Minimal", hint: "a big icon, little else" },
        { id: "bigvalue", name: "Big value", hint: "the value, as big as it fits" },
        { id: "fill", name: "Solid fill", hint: "the whole key lights up" },
        { id: "neon", name: "Neon", hint: "a glowing outline" },
        { id: "ring", name: "Ring gauge", hint: "a ring that fills" },
        { id: "split", name: "Two-tone", hint: "a coloured band over a dark one" },
        { id: "glass", name: "Glass", hint: "a frosted pane with a glow" },
        { id: "label", name: "Bold label", hint: "the name, big" },
        { id: "dot", name: "Status dot", hint: "a lamp and clean type" },
        { id: "light", name: "Light", hint: "bright paper, dark ink" },
        { id: "contrast", name: "High contrast", hint: "black and white, thick lines" },
        // (1.2) the clear looks: one thing big, at most one small line
        { id: "huge", name: "Huge", hint: "the value fills the key" },
        { id: "pill", name: "Pill", hint: "the state in a big pill" },
        { id: "orb", name: "Orb", hint: "a sphere that glows when on" },
        { id: "tile", name: "Tile", hint: "an app tile and one word" },
        { id: "gauge", name: "Gauge", hint: "a thick arc, the number inside" },
        { id: "bars", name: "Bars", hint: "a big number over chunky bars" },
        { id: "wave", name: "Wave", hint: "fills up like water" },
        { id: "aurora", name: "Aurora", hint: "a glowing gradient, white type" },
        { id: "outline", name: "Outline", hint: "a thick border when on" },
        { id: "mono", name: "Mono", hint: "one colour, a giant icon" },
        // (1.3) twenty more, as clear, each with its own shape
        { id: "diagonal", name: "Diagonal", hint: "a coloured corner, the value across" },
        { id: "hex", name: "Hex", hint: "a hexagon plate" },
        { id: "stripe", name: "Stripe", hint: "a side stripe that fills" },
        { id: "switch", name: "Switch", hint: "a toggle switch over the value" },
        { id: "lcd", name: "LCD", hint: "a retro screen" },
        { id: "dial", name: "Dial", hint: "a knob with a ring of ticks" },
        { id: "ticket", name: "Ticket", hint: "a ticket with a coloured stub" },
        { id: "bubble", name: "Bubble", hint: "the state in a speech bubble" },
        { id: "frame", name: "Frame", hint: "corner brackets when on" },
        { id: "shadow", name: "Shadow", hint: "a card with a coloured shadow" },
        { id: "line", name: "Line", hint: "the value over one line" },
        { id: "tube", name: "Tube", hint: "a thermometer tube that fills" },
        { id: "stamp", name: "Stamp", hint: "a giant faint icon behind the value" },
        { id: "pastel", name: "Pastel", hint: "soft colour, dark type" },
        { id: "carbon", name: "Carbon", hint: "carbon weave and a light strip" },
        { id: "grid", name: "Grid", hint: "a grid of lamps that fills" },
        { id: "tab", name: "Tab", hint: "a folder with the name on its tab" },
        { id: "rise", name: "Rise", hint: "a sun rising with the level" },
        { id: "spot", name: "Spot", hint: "a spotlight on the value" },
        { id: "button", name: "Button", hint: "a real key, pressed when on" },
        // (1.3) eighteen name-first looks: the name big and whole, the status right with it
        { id: "namebar", name: "Name bar", hint: "the name on a coloured band, the status under it" },
        { id: "caption", name: "Caption", hint: "the name centred, the status in a pill" },
        { id: "led", name: "LED", hint: "the name, a lit lamp and the status" },
        { id: "tworows", name: "Two rows", hint: "the name and the status split by a line" },
        { id: "plate", name: "Plate", hint: "an engraved nameplate with a status window" },
        { id: "ticker", name: "Ticker", hint: "the name over a status strip" },
        { id: "card", name: "Card", hint: "an icon tile, the name and the status beside it" },
        { id: "halves", name: "Halves", hint: "the name on top, the status on a coloured half" },
        { id: "stacked", name: "Stacked", hint: "the name, the status, a tiny icon" },
        { id: "corner", name: "Corner", hint: "the name big, the status in a corner badge" },
        { id: "lined", name: "Lined", hint: "the name underlined in the accent when on" },
        { id: "terminal", name: "Terminal", hint: "a console: the name, then > status" },
        { id: "marquee", name: "Marquee", hint: "the name in a ring of bulbs" },
        { id: "widget", name: "Widget", hint: "a phone widget, the name at its foot" },
        { id: "sign", name: "Sign", hint: "a road sign with the name on it" },
        { id: "note", name: "Note", hint: "an index card, the status highlighted" },
        { id: "pass", name: "Pass", hint: "a lanyard pass, the name big" },
        { id: "glow", name: "Glow", hint: "the name itself glows when on" },
    ];
    const ALL_INFO = { target: true };
    /** (1.3) The new actions say one more short thing under the big words in the clear looks: their detail. */
    const TAGGED = new Set(["power", "security", "heatgroup", "away", "openings", "batteries", "zigbee", "timer", "room", "sms"]);
    /** (1.3) The item's icon as an element of its own size (svg.ts iconEl). */
    const IC = iconEl;
    /** (1.3) How much an icon `s` px big grows at its size (0 at 100 % and smaller): what lies beside it moves as much. */
    const ig$2 = (s) => (ek("icon") > 1 ? s * (ek("icon") - 1) : 0);
    /** (1.3) How much further left the badges (and the unread pill) reach at their size than at 100 %. */
    function badgeRoom(f) {
        const kb = ek("badges");
        if (kb <= 1)
            return 0;
        const k = (f.allowed ? 0 : 1) + (f.online ? 0 : 1) + (f.hold ? 1 : 0) + (f.taken ? 1 : 0) + (f.battery !== null && f.battery <= 20 ? 1 : 0);
        return (k * 22 + (f.badge ? 30 : 0)) * (kb - 1);
    }
    /** (1.3) An icon's growth as far as a band of `band` px under it keeps room for the smallest big words (and their tag). */
    const igIn = (s, band, tg) => Math.min(ig$2(s), Math.max(0, band - (tg ? 38 : 18)));
    /** (1.3) How much an element of `role` and `s` px grows (0 at 100 % and smaller). */
    const eg = (role, s) => (ek(role) > 1 ? s * (ek(role) - 1) : 0);
    /** (1.3) The text sizes of the key being drawn (renderLook sets them; drawing is synchronous). */
    let T = ONE;
    /** How far a size may grow where a look has fixed places: the role's own limit on its size. */
    const CAPF$1 = { value: 1.4, name: 1.45, room: 1.5, detail: 1.5, mode: 1.5, unit: 1.6, badge: 1.4 };
    /** A size in its role, held to `cap` px (else to the role's own limit; null: as big as asked). */
    const S = (role, size, cap) => grow(size, T[role], cap === null ? undefined : cap ?? size * CAPF$1[role]);
    /** Candidate sizes in their role, alike. */
    const SS = (role, sizes, cap) => growAll(sizes, T[role], (s) => (cap === null ? undefined : cap ?? s * CAPF$1[role]));
    /** The room a fixed baseline leaves for big text under `top`: the largest size whose capitals stay below it. */
    const room = (y, top) => (y - top) / 0.74;
    /** (1.3) Some text is drawn bigger than at 100 %: what is near it may have to give way. */
    const bigger = () => T.value > 1 || T.name > 1 || T.room > 1 || T.detail > 1 || T.mode > 1 || T.unit > 1 || T.badge > 1;
    /** How much taller a size grew (0 at 100 %). */
    const dz = (z, base) => z - base;
    const DARK = { bg: P.bg, bg2: P.panel2, line: P.line, text: P.text, dim: P.dim, muted: P.muted, crit: P.crit, warn: P.warn, badge: P.bg };
    const PAPER = { bg: X.paper, line: X.paperLine, text: X.ink, dim: X.inkDim, muted: X.inkMuted, crit: X.inkCrit, warn: X.inkWarn, badge: X.white };
    const HC = { bg: X.black, bg2: X.black, line: X.white, text: X.white, dim: X.white, muted: X.hcGrey, crit: X.hcRed, warn: X.hcYellow, badge: X.black };
    /** (1.3) Where a look draws an unlit key in its grey (`grey`): the user's Off colour instead, if one is set. */
    function offInk(f, grey) {
        return f.offAccent && f.online && !f.active ? f.offAccent : grey;
    }
    /** (1.3) An Off colour applies to this key now (it is online, unlit, and one is set). */
    const offLit = (f) => !!f.offAccent && f.online && !f.active;
    // ------------------------------------------------------------------ shared pieces
    /** The badges at the top right: lock, offline, low battery, hold - each on a disc of the look's paper. */
    function badges$2(f, info, ink, y = 13, backdrop = false) {
        let x = 128;
        let out = "";
        const put = (name, c) => {
            if (backdrop)
                out += `<circle cx="${n(x - 9)}" cy="${n(y + 9)}" r="12.5" fill="${ink.badge}" fill-opacity="0.85"/>`;
            out += icon$1(name, x - 18, y, 18, c, 2.1);
            x -= backdrop ? 26 : 22;
        };
        if (!f.allowed)
            put("lock", ink.crit);
        if (!f.online)
            put("wifiOff", ink.crit);
        if (info.battery && f.battery !== null && f.battery <= 20)
            put("battery", f.battery <= 10 ? ink.crit : ink.warn);
        if (f.hold)
            put("hand", backdrop ? ink.text : ink.dim);
        if (f.taken)
            put("person", ink.warn);
        // (1.3) the row is an element of its own size, grown from its top right
        const left = backdrop ? x + 26 - 9 - 12.5 : x + 22 - 18;
        const box = backdrop ? { x: left, y: y - 3.5, w: 131.5 - left, h: 25 } : { x: left, y, w: 128 - left, h: 18 };
        return scaled("badges", out, box, { ax: box.x + box.w, ay: box.y });
    }
    /**
     * (1.3.6) The unit after the state, as the looks that draw it in the state's own line have it: as big as
     * the state ("21.5 °C"), but the watts' "W small, grey" small and grey after the number (svg.ts UNIT_MARK).
     */
    function unitPart(f) {
        return [f.unit && f.online ? (f.unitSmall ? UNIT_MARK : " ") + f.unit : "", "unit"];
    }
    /**
     * (1.3.6) The watts' "W small, grey" where a look draws the unit in the very colour of the number (white on a
     * lit gradient, Mono's and LCD's one colour): that colour, fainter - muted as on every other key.
     */
    function smallFaint(f, fill, unitFill) {
        return f.unitSmall && f.online && unitFill === fill ? ' fill-opacity="0.7"' : "";
    }
    /** (1.3.6) Words in capitals - a small unit after a number keeps its own ("kW", not "KW"). */
    function upperWords(t) {
        const i = t.indexOf(UNIT_MARK);
        return i < 0 ? t.toUpperCase() : t.slice(0, i).toUpperCase() + t.slice(i);
    }
    function stateText(f) {
        if (!f.online)
            return "Offline";
        return f.state || "—";
    }
    /** The name (and room) block, bottom-up from `bottom`. Returns the svg and the top it reached. */
    function nameBlock(f, o, x, bottom, maxW, ink, size = 15.5, anchor = "start", lines = 2, nameColour) {
        let svg = "";
        let y = bottom;
        const ns = S("name", size);
        if (ns > size * 1.25)
            lines = 1;
        if (o.info.room && f.room) {
            const rs = S("room", size * 0.8);
            svg += text(x, y, fit(f.room, rs, maxW, 500), { size: rs, weight: 500, fill: ink.dim, anchor, role: "room" });
            y -= size * 1.12 + dz(ns, size) * 0.76 + dz(rs, size * 0.8) * 0.2;
            lines = 1;
        }
        if (o.info.name && f.name) {
            const nl = nameLines(f.name, o.fit, ns, maxW, 650, lines);
            for (let i = nl.lines.length - 1; i >= 0; i--) {
                svg += text(x, y, nl.lines[i], { size: nl.size, weight: 650, fill: nameColour ?? ink.text, anchor, role: "name" });
                y -= nl.size * 1.14;
            }
        }
        return { svg, top: y };
    }
    /** The graph: the history (with its target dashed and min / max when asked), else a level bar. */
    function graph(f, info, x, y, w, h, colour, ink, id, labelK = T.detail, post, behind = false) {
        const g = graphAt(f, info, x, y, w, h, colour, ink, id, labelK);
        const p = post ?? ((b) => b);
        if (!g.body)
            return g;
        const series = f.series.filter((a) => Number.isFinite(a)).length >= 2;
        if (series || f.level === null) {
            // (1.3) a graph's height: grown from the key edge it is nearer, as wide as before
            const up = y + h / 2 > 72;
            return { defs: g.defs, body: element("graph", (k) => {
                    const hk = h * k, yk = up ? y + h - hk : y;
                    return { svg: p(k === 1 ? g.body : graphAt(f, info, x, yk, w, hk, colour, ink, id, labelK).body), box: { x, y: yk, w, h: hk } };
                }, { behind }) };
        }
        // a level bar: thicker or thinner about its middle
        const r = Math.min(4, h / 2);
        return { defs: g.defs, body: element("bar", (k) => {
                if (k === 1)
                    return { svg: p(g.body), box: { x, y: y + h / 2 - r, w, h: 2 * r } };
                const rk = r * k;
                return { svg: p(rect(x, y + h / 2 - rk, w, 2 * rk, rk, ink.line) + (f.online ? rect(x, y + h / 2 - rk, Math.max(2 * rk, w * Math.max(0, Math.min(1, f.level))), 2 * rk, rk, f.active ? colour : ink.muted) : "")),
                    box: { x, y: y + h / 2 - rk, w, h: 2 * rk } };
            }) };
    }
    function graphAt(f, info, x, y, w, h, colour, ink, id, labelK) {
        const v = f.series.filter((a) => Number.isFinite(a)).slice(-96);
        if (v.length >= 2) {
            const tgt = info.target && f.target !== null && Number.isFinite(f.target) ? f.target : null;
            // (1.3) an honest scale: the quantity's own range, from 0, or a sensible span - never min to max
            const { lo, hi } = seriesScale(v, f.scale ?? { unit: f.unit }, tgt !== null ? [tgt] : []);
            const lw = info.scale ? 26 : 0;
            const gw = w - lw;
            const Y = (a) => y + h - ((a - lo) / (hi - lo)) * (h - 4) - 2;
            const pts = v.map((a, i) => [x + (i / (v.length - 1)) * gw, Y(a)]);
            const line = pts.map((p, i) => (i ? "L " : "M ") + n(p[0]) + " " + n(p[1])).join(" ");
            const area = line + ` L ${n(x + gw)} ${n(y + h)} L ${n(x)} ${n(y + h)} Z`;
            const last = pts[pts.length - 1];
            let body = `<path d="${area}" fill="url(#${id})"/>`
                + `<path d="${line}" fill="none" stroke="${colour}" stroke-width="2.2" stroke-linecap="round" stroke-linejoin="round"/>`;
            if (tgt !== null)
                body += `<path d="M ${n(x)} ${n(Y(tgt))} H ${n(x + gw)}" stroke="${ink.dim}" stroke-width="1.4" stroke-dasharray="4 3"/>`;
            body += `<circle cx="${n(last[0])}" cy="${n(last[1])}" r="3.2" fill="${colour}" stroke="${ink.bg}" stroke-width="1.4"/>`;
            if (info.scale) {
                const fmt = (a) => (Math.abs(a) >= 100 ? String(Math.round(a)) : String(Math.round(a * 10) / 10));
                // as far as the two labels stay apart in the graph's height
                const ls = grow(9.5, labelK, Math.min(9.5 * 1.2, 9.5 + Math.max(0, h - 22)));
                body += text(x + w, y + 8 + dz(ls, 9.5) * 0.7, fmt(hi), { size: ls, weight: 600, fill: ink.dim, anchor: "end", role: "detail" });
                body += text(x + w, y + h, fmt(lo), { size: ls, weight: 600, fill: ink.dim, anchor: "end", role: "detail" });
            }
            return {
                defs: `<linearGradient id="${id}" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="${colour}" stop-opacity="0.34"/><stop offset="1" stop-color="${colour}" stop-opacity="0"/></linearGradient>`,
                body,
            };
        }
        if (f.level !== null) {
            const r = Math.min(4, h / 2);
            return { defs: "", body: rect(x, y + h / 2 - r, w, 2 * r, r, ink.line) + (f.online ? rect(x, y + h / 2 - r, Math.max(2 * r, w * Math.max(0, Math.min(1, f.level))), 2 * r, r, f.active ? colour : ink.muted) : "") };
        }
        if (f.kind === "reading" || f.kind === "thermostat") {
            return { defs: "", body: `<path d="M ${n(x)} ${n(y + h - 1)} H ${n(x + w)}" stroke="${ink.line}" stroke-width="2" stroke-linecap="round" stroke-dasharray="2 5"/>` };
        }
        return { defs: "", body: "" };
    }
    /** The value with its unit as a smaller tspan, sized to fit. */
    /**
     * (1.3) The value and its unit at other sizes than 100 %: the largest of `cands` with which both
     * fit maxW - the unit at its own size (`uz`), else back at its size by the value's (`uz0`) - else the
     * smallest, cut. Returns the value's words and size and the unit's size.
     */
    function fitWithUnit(v, cands, unit, uz0, uz, maxW, weight, uweight, dx) {
        if (!unit) {
            const f = fitSize(v, cands, maxW, weight);
            return { text: f.text, size: f.size, usize: uz };
        }
        for (const u of uz > uz0 ? [uz, uz0] : [uz]) {
            const uw = textWidth(unit, u, uweight) + dx;
            for (const c of cands)
                if (textWidth(v, c, weight) + uw <= maxW)
                    return { text: v, size: c, usize: u };
        }
        const c = cands[cands.length - 1], u = Math.min(uz, uz0);
        return { text: fit(v, c, Math.max(20, maxW - textWidth(unit, u, uweight) - dx), weight), size: c, usize: u };
    }
    function value(f, x, y, maxW, sizes, fill, ink, anchor = "start", weight = 750, cap) {
        const v = stateText(f);
        const unit = f.unit && f.online ? f.unit : "";
        const uk = T.unit === 1 ? 1 : S("unit", 14) / 14;
        const room0 = unit ? maxW - Math.min(40, unit.length * 9) : maxW;
        let vf = fitSize(v, sizes, room0, weight);
        // the unit's size from the value as it would be at 100 %: the value's own size leaves it be
        const uz0 = Math.max(11, vf.size * 0.42);
        let uz = uz0;
        const ut = unit ? fit(unit, 14 * uk, 40 * uk, 600) : "";
        if (T.value !== 1 || uk !== 1) {
            const r = fitWithUnit(v, T.value < 1 ? smallerThan(SS("value", sizes), vf.size * T.value) : SS("value", sizes, cap), ut, uz0, uz0 * uk, maxW, weight, 600, 3);
            // (never smaller than at 100 % for being asked to be bigger: as at 100 %, then)
            if (!(T.value > 1 && r.size < vf.size)) {
                vf = { text: r.text, size: r.size };
                uz = r.usize;
            }
        }
        const u = unit ? `<tspan dx="3" font-size="${n(uz)}" font-weight="600" fill="${ink.dim}"${roleAttr()}>${escText(ut)}</tspan>` : "";
        return text(x, y, vf.text, { size: vf.size, weight, fill: f.online ? fill : ink.crit, anchor, spacing: -0.4, role: "value" }).replace(/<\/text>$/, u + "</text>");
    }
    function escText(s) {
        return text(0, 0, s, { size: 1, fill: P.text }).replace(/^<text[^>]*>/, "").replace(/<\/text>$/, "");
    }
    /** The second line under the state: the detail, then the mode, as far as each is shown. */
    function subline(f, info) {
        if (!f.online)
            return "";
        return [info.detail ? f.detail : "", info.mode ? f.mode : ""].filter(Boolean).join(" · ");
    }
    /** (1.3) The pieces of the subline: the detail and the mode, as far as each is shown. */
    function subParts(f, info) {
        if (!f.online)
            return [];
        return pairParts(info.detail ? f.detail : "", info.mode ? f.mode : "");
    }
    /** The size the subline is drawn at, at its biggest piece (for what is laid out round it). */
    function partsSize(parts, size) {
        return parts.reduce((z, p) => Math.max(z, S(p[1], size)), 0) || size;
    }
    /** (1.3) The subline drawn in one line at `size`, its pieces each in their own size, fitted to maxW. */
    function subText(f, info, x, y, size, maxW, o) {
        return mixLine(x, y, subParts(f, info), [size], maxW, o, T, (z) => z * CAPF$1.detail).svg;
    }
    function frame(ink, stroke, op = 1, w = 2, rx = 20) {
        return `<rect x="3" y="3" width="138" height="138" rx="${rx}" fill="none" stroke="${stroke}" stroke-opacity="${n(op)}" stroke-width="${n(w)}"/>`;
    }
    function doc(body, defs = "") {
        return svgDoc(144, 144, body, defs);
    }
    const grad = (id, a, oa, b, ob, x2 = 0, y2 = 1) => `<linearGradient id="${id}" x1="0" y1="0" x2="${x2}" y2="${y2}"><stop offset="0" stop-color="${a}" stop-opacity="${n(oa)}"/><stop offset="1" stop-color="${b}" stop-opacity="${n(ob)}"/></linearGradient>`;
    // ------------------------------------------------------------------ the looks
    /** Minimal: a big icon on black, a soft disc behind it when lit; a line of state, the name small. */
    function minimal(f, o) {
        const ink = DARK, i = o.info;
        const c = f.online ? f.accent : P.crit;
        const lit = f.active && f.online;
        let body = rect(0, 0, 144, 144, 0, X.night);
        let defs = "";
        let bottom = 138;
        if (i.name && f.name) {
            const ns = S("name", 13);
            const nl = nameLines(f.name, o.fit, ns, 128, 600, 1);
            body += text(72, 136, nl.lines[0], { size: nl.size, weight: 600, fill: ink.dim, anchor: "middle", role: "name" });
            bottom = 120 - dz(ns, 13) * 0.76;
        }
        if (i.graph && f.series.length >= 2) {
            const g = graph(f, i, 24, bottom - 18, 96, 18, f.stateColour ?? c, ink, "mg");
            body += g.body;
            defs += g.defs;
            bottom -= 24;
        }
        else if (i.graph && f.level !== null) {
            body += graph(f, i, 40, bottom - 4, 64, 4, c, ink, "mg").body;
            bottom -= 10;
        }
        if (i.state || (i.detail && f.detail) || (i.mode && f.mode)) {
            const w = i.state ? [[stateText(f), "value"], unitPart(f)] : subParts(f, i).length ? subParts(f, i) : [["", "detail"]];
            const big = !i.icon;
            if (!big && i.state && subline(f, i)) {
                // the detail and the mode small under the state, the icon a little smaller for them
                body += subText(f, i, 72, bottom - 1, 11, 128, { weight: 600, fill: ink.dim, anchor: "middle" });
                bottom -= 14 + dz(partsSize(subParts(f, i), 11), 11) * 0.76;
            }
            const fs = mixLine(72, bottom - 3, w, big ? [40, 32, 26, 20] : [17, 15, 13], 124, { weight: 700, fill: !f.online ? ink.crit : f.stateColour ?? (lit ? c : offInk(f, ink.dim)), anchor: "middle" }, T, (z) => z * CAPF$1.value);
            body += fs.svg;
            bottom -= fs.size + 6;
            if (big && i.state && subline(f, i)) {
                body += subText(f, i, 72, bottom - 2, 12.5, 124, { weight: 500, fill: ink.dim, anchor: "middle" });
                bottom -= 18 + dz(partsSize(subParts(f, i), 12.5), 12.5) * 0.76;
            }
        }
        if (i.icon) {
            const sz = Math.max(26, Math.min(78, bottom - 22));
            const cy = (8 + bottom) / 2;
            let disc = "";
            if (lit)
                disc += `<circle cx="72" cy="${n(cy)}" r="${n(sz * 0.74)}" fill="${c}" fill-opacity="0.16"/>`;
            if (offLit(f))
                disc += `<circle cx="72" cy="${n(cy)}" r="${n(sz * 0.74)}" fill="${f.offAccent}" fill-opacity="0.1"/>`;
            body += IC(f.icon, 72 - sz / 2, cy - sz / 2, sz, lit ? c : !f.online ? ink.crit : offInk(f, ink.muted), 1.8, { under: disc, ax: 72, ay: cy });
        }
        body += badges$2(f, i, ink);
        return doc(body, defs);
    }
    /** Big value: the state as large as it fits, the name small on top, the detail and the graph under it. */
    function bigvalue(f, o) {
        const ink = DARK, i = o.info, c = f.accent;
        let b = rect(0, 0, 144, 144, 0, "url(#bg)") + frame(ink, f.active ? c : offInk(f, ink.line), f.active || offLit(f) ? 0.7 : 1);
        let x0 = 14;
        if (i.icon) {
            b += IC(f.icon, 13, 13, 20, f.active ? c : offInk(f, ink.dim), 2);
            x0 = 39 + ig$2(20);
        }
        let nameFoot = 0;
        if (i.name && f.name) {
            const ns = S("name", 13, 18);
            const nl = nameLines(f.name, o.fit, ns, 128 - x0 - (f.hold || !f.online || !f.allowed ? 26 : 0) - (T.name !== 1 && f.badge ? 30 : 0) - badgeRoom(f), 650, 1);
            nameFoot = dz(ns, 13) * 0.6;
            b += text(x0, 29 + nameFoot, nl.lines[0], { size: nl.size, weight: 650, fill: ink.dim, role: "name" });
        }
        const hasGraph = i.graph && (f.series.length >= 2 || f.level !== null || f.kind === "reading");
        const sub = subline(f, i);
        const vy = hasGraph ? (sub ? 76 : 84) : sub ? 88 : 96;
        if (i.state)
            b += value(f, 72, vy, 124, [54, 46, 38, 30, 24, 19], f.stateColour ?? (f.active ? c : offInk(f, ink.text)), ink, "middle", 800, room(vy, (i.name && f.name ? 36 : 14) + nameFoot));
        if (sub)
            b += subText(f, i, 72, vy + 20 + dz(partsSize(subParts(f, i), 13.5), 13.5) * 0.5, 13.5, 126, { weight: 600, fill: f.active ? c : ink.dim, anchor: "middle" });
        let defs = grad("bg", P.panel2, 1, P.bg, 1);
        if (hasGraph) {
            const g = graph(f, i, 14, 110, 116, 22, f.stateColour ?? c, ink, "g");
            b += g.body;
            defs += g.defs;
        }
        else if (i.room && f.room)
            b += text(72, 132, fit(f.room, S("room", 12), 124, 500), { size: S("room", 12), weight: 500, fill: ink.muted, anchor: "middle", role: "room" });
        b += badges$2(f, i, ink);
        return doc(b, defs);
    }
    /** Solid fill: lit, the whole key is the accent and the words are dark on it; unlit, a dark panel. */
    function solid(f, o) {
        const i = o.info, c = f.accent;
        const lit = f.active && f.online;
        const ink = lit ? { ...DARK, text: P.bg, dim: P.panel2, muted: P.panel2, line: P.bg, badge: P.bg } : DARK;
        let defs = lit ? grad("fill", c, 1, c, 0.72, 1, 1) : grad("fill", P.panel2, 1, P.bg, 1);
        let b = `<rect width="144" height="144" rx="0" fill="url(#fill)"/>`;
        b += lit ? `<rect x="3" y="3" width="138" height="138" rx="20" fill="none" stroke="${X.white}" stroke-opacity="0.35" stroke-width="2"/>` : frame(DARK, offInk(f, P.line));
        if (i.icon) {
            const disc = `<circle cx="36" cy="36" r="23" fill="${lit ? P.bg : P.panel}" fill-opacity="${lit ? 0.16 : 1}" stroke="${lit ? P.bg : offInk(f, P.line)}" stroke-opacity="${lit ? 0.25 : 1}" stroke-width="1.5"/>`;
            b += IC(f.icon, 22, 22, 28, lit ? P.bg : f.online ? offInk(f, P.dim) : P.crit, 2, { under: disc, box: { x: 12.25, y: 12.25, w: 47.5, h: 47.5 } });
        }
        const sub = subline(f, i);
        let y = 86;
        const nb = nameBlock(f, o, 14, 133, 118, ink, 14.5, "start", i.state || sub ? 1 : 2);
        // (1.3) a taller name block lifts the value and the line under it
        const zs = partsSize(subParts(f, i), 13);
        let sy = (i.state ? (sub ? 82 : 88) : 86) + 17 + dz(zs, 13) * 0.6;
        const lift = T === ONE ? 0 : Math.max(0, (sub ? sy : (sub ? 82 : 88)) - (nb.top + 2));
        if (i.state) {
            y = (sub ? 82 : 88) - lift;
            b += value(f, 14, y, 120, [30, 26, 22, 18], lit ? P.bg : f.stateColour ?? offInk(f, P.dim), ink, "start", 800, room(y, i.icon ? 60 + ig$2(47.5) : 14));
        }
        sy -= lift;
        if (sub)
            b += subText(f, i, 14, sy, 13, 120, { weight: 650, fill: lit ? P.panel2 : f.active ? c : P.muted });
        b += nb.svg;
        if (i.graph && f.level !== null && f.series.length < 2) {
            const g = graph(f, i, 76, 34, 54, 6, lit ? P.bg : c, ink, "g");
            b += g.body;
        }
        else if (i.graph && f.series.length >= 2) {
            const g = graph(f, i, 68, 24, 62, 26, lit ? P.bg : c, ink, "g");
            b += g.body;
            defs += g.defs;
        }
        b += badges$2(f, i, ink, 13, true);
        return doc(b, defs);
    }
    /** Neon: a glowing outline in the accent on near-black; unlit, a faint one. */
    function neon(f, o) {
        const i = o.info, ink = DARK, c = f.online ? f.accent : P.crit;
        const lit = f.active && f.online;
        let b = rect(0, 0, 144, 144, 0, X.night);
        if (lit) {
            b += `<rect x="7" y="7" width="130" height="130" rx="22" fill="none" stroke="${c}" stroke-opacity="0.10" stroke-width="12"/>`;
            b += `<rect x="7" y="7" width="130" height="130" rx="22" fill="none" stroke="${c}" stroke-opacity="0.22" stroke-width="6"/>`;
            b += `<rect x="7" y="7" width="130" height="130" rx="22" fill="none" stroke="${c}" stroke-width="2.4"/>`;
        }
        else
            b += `<rect x="7" y="7" width="130" height="130" rx="22" fill="none" stroke="${f.online ? offInk(f, P.muted) : P.crit}" stroke-opacity="${f.online ? 0.55 : 0.8}" stroke-width="1.6" stroke-dasharray="${f.online ? "0" : "6 5"}"/>`;
        const texts = (i.state ? 1 : 0) + (i.name ? 1 : 0);
        const sz = texts ? 34 : 56;
        const cy = texts ? 42 : 72;
        if (i.icon) {
            const glowing = lit ? icon$1(f.icon, 72 - sz / 2, cy - sz / 2, sz, c, 5.5).replace('stroke-width="5.5"', 'stroke-width="5.5" stroke-opacity="0.18"') : "";
            b += IC(f.icon, 72 - sz / 2, cy - sz / 2, sz, lit ? c : offInk(f, P.muted), 1.9, { under: glowing });
        }
        let y = i.icon ? 84 : 66;
        if (i.state) {
            const cap = room(y, i.icon ? cy + sz / 2 + 2 + ig$2(sz) / 2 : 14);
            if (lit)
                b += value(f, 72, y, 116, [26, 22, 18, 15], c, ink, "middle", 750, cap).replace(/fill="([^"]+)"/, 'fill="$1" fill-opacity="0.25" stroke="' + c + '" stroke-opacity="0.25" stroke-width="3"');
            b += value(f, 72, y, 116, [26, 22, 18, 15], f.stateColour ?? (lit ? c : offInk(f, P.dim)), ink, "middle", 750, cap);
            y += 18;
        }
        const sub = subline(f, i);
        if (sub) {
            const zs = partsSize(subParts(f, i), 12);
            y += dz(zs, 12) * 0.76;
            b += subText(f, i, 72, y, 12, 116, { weight: 600, fill: lit ? P.text : P.muted, anchor: "middle" });
            y += 14;
        }
        const nb = nameBlock(f, sub ? { ...o, info: { ...i, room: false } } : o, 72, 128, 112, ink, 13.5, "middle", 1, lit ? P.text : P.dim);
        if (nb.top > y - 8 || !i.state)
            b += nb.svg;
        let defs = "";
        if (i.graph && f.series.length >= 2 && !i.state) {
            const g = graph(f, i, 24, 92, 96, 18, c, ink, "g");
            b += g.body;
            defs = g.defs;
        }
        else if (i.graph && f.level !== null)
            b += graph(f, i, 30, 134, 84, 3, c, ink, "g").body;
        b += badges$2(f, i, ink, 15);
        return doc(b, defs);
    }
    /** Ring gauge: a ring that fills with the level (whole when on), the icon and value inside it. */
    function ring(f, o) {
        const i = o.info, ink = DARK, c = f.online ? f.accent : P.crit;
        const lit = f.active && f.online;
        const named = (i.name && f.name) || (i.room && f.room);
        const cx = 72, cy = named ? 60 : 72, r = named ? 40 : 52;
        let b = rect(0, 0, 144, 144, 0, "url(#bg)") + frame(ink, P.line);
        const lv = i.graph && f.level !== null ? Math.max(0, Math.min(1, f.level)) : onFill(f, lit);
        const mk = f.level !== null ? markOf(f, i) : null;
        b += ringEl(cx, cy, r, 8, (r, sw) => {
            let m = `<circle cx="${cx}" cy="${cy}" r="${n(r)}" fill="none" stroke="${offInk(f, P.line)}"${offLit(f) ? ' stroke-opacity="0.45"' : ""} stroke-width="${n(sw)}"/>`;
            if (f.online && lv > 0)
                m += lv >= 1 ? `<circle cx="${cx}" cy="${cy}" r="${n(r)}" fill="none" stroke="${c}" stroke-width="${n(sw)}"/>`
                    : `<path d="${arcPath(cx, cy, r, 0, 360 * lv)}" fill="none" stroke="${c}" stroke-width="${n(sw)}" stroke-linecap="round"/>`;
            if (mk !== null)
                m += notch(cx, cy, r, 360 * mk, 7 * (sw / 8), X.white, P.bg);
            return m;
        });
        if (lit)
            b += `<circle cx="${cx}" cy="${cy}" r="${r - 9}" fill="${c}" fill-opacity="0.1"/>`;
        const st = i.state;
        if (i.icon) {
            const s = st ? 22 : 38;
            b += IC(f.icon, cx - s / 2, st ? cy - 30 : cy - s / 2, s, lit ? c : offInk(f, P.dim), 2);
        }
        if (st) {
            const vy = i.icon ? cy + 10 : cy + 7;
            b += value(f, cx, vy, r * 1.55, named ? [24, 20, 16, 13] : [30, 26, 20, 16], f.stateColour ?? (lit ? P.text : offInk(f, P.dim)), ink, "middle", 750, room(vy, i.icon ? cy - 7 + ig$2(22) : cy - r + 12));
            const sub = i.detail && f.online ? f.detail : "";
            const ds = S("detail", 10.5, 13);
            if (sub)
                b += text(cx, cy + (i.icon ? 25 : 24) + dz(ds, 10.5) * 0.5, fit(sub, ds, r * 1.45, 600), { size: ds, weight: 600, fill: lit ? c : P.muted, anchor: "middle", role: "detail" });
        }
        const modeLine = i.mode && f.online ? f.mode : "";
        const ms = S("mode", named ? 11 : 10, named ? 14 : 12);
        if (modeLine && named)
            b += text(72, cy + r + 15 + dz(ms, 11) * 0.5, fit(modeLine, ms, 124, 700), { size: ms, weight: 700, fill: lit ? c : P.dim, anchor: "middle", role: "mode" });
        else if (modeLine)
            b += text(cx, cy + r - 8, fit(modeLine, ms, r * 1.2, 700), { size: ms, weight: 700, fill: lit ? c : P.dim, anchor: "middle", role: "mode" });
        if (named)
            b += nameBlock(f, modeLine ? { ...o, info: { ...i, room: false } } : o, 72, 136, 124, ink, modeLine ? 12 : 13.5, "middle", 1).svg;
        b += badges$2(f, i, ink, 10);
        return doc(b, grad("bg", P.panel2, 1, P.bg, 1));
    }
    /** Two-tone: the top a band in the accent (lit) with the icon and the state, the bottom dark with the name. */
    function split(f, o) {
        const i = o.info, c = f.online ? f.accent : P.crit;
        const lit = f.active && f.online;
        const band = i.name || i.room ? 66 : 144;
        let b = rect(0, 0, 144, 144, 0, P.bg);
        b += band >= 144 ? rect(0, 0, 144, 144, 0, lit ? "url(#band)" : P.panel2)
            : `<path d="M 0 0 H 144 V ${band} H 0 Z" fill="${lit ? "url(#band)" : P.panel2}"/>` + `<path d="M 0 ${band} H 144" stroke="${lit ? c : offInk(f, P.line)}" stroke-width="2"/>`;
        if (offLit(f))
            b += band >= 144 ? rect(0, 0, 144, 144, 0, f.offAccent, 'fill-opacity="0.14"') : `<path d="M 0 0 H 144 V ${band} H 0 Z" fill="${f.offAccent}" fill-opacity="0.14"/>`;
        const on = lit ? P.bg : offInk(f, P.dim);
        if (i.icon)
            b += IC(f.icon, 13, band >= 144 ? 14 : 14, band >= 144 ? 34 : 30, lit ? P.bg : f.online ? offInk(f, P.dim) : P.crit, 2);
        if (i.state) {
            const ink = lit ? { dim: P.panel2, crit: P.bg } : DARK;
            b += value(f, 131, band >= 144 ? 96 : 56, i.icon ? 80 : 118, band >= 144 ? [40, 32, 26, 20] : [24, 20, 16, 13], f.stateColour && !lit ? f.stateColour : on, ink, "end", 800, band >= 144 ? room(96, f.badge ? 36 : 14) : room(56, f.badge ? 34 : 10));
        }
        const sub = subline(f, i);
        let defs = grad("band", c, 1, c, 0.78, 1, 1);
        const ink = DARK;
        if (band < 144) {
            const nb = nameBlock(f, o, 14, (sub || i.graph ? 118 : 132) - (sub ? dz(partsSize(subParts(f, i), 12.5), 12.5) * 0.76 : 0), 118, ink, 15, "start", sub || i.graph ? 1 : 2);
            b += nb.svg;
            if (sub)
                b += subText(f, i, 14, 135, 12.5, 118, { weight: 600, fill: lit ? c : P.muted });
            else if (i.graph) {
                const g = graph(f, i, 14, 124, 116, 12, c, ink, "g");
                b += g.body;
                defs += g.defs;
            }
        }
        else if (sub)
            b += subText(f, i, 131, 118 + dz(partsSize(subParts(f, i), 13), 13) * 0.6, 13, 118, { weight: 600, fill: lit ? P.panel2 : P.muted, anchor: "end" });
        b += frame(ink, lit ? c : offInk(f, P.line), lit || offLit(f) ? 0.5 : 1);
        b += badges$2(f, i, lit && band >= 144 ? { ...DARK, badge: P.bg } : DARK, band >= 144 ? 13 : 13, lit);
        return doc(b, defs);
    }
    /** Glass: a frosted pane over a glow of the accent, a bright edge and a sheen across the top. */
    function glass(f, o) {
        const i = o.info, ink = DARK, c = f.online ? f.accent : P.crit;
        const lit = f.active && f.online;
        const oc = lit ? c : offInk(f, c);
        let defs = `<radialGradient id="orb" cx="0.3" cy="0.3" r="0.8"><stop offset="0" stop-color="${oc}" stop-opacity="${lit ? 0.75 : offLit(f) ? 0.4 : 0.18}"/><stop offset="1" stop-color="${oc}" stop-opacity="0"/></radialGradient>`
            + grad("sheen", X.white, 0.16, X.white, 0) + grad("bg", P.panel2, 1, X.night, 1, 1, 1);
        let b = rect(0, 0, 144, 144, 0, "url(#bg)");
        b += `<circle cx="40" cy="40" r="70" fill="url(#orb)"/>`;
        b += rect(8, 8, 128, 128, 22, X.white, `fill-opacity="${lit ? 0.07 : 0.04}" stroke="${X.white}" stroke-opacity="${lit ? 0.3 : 0.14}" stroke-width="1.4"`);
        b += `<path d="M 30 8 H 114 A 22 22 0 0 1 136 30 V 52 C 96 40 52 44 8 60 V 30 A 22 22 0 0 1 30 8 Z" fill="url(#sheen)"/>`;
        if (i.icon)
            b += IC(f.icon, 20, 20, 30, lit ? X.white : f.online ? offInk(f, P.dim) : P.crit, 2);
        const sub = subline(f, i);
        if (i.state)
            b += value(f, 128, 58, i.icon ? 70 : 110, [26, 22, 18, 14], f.stateColour ?? (lit ? X.white : offInk(f, P.dim)), ink, "end", 750, room(58, f.badge ? 34 : 14));
        if (sub)
            b += subText(f, i, 128, 74 + dz(partsSize(subParts(f, i), 12), 12) * 0.5, 12, 108, { weight: 600, fill: lit ? c : P.muted, anchor: "end" });
        if (i.graph && (f.series.length >= 2 || f.level !== null)) {
            const g = graph(f, i, 20, 80, 104, 14, lit ? c : P.muted, ink, "g");
            b += g.body;
            defs += g.defs;
        }
        b += nameBlock(f, o, 20, 126, 106, ink, 14.5, "start", 2, lit ? X.white : P.text).svg;
        b += badges$2(f, i, ink, 12, true);
        return doc(b, defs);
    }
    /** Bold label: the name, big, set like a sign; the state as a bar under it that fills with the level. */
    function label(f, o) {
        const i = o.info, ink = DARK, c = f.online ? f.accent : P.crit;
        const lit = f.active && f.online;
        let b = rect(0, 0, 144, 144, 0, P.bg) + frame(ink, lit ? c : offInk(f, P.line), lit || offLit(f) ? 0.6 : 1);
        if (i.icon)
            b += IC(f.icon, 14, 14, 20, lit ? c : offInk(f, P.dim), 2.1);
        const wrole = i.name && f.name ? "name" : i.room && f.room ? "room" : "value";
        const words = i.name && f.name ? f.name : i.room && f.room ? f.room : i.state ? stateText(f) : "";
        const nl = nameLines(words, o.fit === "cut" ? "cut" : "fit", S(wrole, 25, 30), 124, 800, 3);
        const lines = nl.lines.length > 2 ? nl.lines.slice(0, 2) : nl.lines;
        let y = 74 - (lines.length - 1) * nl.size * 0.55;
        for (const l of lines) {
            b += text(72, y, l, { size: nl.size, weight: 800, fill: lit ? P.text : P.dim, anchor: "middle", spacing: -0.3, role: wrole });
            y += nl.size * 1.08;
        }
        const lv = i.graph && f.level !== null ? Math.max(0, Math.min(1, f.level)) : onFill(f, lit);
        b += barEl(36, 102, 72, 5, (y, h) => rect(36, y, 72, h, h / 2, offInk(f, P.line), offLit(f) ? 'fill-opacity="0.5"' : "")
            + (lv > 0 && f.online ? rect(36, y, Math.max(h, 72 * lv), h, h / 2, c) : ""));
        const sub = subline(f, i);
        if (i.state) {
            const st = [[stateText(f), "value"], unitPart(f)];
            const zs = sub ? partsSize(subParts(f, i), 11) : 11;
            const sy = 137 + Math.min(4, dz(zs, 11) * 0.3);
            b += mixLine(72, (sub ? 122 : 127) + (sub ? dz(zs, 11) * 0.6 : 0), st, [13], 124, { weight: 700, fill: !f.online ? P.crit : f.stateColour ?? (lit ? c : offInk(f, P.muted)), anchor: "middle" }, T, (z) => z * 1.5).svg;
            if (sub)
                b += subText(f, i, 72, sy, 11, 124, { weight: 600, fill: P.muted, anchor: "middle" });
        }
        else if (sub)
            b += subText(f, i, 72, 127, 12.5, 124, { weight: 600, fill: P.muted, anchor: "middle" });
        b += badges$2(f, i, ink);
        return doc(b);
    }
    /** Status dot: a lamp at the top left - lit, hollow or red - with the state beside it in clean type. */
    function dot(f, o) {
        const i = o.info, ink = DARK, c = f.accent;
        const lit = f.active && f.online;
        const lamp = !f.online ? P.crit : f.stateColour ?? (lit ? c : offInk(f, P.muted));
        let b = rect(0, 0, 144, 144, 0, P.panel) + frame(ink, P.line, 1, 1.5, 18);
        if (lit || !f.online)
            b += `<circle cx="25" cy="27" r="14" fill="${lamp}" fill-opacity="0.18"/>`;
        b += lit || !f.online || f.stateColour ? `<circle cx="25" cy="27" r="8" fill="${lamp}"/>` : `<circle cx="25" cy="27" r="7" fill="none" stroke="${lamp}" stroke-width="2.4"/>`;
        const nb = (!f.allowed ? 1 : 0) + (!f.online ? 1 : 0) + (f.hold ? 1 : 0) + (i.battery && f.battery !== null && f.battery <= 20 ? 1 : 0);
        const vz = i.state ? grow(22, T.value, 28) : 22;
        if (i.state)
            b += value(f, 42, 35 + dz(vz, 22) * 0.6, 86 - nb * 22 - ((T.value !== 1 || T.unit !== 1) && f.badge ? 30 : 0) - badgeRoom(f), [22, 19, 16, 13], lit || !f.online ? P.text : f.stateColour ?? P.dim, ink, "start", 700, 28);
        const det = i.detail && f.online ? f.detail : "", md = i.mode && f.online ? f.mode : "";
        const dsz = S("detail", 12.5, 16), msz = S("mode", 11.5, 15);
        const dy = 53 + dz(vz, 22) * 0.6 + dz(dsz, 12.5) * 0.6;
        if (det)
            b += text(42, dy, fit(det, dsz, i.icon ? 56 - ig$2(30) : 88, 600), { size: dsz, weight: 600, fill: lit ? c : P.muted, role: "detail" });
        if (md)
            b += text(42, det ? dy + 15 + dz(msz, 11.5) * 0.8 : 53 + dz(vz, 22) * 0.6 + dz(msz, 11.5) * 0.6, fit(md, msz, i.icon ? 56 - ig$2(30) : 88, 700), { size: msz, weight: 700, fill: P.dim, role: "mode" });
        if (i.icon)
            b += IC(f.icon, 100, 44, 30, lit ? c : offInk(f, P.muted), 1.9);
        let defs = "";
        if (i.graph && (f.series.length >= 2 || f.level !== null)) {
            const g = graph(f, i, 14, md && det ? 74 : 70, 76, md && det ? 12 : 14, lamp, ink, "g");
            b += g.body;
            defs = g.defs;
        }
        b += nameBlock(f, o, 14, 131, 118, ink, 15, "start", 2).svg;
        b += badges$2(f, i, ink, 12);
        return doc(b, defs);
    }
    /** Light: the Classic layout on bright paper with dark ink - for decks beside a bright screen. */
    function light(f, o) {
        const i = o.info, ink = PAPER, c = f.online ? f.accent : X.inkCrit;
        const lit = f.active && f.online;
        let defs = grad("bg", X.white, 1, X.paper2, 1) + (lit ? grad("glow", c, 0.3, c, 0) : "");
        let b = rect(0, 0, 144, 144, 0, "url(#bg)") + (lit ? `<rect width="144" height="72" fill="url(#glow)"/>` : "");
        b += frame(ink, lit ? c : offInk(f, X.paperLine), 1, 2);
        if (i.icon) {
            const tile = rect(14, 14, 44, 44, 13, lit ? c : offInk(f, X.white), `fill-opacity="${lit ? 0.2 : offLit(f) ? 0.12 : 1}" stroke="${lit ? c : offInk(f, X.paperLine)}" stroke-width="1.5"`);
            b += IC(f.icon, 22, 22, 28, lit ? X.ink : f.online ? offInk(f, X.inkDim) : X.inkCrit, 2, { under: tile, box: { x: 13.25, y: 13.25, w: 45.5, h: 45.5 } });
        }
        const sub = subline(f, i);
        const nb = nameBlock(f, o, 14, 133, 118, ink, 14.5, "start", i.state || sub ? 1 : 2);
        // (1.3) a taller name block lifts the value and the line under it
        const sy0 = 99 + dz(partsSize(subParts(f, i), 13), 13) * 0.6;
        const lift = T === ONE ? 0 : Math.max(0, (sub ? sy0 : sub ? 82 : 88) - (nb.top + 2));
        if (i.state)
            b += value(f, 14, (sub ? 82 : 88) - lift, 118, [28, 24, 20, 16], f.stateColour ? f.stateColour : lit ? X.ink : X.inkDim, ink, "start", 800, room((sub ? 82 : 88) - lift, i.icon ? 61 + ig$2(45.5) : 14));
        if (sub)
            b += subText(f, i, 14, sy0 - lift, 13, 118, { weight: 650, fill: lit ? X.ink : X.inkMuted });
        if (i.graph && (f.series.length >= 2 || (f.level !== null && f.kind !== "control"))) {
            const g = graph(f, i, 66, 22, 64, 26, c, ink, "g");
            b += g.body;
            defs += g.defs;
        }
        b += nb.svg;
        b += badges$2(f, i, ink, 13, true);
        return doc(b, defs);
    }
    /** High contrast: black and white with thick lines; lit, the key turns white with black words. */
    function contrast(f, o) {
        const i = o.info;
        const lit = f.active && f.online;
        const ink = lit ? { ...HC, bg: X.white, text: X.black, dim: X.black, muted: X.black, line: X.black, badge: X.white, crit: P.bg } : HC;
        let b = rect(0, 0, 144, 144, 0, lit ? X.white : X.black);
        b += `<rect x="4" y="4" width="136" height="136" rx="16" fill="none" stroke="${!f.online ? X.hcRed : lit ? X.black : offInk(f, X.white)}" stroke-width="5"${f.online ? "" : ' stroke-dasharray="10 6"'}/>`;
        if (i.icon)
            b += IC(f.icon, 16, 16, 34, lit ? X.black : offInk(f, X.white), 2.8);
        const sub = subline(f, i);
        if (i.state) {
            const t = upperWords(stateText(f));
            const vy = sub ? 86 : 92;
            const top = i.icon ? 54 + ig$2(34) : 14;
            b += mixLine(16, vy, [[t, "value"], unitPart(f)], [30, 26, 22, 18, 15], 116, { weight: 900, fill: !f.online ? X.hcRed : lit ? X.black : f.stateColour ? X.hcYellow : offInk(f, X.white) }, T, () => room(vy, top)).svg;
        }
        if (sub)
            b += subText(f, i, 16, 104 + dz(partsSize(subParts(f, i), 13.5), 13.5) * 0.6, 13.5, 114, { weight: 800, fill: lit ? X.black : X.hcYellow });
        if (i.graph && (f.series.length >= 2 || f.level !== null)) {
            const g = graph(f, i, 64, 24, 64, 22, lit ? X.black : X.hcYellow, ink, "g", T.detail, (body) => body.replace(/url\(#g\)/, lit ? X.white : X.black));
            b += g.body;
        }
        b += nameBlock(f, sub && i.state ? { ...o, info: { ...i, room: false } } : o, 16, 131, 114, ink, 15, "start", i.state || sub ? 1 : 2, lit ? X.black : X.white).svg.replace(/font-weight="650"/g, 'font-weight="800"');
        b += badges$2(f, i, ink, 14, true);
        return doc(b);
    }
    // ------------------------------------------------------------------ (1.2) the clear looks
    //
    // Ten looks that say one thing big - the state or the value - and at most one small line
    // with it (the name, else the room). A thermostat adds its target and mode and a moving blind
    // says so; the power, the trend and the rest stay off these keys even when they are shown
    // elsewhere. Every piece still goes when its choice is switched off, and the graph is drawn
    // only where it fits without clutter: a level as a bar, an arc or a fill, a sparkline, columns.
    /** The one small line: the name, else the room. */
    function caption(f, o, x, y, maxW, size, fill, anchor = "middle", weight = 650, opacity) {
        const i = o.info;
        const role = i.name && f.name ? "name" : "room";
        const t = i.name && f.name ? f.name : i.room && f.room ? f.room : "";
        if (!t)
            return "";
        const nl = nameLines(t, o.fit, S(role, size), maxW, weight, 1);
        return text(x, y, nl.lines[0], { size: nl.size, weight, fill, anchor, opacity, role });
    }
    /** (1.3) How much the caption grew (what is laid out above it moves up as much). */
    function capLift(f, o, size) {
        const i = o.info;
        const role = i.name && f.name ? "name" : "room";
        return i.name && f.name || i.room && f.room ? dz(S(role, size), size) * 0.76 : 0;
    }
    function mkTag(d, m) {
        const parts = pairParts(d, m);
        return parts.length ? { s: parts.map((p) => p[0]).join(""), parts } : "";
    }
    /** What is essential besides the state: a thermostat's target and mode, a blind on its way. */
    function tag(f, i) {
        if (!f.online || !i.state)
            return "";
        if (f.kind === "thermostat") {
            // "→ 22.0 °C" said as "→ 22.0°": the unit is already by the big value
            const d = i.detail ? f.detail.replace(/\s*°[CF]$/, "°") : "";
            return mkTag(d, i.mode ? f.mode : "");
        }
        if (f.kind === "blinds")
            return mkTag(i.detail ? f.detail : "", "");
        if (TAGGED.has(f.kind))
            return i.detail ? mkTag(f.detail, "") : mkTag("", i.mode ? f.mode : "");
        return "";
    }
    /** The tag's size as drawn (its biggest piece), for what is laid out under or round it. */
    function tagSize(t, size) {
        return t ? partsSize(t.parts, size) : size;
    }
    /** (1.3) How much taller the tag grew, for what sits above it. */
    function tagLift(t, size) {
        return t ? dz(tagSize(t, size), size) * 0.76 : 0;
    }
    /** The tag in one line, a little smaller before it is cut. */
    function tagText(x, y, t, maxW, size, fill, anchor = "start", opacity) {
        return mixLine(x, y, t.parts, [size, size * 0.9, size * 0.8], maxW, { weight: 700, fill, anchor, opacity }, T, (z) => z * CAPF$1.detail).svg;
    }
    /**
     * The big words: the state and its unit (with the state hidden, the detail and the mode, smaller). Size 0: nothing to say.
     * (1.3) `band`: the sizes the layout has room for, of those the value's factor makes (the base sizes are what the unit goes by).
     */
    function bigWords(f, i, sizes, maxW, weight = 800, upper = false, band, cap, grown) {
        const within = (l) => {
            if (!band)
                return l;
            const ok = l.filter(band);
            return ok.length ? ok : [l[l.length - 1]];
        };
        const base = within(sizes);
        if (!i.state) {
            const parts = subParts(f, i);
            if (!parts.length)
                return { words: "", unit: "", size: 0, usize: 0, role: "detail" };
            const s = parts.map((p) => p[0]).join("");
            const role = parts[0][1];
            const cands = base.map((a) => Math.round(a * 0.55));
            if (parts.every((p) => T[p[1]] === T[role])) {
                // as big as the value's own sizes, at most
                const t = fitSizeK(s, cands, T[role], maxW, weight, (z) => z / 0.55);
                return { words: t.text, unit: "", size: t.size, usize: 0, role, ...(parts.length > 1 ? { multi: parts.map((p) => p[1]).join(" ") } : {}) };
            }
            return { words: s, unit: "", size: partsSize(parts, cands[0]), usize: 0, role, svgParts: parts, cands, maxW };
        }
        const v = upper ? upperWords(stateText(f)) : stateText(f);
        const unit = f.unit && f.online ? f.unit : "";
        const uk = T.unit === 1 ? 1 : S("unit", 14) / 14;
        // (1.3) room for the unit as at the band's biggest size - with an element grown into the band, as at the biggest size of all,
        // so a narrower band never leaves the value more room than it had
        const room0 = unit ? maxW - Math.min(44, textWidth(unit, Math.max(11, (elemsOn() ? sizes : base)[0] * 0.42), 650) + 4) : maxW;
        // bigger, as far as the place has room - and never smaller than at 100 %
        const b0 = T.value > 1 && grown ? fitSize(v, base, room0, weight).size : 0;
        const scaled0 = T.value === 1 ? base : within(SS("value", sizes, cap)).filter((s) => !grown || grown(s) || s <= b0);
        const scaled = T.value < 1 && scaled0.length ? smallerThan(scaled0, fitSize(v, base, room0, weight).size * T.value) : scaled0;
        if (T.value === 1 && uk === 1) {
            const vf = fitSize(v, base, room0, weight);
            return { words: vf.text, unit, size: vf.size, usize: Math.max(11, vf.size * 0.42), role: "value" };
        }
        const f0 = fitSize(v, base, room0, weight);
        const uz0 = Math.max(11, f0.size * 0.42);
        const r = fitWithUnit(v, scaled.length ? scaled : base, unit ? fit(unit, 14 * uk, 44 * uk, 650) : "", uz0, uz0 * uk, maxW, weight, 650, 3);
        // never smaller than at 100 % for being asked to be bigger: as at 100 %, then
        if (T.value > 1 && r.size < f0.size)
            return { words: f0.text, unit, size: f0.size, usize: uz0, role: "value" };
        return { words: r.text, unit, size: r.size, usize: r.usize, role: "value" };
    }
    /** Draws the big words: the unit a smaller tspan, offline in red. */
    function drawBig(b, f, x, y, fill, unitFill, anchor, extra = "", spacing = -0.6) {
        if (!b.size)
            return "";
        if (b.svgParts) {
            const t = mixLine(x, y, b.svgParts, b.cands, b.maxW, { weight: 800, fill: f.online ? fill : P.crit, anchor, spacing }, T, (z) => z / 0.55).svg;
            return extra ? t.replace("<text ", "<text " + extra + " ") : t;
        }
        const uk = T.unit === 1 ? 1 : S("unit", 14) / 14;
        const u = b.unit ? `<tspan dx="3" font-size="${n(b.usize)}" font-weight="650" fill="${unitFill}"${smallFaint(f, fill, unitFill)}${roleAttr()}>${escText(fit(b.unit, 14 * uk, 44 * uk, 650))}</tspan>` : "";
        let t = text(x, y, b.words, { size: b.size, weight: 800, fill: f.online ? fill : P.crit, anchor, spacing, role: b.role });
        if (b.multi && roleAttr(b.role))
            ;
        return (extra ? t.replace("<text ", "<text " + extra + " ") : t).replace(/<\/text>$/, u + "</text>");
    }
    /**
     * The level a look may draw: the item's own, in its true range (a brightness, a position, a battery,
     * a thermostat's temperature) - (1.3) never where a reading stands between the lowest and highest
     * of its history, which drew a random-looking level. None: the look shows on / off, or nothing.
     */
    function levelOf(f, i) {
        if (!i.graph || !f.online || f.level === null || !Number.isFinite(f.level))
            return null;
        return Math.max(0, Math.min(1, f.level));
    }
    /**
     * (1.3) How far a look fills with no level: whole when on (a switch, a mode word) - but never under
     * a number, where a whole ring or tube would read as its maximum (1.84 kW drawn as a full gauge).
     */
    function onFill(f, on) {
        return on && !/^[-+−]?\d/.test(f.state) ? 1 : 0;
    }
    /** (1.3) The target's place on the level's scale, to mark on an arc - when the level and the target are shown. */
    function markOf(f, i) {
        if (!i.graph || !i.target || !f.online || f.mark === null || f.mark === undefined || !Number.isFinite(f.mark))
            return null;
        return Math.max(0, Math.min(1, f.mark));
    }
    /** (1.3) A notch across an arc at angle `a` (degrees, 0 at the top): where the target stands. */
    function notch(cx, cy, r, a, w, colour, bg) {
        const rad = ((a - 90) * Math.PI) / 180;
        const c = Math.cos(rad), s = Math.sin(rad);
        const d = `M ${n(cx + (r - w) * c)} ${n(cy + (r - w) * s)} L ${n(cx + (r + w) * c)} ${n(cy + (r + w) * s)}`;
        return `<path d="${d}" stroke="${bg}" stroke-width="5" stroke-linecap="round"/><path d="${d}" stroke="${colour}" stroke-width="2.4" stroke-linecap="round" data-mark="${n(a)}"/>`;
    }
    /** A colour of ours that sits well beside the accent in a gradient. */
    function companion(c) {
        const m = {
            [P.info]: P.purple, [P.ok]: P.water, [P.warn]: P.orange, [P.crit]: P.pink, [P.purple]: P.pink, [P.orange]: P.crit,
            [P.water]: P.info, [P.pink]: P.purple, [X.yellow]: P.orange, [X.silver]: P.info, [P.dim]: P.muted,
        };
        return m[c] ?? P.purple;
    }
    const radial = (id, stops, cx = 0.5, cy = 0.5, r = 0.5) => `<radialGradient id="${id}" cx="${n(cx)}" cy="${n(cy)}" r="${n(r)}">` + stops.map(([o, c, a]) => `<stop offset="${n(o)}" stop-color="${c}" stop-opacity="${n(a)}"/>`).join("") + `</radialGradient>`;
    /** Nothing but the icon is to be shown: it is drawn big, in the middle. */
    const iconAlone = (f, o) => o.info.icon && !o.info.state && !subline(f, o.info) && !(o.info.name && f.name) && !(o.info.room && f.room);
    /** Huge: the value fills the key, a soft glow rising under it when lit, the name small at the foot. */
    function huge(f, o) {
        const i = o.info, ink = DARK, c = f.online ? f.accent : P.crit;
        const lit = f.active && f.online;
        const glow = f.stateColour ?? c;
        let defs = radial("glow", [[0, glow, 0.5], [1, glow, 0]], 0.5, 1, 0.8);
        let b = rect(0, 0, 144, 144, 0, X.night);
        if (lit)
            b += `<rect width="144" height="144" fill="url(#glow)"/>`;
        const cap = caption(f, o, 72, 134, 124, 14, lit ? P.text : P.dim);
        const tg = tag(f, i);
        if (iconAlone(f, o))
            b += IC(f.icon, 32, 32, 80, lit ? c : offInk(f, P.muted), 2);
        else if (i.icon)
            b += IC(f.icon, 14, 14, 22, lit ? c : f.online ? offInk(f, P.muted) : P.crit, 2.2);
        const lv = levelOf(f, i);
        if (i.graph && f.online && f.series.length >= 2) {
            const g = graph(f, { ...i, scale: false }, -2, 58, 148, 56, glow, ink, "g", T.detail, undefined, true);
            b += `<g opacity="${lit ? 0.5 : 0.32}">${g.body}</g>`;
            defs += g.defs;
        }
        else if (lv !== null)
            b += barEl(0, 140, 144, 4, (y, h) => rect(0, y, 144, h, 0, P.line) + rect(0, y, Math.max(h, 144 * lv), h, 0, lit ? c : offInk(f, P.muted)), "bar", "foot");
        const bottom = (cap ? 114 - capLift(f, o, 14) : 136) - (tg ? 18 + tagLift(tg, 14) : 0);
        const top = i.icon ? 40 + ig$2(22) : 12;
        const big = bigWords(f, i, [80, 72, 64, 56, 48, 42, 36, 30, 26], 130, 800, false, undefined, null, (z) => z * 0.72 <= bottom - top);
        const vy = (top + bottom) / 2 + big.size * 0.36;
        b += drawBig(big, f, 72, vy, f.stateColour ?? (lit ? c : offInk(f, P.dim)), lit ? P.text : P.muted, "middle");
        if (tg)
            b += tagText(72, bottom + 14 + tagLift(tg, 14), tg, 128, 14, lit ? c : P.dim, "middle");
        b += cap;
        b += badges$2(f, i, ink);
        return doc(b, defs);
    }
    /** Pill: the state in a big rounded pill - filled with the accent when lit, an empty outline when not. */
    function pill(f, o) {
        const i = o.info, ink = DARK, c = f.online ? f.accent : P.crit;
        const lit = f.active && f.online;
        const base = lit && f.stateColour ? f.stateColour : c;
        const defs = grad("bg", P.panel2, 1, P.bg, 1) + grad("pill", base, 1, base, 0.8, 1, 1) + grad("sheen", X.white, 0.34, X.white, 0);
        let b = rect(0, 0, 144, 144, 0, "url(#bg)");
        if (iconAlone(f, o))
            return doc(b + IC(f.icon, 36, 36, 72, lit ? c : offInk(f, P.muted), 2) + badges$2(f, i, ink, 12, true), defs);
        const cap = caption(f, o, 72, 134, 124, 14, P.dim);
        const tg = tag(f, i);
        const lv = levelOf(f, i);
        const below = tg ? 22 + tagLift(tg, 13) : lv !== null ? 16 : 0;
        const room = (cap ? 116 - capLift(f, o, 14) : 136) - 10;
        // (1.3) bigger words make the pill taller, as far as the key has room
        const big0 = T.value === 1 ? null : bigWords(f, i, [36, 32, 28, 24, 20, 17], 104);
        const grownBy = big0 && big0.size > 36 ? Math.min(big0.size - 36, Math.max(0, room - (i.icon ? 32 : 0) - 48 - below - 10) / 0.72) : 0;
        const big = bigWords(f, i, [36, 32, 28, 24, 20, 17], 104, 800, false, undefined, null, (z) => z <= 36 + grownBy);
        const tight = (i.icon ? 40 : 0) + 56 + (big.size > 36 ? (big.size - 36) * 0.72 : 0) + below > room;
        const ph = (tight ? 48 : 56) + (big.size > 36 ? (big.size - 36) * 0.72 : 0);
        const pillH = big.size ? ph : 0;
        const iconH = i.icon ? (tight ? 32 : 40) : 0;
        const is = big.size ? (tight ? 24 : 30) : 44;
        const top = 10 + Math.max(0, (room - iconH - pillH - below) / 2);
        const py = top + iconH;
        if (i.icon)
            b += IC(f.icon, 72 - is / 2, big.size ? py - is - 6 : top + 4, is, lit ? c : f.online ? offInk(f, P.dim) : P.crit, 2.2, big.size ? { ax: 72, ay: py - 6 } : {});
        if (big.size) {
            if (lit) {
                b += `<rect x="10" y="${n(py + 4)}" width="124" height="${ph}" rx="${ph / 2}" fill="${base}" fill-opacity="0.25"/>`;
                b += `<rect x="10" y="${n(py)}" width="124" height="${ph}" rx="${ph / 2}" fill="url(#pill)"/>`;
                b += `<rect x="20" y="${n(py + 3)}" width="104" height="${ph / 2 - 4}" rx="${(ph / 2 - 4) / 2}" fill="url(#sheen)"/>`;
            }
            else
                b += `<rect x="11" y="${n(py + 1)}" width="122" height="${ph - 2}" rx="${(ph - 2) / 2}" fill="${P.panel}" stroke="${f.online ? offInk(f, P.line) : P.crit}" stroke-width="2.5"${f.online ? "" : ' stroke-dasharray="7 5"'}/>`;
            b += drawBig(big, f, 72, py + ph / 2 + big.size * 0.35, lit ? P.bg : f.stateColour ?? offInk(f, P.dim), lit ? P.panel2 : P.muted, "middle", "", -0.4);
        }
        const y = py + pillH;
        if (tg)
            b += tagText(72, y + 19, tg, 124, 13, lit ? c : P.dim, "middle");
        else if (lv !== null)
            b += barEl(40, y + 9, 64, 5, (y, h) => rect(40, y, 64, h, h / 2, P.line) + rect(40, y, Math.max(h, 64 * lv), h, h / 2, lit ? c : P.muted));
        b += cap;
        b += badges$2(f, i, ink, 12, true);
        return doc(b, defs);
    }
    /** Orb: a glowing sphere, lit from inside when on, a dark glass ball when off; the state under it. */
    function orb(f, o) {
        const i = o.info, ink = DARK, c = f.online ? f.accent : P.crit;
        const lit = f.active && f.online;
        const base = lit && f.stateColour ? f.stateColour : c;
        const cap = caption(f, o, 72, 136, 124, 13, P.dim);
        const tg = tag(f, i);
        const lv = levelOf(f, i);
        const ringR = lv !== null ? 7 : 0;
        const room = (cap ? 120 - capLift(f, o, 13) : 138) - 8;
        const tagH = tg ? 16 + tagLift(tg, 12.5) : 0;
        // (1.3) the words no bigger than leaves the sphere its smallest
        const big = bigWords(f, i, [32, 28, 24, 20, 16], 124, 800, false, undefined, 46, (z) => z + 6 + tagH <= room - 2 * ringR - 50);
        const below = (big.size ? big.size + 6 : 0) + tagH;
        const r = Math.max(22, Math.min(46, (room - below - 2 * ringR - 6) / 2));
        const cy = 8 + ringR + r + Math.max(0, (room - below - 2 * ringR - 2 * r) / 2);
        const defs = radial("halo", [[0, base, 0.5], [0.55, base, 0.14], [1, base, 0]])
            + (lit ? radial("ball", [[0, X.white, 1], [0.3, base, 1], [1, base, 0.55]], 0.36, 0.3, 0.75)
                : radial("ball", [[0, P.panel2, 1], [0.7, P.panel, 1], [1, X.night, 1]], 0.36, 0.3, 0.8))
            + grad("spec", X.white, 0.55, X.white, 0);
        let b = rect(0, 0, 144, 144, 0, X.night);
        if (lit)
            b += `<circle cx="72" cy="${n(cy)}" r="${n(r * 1.75)}" fill="url(#halo)"/>`;
        b += `<circle cx="72" cy="${n(cy)}" r="${n(r)}" fill="url(#ball)"${lit ? "" : ` stroke="${f.online ? offInk(f, P.line) : P.crit}" stroke-width="2"${f.online ? "" : ' stroke-dasharray="5 4"'}`}/>`;
        b += `<ellipse cx="${n(72 - r * 0.22)}" cy="${n(cy - r * 0.55)}" rx="${n(r * 0.5)}" ry="${n(r * 0.26)}" fill="url(#spec)"${lit ? "" : ' opacity="0.35"'}/>`;
        if (lv !== null) {
            const mk = markOf(f, i);
            b += ringEl(72, cy, r + ringR, 3.5, (rr, sw) => `<circle cx="72" cy="${n(cy)}" r="${n(rr)}" fill="none" stroke="${P.line}" stroke-width="${n(sw)}"/>`
                + (lv > 0 ? `<path d="${arcPath(72, cy, rr, 0, 360 * lv)}" fill="none" stroke="${lit ? base : P.muted}" stroke-width="${n(sw)}" stroke-linecap="round"/>` : "")
                + (mk !== null ? notch(72, cy, rr, 360 * mk, 5 * (sw / 3.5), X.white, X.night) : ""));
        }
        if (i.icon) {
            const s = r * 1.05;
            b += IC(f.icon, 72 - s / 2, cy - s / 2, s, lit ? P.bg : f.online ? offInk(f, P.muted) : P.crit, 2.3);
        }
        let y = cy + r + ringR;
        if (big.size) {
            y += big.size + 4;
            b += drawBig(big, f, 72, y, f.stateColour ?? (lit ? P.text : P.dim), P.muted, "middle");
        }
        if (tg)
            b += tagText(72, y + 16 + tagLift(tg, 12.5), tg, 124, 12.5, lit ? base : P.dim, "middle");
        b += cap;
        b += badges$2(f, i, ink, 12, true);
        return doc(b, defs);
    }
    /** Tile: an app-icon tile - filled with the accent when lit - and the state in one big word under it. */
    function tile$2(f, o) {
        const i = o.info, ink = DARK, c = f.online ? f.accent : P.crit;
        const lit = f.active && f.online;
        const base = lit && f.stateColour ? f.stateColour : c;
        const defs = grad("tile", base, 1, base, 0.72, 1, 1) + grad("sheen", X.white, 0.3, X.white, 0);
        let b = rect(0, 0, 144, 144, 0, P.bg);
        const dash = f.online ? "" : ' stroke-dasharray="6 4"';
        if (iconAlone(f, o)) {
            const tl = lit ? rect(28, 28, 88, 88, 26, "url(#tile)") : rect(28, 28, 88, 88, 26, P.panel2, `stroke="${f.online ? offInk(f, P.line) : P.crit}" stroke-width="2"${dash}`);
            b += IC(f.icon, 44, 44, 56, lit ? P.bg : f.online ? offInk(f, P.dim) : P.crit, 2.2, { under: tl, box: { x: 28, y: 28, w: 88, h: 88 } });
            return doc(b + badges$2(f, i, ink, 12, true), defs);
        }
        const cap = caption(f, o, 14, 134, 118, 14, P.dim, "start");
        const tg = tag(f, i);
        const lv = levelOf(f, i);
        const t = cap && tg ? 54 : cap || tg ? 62 : 68;
        const by0 = (cap ? 114 - capLift(f, o, 14) : 132) - (tg ? 18 + tagLift(tg, 13) : 0);
        const big = bigWords(f, i, [42, 36, 30, 26, 22, 18], 118, 800, false, undefined, null, (z) => z * 0.72 <= by0 - (i.icon || lv !== null ? 12 + t + 4 + (i.icon ? ig$2(t) : 0) : 12));
        if (i.icon) {
            const tl = lit ? rect(14, 12, t, t, t * 0.29, "url(#tile)") + rect(19, 14, t - 10, t * 0.4, t * 0.2, "url(#sheen)")
                : rect(14, 12, t, t, t * 0.29, P.panel2, `stroke="${f.online ? offInk(f, P.line) : P.crit}" stroke-width="2"${dash}`);
            const s = t * 0.58;
            b += IC(f.icon, 14 + (t - s) / 2, 12 + (t - s) / 2, s, lit ? P.bg : f.online ? offInk(f, P.dim) : P.crit, 2.3, { under: tl, box: { x: 14, y: 12, w: t, h: t }, ax: 14, ay: 12 });
        }
        if (lv !== null) {
            // the level: a slim upright bar beside the tile, or a bar across the top without one
            const bx = 14 + t + 9 + ig$2(t);
            b += i.icon ? element("bar", (k) => {
                const bw = 6 * k, h = Math.max(bw, t * lv);
                return { svg: rect(bx, 12, bw, t, bw / 2, P.line) + rect(bx, 12 + t - h, bw, h, bw / 2, lit ? base : P.muted), box: { x: bx, y: 12, w: bw, h: t } };
            }) : barEl(14, 18, 116, 6, (y, h) => rect(14, y, 116, h, h / 2, P.line) + rect(14, y, Math.max(h, 116 * lv), h, h / 2, lit ? base : P.muted));
        }
        const by = by0;
        b += drawBig(big, f, 12, by, f.stateColour ?? (lit ? P.text : P.dim), P.muted, "start");
        if (tg)
            b += tagText(14, by + 18 + tagLift(tg, 13), tg, 118, 13, lit ? base : P.dim);
        b += cap;
        b += badges$2(f, i, ink, 12, true);
        return doc(b, defs);
    }
    /** Gauge: a thick 270° arc that fills with the level (whole when lit), the big number in its middle. */
    function gauge(f, o) {
        const i = o.info, ink = DARK, c = f.online ? f.accent : P.crit;
        const lit = f.active && f.online;
        const base = f.stateColour && lit ? f.stateColour : c;
        const cx = 72, cy = 70, r = 50, a0 = -135, a1 = 135;
        const defs = `<linearGradient id="arc" x1="0" y1="1" x2="1" y2="0"><stop offset="0" stop-color="${companion(base)}" stop-opacity="1"/><stop offset="1" stop-color="${base}" stop-opacity="1"/></linearGradient>`
            + radial("glow", [[0, base, 0.24], [1, base, 0]]);
        let b = rect(0, 0, 144, 144, 0, X.night);
        if (lit)
            b += `<circle cx="${cx}" cy="${cy}" r="64" fill="url(#glow)"/>`;
        const lv = levelOf(f, i) ?? onFill(f, lit);
        const mk = markOf(f, i);
        // (1.3) the arc is the gauge: its stroke at the gauge's size
        b += ringEl(cx, cy, r, 12, (r, sw) => {
            let m = `<path d="${arcPath(cx, cy, r, a0, a1)}" fill="none" stroke="${f.online ? P.line : P.crit}" stroke-opacity="${f.online ? 1 : 0.4}" stroke-width="${n(sw)}" stroke-linecap="round"/>`;
            if (f.online && lv > 0.005) {
                const end = a0 + (a1 - a0) * lv;
                m += `<path d="${arcPath(cx, cy, r, a0, end)}" fill="none" stroke="${lit ? "url(#arc)" : offInk(f, P.muted)}" stroke-width="${n(sw)}" stroke-linecap="round"/>`;
                const rad = ((end - 90) * Math.PI) / 180;
                m += `<circle cx="${n(cx + r * Math.cos(rad))}" cy="${n(cy + r * Math.sin(rad))}" r="${n(3.6 * (sw / 12))}" fill="${X.white}" fill-opacity="${lit ? 0.95 : 0.5}"/>`;
            }
            if (mk !== null)
                m += notch(cx, cy, r, a0 + (a1 - a0) * mk, 9 * (sw / 12), X.white, X.night);
            return m;
        }, false, a0, a1);
        const tg = tag(f, i);
        const big = bigWords(f, i, [40, 36, 32, 28, 24, 20], 86, 800, false, undefined, null, (z) => z * 0.72 <= (i.icon ? 88 - 60 - ig$2(22) / 2 : 82 - 26) + 6);
        if (!big.size && i.icon)
            b += IC(f.icon, cx - 22, cy - 22, 44, lit ? base : f.online ? offInk(f, P.muted) : P.crit, 2.1);
        else {
            if (i.icon)
                b += IC(f.icon, cx - 11, 36, 22, lit ? base : f.online ? offInk(f, P.muted) : P.crit, 2.2);
            b += drawBig(big, f, cx, i.icon ? 88 : 82, f.stateColour ?? (lit ? P.text : offInk(f, P.dim)), P.muted, "middle");
        }
        // the target and the mode in the gap under the arc, the name below them
        if (tg)
            b += tagText(cx, 125 - capLift(f, o, 12) * (tg ? 1 : 0), tg, 120, 13, lit ? base : P.dim, "middle");
        b += caption(f, o, 72, tg ? 140 : 136, 120, tg ? 12 : 13.5, lit ? P.text : P.dim);
        b += badges$2(f, i, ink, 10, true);
        return doc(b, defs);
    }
    /** Bars: the big number over chunky bars - the level as a meter, a reading's recent values as columns. */
    function bars(f, o) {
        const i = o.info, ink = DARK, c = f.online ? f.accent : P.crit;
        const lit = f.active && f.online;
        const base = f.stateColour ?? c;
        const defs = grad("glow", base, 0, base, 0.18);
        let b = rect(0, 0, 144, 144, 0, P.bg);
        if (lit)
            b += `<rect width="144" height="144" fill="url(#glow)"/>`;
        if (iconAlone(f, o))
            return doc(b + IC(f.icon, 36, 36, 72, lit ? c : offInk(f, P.muted), 2) + badges$2(f, i, ink), defs);
        if (i.icon)
            b += IC(f.icon, 13, 12, 22, lit ? c : f.online ? offInk(f, P.muted) : P.crit, 2.2);
        const cap = caption(f, o, 72, 136, 124, 13.5, P.dim);
        const foot = cap ? 118 - capLift(f, o, 13.5) : 132;
        // the bars: the recent values, else the level, else none
        const v = f.series.filter((a) => Number.isFinite(a)).slice(-9);
        const lv = levelOf(f, i);
        let cols = [];
        if (i.graph && f.online && v.length >= 2) {
            // (1.3) on the same honest scale as the sparklines: a flat series stands as flat columns
            const { lo, hi } = seriesScale(v, f.scale ?? { unit: f.unit });
            cols = v.map((a, k) => ({ h: Math.max(0, Math.min(1, (a - lo) / (hi - lo))), on: true, last: k === v.length - 1 }));
        }
        else if (lv !== null) {
            const k = lv <= 0 ? 0 : Math.max(1, Math.round(lv * 6));
            cols = [0, 1, 2, 3, 4, 5].map((j) => ({ h: (j + 1) / 6, on: j < k, last: false }));
        }
        const tg = tag(f, i);
        const has = cols.length > 0;
        const barH = has ? (tg ? 24 : 30) : 0;
        // (1.3) taller bars (the graph's size) lift the words above them, as far as the smallest words keep clear of the icon
        const vy0 = has ? foot - barH - (tg ? 30 + tagLift(tg, 13) : 12) : foot - (tg ? 30 + tagLift(tg, 13) : 22) + (cap ? 0 : -6);
        const big = bigWords(f, i, has ? [48, 44, 38, 32, 26, 22] : [60, 54, 48, 42, 36, 30, 24], 124, 800, false, undefined, null, (z) => z * 0.72 <= vy0 - (i.icon ? 38 + ig$2(22) : 12));
        const vy = has ? vy0 - Math.min(eg("graph", barH), Math.max(0, vy0 - big.size * 0.74 - (i.icon ? 38 + ig$2(22) : 12))) : vy0;
        b += drawBig(big, f, 72, vy, f.stateColour ?? (lit ? P.text : offInk(f, P.dim)), P.muted, "middle");
        if (tg)
            b += tagText(72, vy + 18 + tagLift(tg, 13), tg, 124, 13, lit ? c : P.dim, "middle");
        if (has) {
            // (1.3) the columns are the graph: their height at its size, standing on the same foot
            b += element("graph", (kk) => {
                const bh = kk === 1 ? barH : barH * kk;
                const top = foot - bh, gap = cols.length > 6 ? 4 : 6;
                const w = (116 - gap * (cols.length - 1)) / cols.length;
                let m = "";
                cols.forEach((col, k) => {
                    const h = 5 + (bh - 5) * col.h;
                    const x = 14 + k * (w + gap);
                    m += rect(x, top, w, bh, Math.min(4, w / 3), P.panel2);
                    if (col.on)
                        m += rect(x, foot - h, w, h, Math.min(4, w / 3), lit || col.last ? base : offInk(f, P.muted), col.last || lv !== null || v.length < 2 ? "" : 'fill-opacity="0.55"');
                });
                return { svg: m, box: { x: 14, y: top, w: 116, h: bh } };
            });
        }
        else if (!tg && big.size && f.online && i.graph) {
            // nothing to measure: one fat bar says on or off
            b += barEl(52, vy + 12, 40, 7, (y, h) => rect(52, y, 40, h, h / 2, lit ? base : offInk(f, P.line)));
        }
        b += cap;
        b += badges$2(f, i, ink, 11);
        return doc(b, defs);
    }
    /** Wave: the key fills with the accent like water - to the level, or (1.3) to the brim when on with no level - big white words over it. */
    function wave(f, o) {
        const i = o.info, ink = DARK, c = f.online ? f.accent : P.crit;
        const lit = f.active && f.online;
        const base = f.stateColour && lit ? f.stateColour : c;
        const lv = !f.online ? 0 : levelOf(f, i) ?? onFill(f, lit);
        const defs = grad("water", base, 0.95, base, 0.6) + grad("back", base, 0.5, base, 0.22);
        let b = rect(0, 0, 144, 144, 0, X.night);
        if (lv > 0.003) {
            const y = 144 - Math.max(8, lv * 140);
            const w = (dy, flip) => {
                let d = `M -10 ${n(y + dy)}`;
                for (let k = 0; k < 4; k++) {
                    const x = -10 + k * 42;
                    d += ` Q ${n(x + 10.5)} ${n(y + dy + (k % 2 === flip ? -5 : 5))} ${n(x + 21)} ${n(y + dy)} T ${n(x + 42)} ${n(y + dy)}`;
                }
                return d + " L 160 160 L -10 160 Z";
            };
            // unlit, grey water - but a reading keeps its colour, dimmed: its value is never "off"
            const calm = f.kind === "reading" && f.stateColour ? f.stateColour : null;
            b += `<path d="${w(-4, 1)}" fill="${lit ? "url(#back)" : calm ?? P.panel2}"${!lit && calm ? ' fill-opacity="0.1"' : ""}/>`;
            b += `<path d="${w(0, 0)}" fill="${lit ? "url(#water)" : calm ?? offInk(f, P.line)}"${!lit && calm ? ' fill-opacity="0.2"' : !calm && offLit(f) ? ' fill-opacity="0.35"' : ""}/>`;
        }
        const cap = caption(f, o, 72, 134, 124, 14, lit ? X.white : P.dim, "middle", 700, lit ? 0.92 : undefined);
        const tg = tag(f, i);
        if (iconAlone(f, o))
            b += IC(f.icon, 36, 22, 72, lit ? X.white : offInk(f, P.muted), 2);
        else if (i.icon)
            b += IC(f.icon, 14, 14, 24, lit && lv > 0.82 ? X.white : lit ? c : f.online ? offInk(f, P.muted) : P.crit, 2.2);
        const vy = (tg ? 76 : 84) + (cap ? 0 : 6) - (tg ? tagLift(tg, 13.5) : 0) - capLift(f, o, 14);
        const big = bigWords(f, i, [54, 48, 42, 36, 30, 24], 124, 800, false, undefined, null, (z) => z * 0.72 <= vy - (i.icon ? 42 + ig$2(24) : 12));
        if (big.size && lit)
            b += drawBig(big, f, 73.5, vy + 2, X.night, X.night, "middle", 'fill-opacity="0.3"');
        b += drawBig(big, f, 72, vy, lit ? X.white : f.stateColour ?? offInk(f, P.dim), lit ? X.white : P.muted, "middle");
        if (tg)
            b += tagText(72, vy + 21 + tagLift(tg, 13.5), tg, 124, 13.5, lit ? X.white : P.dim, "middle");
        b += cap;
        b += badges$2(f, i, ink, 12, true);
        return doc(b, defs);
    }
    /** Aurora: lit, a gradient of the accent and its neighbour with soft light in it and big white words; unlit, dusk. */
    function aurora(f, o) {
        const i = o.info, ink = DARK, c = f.online ? f.accent : P.crit;
        const lit = f.active && f.online;
        const base = f.stateColour && lit ? f.stateColour : c;
        let defs = lit ? grad("sky", base, 1, companion(base), 1, 1, 1) : grad("sky", P.panel2, 1, X.night, 1, 1, 1);
        defs += radial("a1", [[0, X.white, lit ? 0.4 : 0.06], [1, X.white, 0]]) + radial("a2", [[0, lit ? X.night : offInk(f, base), lit ? 0.42 : 0.24], [1, lit ? X.night : offInk(f, base), 0]]);
        let b = rect(0, 0, 144, 144, 0, "url(#sky)");
        b += `<ellipse cx="26" cy="16" rx="92" ry="56" fill="url(#a1)"/><ellipse cx="130" cy="140" rx="96" ry="72" fill="url(#a2)"/>`;
        const cap = caption(f, o, 72, 132, 124, 14.5, lit ? X.white : P.dim, "middle", 700, lit ? 0.92 : undefined);
        const tg = tag(f, i);
        if (iconAlone(f, o))
            b += IC(f.icon, 36, 36, 72, lit ? X.white : offInk(f, P.muted), 2);
        else if (i.icon)
            b += IC(f.icon, 14, 14, 26, lit ? X.white : f.online ? offInk(f, P.muted) : P.crit, 2.2);
        const lv = levelOf(f, i);
        const spark = i.graph && f.online && f.series.length >= 2 && !tg;
        const vy = (tg || spark ? 80 : 88) + (cap ? 0 : 8) - (tg ? tagLift(tg, 13.5) : 0) - capLift(f, o, 14.5);
        const big = bigWords(f, i, [54, 48, 42, 36, 30, 24], 126, 800, false, undefined, null, (z) => z * 0.72 <= vy - (i.icon ? 44 + ig$2(26) : 12));
        b += drawBig(big, f, 72, vy, lit ? X.white : f.stateColour ?? offInk(f, P.dim), lit ? X.white : P.muted, "middle");
        if (tg)
            b += tagText(72, vy + 20 + tagLift(tg, 13.5), tg, 124, 13.5, lit ? X.white : P.dim, "middle", lit ? 0.92 : undefined);
        if (spark) {
            const g = graph(f, { ...i, scale: false, target: false }, 24, 92, 96, 18, lit ? X.white : P.muted, lit ? { ...ink, bg: base } : ink, "g");
            b += `<g opacity="0.85">${g.body}</g>`;
            defs += g.defs;
        }
        else if (lv !== null)
            b += barEl(36, 140, 72, 4, (y, h) => rect(36, y, 72, h, h / 2, lit ? X.white : P.line, lit ? 'fill-opacity="0.3"' : "") + rect(36, y, Math.max(h, 72 * lv), h, h / 2, lit ? X.white : P.muted), "bar", "foot");
        b += cap;
        b += badges$2(f, i, ink, 12, true);
        return doc(b, defs);
    }
    /** Outline: a thick accent border when lit (going round as far as the level), a faint line when off. */
    function outline(f, o) {
        const i = o.info, ink = DARK, c = f.online ? f.accent : P.crit;
        const lit = f.active && f.online;
        const base = f.stateColour && lit ? f.stateColour : c;
        let b = rect(0, 0, 144, 144, 0, X.night);
        const box = `x="8" y="8" width="128" height="128" rx="26"`;
        const per = 4 * 128 - 8 * 26 + 2 * Math.PI * 26;
        const lv = levelOf(f, i);
        if (lit) {
            b += `<rect ${box} fill="${base}" fill-opacity="0.08"/>`;
            if (lv !== null && lv < 0.995) {
                b += `<rect ${box} fill="none" stroke="${base}" stroke-opacity="0.22" stroke-width="9"/>`;
                b += `<rect ${box} fill="none" stroke="${base}" stroke-width="9" stroke-dasharray="${n(Math.max(1, per * lv))} ${n(per)}"/>`;
            }
            else
                b += `<rect ${box} fill="none" stroke="${base}" stroke-width="9"/>`;
        }
        else {
            b += `<rect ${box} fill="none" stroke="${f.online ? offInk(f, P.line) : P.crit}" stroke-width="3"${f.online ? "" : ' stroke-dasharray="8 6"'}/>`;
            if (lv !== null && lv > 0)
                b += `<rect ${box} fill="none" stroke="${offInk(f, P.muted)}" stroke-width="3" stroke-dasharray="${n(Math.max(1, per * lv))} ${n(per)}"/>`;
        }
        const cap = caption(f, o, 72, 118, 104, 14, lit ? P.text : P.dim);
        const tg = tag(f, i);
        if (iconAlone(f, o))
            b += IC(f.icon, 38, 38, 68, lit ? base : offInk(f, P.muted), 2);
        else if (i.icon)
            b += IC(f.icon, 60, 22, 24, lit ? base : f.online ? offInk(f, P.muted) : P.crit, 2.2);
        const bottom = (cap ? 100 - capLift(f, o, 14) : 124) - (tg ? 16 + tagLift(tg, 12.5) : 0);
        const top = i.icon ? 48 + igIn(24, bottom - 48, tg) : 20;
        const big = bigWords(f, i, [46, 40, 34, 28, 24, 20], 106, 800, false, undefined, null, (z) => z * 0.72 <= bottom - top);
        const vy = (top + bottom) / 2 + big.size * 0.36;
        b += drawBig(big, f, 72, vy, f.stateColour ?? (lit ? P.text : offInk(f, P.dim)), P.muted, "middle");
        if (tg)
            b += tagText(72, bottom + 12 + tagLift(tg, 12.5), tg, 104, 12.5, lit ? base : P.dim, "middle");
        b += cap;
        b += badges$2(f, i, ink, 13, true);
        return doc(b);
    }
    /** Mono: one colour only - a giant icon and the state in spaced capitals; lit, the key is tinted with it. */
    function mono(f, o) {
        const i = o.info, ink = DARK;
        const lit = f.active && f.online;
        const m = !f.online ? P.crit : f.stateColour ?? (lit ? f.accent : offInk(f, P.muted));
        const defs = radial("tint", [[0, m, 0.3], [1, m, 0]], 0.5, 0.36, 0.6);
        let b = rect(0, 0, 144, 144, 0, X.night);
        if (lit)
            b += rect(0, 0, 144, 144, 0, m, 'fill-opacity="0.1"') + `<rect width="144" height="144" fill="url(#tint)"/>`;
        const cap = caption(f, o, 72, 134, 124, 12.5, m, "middle", 650, lit ? 0.75 : 0.85);
        const tg = tag(f, i);
        const big = bigWords(f, i, [30, 26, 22, 18, 15], 124, 800, true, undefined, 46);
        const lower = (cap ? 116 - capLift(f, o, 12.5) : 136) - (big.size ? big.size + 8 : 0) - (tg ? 16 + tagLift(tg, 12) : 0);
        if (i.icon) {
            const s = Math.max(30, Math.min(84, lower - 16));
            b += IC(f.icon, 72 - s / 2, (8 + lower) / 2 - s / 2, s, m, lit ? 2.1 : 1.7);
        }
        const y = i.icon ? lower + big.size + 4 : (cap ? 66 : 76) + big.size * 0.36 - (tg ? 8 : 0);
        b += drawBig(big, f, 72, y, m, m, "middle", "", 1.6);
        if (tg)
            b += tagText(72, y + 17 + tagLift(tg, 12), tg, 124, 12, m, "middle", 0.85);
        const lv = levelOf(f, i);
        if (lv !== null)
            b += barEl(0, 141, 144, 3, (y, h) => rect(0, y, 144, h, 0, m, 'fill-opacity="0.25"') + rect(0, y, Math.max(h, 144 * lv), h, 0, m), "bar", "foot");
        b += cap;
        b += badges$2(f, i, ink, 12, true);
        return doc(b, defs);
    }
    function bits(f, o) {
        const lit = f.active && f.online;
        const c = f.online ? f.accent : P.crit;
        return {
            i: o.info, lit, c, base: lit && f.stateColour ? f.stateColour : c, off: !f.active && f.online && f.offAccent ? f.offAccent : null,
            tg: tag(f, o.info), lv: levelOf(f, o.info), alone: iconAlone(f, o),
        };
    }
    /** The big words for a band `band` high: no size so big that the words and the tag leave it. */
    function fitBig(f, i, sizes, maxW, band, tg, tagSz = 13, upper = false) {
        const th = tg ? tagSize(tg, tagSz) + 7 : 0;
        // (1.3) bigger words as far as the band has room for them, no further
        return bigWords(f, i, sizes, maxW, 800, upper, (s) => s * 0.72 + th <= band, null);
    }
    /** The big words and the tag under them in the band top..bottom: centred in it, or sat on its foot. */
    function words(f, big, tg, x, top, bottom, anchor, fill, unitFill, tagFill, tagW, tagSz = 13, extra = "", foot = false) {
        if (!big.size)
            return { svg: "", end: top };
        const capH = big.size * 0.72;
        const th = tg ? tagSize(tg, tagSz) + 7 : 0;
        let vy = (foot ? Math.max(top, bottom - capH - th) : top + Math.max(0, (bottom - top - capH - th) / 2)) + capH;
        // (1.3) bigger text than the band holds: it rises rather than run into what is under the band
        if (T !== ONE)
            vy = Math.min(vy, bottom - th);
        let svg = drawBig(big, f, x, vy, fill, unitFill, anchor, extra);
        if (tg)
            svg += tagText(x, vy + th, tg, tagW, tagSz, tagFill, anchor);
        return { svg, end: vy + th };
    }
    /** The colour of an off key's grey piece: the user's off colour, else the grey. */
    const greyOr = (b, grey) => b.off ?? grey;
    /** The words' colour: a reading's own, else white lit, the off colour or grey off. */
    const ink = (f, b, litInk = P.text, grey = P.dim) => f.stateColour ?? (b.lit ? litInk : b.off ?? grey);
    /** The icon's colour: lit, offline, off. */
    const iconInk = (f, b, litInk, grey = P.muted) => (b.lit ? litInk : !f.online ? P.crit : b.off ?? grey);
    /** A dark edge round every piece of text, so it reads over a busy paper. */
    const edged = (svg, c, w) => svg.replace(/<text /g, `<text stroke="${c}" stroke-width="${n(w)}" stroke-linejoin="round" paint-order="stroke" `);
    const MONO$1 = "Consolas, Menlo, Courier New, monospace";
    /** Diagonal: a coloured corner cut across the key with the icon in it, the value set to the right below it. */
    function diagonal(f, o) {
        const b = bits(f, o), i = b.i;
        const defs = grad("tri", b.base, 1, b.base, 0.74, 1, 1);
        const T = b.alone ? 144 : i.icon ? 86 : 58;
        let s = rect(0, 0, 144, 144, 0, P.bg);
        s += `<path d="M 0 0 H ${T} L 0 ${T} Z" fill="${b.lit ? "url(#tri)" : greyOr(b, P.panel2)}"${!b.lit && b.off ? ' fill-opacity="0.3"' : ""}/>`;
        s += `<path d="M ${T} 0 L 0 ${T}" stroke="${f.online ? (b.lit ? b.base : greyOr(b, P.line)) : P.crit}" stroke-width="2.5"${f.online ? "" : ' stroke-dasharray="6 5"'}/>`;
        if (b.lv !== null && b.lv > 0.01) {
            const lv = b.lv;
            // (1.3) the level along the cut: its thickness at the level bar's size
            s += element("bar", (k) => ({ svg: `<path d="M 0 ${T} L ${n(T * lv)} ${n(T - T * lv)}" stroke="${b.lit ? X.white : greyOr(b, P.muted)}" stroke-width="${n(5 * k)}" stroke-linecap="round"/>`,
                box: { x: -2.5 * k, y: T - T * lv - 2.5 * k, w: T * lv + 5 * k, h: T * lv + 5 * k } }));
        }
        const ic = b.lit ? P.bg : !f.online ? P.crit : b.off ?? P.dim;
        if (b.alone)
            return doc(s + IC(f.icon, 14, 14, 56, ic, 2.2) + badges$2(f, i, DARK, 12, true), defs);
        if (i.icon)
            s += IC(f.icon, 11, 11, 30, ic, 2.2);
        const cap = caption(f, o, 132, 134, 120, 14, P.dim, "end");
        const bottom = cap ? 114 - capLift(f, o, 14) : 134;
        const top = i.icon ? 56 + igIn(30, bottom - 56, b.tg) : 36;
        const big = fitBig(f, i, [56, 50, 44, 38, 32, 28, 24], 120, bottom - top, b.tg);
        s += words(f, big, b.tg, 132, top, bottom, "end", ink(f, b), P.muted, b.lit ? b.base : greyOr(b, P.dim), 120).svg;
        s += cap;
        s += badges$2(f, i, DARK, 12, true);
        return doc(s, defs);
    }
    /** Hex: a hexagon plate - filled with the accent when lit, an outline when off - the value on it. */
    function hex(f, o) {
        const b = bits(f, o), i = b.i;
        const cap = b.alone ? "" : caption(f, o, 72, 136, 124, 13.5, P.dim);
        const R = cap ? 62 : 66, cx = 72, cy = cap ? 63 : 72, h = (R * Math.sqrt(3)) / 2;
        const pts = [[cx - R, cy], [cx - R / 2, cy - h], [cx + R / 2, cy - h], [cx + R, cy], [cx + R / 2, cy + h], [cx - R / 2, cy + h]];
        const d = "M " + pts.map((p) => n(p[0]) + " " + n(p[1])).join(" L ") + " Z";
        const defs = grad("hx", b.base, 1, b.base, 0.72, 1, 1);
        let s = rect(0, 0, 144, 144, 0, X.night);
        if (b.lit)
            s += `<path d="${d}" fill="url(#hx)"/><path d="${d}" fill="none" stroke="${X.white}" stroke-opacity="0.25" stroke-width="2" stroke-linejoin="round"/>`;
        else
            s += `<path d="${d}" fill="${P.panel}" stroke="${f.online ? greyOr(b, P.line) : P.crit}" stroke-width="${b.off ? 3.5 : 2.5}" stroke-linejoin="round"${f.online ? "" : ' stroke-dasharray="7 5"'}/>`;
        const ic = b.lit ? P.bg : !f.online ? P.crit : b.off ?? P.muted;
        if (b.alone)
            return doc(s + IC(f.icon, cx - 30, cy - 30, 60, ic, 2.2) + badges$2(f, i, DARK, 10, true), defs);
        if (i.icon)
            s += IC(f.icon, cx - 11, cy - h + 11, 22, ic, 2.2);
        const showLv = b.lv !== null && !b.tg;
        const bottom = cy + h - (showLv ? 20 : 10);
        const top = cy - h + (i.icon ? 38 + igIn(22, bottom - (cy - h + 38), b.tg) : 14);
        const big = fitBig(f, i, [46, 42, 38, 34, 30, 28, 24], 100, bottom - top, b.tg);
        s += words(f, big, b.tg, cx, top, bottom, "middle", b.lit ? P.bg : ink(f, b), b.lit ? P.panel2 : P.muted, b.lit ? P.bg : greyOr(b, P.dim), 96).svg;
        if (showLv) {
            const y = cy + h - 14;
            s += barEl(cx - 30, y, 60, 5, (y, hh) => rect(cx - 30, y, 60, hh, hh / 2, b.lit ? P.bg : P.line, b.lit ? 'fill-opacity="0.25"' : "") + rect(cx - 30, y, Math.max(hh, 60 * b.lv), hh, hh / 2, b.lit ? P.bg : greyOr(b, P.muted)));
        }
        s += cap;
        s += badges$2(f, i, DARK, 10, true);
        return doc(s, defs);
    }
    /** Stripe: a stripe down the left edge that fills with the level (whole when lit), the words beside it. */
    function stripe(f, o) {
        const b = bits(f, o), i = b.i;
        const W = 16;
        const fillTo = b.lv ?? onFill(f, b.lit || !!b.off);
        const defs = grad("st", b.base, 0.75, b.base, 1);
        let s = rect(0, 0, 144, 144, 0, P.bg);
        // (1.3) the stripe is the level bar: as wide as its size, the words beside it moving over
        s += element("bar", (k) => {
            const w = k === 1 ? W : W * k;
            let m = rect(0, 0, w, 144, 0, f.online ? P.panel2 : P.crit, f.online ? "" : 'fill-opacity="0.35"');
            if (f.online && fillTo > 0.003)
                m += rect(0, 144 - 144 * fillTo, w, 144 * fillTo, 0, b.lit ? "url(#st)" : greyOr(b, P.muted));
            if (b.lit)
                m += rect(w, 0, 3, 144, 0, b.base, 'fill-opacity="0.3"');
            return { svg: m, box: { x: 0, y: 0, w: w + (b.lit ? 3 : 0), h: 144 } };
        });
        const sx = eg("bar", W);
        const ic = iconInk(f, b, b.base);
        if (b.alone)
            return doc(s + IC(f.icon, 44, 38, 68, ic, 2) + badges$2(f, i, DARK, 12, true), defs);
        if (i.icon)
            s += IC(f.icon, 30 + sx, 14, 24, ic, 2.2);
        const cap = caption(f, o, 28 + sx, 134, 110 - sx, 14, P.dim, "start");
        const bottom = cap ? 114 - capLift(f, o, 14) : 134;
        const top = i.icon ? 46 + igIn(24, bottom - 46, b.tg) : 16;
        const big = fitBig(f, i, [54, 48, 42, 36, 32, 28, 24], 104 - sx, bottom - top, b.tg);
        s += words(f, big, b.tg, 29 + sx, top, bottom, "start", ink(f, b), P.muted, b.lit ? b.base : greyOr(b, P.dim), 104 - sx).svg;
        s += cap;
        s += badges$2(f, i, DARK, 12, true);
        return doc(s, defs);
    }
    /** Switch: a toggle switch - the knob right and the track lit when on, the knob at the level for a dimmer - the value under it. */
    function toggle(f, o) {
        const b = bits(f, o), i = b.i;
        const pos = b.lit ? b.lv ?? 1 : f.kind === "reading" && b.lv !== null ? b.lv : 0;
        const [tx, ty, tw, th] = b.alone ? [14, 44, 116, 56] : [12, 14, 84, 44];
        const r = th / 2, kr = r - 4;
        const kx = tx + r + (tw - 2 * r) * pos, ky = ty + r;
        const defs = grad("tr", b.base, 0.8, b.base, 1, 1, 0);
        let s = rect(0, 0, 144, 144, 0, P.bg);
        if (b.lit)
            s += rect(tx, ty + 3, tw, th, r, b.base, 'fill-opacity="0.2"');
        s += rect(tx, ty, tw, th, r, b.lit ? "url(#tr)" : !f.online ? P.panel2 : b.off ?? P.line, !f.online ? `stroke="${P.crit}" stroke-width="2" stroke-dasharray="6 4"` : !b.lit && b.off ? 'fill-opacity="0.35"' : "");
        s += `<circle cx="${n(kx)}" cy="${n(ky + 1.5)}" r="${n(kr)}" fill="${X.night}" fill-opacity="0.35"/>`;
        s += `<circle cx="${n(kx)}" cy="${n(ky)}" r="${n(kr)}" fill="${b.lit ? X.white : !f.online ? P.muted : b.off ?? P.dim}"/>`;
        const is = kr * 1.15;
        if (i.icon)
            s += IC(f.icon, kx - is / 2, ky - is / 2, is, b.lit ? b.base : P.bg, 2.2);
        if (b.alone)
            return doc(s + badges$2(f, i, DARK, 12, true), defs);
        const cap = caption(f, o, 14, 134, 118, 14, P.dim, "start");
        const top = ty + th + 8, bottom = cap ? 114 - capLift(f, o, 14) : 134;
        const big = fitBig(f, i, [52, 46, 40, 36, 32, 28, 24], 120, bottom - top, b.tg);
        s += words(f, big, b.tg, 13, top, bottom, "start", ink(f, b), P.muted, b.lit ? b.base : greyOr(b, P.dim), 120).svg;
        s += cap;
        s += badges$2(f, i, DARK, 12, true);
        return doc(s, defs);
    }
    /** LCD: a retro screen - glowing in the accent when on, dark when off - the value in capitals of a fixed width. */
    function lcd(f, o) {
        const b = bits(f, o), i = b.i;
        const cap = b.alone ? "" : caption(f, o, 72, 134, 124, 12.5, P.dim, "middle", 700);
        const sb = cap ? 114 - capLift(f, o, 12.5) : 134;
        const defs = radial("scr", [[0, b.base, 0.3], [1, b.base, 0.08]], 0.5, 0.45, 0.75)
            + `<pattern id="sl" width="4" height="3" patternUnits="userSpaceOnUse"><rect width="4" height="1" fill="${X.black}" fill-opacity="0.35"/></pattern>`;
        let s = rect(0, 0, 144, 144, 0, P.panel2);
        s += rect(9, 9, 126, sb - 9, 9, X.night, `stroke="${f.online ? (b.lit ? b.base : greyOr(b, P.line)) : P.crit}" stroke-width="2"${f.online ? "" : ' stroke-dasharray="6 4"'}`);
        if (b.lit)
            s += rect(10, 10, 124, sb - 11, 8, "url(#scr)");
        else if (b.off)
            s += rect(10, 10, 124, sb - 11, 8, b.off, 'fill-opacity="0.08"');
        const col = b.lit ? b.base : f.stateColour ?? b.off ?? P.muted;
        const ic = b.lit ? b.base : !f.online ? P.crit : col;
        if (b.alone)
            s += IC(f.icon, 38, 32, 68, ic, 2);
        else {
            if (i.icon)
                s += IC(f.icon, 18, 17, 20, ic, 2.2);
            const showLv = b.lv !== null && !b.tg;
            const bottom = sb - (showLv ? 22 : 10);
            const top = i.icon ? 40 + igIn(20, bottom - 40, b.tg) : 18;
            const big = fitBig(f, i, [48, 42, 38, 34, 30, 28, 24], 110, bottom - top, b.tg, 13, true);
            const w = words(f, big, b.tg, 72, top, bottom, "middle", col, col, col, 112);
            const glow = b.lit ? words(f, big, b.tg, 72, top, bottom, "middle", col, col, col, 112, 13, `stroke="${b.base}" stroke-opacity="0.3" stroke-width="5" stroke-linejoin="round"`).svg.match(/^<text[\s\S]*?<\/text>/)?.[0] ?? "" : "";
            s += (glow + w.svg).replace(/font-family="[^"]*"/g, `font-family="${MONO$1}"`);
            if (showLv) {
                const on = Math.round(b.lv * 10);
                s += barEl(17, sb - 16, 109.2, 6, (y, h) => {
                    let m = "";
                    for (let k = 0; k < 10; k++)
                        m += rect(17 + k * 11.2, y, 8.4, h, 1, k < on ? (b.lit ? b.base : greyOr(b, P.muted)) : P.panel2);
                    return m;
                });
            }
        }
        s += `<rect x="10" y="10" width="124" height="${n(sb - 11)}" rx="8" fill="url(#sl)"/>`;
        s += cap;
        s += badges$2(f, i, DARK, 14, true);
        return doc(s, defs);
    }
    /** Dial: a knob in a ring of ticks lit as far as the level (all of them when on), the value under it. */
    function dial(f, o) {
        const b = bits(f, o), i = b.i;
        const cap = b.alone ? "" : caption(f, o, 72, 136, 124, 13.5, P.dim);
        const bottom = cap ? 120 - capLift(f, o, 13.5) : 138;
        const big = b.alone ? { words: "", unit: "", size: 0, usize: 0, role: "value" } : fitBig(f, i, [44, 40, 36, 32, 28, 24], 124, b.tg ? 44 : 50, b.tg);
        const need = big.size ? big.size * 0.72 + (b.tg ? 20 : 0) : 0;
        const tTop = bottom - need - 6;
        const Ro = b.alone ? 60 : Math.max(26, Math.min(44, (tTop - 10) / 2));
        const cx = 72, cy = b.alone ? 72 : 6 + Ro + Math.max(0, (tTop - 10 - 2 * Ro) / 2);
        const shown = b.lv ?? onFill(f, b.lit);
        let s = rect(0, 0, 144, 144, 0, X.night);
        const defs = radial("knob", [[0, P.panel2, 1], [1, P.bg, 1]], 0.4, 0.35, 0.7);
        // (1.3) the ring of ticks is the gauge: their stroke at its size
        s += element("meter", (kk) => {
            let m = "";
            for (let k = 0; k <= 24; k++) {
                const a = ((-135 + (270 * k) / 24 - 90) * Math.PI) / 180;
                const on = f.online && shown > 0.005 && k / 24 <= shown + 0.001;
                const r0 = Ro - (k % 6 === 0 ? 10 : 7);
                m += `<path d="M ${n(cx + r0 * Math.cos(a))} ${n(cy + r0 * Math.sin(a))} L ${n(cx + Ro * Math.cos(a))} ${n(cy + Ro * Math.sin(a))}" stroke="${on ? (b.lit ? b.base : greyOr(b, P.muted)) : !f.online ? P.crit : b.off && !b.lv ? b.off : P.line}" stroke-width="${n(3 * kk)}" stroke-linecap="round"${!f.online || (!on && b.off && !b.lv) ? ' stroke-opacity="0.45"' : ""}/>`;
            }
            const o = Ro + 1.5 * kk;
            return { svg: m, box: { x: cx - o, y: cy - o, w: 2 * o, h: 2 * o } };
        });
        const mk = b.lv !== null ? markOf(f, i) : null;
        if (mk !== null)
            s += notch(cx, cy, Ro - 5, -135 + 270 * mk, 7, X.white, X.night);
        const kr = Ro - 14;
        if (b.lit)
            s += `<circle cx="${cx}" cy="${n(cy)}" r="${n(kr + 3)}" fill="${b.base}" fill-opacity="0.18"/>`;
        s += `<circle cx="${cx}" cy="${n(cy)}" r="${n(kr)}" fill="url(#knob)" stroke="${b.lit ? b.base : !f.online ? P.crit : greyOr(b, P.line)}" stroke-width="1.6"/>`;
        const pa = ((-135 + 270 * shown - 90) * Math.PI) / 180;
        s += `<circle cx="${n(cx + (kr - 5) * Math.cos(pa))}" cy="${n(cy + (kr - 5) * Math.sin(pa))}" r="2.6" fill="${b.lit ? b.base : greyOr(b, P.muted)}"/>`;
        if (i.icon) {
            const is = kr * 0.95;
            s += IC(f.icon, cx - is / 2, cy - is / 2, is, iconInk(f, b, b.base), 2.2);
        }
        s += words(f, big, b.tg, 72, tTop, bottom, "middle", ink(f, b), P.muted, b.lit ? b.base : greyOr(b, P.dim), 124).svg;
        s += cap;
        s += badges$2(f, i, DARK, 10, true);
        return doc(s, defs);
    }
    /** Ticket: a ticket with notches and a torn line - its stub in the accent when on, holding the icon - the value on the rest. */
    function ticket(f, o) {
        const b = bits(f, o), i = b.i;
        const py = 50;
        const defs = grad("stub", b.base, 1, b.base, 0.78, 1, 1);
        let s = rect(0, 0, 144, 144, 0, X.night);
        s += rect(6, 8, 132, 128, 12, P.panel2, f.online ? (b.lit ? `stroke="${b.base}" stroke-opacity="0.6" stroke-width="1.5"` : "") : `stroke="${P.crit}" stroke-width="2" stroke-dasharray="6 4"`);
        s += `<path d="M 6 ${py} V 20 A 12 12 0 0 1 18 8 H 126 A 12 12 0 0 1 138 20 V ${py} Z" fill="${b.lit ? "url(#stub)" : !f.online ? P.panel : b.off ?? P.line}"${!b.lit && b.off ? ' fill-opacity="0.4"' : ""}/>`;
        s += `<circle cx="6" cy="${py}" r="8" fill="${X.night}"/><circle cx="138" cy="${py}" r="8" fill="${X.night}"/>`;
        s += `<path d="M 18 ${py} H 126" stroke="${X.night}" stroke-width="2" stroke-dasharray="4 4"/>`;
        const showLv = b.lv !== null && !b.tg;
        if (showLv && b.lv > 0.01)
            s += barEl(18, py - 1.5, 108, 3, (_y, h) => `<path d="M 18 ${py} H ${n(18 + 108 * b.lv)}" stroke="${b.lit ? X.white : greyOr(b, P.muted)}" stroke-width="${n(h)}" stroke-dasharray="4 4"/>`);
        const ic = b.lit ? P.bg : !f.online ? P.crit : b.off ?? P.dim;
        if (b.alone)
            return doc(s + IC(f.icon, 46, 62, 52, iconInk(f, b, b.base), 2) + badges$2(f, i, DARK, 13, true), defs);
        if (i.icon)
            s += IC(f.icon, 17, 16, 26, ic, 2.2);
        const cap = caption(f, o, 72, 127, 120, 13.5, P.dim);
        const top = py + 8, bottom = cap ? 110 - capLift(f, o, 13.5) : 128;
        const big = fitBig(f, i, [48, 42, 38, 34, 30, 28, 24], 120, bottom - top, b.tg);
        s += words(f, big, b.tg, 72, top, bottom, "middle", ink(f, b), P.muted, b.lit ? b.base : greyOr(b, P.dim), 120).svg;
        s += cap;
        s += badges$2(f, i, DARK, 13, true);
        return doc(s, defs);
    }
    /** Bubble: the state in a speech bubble - filled when on - and the name beside its tail. */
    function bubble(f, o) {
        const b = bits(f, o), i = b.i;
        const cap = b.alone ? "" : caption(f, o, 40, 128, 96, 13.5, P.dim, "start");
        const y1 = cap ? 100 - capLift(f, o, 13.5) : 112, x0 = 8, y0 = 8, x1 = 136, r = 22;
        const d = `M ${x0 + r} ${y0} H ${x1 - r} A ${r} ${r} 0 0 1 ${x1} ${y0 + r} V ${y1 - r} A ${r} ${r} 0 0 1 ${x1 - r} ${y1} H 42 L 18 ${y1 + 18} L 26 ${y1} H ${x0 + r} A ${r} ${r} 0 0 1 ${x0} ${y1 - r} V ${y0 + r} A ${r} ${r} 0 0 1 ${x0 + r} ${y0} Z`;
        const defs = grad("bub", b.base, 1, b.base, 0.76, 1, 1);
        let s = rect(0, 0, 144, 144, 0, P.bg);
        s += b.lit ? `<path d="${d}" fill="url(#bub)"/>`
            : `<path d="${d}" fill="${P.panel2}" stroke="${f.online ? greyOr(b, P.line) : P.crit}" stroke-width="${b.off ? 3 : 2}" stroke-linejoin="round"${f.online ? "" : ' stroke-dasharray="7 5"'}/>`;
        const ic = b.lit ? P.bg : !f.online ? P.crit : b.off ?? P.muted;
        if (b.alone)
            return doc(s + IC(f.icon, 42, 30, 60, ic, 2.2) + badges$2(f, i, DARK, 14, true), defs);
        if (i.icon)
            s += IC(f.icon, 20, 18, 22, ic, 2.2);
        const showLv = b.lv !== null && !b.tg;
        const bottom = y1 - (showLv ? 20 : 8);
        const top = i.icon ? 42 + igIn(22, bottom - 42, b.tg) : 18;
        const big = fitBig(f, i, [46, 42, 38, 34, 30, 28, 24], 112, bottom - top, b.tg);
        s += words(f, big, b.tg, 72, top, bottom, "middle", b.lit ? P.bg : ink(f, b), b.lit ? P.panel2 : P.muted, b.lit ? P.bg : greyOr(b, P.dim), 110).svg;
        if (showLv)
            s += barEl(34, y1 - 15, 76, 5, (y, h) => rect(34, y, 76, h, h / 2, b.lit ? P.bg : P.line, b.lit ? 'fill-opacity="0.25"' : "") + rect(34, y, Math.max(h, 76 * b.lv), h, h / 2, b.lit ? P.bg : greyOr(b, P.muted)));
        s += cap;
        s += badges$2(f, i, DARK, 14, true);
        return doc(s, defs);
    }
    /** Frame: corner brackets round the words - thick in the accent when on, thin when off - the level along the foot. */
    function brackets(f, o) {
        const b = bits(f, o), i = b.i;
        let s = rect(0, 0, 144, 144, 0, X.night);
        if (b.lit)
            s += rect(10, 10, 124, 124, 14, b.base, 'fill-opacity="0.07"');
        const col = b.lit ? b.base : !f.online ? P.crit : b.off ?? P.muted;
        const w = b.lit ? 6 : b.off ? 4 : 3, L = 28, a = 10, z = 134, q = 8;
        const arms = [
            `M ${a} ${a + L} V ${a + q} Q ${a} ${a} ${a + q} ${a} H ${a + L}`, `M ${z - L} ${a} H ${z - q} Q ${z} ${a} ${z} ${a + q} V ${a + L}`,
            `M ${z} ${z - L} V ${z - q} Q ${z} ${z} ${z - q} ${z} H ${z - L}`, `M ${a + L} ${z} H ${a + q} Q ${a} ${z} ${a} ${z - q} V ${z - L}`,
        ];
        s += `<path d="${arms.join(" ")}" fill="none" stroke="${col}" stroke-width="${w}" stroke-linecap="round" stroke-linejoin="round"${f.online ? "" : ' stroke-dasharray="7 5"'}/>`;
        const showLv = b.lv !== null && !b.tg;
        if (showLv)
            s += barEl(48, z - 1.5, 48, 3, (_y, h) => `<path d="M 48 ${z} H 96" stroke="${P.line}" stroke-width="${n(h)}" stroke-linecap="round"/>` + (b.lv > 0.01 ? `<path d="M 48 ${z} H ${n(48 + 48 * b.lv)}" stroke="${b.lit ? b.base : greyOr(b, P.muted)}" stroke-width="${n(h)}" stroke-linecap="round"/>` : ""));
        const ic = iconInk(f, b, b.base);
        if (b.alone)
            return doc(s + IC(f.icon, 38, 38, 68, ic, 2) + badges$2(f, i, DARK, 14, true));
        if (i.icon)
            s += IC(f.icon, 60, 20, 24, ic, 2.2);
        const cap = caption(f, o, 72, 122, 108, 13.5, b.lit ? P.text : P.dim);
        const bottom = cap ? 104 - capLift(f, o, 13.5) : 124;
        const top = i.icon ? 50 + igIn(24, bottom - 50, b.tg) : 22;
        const big = fitBig(f, i, [46, 42, 38, 34, 30, 28, 24], 108, bottom - top, b.tg);
        s += words(f, big, b.tg, 72, top, bottom, "middle", ink(f, b), P.muted, b.lit ? b.base : greyOr(b, P.dim), 108).svg;
        s += cap;
        s += badges$2(f, i, DARK, 14, true);
        return doc(s);
    }
    /** Shadow: a card with a hard shadow under it - in the accent when on, a grey line when off. */
    function shadow(f, o) {
        const b = bits(f, o), i = b.i;
        let s = rect(0, 0, 144, 144, 0, P.bg);
        s += rect(18, 18, 118, 118, 16, f.online ? (b.lit ? b.base : b.off ?? P.line) : P.crit, f.online ? "" : 'fill-opacity="0.35"');
        s += rect(8, 8, 118, 118, 16, P.panel2, `stroke="${f.online ? (b.lit ? b.base : greyOr(b, P.line)) : P.crit}" stroke-width="2"${f.online ? "" : ' stroke-dasharray="6 4"'}`);
        const ic = iconInk(f, b, b.base);
        if (b.alone)
            return doc(s + IC(f.icon, 34, 34, 66, ic, 2) + badges$2(f, i, DARK, 14, true));
        if (i.icon)
            s += IC(f.icon, 20, 20, 24, ic, 2.2);
        const cap = caption(f, o, 20, 115, 100, 13.5, P.dim, "start");
        const showLv = b.lv !== null && !b.tg;
        const bar = cap ? 98 : 110;
        const bottom = (cap ? 98 - capLift(f, o, 13.5) : 116) - (showLv ? 8 : 0);
        const top = i.icon ? 50 + igIn(24, bottom - 50, b.tg) : 22;
        const big = fitBig(f, i, [46, 42, 38, 34, 30, 28, 24], 100, bottom - top, b.tg);
        s += words(f, big, b.tg, 19, top, bottom, "start", ink(f, b), P.muted, b.lit ? b.base : greyOr(b, P.dim), 100).svg;
        if (showLv)
            s += barEl(20, bar, 94, 4, (y, h) => rect(20, y, 94, h, h / 2, P.line) + rect(20, y, Math.max(h, 94 * b.lv), h, h / 2, b.lit ? b.base : greyOr(b, P.muted)));
        s += cap;
        s += badges$2(f, i, DARK, 14, true);
        return doc(s);
    }
    /** Line: nothing but the value standing on one line - the accent's, as long as the level, when on. */
    function line(f, o) {
        const b = bits(f, o), i = b.i;
        let s = rect(0, 0, 144, 144, 0, X.night);
        const ic = iconInk(f, b, b.base);
        if (b.alone) {
            s += IC(f.icon, 38, 28, 68, ic, 2) + barEl(30, 112, 84, 4, (y, h) => rect(30, y, 84, h, h / 2, b.lit ? b.base : !f.online ? P.crit : b.off ?? P.line));
            return doc(s + badges$2(f, i, DARK, 12, true));
        }
        if (i.icon)
            s += IC(f.icon, 14, 14, 22, ic, 2.2);
        const cap = caption(f, o, 14, 134, 120, 14, P.dim, "start");
        const uy = cap ? 104 - capLift(f, o, 14) : 122;
        const bottom = uy - 10 - eg("bar", 4) / 2;
        const top = i.icon ? 44 + igIn(22, bottom - 44, b.tg) : 16;
        const big = fitBig(f, i, [56, 50, 44, 38, 32, 28, 24], 120, bottom - top, b.tg);
        s += words(f, big, b.tg, 13, top, bottom, "start", ink(f, b), P.muted, b.lit ? b.base : greyOr(b, P.dim), 120, 13, "", true).svg;
        const len = b.lv ?? onFill(f, b.lit);
        // (1.3) the line is the level bar: as thick as its size
        s += barEl(14, uy - 1, 116, 4, (y, h) => rect(14, y + h / 4, 116, ((b.off ? 3 : 2) * h) / 4, h / 4, !f.online ? P.crit : b.off ?? P.line)
            + (f.online && len > 0.005 ? rect(14, y, Math.max(h, 116 * len), h, h / 2, b.lit ? b.base : greyOr(b, P.muted)) : ""));
        s += cap;
        s += badges$2(f, i, DARK, 12, true);
        return doc(s);
    }
    /** Tube: a thermometer tube at the side, filled as far as the level ((1.3) full when on with no level), the value beside it. */
    function tube(f, o) {
        const b = bits(f, o), i = b.i;
        const tx = 106, tw = 18, t0 = b.alone ? 20 : 40, t1 = b.alone ? 104 : 96, by = t1 + 10, br = 12;
        const h = b.lv ?? onFill(f, b.lit);
        const col = b.lit ? b.base : !f.online ? P.crit : b.off ?? (b.lv !== null ? P.muted : P.line);
        let s = rect(0, 0, 144, 144, 0, P.bg);
        // (1.3) the tube is the gauge: as wide as its size, from the right
        s += element("meter", (k) => {
            const tw2 = k === 1 ? tw : tw * k, br2 = k === 1 ? br : br * k, tx2 = k === 1 ? tx : tx + tw - tw2, cx2 = tx2 + tw2 / 2;
            let m = rect(tx2, t0, tw2, t1 - t0 + 6, tw2 / 2, P.panel2, `stroke="${P.line}" stroke-width="1.5"`);
            m += `<circle cx="${n(cx2)}" cy="${by}" r="${n(br2 + 1.5)}" fill="${P.panel2}" stroke="${P.line}" stroke-width="1.5"/>`;
            if (f.online && h > 0.003)
                m += rect(tx2 + 4, t0 + 4 + (t1 - t0 - 4) * (1 - h), tw2 - 8, (t1 - t0 - 4) * h + 8, (tw2 - 8) / 2, col);
            m += `<circle cx="${n(cx2)}" cy="${by}" r="${n(br2 - 2)}" fill="${col}"${f.online ? "" : ' fill-opacity="0.5"'}/>`;
            for (let j = 1; j <= 4; j++)
                m += `<path d="M ${n(tx2 - 8)} ${n(t0 + ((t1 - t0) * j) / 5)} H ${n(tx2 - 3)}" stroke="${P.line}" stroke-width="2" stroke-linecap="round"/>`;
            const left = Math.min(tx2 - 9, cx2 - br2 - 2.25);
            return { svg: m, box: { x: left, y: t0, w: Math.max(tx2 + tw2, cx2 + br2 + 2.25) - left, h: by + br2 + 2.25 - t0 } };
        });
        const tg = eg("meter", tw);
        const ic = iconInk(f, b, b.base);
        if (b.alone)
            return doc(s + IC(f.icon, 14, 42, 60, ic, 2) + badges$2(f, i, DARK, 12, true));
        if (i.icon)
            s += IC(f.icon, 14, 14, 22, ic, 2.2);
        const cap = caption(f, o, 13, 136, 120, 14, P.dim, "start");
        const bottom = cap ? 116 - capLift(f, o, 14) : 134;
        const top = i.icon ? 44 + igIn(22, bottom - 44, b.tg) : 16;
        const big = fitBig(f, i, [48, 42, 38, 34, 30, 28, 24], 88 - tg, bottom - top, b.tg);
        s += words(f, big, b.tg, 12, top, bottom, "start", ink(f, b), P.muted, b.lit ? b.base : greyOr(b, P.dim), 88 - tg).svg;
        s += cap;
        s += badges$2(f, i, DARK, 12, true);
        return doc(s);
    }
    /** Stamp: the icon giant and faint, cut off by the edge - in the accent when on - with the value over it. */
    function stamp(f, o) {
        const b = bits(f, o), i = b.i;
        let s = rect(0, 0, 144, 144, 0, P.bg);
        if (b.alone)
            return doc(s + IC(f.icon, 30, 30, 84, iconInk(f, b, b.base), 2) + badges$2(f, i, DARK, 12, true));
        if (i.icon)
            s += `<g opacity="${b.lit ? 0.32 : !f.online ? 0.22 : b.off ? 0.3 : 1}">${IC(f.icon, 50, 40, 112, b.lit ? b.base : !f.online ? P.crit : b.off ?? P.panel2, 2.6, { behind: true, box: { x: 50, y: 40, w: 94, h: 104 }, ax: 144, ay: 144 })}</g>`;
        let defs = "";
        if (i.graph && f.online && f.series.length >= 2) {
            // a reading's history, faint, across the foot behind the words
            const g = graph(f, { ...i, scale: false }, -2, 84, 148, 34, f.stateColour ?? b.c, DARK, "g");
            s += `<g opacity="0.4">${g.body}</g>`;
            defs = g.defs;
        }
        // the mark at the top: as long as the level, when there is one
        if (b.lv !== null)
            s += rect(14, 16, 88, 6, 3, P.panel2) + rect(14, 16, Math.max(6, 88 * b.lv), 6, 3, b.lit ? b.base : b.off ?? P.muted);
        else
            s += rect(14, 16, 26, 6, 3, b.lit ? b.base : !f.online ? P.crit : b.off ?? P.line);
        const cap = caption(f, o, 14, 134, 120, 14, b.lit ? P.text : P.dim, "start");
        const top = 30, bottom = cap ? 114 - capLift(f, o, 14) : 134;
        const big = fitBig(f, i, [56, 50, 44, 38, 32, 28, 24], 120, bottom - top, b.tg);
        s += words(f, big, b.tg, 13, top, bottom, "start", ink(f, b), P.dim, b.lit ? b.base : greyOr(b, P.dim), 120).svg;
        s += cap;
        s += badges$2(f, i, DARK, 12, true);
        return doc(s, defs);
    }
    /** Pastel: a soft wash of the accent on white paper with dark type; off, plain grey paper. */
    function pastel(f, o) {
        const b = bits(f, o), i = b.i;
        let s = rect(0, 0, 144, 144, 0, X.white);
        s += b.lit ? rect(0, 0, 144, 144, 0, b.base, 'fill-opacity="0.32"') : b.off ? rect(0, 0, 144, 144, 0, b.off, 'fill-opacity="0.2"') : rect(0, 0, 144, 144, 0, X.paper2);
        s += `<circle cx="126" cy="8" r="56" fill="${X.white}" fill-opacity="${b.lit ? 0.4 : 0.55}"/>`;
        if (!f.online)
            s += `<rect x="3" y="3" width="138" height="138" rx="20" fill="none" stroke="${X.inkCrit}" stroke-width="2.5" stroke-dasharray="7 5"/>`;
        const ic = b.lit ? X.ink : !f.online ? X.inkCrit : b.off ?? X.inkMuted;
        if (b.alone)
            return doc(s + IC(f.icon, 44, 44, 56, ic, 2.2, { under: `<circle cx="72" cy="72" r="46" fill="${X.white}"/>`, box: { x: 26, y: 26, w: 92, h: 92 } }) + badges$2(f, i, PAPER, 12, true));
        if (i.icon)
            s += IC(f.icon, 21, 21, 24, ic, 2.2, { under: `<circle cx="33" cy="33" r="20" fill="${X.white}"/>`, box: { x: 13, y: 13, w: 40, h: 40 } });
        const cap = caption(f, o, 14, 134, 120, 14, X.inkDim, "start");
        const bottom = cap ? 114 - capLift(f, o, 14) : 132;
        const top = i.icon ? 62 + igIn(40, bottom - 62, b.tg) : 18;
        const big = fitBig(f, i, [50, 44, 40, 36, 32, 28, 24], 120, bottom - top, b.tg);
        s += words(f, big, b.tg, 13, top, bottom, "start", b.lit ? X.ink : f.stateColour ?? (b.off ? X.ink : X.inkDim), X.inkDim, b.lit ? X.ink : X.inkDim, 120).svg;
        if (b.lv !== null)
            s += barEl(0, 140, 144, 4, (y, h) => rect(0, y, 144, h, 0, X.paperLine) + rect(0, y, Math.max(h, 144 * b.lv), h, 0, b.lit ? b.base : b.off ?? X.inkMuted), "bar", "foot");
        s += cap;
        s += badges$2(f, i, PAPER, 12, true);
        return doc(s);
    }
    /** Carbon: a carbon weave with a light strip along the foot - lit in the accent as far as the level - and slanted type. */
    function carbon(f, o) {
        const b = bits(f, o), i = b.i;
        const defs = `<pattern id="cf" width="8" height="8" patternUnits="userSpaceOnUse"><rect width="8" height="8" fill="${P.bg}"/><rect width="4" height="4" fill="${P.panel2}"/><rect x="4" y="4" width="4" height="4" fill="${P.panel2}"/></pattern>`
            + grad("sh", X.white, 0.12, X.white, 0);
        let s = `<rect width="144" height="144" fill="url(#cf)"/><rect width="144" height="72" fill="url(#sh)"/>`;
        const len = b.lv ?? onFill(f, b.lit || !!b.off);
        // (1.3) the light strip is the level bar
        s += barEl(14, 130, 116, 6, (y, h) => rect(14, y, 116, h, h / 2, X.night)
            + (b.lit && len > 0.005 ? rect(10, y - 4, Math.max(h + 8, 116 * len + 8), h + 8, (h + 8) / 2, b.base, 'fill-opacity="0.25"') : "")
            + (len > 0.005 && f.online ? rect(14, y, Math.max(h, 116 * len), h, h / 2, b.lit ? b.base : greyOr(b, P.muted)) : "")
            + (!f.online ? rect(14, y, 116, h, h / 2, P.crit, 'fill-opacity="0.6"') : ""));
        const ic = iconInk(f, b, b.base, P.dim);
        if (b.alone)
            return doc(s + IC(f.icon, 36, 28, 72, ic, 2) + badges$2(f, i, DARK, 12, true), defs);
        if (i.icon)
            s += IC(f.icon, 14, 14, 22, ic, 2.2);
        const cap = caption(f, o, 14, 120, 120, 13.5, P.dim, "start");
        const bottom = cap ? 102 - capLift(f, o, 13.5) : 120;
        const top = i.icon ? 44 + igIn(22, bottom - 44, b.tg) : 16;
        const big = fitBig(f, i, [52, 46, 40, 36, 32, 28, 24], 118, bottom - top, b.tg);
        s += words(f, big, b.tg, 13, top, bottom, "start", ink(f, b, X.white), P.dim, b.lit ? b.base : greyOr(b, P.dim), 118, 13, 'font-style="italic"').svg;
        s += cap;
        s += badges$2(f, i, DARK, 12, true);
        return doc(s, defs);
    }
    /** Grid: a grid of lamps that light row by row as far as the level (all of them when on), the words edged over them. */
    function grid(f, o) {
        const b = bits(f, o), i = b.i;
        const shown = b.lv ?? onFill(f, b.lit);
        // (1.3) as many rows as the level has eighths (one at least for any level) - it lit one too many
        const rows = shown > 0.005 ? Math.max(1, Math.round(shown * 8)) : 0;
        let s = rect(0, 0, 144, 144, 0, X.night);
        for (let r = 0; r < 8; r++) {
            const on = f.online && 7 - r < rows;
            for (let k = 0; k < 8; k++) {
                const fill = on ? (b.lit ? b.base : greyOr(b, P.muted)) : !f.online && (r + k) % 3 === 0 ? P.crit : b.off ?? P.panel2;
                const op = on ? (b.lit ? 0.6 : 0.55) : !f.online ? 0.35 : b.off ? 0.3 : 1;
                s += `<circle cx="${16 + k * 16}" cy="${16 + r * 16}" r="5" fill="${fill}"${op < 1 ? ` fill-opacity="${n(op)}"` : ""}/>`;
            }
        }
        // on with no lamps to light (a number with no range): the icon says it in the accent
        const ic = iconInk(f, b, b.lit && rows > 0 ? X.white : b.base);
        if (b.alone)
            return doc(s + IC(f.icon, 44, 44, 56, ic, 2.2, { under: `<circle cx="72" cy="72" r="40" fill="${X.night}" fill-opacity="0.8"/>`, box: { x: 32, y: 32, w: 80, h: 80 } }) + badges$2(f, i, DARK, 12, true));
        if (i.icon)
            s += IC(f.icon, 15, 15, 22, ic, 2.2, { under: `<circle cx="26" cy="26" r="16" fill="${X.night}" fill-opacity="0.85"/>`, box: { x: 10, y: 10, w: 32, h: 32 } });
        const cap = caption(f, o, 72, 134, 124, 14, b.lit ? P.text : P.dim, "middle", 700);
        const bottom = cap ? 114 - capLift(f, o, 14) : 132;
        const top = i.icon ? 44 + igIn(32, bottom - 44, b.tg) : 14;
        const big = fitBig(f, i, [52, 46, 40, 36, 32, 28, 24], 124, bottom - top, b.tg);
        s += edged(words(f, big, b.tg, 72, top, bottom, "middle", ink(f, b, X.white), b.lit ? P.text : P.muted, b.lit ? X.white : greyOr(b, P.dim), 124).svg + cap, X.night, 6);
        s += badges$2(f, i, DARK, 12, true);
        return doc(s);
    }
    /** Tab: a folder with the name on its tab - the tab in the accent when on - and the value in the folder. */
    function tab$1(f, o) {
        const b = bits(f, o), i = b.i;
        const t = b.alone ? "" : i.name && f.name ? f.name : i.room && f.room ? f.room : "";
        const trole = i.name && f.name ? "name" : "room";
        const nl0 = t ? nameLines(t, o.fit, S(trole, 13.5, 17), 100 - (T[trole] > 1 && f.badge ? 34 : 0) - badgeRoom(f), 700, 1) : null;
        // (bigger, beside the unread pill: never smaller than at 100 %)
        const nl = nl0 && T[trole] > 1 && f.badge && nl0.size < 13.5 ? nameLines(t, o.fit, 13.5, 100, 700, 1) : nl0;
        // the tab's right end: past the name, at most the folder's edge
        const tw = Math.min(116, nl ? Math.max(40, textWidth(nl.lines[0], nl.size, 700) + 22) : 40);
        const tabFill = b.lit ? b.base : !f.online ? P.panel2 : b.off ?? P.line;
        let s = rect(0, 0, 144, 144, 0, X.night);
        s += `<path d="M 8 36 V 18 A 10 10 0 0 1 18 8 H ${n(8 + tw - 6)} Q ${n(8 + tw)} 8 ${n(8 + tw + 4)} 16 L ${n(8 + tw + 12)} 36 Z" fill="${tabFill}"/>`;
        s += rect(8, 30, 128, 106, 14, b.lit ? P.panel2 : P.panel, `stroke="${f.online ? (b.lit ? b.base : greyOr(b, P.line)) : P.crit}" stroke-width="2"${f.online ? "" : ' stroke-dasharray="6 4"'}`);
        s += rect(9, 31, Math.min(126, tw + 10), 6, 0, tabFill);
        if (nl)
            s += text(20, 26 + dz(S(trole, 13.5, 17), 13.5) * 0.3, nl.lines[0], { size: nl.size, weight: 700, fill: b.lit || b.off ? P.bg : P.dim, role: trole });
        const ic = iconInk(f, b, b.base);
        if (b.alone)
            return doc(s + IC(f.icon, 40, 50, 64, ic, 2) + badges$2(f, i, DARK, 40, true));
        if (i.icon)
            s += IC(f.icon, 20, 44, 22, ic, 2.2);
        const showLv = b.lv !== null && !b.tg;
        const bottom = showLv ? 116 : 128;
        const top = i.icon ? 72 + igIn(22, bottom - 72, b.tg) : 44;
        const big = fitBig(f, i, [48, 42, 38, 34, 30, 28, 24], 112, bottom - top, b.tg);
        s += words(f, big, b.tg, 19, top, bottom, "start", ink(f, b), P.muted, b.lit ? b.base : greyOr(b, P.dim), 112).svg;
        if (showLv)
            s += barEl(20, 122, 104, 4, (y, h) => rect(20, y, 104, h, h / 2, P.line) + rect(20, y, Math.max(h, 104 * b.lv), h, h / 2, b.lit ? b.base : greyOr(b, P.muted)));
        s += badges$2(f, i, DARK, 40, true);
        return doc(s);
    }
    /** Rise: a sun rising from the foot of the key - as high as the level, glowing when on - the value in the sky above it. */
    function rise(f, o) {
        const b = bits(f, o), i = b.i;
        // (1.3) as high as the level, lit or not (it rose higher for the same level when lit); full when on with no level
        const H = 12 + 38 * (b.lv ?? onFill(f, b.lit));
        const R = 96, cy = 144 - H + R;
        const defs = grad("sky", P.panel2, 1, X.night, 1) + radial("sun", [[0, b.base, 1], [1, b.base, 0.7]], 0.5, 0.1, 0.6);
        let s = rect(0, 0, 144, 144, 0, "url(#sky)");
        if (b.lit)
            s += rect(0, 0, 144, 144, 0, b.base, 'fill-opacity="0.08"') + `<circle cx="72" cy="${n(cy)}" r="${R + 14}" fill="${b.base}" fill-opacity="0.14"/>`;
        s += `<circle cx="72" cy="${n(cy)}" r="${R}" fill="${b.lit ? "url(#sun)" : !f.online ? P.crit : b.off ?? (b.lv !== null ? P.muted : P.line)}"${b.lit ? "" : ` fill-opacity="${!f.online ? 0.4 : b.off ? 0.5 : 1}"`}/>`;
        const ic = iconInk(f, b, b.base);
        if (b.alone)
            return doc(s + IC(f.icon, 40, 22, 64, ic, 2) + badges$2(f, i, DARK, 12, true), defs);
        if (i.icon)
            s += IC(f.icon, 14, 12, 22, ic, 2.2);
        const cap = caption(f, o, 72, 136, 124, 13.5, b.lit ? P.bg : P.text, "middle", 700);
        const bottom = Math.min(144 - H, cap ? 118 - capLift(f, o, 13.5) : 138) - 6;
        const top = i.icon ? 38 + igIn(22, bottom - 38, b.tg) : 14;
        const big = fitBig(f, i, [52, 46, 40, 36, 32, 28, 24], 124, bottom - top, b.tg);
        s += words(f, big, b.tg, 72, top, bottom, "middle", ink(f, b), P.muted, b.lit ? b.base : greyOr(b, P.dim), 124).svg;
        s += cap;
        s += badges$2(f, i, DARK, 12, true);
        return doc(s, defs);
    }
    /** Spot: a spotlight from the top shining down on the value - bright in the accent when on, faint when off. */
    function spot(f, o) {
        const b = bits(f, o), i = b.i;
        const beam = b.lit ? b.base : b.off ?? P.panel2;
        const defs = grad("cone", beam, b.lit ? 0.55 : b.off ? 0.35 : 0.9, beam, 0);
        let s = rect(0, 0, 144, 144, 0, X.night);
        s += `<path d="M 60 6 L 84 6 L 138 118 L 6 118 Z" fill="url(#cone)"/>`;
        s += `<ellipse cx="72" cy="118" rx="62" ry="9" fill="${beam}" fill-opacity="${b.lit ? 0.32 : b.off ? 0.25 : 0.7}"/>`;
        s += rect(54, 0, 36, 8, 3, b.lit ? b.base : !f.online ? P.crit : b.off ?? P.line);
        const ic = iconInk(f, b, b.base);
        if (b.alone)
            return doc(s + IC(f.icon, 40, 40, 64, ic, 2) + badges$2(f, i, DARK, 12, true), defs);
        if (i.icon)
            s += IC(f.icon, 14, 12, 22, ic, 2.2);
        const cap = caption(f, o, 72, 136, 124, 13.5, P.dim);
        const bottom = cap ? 112 - capLift(f, o, 13.5) : 130;
        const top = i.icon ? 38 + igIn(22, bottom - 38, b.tg) : 16;
        const big = fitBig(f, i, [52, 46, 40, 36, 32, 28, 24], 120, bottom - top, b.tg);
        s += words(f, big, b.tg, 72, top, bottom, "middle", ink(f, b), P.muted, b.lit ? b.base : greyOr(b, P.dim), 120).svg;
        if (b.lv !== null && !b.tg)
            s += barEl(36, 140, 72, 3, (y, h) => rect(36, y, 72, h, h / 2, P.line) + rect(36, y, Math.max(h, 72 * b.lv), h, h / 2, b.lit ? b.base : greyOr(b, P.muted)), "bar", "foot");
        s += cap;
        s += badges$2(f, i, DARK, 12, true);
        return doc(s, defs);
    }
    /** Button: a real key - raised when off, pressed in with a glow in the accent when on - with lamps for the level. */
    function button(f, o) {
        const b = bits(f, o), i = b.i;
        const dy = b.lit ? 4 : 0;
        const defs = (b.lit ? grad("face", b.base, 0.42, b.base, 0.16) : grad("face", P.panel2, 1, P.panel, 1)) + grad("hi", X.white, 0.1, X.white, 0);
        let s = rect(0, 0, 144, 144, 0, X.night) + rect(5, 5, 134, 134, 24, P.bg, `stroke="${P.line}" stroke-width="1"`);
        if (b.lit)
            s += rect(10, 12, 124, 122, 21, b.base, 'fill-opacity="0.25"');
        else
            s += rect(12, 16, 120, 118, 20, X.night);
        s += rect(12, 10 + dy, 120, 116, 20, P.panel2);
        s += rect(12, 10 + dy, 120, 116, 20, "url(#face)", `stroke="${f.online ? (b.lit ? b.base : greyOr(b, P.line)) : P.crit}" stroke-width="${b.off ? 2.5 : 1.5}"${f.online ? "" : ' stroke-dasharray="6 4"'}`);
        s += rect(16, 12 + dy, 112, 40, 18, "url(#hi)");
        const ic = iconInk(f, b, X.white, P.dim);
        // the lamps: five for a level, else one
        const cnt = b.lv !== null && !b.tg ? 5 : 1;
        const lit = b.lv !== null && !b.tg ? Math.round(b.lv * 5) : b.lit ? 1 : 0;
        const ly = 116 + dy;
        for (let k = 0; k < cnt; k++) {
            const x = 72 - ((cnt - 1) * 11) / 2 + k * 11;
            const on = f.online && k < lit;
            if (on && b.lit)
                s += `<circle cx="${n(x)}" cy="${ly}" r="5.5" fill="${b.base}" fill-opacity="0.3"/>`;
            s += `<circle cx="${n(x)}" cy="${ly}" r="3" fill="${on ? (b.lit ? b.base : greyOr(b, P.muted)) : !f.online ? P.crit : b.off ?? P.line}"/>`;
        }
        if (b.alone)
            return doc(s + IC(f.icon, 42, 34 + dy, 60, ic, 2.2) + badges$2(f, i, DARK, 14, true), defs);
        if (i.icon)
            s += IC(f.icon, 22, 20 + dy, 22, ic, 2.2);
        const cap = caption(f, o, 72, 106 + dy, 104, 13, b.lit ? P.text : P.dim);
        const bottom = (cap ? 92 - capLift(f, o, 13) : 108) + dy;
        const top = (i.icon ? 44 + igIn(22, bottom - 44 - dy, b.tg) : 22) + dy;
        const big = fitBig(f, i, [46, 42, 38, 34, 30, 28, 24], 104, bottom - top, b.tg);
        s += words(f, big, b.tg, 72, top, bottom, "middle", ink(f, b, X.white), b.lit ? P.text : P.muted, b.lit ? X.white : greyOr(b, P.dim), 104).svg;
        s += cap;
        s += badges$2(f, i, DARK, 14 + dy, true);
        return doc(s, defs);
    }
    function nf(f, o) {
        const b = bits(f, o), i = b.i;
        const title = i.name && f.name ? f.name : i.room && f.room ? f.room : "";
        const room = i.name && f.name && i.room && f.room ? f.room : "";
        const k = (f.allowed ? 0 : 1) + (f.online ? 0 : 1) + (i.battery && f.battery !== null && f.battery <= 20 ? 1 : 0) + (f.hold ? 1 : 0) + (f.taken ? 1 : 0);
        return { ...b, title, room, bw: k ? k * 26 * ek("badges") + 4 : f.badge && (bigger() || ek("badges") > 1) ? 34 * ek("badges") : 0, titleRole: i.name && f.name ? "name" : "room" };
    }
    /** (1.3) How much further down a name-first look starts: as much as its icon (`s` px) or its badges grew. */
    const nt = (b, s) => Math.max(b.i.icon ? ig$2(s) : 0, b.bw ? eg("badges", 25) : 0);
    /** The title laid out as the key's name fit says: two lines by default, smaller before it is cut. */
    function nameOf(b, o, size, maxW, weight = 750, lines = 2, at100 = false) {
        if (!b.title)
            return null;
        const w = Math.max(40, maxW);
        // (1.3) in the title's own size (the layouts round it make room, or make it smaller again)
        const z = at100 ? size : S(b.titleRole, size);
        const ns = nameLines(b.title, o.fit, z, w, weight, lines);
        // wrapped, but still cut: smaller rather than cut, as fit does (these looks are for the name)
        if (o.fit === "wrap" && ns.lines.some((l) => l.endsWith("…")))
            return { ...nameLines(b.title, "fit", z, w, weight, lines), role: b.titleRole };
        return { ...ns, role: b.titleRole };
    }
    /** (1.3) The title made smaller (from its size at 100 %) until its block is no taller than `avail` - only when some text is drawn bigger. */
    function fitName(b, o, size, maxW, weight, avail) {
        let ns = nameOf(b, o, size, maxW, weight);
        // (and where a bigger element took the room)
        if (!bigger() && !elemsOn())
            return ns;
        // (a bigger title gives way down to its size at 100 %, no further; other bigger text may push it smaller)
        const at1 = T[b.titleRole] > 1 ? nameOf(b, o, size, maxW, weight, 2, true) : null;
        for (let z = size - 1.5; ns && nameH(ns) > avail && z >= 11; z -= 1.5) {
            const c = nameOf(b, o, z, maxW, weight);
            if (at1 && c && c.size < at1.size) {
                if (nameH(at1) < nameH(ns))
                    ns = at1;
                break;
            }
            ns = c;
        }
        return ns;
    }
    /** How tall a name block is, from the top of its first line to below its last. */
    const nameH = (ns, lh = 1.1) => (ns ? ns.size * 0.74 + (ns.lines.length - 1) * ns.size * lh + ns.size * 0.24 : 0);
    /** The name's lines, the first one's baseline at y. */
    function linesSvg(ns, x, y, anchor, fill, weight = 750, family, lh = 1.1, extra = "") {
        if (!ns)
            return "";
        let s = "";
        ns.lines.forEach((l, k) => {
            const t = text(x, y + k * ns.size * lh, l, { size: ns.size, weight, fill, anchor, family, spacing: -0.2, role: ns.role });
            s += extra ? t.replace("<text ", "<text " + extra + " ") : t;
        });
        return s;
    }
    /** (1.3) The height the sub line takes (18 at 100 %). */
    const subHOf = (parts) => (parts.length ? 18 + dz(partsSize(parts, 12.5), 12.5) * 0.8 : 18);
    /**
     * The status: the state with its unit, at the largest of `sizes` that fits `maxW`; with the state
     * hidden, the detail and the mode in its place. `sub` is the line under it: the detail and the mode.
     * A size small enough that the status and its line fit a band `band` high is chosen first.
     */
    function statOf(f, i, sizes, maxW, band = 999, weight = 800) {
        if (!i.state) {
            const parts = subParts(f, i);
            const s = subline(f, i);
            if (!s)
                return { words: "", unit: "", size: 0, sub: "" };
            const role = parts[0][1];
            const ok = growAll(sizes.map((a) => Math.max(14, Math.round(a * 0.72))), T[role], (z) => z / 0.72).filter((a) => a * 0.74 <= band);
            const t = fitSize(s, ok.length ? ok : [14], maxW, weight);
            return { words: t.text, unit: "", size: t.size, sub: "", role, ...(parts.length > 1 ? { multi: parts.map((p) => p[1]).join(" ") } : {}) };
        }
        const v = stateText(f);
        const unit = f.unit && f.online ? f.unit : "";
        const subP = f.kind === "thermostat" && f.online ? pairParts(i.detail ? f.detail.replace(/\s*°[CF]$/, "°") : "", i.mode ? f.mode : "") : subParts(f, i);
        const sub = subP.map((p) => p[0]).join("");
        const subH = subHOf(subP);
        const fits = sizes.filter((s) => s * 0.74 + (sub ? 18 : 0) <= band);
        const list = fits.length ? fits : [sizes[sizes.length - 1]];
        const uw = (s) => (unit ? textWidth(fit(unit, 14, 44, 650), Math.max(11, s * 0.5), 600) + 4 : 0);
        const pick = () => {
            for (const s of list)
                if (textWidth(v, s, weight) + uw(s) <= maxW)
                    return { words: v, size: s };
            const s = list[list.length - 1];
            return { words: fit(v, s, maxW - uw(s), weight), size: s };
        };
        const p0 = pick();
        const extra = { subParts: subP, subH, role: "value" };
        const uk = T.unit === 1 ? 1 : S("unit", 14) / 14;
        if (T.value === 1 && uk === 1)
            return { words: p0.words, unit, size: p0.size, sub, ...extra };
        // (1.3) the value in its own size (as far as the band and the role's limit let it), the unit in its own
        const uz0 = Math.max(11, p0.size * 0.5);
        const grown0 = SS("value", sizes, band < 999 ? null : undefined).filter((z) => z * 0.74 + (sub ? subH : 0) <= band);
        const grown = T.value < 1 && grown0.length ? smallerThan(grown0, p0.size * T.value) : grown0;
        const utext = unit ? fit(unit, 14 * uk, 44 * uk, 650) : "";
        const r = fitWithUnit(v, grown.length ? grown : [Math.min(...SS("value", sizes))], utext, uz0, uz0 * uk, maxW, weight, 600, 4);
        return { words: r.text, unit, size: r.size, sub, ...extra, usize: r.usize, utext };
    }
    /** The status's words: the unit a smaller tspan, offline in red. */
    function statSvg(st, f, x, y, fill, unitFill, anchor, crit = P.crit, family, extra = "") {
        if (!st.size)
            return "";
        const u = st.unit ? `<tspan dx="3" font-size="${n(unitSize(st))}" font-weight="700" fill="${unitFill}"${smallFaint(f, fill, unitFill)}${roleAttr()}>${escText(st.utext ?? fit(st.unit, 14, 44, 650))}</tspan>` : "";
        let t = text(x, y, st.words, { size: st.size, weight: 800, fill: f.online ? fill : crit, anchor, family, spacing: -0.3, role: st.role ?? "value" });
        if (st.multi && roleAttr(st.role))
            ;
        return (extra ? t.replace("<text ", "<text " + extra + " ") : t).replace(/<\/text>$/, u + "</text>");
    }
    /** (1.3) The unit's size beside the status (half the value's at 100 %). */
    const unitSize = (st) => st.usize ?? Math.max(11, st.size * 0.5);
    /** How wide the status is, its unit with it. */
    const statW = (st) => textWidth(st.words, st.size, 800) + (st.unit ? textWidth(st.utext ?? st.unit, unitSize(st), 600) + 4 : 0);
    /** The small line under the status, a little smaller before it is cut. */
    function subSvg(t, x, y, maxW, fill, anchor = "start", size = 12.5, family, parts) {
        if (!t)
            return "";
        // (1.3) the detail and the mode each in its own size
        return mixLine(x, y, parts && parts.length ? parts : [[t, "detail"]], [size, size * 0.9, size * 0.82], maxW, { weight: 650, fill, anchor, family }, T, (z) => z * CAPF$1.detail).svg;
    }
    /** (1.3) The room under a name in the name-first looks, in its own size. */
    function roomSvg(room, x, y, maxW, fill, size = 12.5, anchor = "start", family) {
        const z = S("room", size);
        return text(x, y, fit(room, z, maxW, 600), { size: z, weight: 600, fill, anchor, family, role: "room" });
    }
    /** How much taller the room line is than at 100 %. */
    const roomD = (size = 12.5) => dz(S("room", size), size) * 0.8;
    /** The status and its small line in the band top..bottom, centred in it. Returns the status's baseline. */
    function statBlock(f, st, x, anchor, top, bottom, maxW, fill, unitFill, subFill, crit = P.crit, family) {
        if (!st.size)
            return { svg: "", y: top, end: top };
        const sh = st.subH ?? 18;
        const sub = st.sub && st.size * 0.74 + sh <= bottom - top + 2 ? st.sub : "";
        const h = st.size * 0.74 + (sub ? sh : 0);
        const y = top + Math.max(0, (bottom - top - h) / 2) + st.size * 0.74;
        return { svg: statSvg(st, f, x, y, fill, unitFill, anchor, crit, family) + (sub ? subSvg(sub, x, y + 17 + (sh - 18), maxW, subFill, anchor, 12.5, family, st.subParts) : ""), y, end: y + (sub ? sh : 0) };
    }
    /**
     * The name, the room under it when the name takes one line, the status and its small line - stacked
     * and centred in top..bottom. Whatever does not fit goes: the room, then the status gets smaller,
     * then the small line, then the name gets smaller (never under 15 px).
     */
    function column(f, o, b, c) {
        const i = b.i, w = c.weight ?? 750, gap = c.gap ?? 9;
        const sizes = c.statSizes ?? [28, 25, 22, 19, 17, 15];
        let size = c.size ?? 22;
        let ns = nameOf(b, o, size, c.maxW, w);
        let st = statOf(f, i, sizes, c.maxW, 999);
        let room = b.room && ns && ns.lines.length === 1 ? b.room : "";
        let sub = st.sub;
        const H = () => nameH(ns) + (room ? 16 + roomD() : 0) + (st.size ? (ns ? gap : 0) + st.size * 0.74 : 0) + (sub ? st.subH ?? 18 : 0);
        const avail = c.bottom - c.top;
        if (H() > avail)
            room = "";
        for (const s of sizes) {
            if (H() <= avail || s >= st.size)
                continue;
            st = { ...statOf(f, i, [s], c.maxW), sub: st.sub };
        }
        if (H() > avail)
            sub = "";
        while (H() > avail && ns && size > 15.5) {
            size = Math.max(15.5, size - 1.5);
            ns = nameOf(b, o, size, c.maxW, w);
        }
        // (1.3) too tall for a band an element pushed down: it rises again, as far as the band's top at 100 %
        let y = c.top0 !== undefined && H() > avail ? Math.max(Math.min(c.top0, c.top), c.bottom - H()) : c.top + Math.max(0, (avail - H()) / 2);
        const nameTop = y;
        let s = "";
        const nameBase = y + (ns ? ns.size * 0.74 : 0);
        if (ns) {
            s += linesSvg(ns, c.x, nameBase, c.anchor, c.nameFill, w, c.family, 1.1, c.nameExtra);
            y += nameH(ns);
        }
        const nameEnd = y;
        if (room) {
            s += roomSvg(room, c.x, y + 12 + roomD(), c.maxW, c.roomFill ?? c.subFill, 12.5, c.anchor, c.family);
            y += 16 + roomD();
        }
        let statY = y;
        if (st.size) {
            statY = y + (ns ? gap : 0) + st.size * 0.74;
            s += statSvg(st, f, c.x, statY, c.statFill, c.unitFill, c.anchor, c.crit, c.family, c.statExtra);
            y = statY;
        }
        if (sub) {
            const sh = st.subH ?? 18;
            s += subSvg(sub, c.x, y + 17 + (sh - 18), c.maxW, c.subFill, c.anchor, 12.5, c.family, st.subParts);
            y += sh;
        }
        return { svg: s, ns, st, nameTop, nameBase, nameEnd, statY, end: y };
    }
    /** The level as a thin bar along the foot: lit in the accent, else the off colour or grey. */
    function footBar(b, x, y, w, h = 4, track = P.line) {
        if (b.lv === null)
            return "";
        const lv = b.lv;
        // (1.3) the level bar: as thick as its size
        return barEl(x, y, w, h, (y, h) => rect(x, y, w, h, h / 2, track) + rect(x, y, Math.max(h, w * lv), h, h / 2, b.lit ? b.base : greyOr(b, P.muted)));
    }
    /** A dashed red edge for an offline key, else a solid one. */
    const edge = (f, b, lit, grey = P.line) => (f.online ? `stroke="${b.lit ? lit : greyOr(b, grey)}"` : `stroke="${P.crit}" stroke-dasharray="6 4"`);
    /** Name bar: the name on a coloured band across the top, the status big under it. */
    function namebar(f, o) {
        const b = nf(f, o), i = b.i;
        const ns = b.alone ? null : nameOf(b, o, 21, 120, 750);
        const band = ns ? Math.max(42, Math.round(12 + nameH(ns) + 10)) : 24;
        let s = rect(0, 0, 144, 144, 0, P.bg);
        s += rect(0, 0, 144, band, 0, b.lit ? b.base : f.online && b.off ? b.off : P.panel2, !b.lit && b.off ? 'fill-opacity="0.35"' : "");
        s += f.online ? rect(0, band - 3, 144, 3, 0, b.lit ? b.c : greyOr(b, P.line)) : `<path d="M 0 ${band - 1.5} H 144" stroke="${P.crit}" stroke-width="3" stroke-dasharray="6 4"/>`;
        const ic = iconInk(f, b, b.base);
        if (b.alone)
            return doc(s + IC(f.icon, 40, 44, 64, ic, 2) + badges$2(f, i, DARK, 3, true));
        s += linesSvg(ns, 12, 12 + (ns ? ns.size * 0.74 : 0), "start", b.lit ? P.bg : P.text);
        const room = b.room && ns && ns.lines.length === 1 && band - 12 - nameH(ns) >= 14 ? b.room : "";
        const showLv = b.lv !== null;
        const top = band + 6, bottom = showLv ? 130 : 138;
        const iw = Math.max(i.icon ? 30 + ig$2(24) : 0, b.bw);
        const st = statOf(f, i, [32, 28, 25, 22, 19, 16], 120 - iw, bottom - top - (room ? 15 : 0));
        const sb = statBlock(f, st, 12, "start", top + (room ? 15 : 0), bottom, 120 - iw, ink(f, b, b.base), P.dim, P.dim);
        if (room)
            s += roomSvg(room, 12, top + 10, 120, P.dim, 12);
        s += sb.svg;
        if (i.icon)
            s += IC(f.icon, 110, b.bw ? bottom - 24 : (top + bottom) / 2 - 12, 24, ic, 2.2);
        if (showLv)
            s += footBar(b, 12, 134, 120);
        s += badges$2(f, i, DARK, band + 4, true);
        return doc(s);
    }
    /** Caption: the name centred and big, the status in a pill under it - filled when on. */
    function captionLook(f, o) {
        const b = nf(f, o), i = b.i;
        const defs = radial("cg", [[0, b.base, 0.3], [1, b.base, 0]], 0.5, 0.3, 0.7);
        let s = rect(0, 0, 144, 144, 0, X.night);
        if (b.lit)
            s += rect(0, 0, 144, 144, 0, "url(#cg)");
        else if (b.off)
            s += rect(0, 0, 144, 144, 0, b.off, 'fill-opacity="0.06"');
        s += frame(DARK, f.online ? (b.lit ? b.c : greyOr(b, P.line)) : P.crit, b.lit ? 0.6 : 1, 1.5, 22);
        const ic = iconInk(f, b, b.base);
        if (b.alone)
            return doc(s + IC(f.icon, 40, 40, 64, ic, 2) + badges$2(f, i, DARK, 12, true), defs);
        if (i.icon)
            s += IC(f.icon, 12, 11, 20, ic, 2.2);
        const st = statOf(f, i, [21, 19, 17, 15], 104);
        const pillH = st.size ? st.size + 10 : 0;
        const top = i.icon || b.bw ? 34 + Math.min(nt(b, 20), Math.max(0, 138 - 34 - (pillH ? 6 + pillH : 0) - 28)) : 14;
        const ns = fitName(b, o, 22, 124, 750, 138 - top - (pillH ? 6 + pillH : 0));
        let sub = st.sub;
        const lv = b.lv !== null;
        const h = () => nameH(ns) + (pillH ? (ns ? 6 : 0) + pillH : 0) + (sub ? 16 + ((st.subH ?? 18) - 18) : 0);
        if (h() > 138 - top)
            sub = "";
        let y = top + Math.max(0, (138 - top - h()) / 2);
        s += linesSvg(ns, 72, y + (ns ? ns.size * 0.74 : 0), "middle", P.text);
        y += nameH(ns) + (ns ? 6 : 0);
        if (pillH) {
            const tw = statW(st);
            const pw = Math.min(128, tw + 26);
            const fill = b.lit ? b.base : P.panel2;
            s += rect(72 - pw / 2, y, pw, pillH, pillH / 2, fill, `${!b.lit && b.off ? 'fill-opacity="1"' : ""} ${edge(f, b, b.base, P.muted)} stroke-width="1.8"`);
            if (lv && f.online)
                s += rect(72 - pw / 2 + 6, y + pillH - 4, Math.max(3, (pw - 12) * b.lv), 2.5, 1.2, b.lit ? P.bg : greyOr(b, P.dim), b.lit ? 'fill-opacity="0.55"' : "");
            s += statSvg(st, f, 72, y + pillH / 2 + st.size * 0.36, b.lit ? P.bg : f.stateColour ?? b.off ?? P.text, b.lit ? P.panel2 : P.dim, "middle");
            y += pillH;
        }
        if (sub)
            s += subSvg(sub, 72, y + 14 + ((st.subH ?? 18) - 18), 124, P.dim, "middle", 12.5, undefined, st.subParts);
        s += badges$2(f, i, DARK, 11, true);
        return doc(s, defs);
    }
    /** LED: the name big at the top left, a lit lamp and the status word at the foot. */
    function led(f, o) {
        const b = nf(f, o), i = b.i;
        const defs = grad("lp", P.panel2, 1, P.bg, 1);
        let s = rect(0, 0, 144, 144, 0, "url(#lp)") + frame(DARK, f.online ? greyOr(b, P.line) : P.crit, 1, 1.5, 18);
        const lamp = b.lit ? b.base : !f.online ? P.crit : b.off ?? P.muted;
        if (b.alone)
            return doc(s + IC(f.icon, 40, 36, 64, iconInk(f, b, b.base), 2) + `<circle cx="72" cy="118" r="6" fill="${lamp}"/>` + badges$2(f, i, DARK, 12, true), defs);
        const st = statOf(f, i, [24, 22, 20, 18, 16], 92 - (i.icon ? 26 + ig$2(20) : 0), 40);
        const hasSt = st.size > 0;
        const statTop = hasSt ? (st.sub ? 92 : 104) : 136;
        // (1.3) down as far as the badges grew, while the name still fits over the status as it is
        const nameTop0 = b.bw ? 36 : 14;
        const ns0 = fitName(b, o, 23, 120, 750, statTop - 6 - nameTop0);
        const nameTop = nameTop0 + (b.bw ? Math.min(eg("badges", 25), Math.max(0, statTop - 6 - nameTop0 - nameH(ns0))) : 0);
        const ns = nameTop === nameTop0 ? ns0 : fitName(b, o, 23, 120, 750, statTop - 6 - nameTop);
        const nh = nameH(ns);
        // the name sits at the top; it may take the room's line when it is one line
        s += linesSvg(ns, 14, nameTop + (ns ? ns.size * 0.74 : 0), "start", P.text);
        if (b.room && ns && ns.lines.length === 1 && nameTop + nh + 16 + roomD() < statTop)
            s += roomSvg(b.room, 14, nameTop + nh + 12 + roomD(), 116, P.dim);
        if (hasSt) {
            const y = Math.max(statTop, nameTop + nh + 6) + st.size * 0.74;
            const cy = y - st.size * 0.36;
            if (b.lit)
                s += `<circle cx="22" cy="${n(cy)}" r="11" fill="${lamp}" fill-opacity="0.22"/>`;
            s += `<circle cx="22" cy="${n(cy)}" r="6.5" fill="${b.lit || !f.online || b.off ? lamp : P.bg}" stroke="${lamp}" stroke-width="2"/>`;
            if (b.lit)
                s += `<circle cx="20" cy="${n(cy - 2)}" r="2" fill="${X.white}" fill-opacity="0.6"/>`;
            s += statSvg(st, f, 38, y, ink(f, b, P.text), P.dim, "start");
            if (st.sub && y + (st.subH ?? 18) <= 140)
                s += subSvg(st.sub, 14, y + (st.subH ?? 18), 120, b.lit ? b.base : P.dim, "start", 12.5, undefined, st.subParts);
        }
        if (i.icon)
            s += IC(f.icon, 110, hasSt ? (st.sub ? 92 : 106) : 112, 20, iconInk(f, b, b.base), 2.2);
        if (b.lv !== null) {
            const lv = b.lv;
            // (1.3) the upright level bar: as wide as its size, from the key's edge
            s += element("bar", (k) => {
                const w = k === 1 ? 3 : 3 * k, x = k === 1 ? 136 : 139 - w;
                return { svg: rect(x, 40, w, 90, w / 2, P.line) + rect(x, 40 + 90 * (1 - lv), w, Math.max(w, 90 * lv), w / 2, b.lit ? b.base : greyOr(b, P.muted)), box: { x, y: 40, w, h: 90 } };
            });
        }
        s += badges$2(f, i, DARK, 12, true);
        return doc(s, defs);
    }
    /** Two rows: the name above a hairline, the status below it - the line lit in the accent when on. */
    function tworows(f, o) {
        const b = nf(f, o), i = b.i;
        let s = rect(0, 0, 144, 144, 0, P.bg);
        const ic = iconInk(f, b, b.base);
        if (b.alone)
            return doc(s + IC(f.icon, 40, 40, 64, ic, 2) + badges$2(f, i, DARK, 12, true));
        const st = statOf(f, i, [28, 25, 22, 19, 16], 124, 52);
        const ns = fitName(b, o, 22, 124, 750, (st.size ? 84 : 120) - 8 - (b.bw ? 32 : 8));
        const mid = ns && st.size ? Math.max(64, Math.min(84, (b.bw ? 30 : 10) + nameH(ns) + 14)) : ns ? 120 : 30;
        // the name centred above the line
        const top = b.bw ? 32 : 8;
        s += linesSvg(ns, 72, top + Math.max(0, (mid - 8 - top - nameH(ns)) / 2) + (ns ? ns.size * 0.74 : 0), "middle", P.text);
        // the hairline, broken by the icon in its middle
        const lc = f.online ? (b.lit ? b.c : greyOr(b, P.line)) : P.crit;
        const lw = b.lit ? 2.5 : 1.5;
        if (i.icon) {
            // (1.3) the gap round the icon as wide as the icon is
            const gp = ig$2(18) / 2;
            s += `<path d="M 12 ${mid} H ${n(58 - gp)} M ${n(86 + gp)} ${mid} H 132" stroke="${lc}" stroke-width="${lw}" stroke-linecap="round"${f.online ? "" : ' stroke-dasharray="5 4"'}/>`;
            s += IC(f.icon, 63, mid - 9, 18, ic, 2.2, { ax: 72, ay: mid });
        }
        else
            s += `<path d="M 12 ${mid} H 132" stroke="${lc}" stroke-width="${lw}" stroke-linecap="round"${f.online ? "" : ' stroke-dasharray="5 4"'}/>`;
        if (b.lv !== null) {
            const lv = b.lv, sw = lw + 1.5;
            s += barEl(12, mid - sw / 2, 120, sw, (_y, h) => `<path d="M 12 ${mid} H ${n(12 + 120 * lv)}" stroke="${b.lit ? b.base : greyOr(b, P.muted)}" stroke-width="${n(h)}" stroke-linecap="round"/>`);
        }
        const sb = statBlock(f, st, 72, "middle", mid + 10, 138, 124, ink(f, b, b.base), P.dim, P.dim);
        s += sb.svg;
        s += badges$2(f, i, DARK, 8, true);
        return doc(s);
    }
    /** Plate: an engraved metal nameplate with four screws, the status in a window set into it. */
    function plate(f, o) {
        const b = nf(f, o), i = b.i;
        const defs = grad("pl", P.line, 1, P.panel, 1, 1, 1) + grad("pw", X.night, 1, P.bg, 1);
        let s = rect(0, 0, 144, 144, 0, X.night);
        s += rect(5, 5, 134, 134, 14, "url(#pl)", `${edge(f, b, b.c, P.muted)} stroke-width="${b.lit ? 2.5 : 1.5}"`);
        s += rect(9, 9, 126, 126, 11, "none", `stroke="${X.white}" stroke-opacity="0.07" stroke-width="1"`);
        for (const [x, y] of [[16, 16], [128, 16], [16, 128], [128, 128]]) {
            s += `<circle cx="${x}" cy="${y}" r="3.6" fill="${P.panel2}" stroke="${X.night}" stroke-width="1"/><path d="M ${x - 2} ${y + 2} L ${x + 2} ${y - 2}" stroke="${X.night}" stroke-width="1.2"/>`;
        }
        const ic = iconInk(f, b, b.base, P.dim);
        if (b.alone)
            return doc(s + IC(f.icon, 40, 40, 64, ic, 2) + badges$2(f, i, DARK, 12, true), defs);
        const st = statOf(f, i, [24, 22, 20, 18, 16], i.icon ? 88 : 104, 44);
        const win = st.size ? st.size * 0.74 + (st.sub ? st.subH ?? 18 : 0) + 16 : 0;
        const winTop = 132 - win;
        const top = b.bw ? 34 : 22;
        const ns = fitName(b, o, 22, 116, 800, winTop - 6 - top);
        const ny = top + Math.max(0, (winTop - 6 - top - nameH(ns)) / 2) + (ns ? ns.size * 0.74 : 0);
        // engraved: a dark cut under light letters
        s += linesSvg(ns, 72, ny + 1.2, "middle", X.night, 800);
        s += linesSvg(ns, 72, ny, "middle", b.lit ? P.text : X.silver, 800);
        if (i.icon && b.bw === 0 && ny - (ns?.size ?? 0) * 0.74 > 40)
            s += IC(f.icon, 62, 14, 20, ic, 2.2);
        if (win) {
            s += rect(16, winTop, 112, win, 8, "url(#pw)", `${edge(f, b, b.base)} stroke-width="1.5"`);
            if (b.lit)
                s += rect(17, winTop + 1, 110, win - 2, 7, b.base, 'fill-opacity="0.14"');
            else if (b.off)
                s += rect(17, winTop + 1, 110, win - 2, 7, b.off, 'fill-opacity="0.12"');
            const inWin = i.icon && !(b.bw === 0 && ny - (ns?.size ?? 0) * 0.74 > 40);
            s += statBlock(f, st, inWin ? 80 : 72, "middle", winTop + 8, winTop + win - 8, inWin ? 88 : 104, ink(f, b, b.base), P.dim, P.dim).svg;
            if (inWin)
                s += IC(f.icon, 22, winTop + win / 2 - 8, 16, ic, 2.2);
            if (b.lv !== null)
                s += footBar(b, 24, winTop + win - 5, 96, 2.5, P.panel2);
        }
        s += badges$2(f, i, DARK, 10, true);
        return doc(s, defs);
    }
    /** Ticker: the name over a strip along the foot that carries the status - lit in the accent when on. */
    function ticker(f, o) {
        const b = nf(f, o), i = b.i;
        let s = rect(0, 0, 144, 144, 0, P.bg);
        const iw = i.icon ? 30 + ig$2(22) : 0;
        const st = b.alone ? null : statOf(f, i, [26, 24, 22, 20, 18], 122 - iw);
        const strip = st && st.size ? 46 : 14;
        const sy = 144 - strip;
        s += rect(0, sy, 144, strip, 0, b.lit ? b.base : P.panel2);
        if (b.off)
            s += rect(0, sy, 144, strip, 0, b.off, 'fill-opacity="0.3"');
        // the strip's top edge: lit as far as the level
        if (!f.online)
            s += `<path d="M 0 ${sy + 1.5} H 144" stroke="${P.crit}" stroke-width="3" stroke-dasharray="6 4"/>`;
        else if (b.lv !== null)
            s += barEl(0, sy, 144, 4, (y, h) => rect(0, y, 144, h, 0, b.lit ? P.bg : P.line, b.lit ? 'fill-opacity="0.3"' : "") + rect(0, y, Math.max(h, 144 * b.lv), h, 0, b.lit ? X.white : greyOr(b, P.muted), b.lit ? 'fill-opacity="0.7"' : ""), "bar", "top");
        else
            s += rect(0, sy, 144, 3, 0, b.lit ? b.c : greyOr(b, P.muted));
        const ic = b.lit ? P.bg : !f.online ? P.crit : b.off ?? P.dim;
        if (b.alone)
            return doc(s + IC(f.icon, 40, 28, 64, iconInk(f, b, b.base), 2) + badges$2(f, i, DARK, 12, true));
        if (i.icon)
            s += IC(f.icon, 110, sy + strip / 2 - 11, 22, ic, 2.2);
        const top = b.bw ? 34 + eg("badges", 25) : 10;
        const sub = st.sub;
        const ns = fitName(b, o, 22, 124, 750, sy - 4 - top - (sub ? st.subH ?? 18 : 0));
        const room = b.room && ns && ns.lines.length === 1 ? b.room : "";
        const sh = st.subH ?? 18;
        const extra = (sub ? sh : 0) + (room ? 16 + roomD() : 0);
        const nb = sy - 4;
        let y = top + Math.max(0, (nb - top - nameH(ns) - extra) / 2);
        s += linesSvg(ns, 12, y + (ns ? ns.size * 0.74 : 0), "start", P.text);
        y += nameH(ns);
        if (room && y + 16 + roomD() <= nb - (sub ? sh : 0)) {
            s += roomSvg(room, 12, y + 12 + roomD(), 120, P.dim);
            y += 16 + roomD();
        }
        if (sub && y + 16 + (sh - 18) <= nb)
            s += subSvg(sub, 12, y + 15 + (sh - 18), 120, b.lit ? b.base : P.dim, "start", 12.5, undefined, st.subParts);
        if (st.size)
            s += statSvg(st, f, 12, sy + strip / 2 + 1.5 + st.size * 0.36, b.lit ? P.bg : f.stateColour ?? b.off ?? P.text, b.lit ? P.panel2 : P.dim, "start");
        s += badges$2(f, i, DARK, 10, true);
        return doc(s);
    }
    /** Card: the name across the top of a card, an icon tile and the status side by side under it. */
    function card(f, o) {
        const b = nf(f, o), i = b.i;
        let s = rect(0, 0, 144, 144, 0, X.night) + rect(4, 4, 136, 136, 16, P.panel, `${edge(f, b, b.c)} stroke-width="${b.lit ? 2 : 1.2}"`);
        const ic = iconInk(f, b, b.lit ? P.bg : b.base);
        if (b.alone)
            return doc(s + IC(f.icon, 40, 40, 64, iconInk(f, b, b.base), 2) + badges$2(f, i, DARK, 10, true));
        const x = i.icon ? 52 + ig$2(34) : 14, w = 132 - x;
        const st = statOf(f, i, [26, 23, 20, 18, 16], w, 44);
        const rowH = Math.max(i.icon ? 34 : 0, st.size ? st.size * 0.74 + (st.sub ? st.subH ?? 18 : 0) : 0);
        const rowTop = 132 - rowH;
        if (i.icon) {
            const ty = rowTop + rowH / 2 - 17;
            let tl = rect(12, ty, 34, 34, 10, b.lit ? b.base : P.panel2, !b.lit && b.off ? `stroke="${b.off}" stroke-width="1.5"` : "");
            if (b.lv !== null)
                tl += rect(12, ty + 34 * (1 - b.lv), 34, 34 * b.lv, 10, b.lit ? X.white : greyOr(b, P.muted), `fill-opacity="${b.lit ? 0.25 : 0.35}"`);
            s += IC(f.icon, 18, ty + 6, 22, ic, 2.2, { under: tl, box: { x: 12, y: ty, w: 34, h: 34 }, ax: 12, ay: ty + 34 });
        }
        if (st.size)
            s += statBlock(f, st, x, "start", rowTop, 132, Math.min(126 - x + 6, w + 6), ink(f, b, b.base), P.dim, P.dim).svg;
        const top = b.bw ? 32 + eg("badges", 25) : 14;
        const ns = fitName(b, o, 22, 118, 800, rowTop - 8 - top - (i.icon ? ig$2(34) : 0));
        const room = b.room && ns && ns.lines.length === 1 ? b.room : "";
        const H = nameH(ns) + (room ? 16 + roomD() : 0);
        const y = top + Math.max(0, (rowTop - 8 - top - H) / 2);
        s += linesSvg(ns, 14, y + (ns ? ns.size * 0.74 : 0), "start", P.text, 800);
        if (room && y + H <= rowTop - 4)
            s += roomSvg(room, 14, y + nameH(ns) + 12 + roomD(), 116, P.dim);
        if (ns && rowH)
            s += `<path d="M 14 ${n(rowTop - 7)} H 130" stroke="${P.line}" stroke-width="1"/>`;
        s += badges$2(f, i, DARK, 9, true);
        return doc(s);
    }
    /** Halves: the name on the dark top half, the status on the bottom half - filled with the accent when on. */
    function halves(f, o) {
        const b = nf(f, o), i = b.i;
        let s = rect(0, 0, 144, 144, 0, P.bg);
        const ic = iconInk(f, b, b.base);
        const st = b.alone ? null : statOf(f, i, [28, 25, 22, 19, 16], 124, 50);
        const ns = b.alone ? null : fitName(b, o, 22, 126, 750, (!st?.size ? 120 : 82) - 4 - (b.bw ? 30 : 6));
        const mid = !ns ? 50 : !st?.size ? 120 : Math.max(66, Math.min(82, Math.round((b.bw ? 30 : 8) + nameH(ns) + 10)));
        const fill = b.lit ? b.base : P.panel2;
        s += rect(0, mid, 144, 144 - mid, 0, fill);
        if (b.off)
            s += rect(0, mid, 144, 144 - mid, 0, b.off, 'fill-opacity="0.32"');
        if (!f.online)
            s += `<path d="M 0 ${mid + 1.5} H 144" stroke="${P.crit}" stroke-width="3" stroke-dasharray="6 4"/>`;
        if (b.lv !== null)
            s += barEl(0, mid, 144, 4, (y, h) => rect(0, y, 144 * b.lv, h, 0, b.lit ? P.bg : greyOr(b, P.muted), b.lit ? 'fill-opacity="0.35"' : ""), "bar", "top");
        if (b.alone)
            return doc(s + IC(f.icon, 40, 30, 64, ic, 2) + badges$2(f, i, DARK, 12, true));
        const top = b.bw ? 30 : 6;
        s += linesSvg(ns, 72, top + Math.max(0, (mid - 4 - top - nameH(ns)) / 2) + (ns ? ns.size * 0.74 : 0), "middle", P.text);
        if (i.icon)
            s += `<g opacity="${b.lit ? 0.28 : 0.4}">` + IC(f.icon, 112, 112, 30, b.lit ? P.bg : ic, 2) + `</g>`;
        if (st)
            s += statBlock(f, st, 72, "middle", mid + 8, 140, 124, b.lit ? P.bg : f.stateColour ?? b.off ?? P.text, b.lit ? P.panel2 : P.dim, b.lit ? P.bg : P.dim).svg;
        s += badges$2(f, i, DARK, 8, true);
        return doc(s);
    }
    /** Stacked: the name, the status under it in the accent, a tiny icon at the foot - all centred. */
    function stacked(f, o) {
        const b = nf(f, o), i = b.i;
        const defs = grad("sg", b.lit ? b.base : b.off ?? P.panel2, b.lit ? 0.28 : b.off ? 0.16 : 0.9, X.night, 0);
        let s = rect(0, 0, 144, 144, 0, X.night) + rect(0, 0, 144, 144, 0, "url(#sg)");
        s += rect(52, 0, 40, 4, 2, f.online ? (b.lit ? b.c : greyOr(b, P.line)) : P.crit);
        const ic = iconInk(f, b, b.base);
        if (b.alone)
            return doc(s + IC(f.icon, 40, 40, 64, ic, 2) + badges$2(f, i, DARK, 12, true), defs);
        const foot = i.icon || b.lv !== null;
        const col = column(f, o, b, { x: 72, anchor: "middle", top: b.bw ? 32 + eg("badges", 25) : 10, top0: b.bw ? 32 : 10, bottom: foot ? 118 - (i.icon ? ig$2(16) : 0) : 136, maxW: 126, size: 23, nameFill: P.text, statFill: ink(f, b, b.base), unitFill: P.dim, subFill: P.dim, gap: 7 });
        s += col.svg;
        if (i.icon)
            s += IC(f.icon, 64, 121, 16, ic, 2.2, { ax: 72, ay: 137 });
        if (b.lv !== null)
            s += footBar(b, 44, 139, 56, 3);
        s += badges$2(f, i, DARK, 8, true);
        return doc(s, defs);
    }
    /** Corner: the name full and big, the status in a badge tucked into the bottom right corner. */
    function corner(f, o) {
        const b = nf(f, o), i = b.i;
        let s = rect(0, 0, 144, 144, 0, P.bg) + frame(DARK, f.online ? greyOr(b, P.line) : P.crit, 1, 1.5, 18);
        const ic = iconInk(f, b, b.base);
        const st = b.alone ? null : statOf(f, i, [24, 22, 20, 18, 16], 112, 40);
        let bh = 0, bwid = 0;
        if (st && st.size) {
            const tw = statW(st);
            const sw = st.sub ? Math.min(118, textWidth(st.sub, partsSize(st.subParts ?? [], 12), 650)) : 0;
            bwid = Math.min(130, Math.max(54, tw, sw) + 24);
            bh = st.size * 0.74 + (st.sub ? st.subH ?? 18 : 0) + 20;
        }
        if (b.alone)
            return doc(s + IC(f.icon, 40, 40, 64, ic, 2) + badges$2(f, i, DARK, 12, true));
        if (i.icon)
            s += IC(f.icon, 13, 12, 20, ic, 2.2);
        const nb = 144 - bh - 4;
        const top = i.icon || b.bw ? 36 + Math.min(nt(b, 20), Math.max(0, nb - 36 - 28)) : 14;
        const ns = fitName(b, o, 24, 120, 800, nb - top);
        const ny = top + Math.max(0, Math.min((nb - top - nameH(ns)) / 2, 6)) + (ns ? ns.size * 0.74 : 0);
        s += linesSvg(ns, 13, ny, "start", P.text, 800);
        if (b.room && ns && ns.lines.length === 1 && ny + 20 + roomD() < nb)
            s += roomSvg(b.room, 13, ny + 19 + roomD(), 118, P.dim);
        if (bh) {
            const x0 = 144 - bwid, y0 = 144 - bh;
            s += `<path d="M ${n(x0)} 144 V ${n(y0 + 16)} Q ${n(x0)} ${n(y0)} ${n(x0 + 16)} ${n(y0)} H 144 V 144 Z" fill="${b.lit ? b.base : P.panel2}"/>`;
            if (b.off)
                s += `<path d="M ${n(x0)} 144 V ${n(y0 + 16)} Q ${n(x0)} ${n(y0)} ${n(x0 + 16)} ${n(y0)} H 144 V 144 Z" fill="${b.off}" fill-opacity="0.35" stroke="${b.off}" stroke-width="1.5"/>`;
            if (!f.online)
                s += `<path d="M ${n(x0)} 144 V ${n(y0 + 16)} Q ${n(x0)} ${n(y0)} ${n(x0 + 16)} ${n(y0)} H 144" fill="none" stroke="${P.crit}" stroke-width="2" stroke-dasharray="5 4"/>`;
            const y = y0 + 12 + st.size * 0.74;
            s += statSvg(st, f, 132, y, b.lit ? P.bg : f.stateColour ?? b.off ?? P.text, b.lit ? P.panel2 : P.dim, "end");
            if (st.sub)
                s += subSvg(st.sub, 132, y + 17 + ((st.subH ?? 18) - 18), bwid - 22, b.lit ? P.bg : P.dim, "end", 12, undefined, st.subParts);
            if (b.lv !== null)
                s += barEl(x0 + 10, 139, bwid - 20, 2.5, (y, h) => rect(x0 + 10, y, (bwid - 20) * b.lv, h, h * 0.48, b.lit ? P.bg : greyOr(b, P.muted), b.lit ? 'fill-opacity="0.5"' : ""));
        }
        s += badges$2(f, i, DARK, 11, true);
        return doc(s);
    }
    /** Lined: the name with an accent line under it - as wide as the name when on, the level when dimmed, a stub when off. */
    function lined(f, o) {
        const b = nf(f, o), i = b.i;
        let s = rect(0, 0, 144, 144, 0, X.night);
        const ic = iconInk(f, b, b.base);
        if (b.alone)
            return doc(s + IC(f.icon, 40, 40, 64, ic, 2) + barEl(44, 116, 56, 5, (y, h) => rect(44, y, 56, h, h / 2, b.lit ? b.base : !f.online ? P.crit : b.off ?? P.line)) + badges$2(f, i, DARK, 12, true));
        if (i.icon)
            s += IC(f.icon, 14, 12, 20, ic, 2.2);
        const col = column(f, o, { ...b, room: "" }, { x: 14, anchor: "start", top: i.icon || b.bw ? 36 + nt(b, 20) : 14, top0: i.icon || b.bw ? 36 : 14, bottom: 136, maxW: 118, size: 23, weight: 800, nameFill: P.text, statFill: ink(f, b, P.text), unitFill: P.dim, subFill: P.dim, gap: 16, statSizes: [26, 23, 20, 18, 16] });
        if (col.ns) {
            const nw = Math.min(118, Math.max(...col.ns.lines.map((l) => textWidth(l, col.ns.size, 800))));
            const y = col.nameEnd + 3;
            // (1.3) the level, else the name's width when on - but not under a number with no range, where it would read as full
            const w = b.lit ? (b.lv !== null ? Math.max(14, nw * b.lv) : onFill(f, true) ? nw : 22) : 22;
            // (1.3) the underline is the level bar: as thick as its size, down from under the name
            s += barEl(14, y, Math.max(nw, w), 5, (y, h) => (b.lit && b.lv !== null ? rect(14, y, nw, h, h / 2, P.line) : "")
                + (f.online ? rect(14, y, w, h, h / 2, b.lit ? b.c : greyOr(b, P.muted)) : `<path d="M 14 ${n(y + h / 2)} H ${n(14 + nw)}" stroke="${P.crit}" stroke-width="${n(h * 0.6)}" stroke-dasharray="5 4"/>`), "bar", "top");
        }
        s += col.svg;
        s += badges$2(f, i, DARK, 11, true);
        return doc(s);
    }
    /** Terminal: a little console window - the name, then "> status" in the accent with a block cursor when on. */
    function terminal(f, o) {
        const b = nf(f, o), i = b.i;
        const green = b.lit ? b.base : !f.online ? P.crit : b.off ?? P.dim;
        let s = rect(0, 0, 144, 144, 0, X.night) + rect(3, 3, 138, 138, 12, P.bg, `${edge(f, b, b.c)} stroke-width="1.5"`);
        s += `<path d="M 3 22 H 141" stroke="${P.line}" stroke-width="1"/>`;
        // the level: a progress line under the title bar
        if (b.lv !== null)
            s += barEl(4, 21, 136, 2.5, (y, h) => rect(4, y, Math.max(2, 136 * b.lv), h, 0, green), "bar", "top");
        for (const [x, c] of [[15, P.crit], [27, P.warn], [39, P.ok]])
            s += `<circle cx="${x}" cy="12.5" r="3.5" fill="${c}" fill-opacity="${b.lit ? 0.9 : 0.4}"/>`;
        if (b.alone)
            return doc(s + IC(f.icon, 42, 44, 60, iconInk(f, b, b.base), 2) + badges$2(f, i, DARK, 3.5, true));
        if (i.icon)
            s += IC(f.icon, 118, 5, 15, iconInk(f, b, b.base), 2.2);
        // a monospace letter is wider than our measure of most letters: measure against less
        const k = 0.86;
        const ns = nameOf(b, o, 21, 120 * k, 700);
        const st = statOf(f, i, [22, 20, 18, 16], (120 - 16) * k, 50);
        const sub = st.sub;
        const H = nameH(ns) + (st.size ? 10 + st.size * 0.74 : 0) + (sub ? st.subH ?? 18 : 0);
        let y = 30 + Math.max(0, (138 - 30 - H) / 2);
        s += linesSvg(ns, 12, y + (ns ? ns.size * 0.74 : 0), "start", P.text, 700, MONO$1, 1.12);
        y += nameH(ns, 1.12);
        if (st.size) {
            y += 10 + st.size * 0.74;
            s += text(12, y, ">", { size: st.size, weight: 800, fill: green, family: MONO$1, role: st.role ?? "value" });
            s += statSvg(st, f, 12 + st.size * 0.75, y, green, P.dim, "start", P.crit, MONO$1);
            const cx = 12 + st.size * 0.75 + statW(st) / k + 4;
            if (b.lit && cx < 128)
                s += rect(cx, y - st.size * 0.72, st.size * 0.5, st.size * 0.82, 1, green, 'fill-opacity="0.75"');
        }
        if (sub && y + (st.subH ?? 18) <= 140)
            s += subSvg(sub, 12, y + 17 + ((st.subH ?? 18) - 18), 120 * k, P.dim, "start", 12, MONO$1, st.subParts);
        s += badges$2(f, i, DARK, 3.5, true);
        return doc(s);
    }
    /** Marquee: the name in lights - a ring of bulbs, lit in the accent when on - the status under it. */
    function marquee(f, o) {
        const b = nf(f, o), i = b.i;
        let s = rect(0, 0, 144, 144, 0, X.night) + rect(4, 4, 136, 136, 14, P.panel2) + rect(16, 16, 112, 112, 8, P.bg, `${edge(f, b, b.c)} stroke-width="1.2"`);
        // (1.3) as many bulbs as the level, all when on with no level - none under a number with no range
        const on = b.lit ? b.lv ?? onFill(f, true) : 0;
        const pts = [];
        for (let k = 0; k < 9; k++)
            pts.push([10 + k * 15.5, 10]);
        for (let k = 1; k < 9; k++)
            pts.push([134, 10 + k * 15.5]);
        for (let k = 7; k >= 0; k--)
            pts.push([10 + k * 15.5, 134]);
        for (let k = 8; k >= 1; k--)
            pts.push([10, 10 + k * 15.5]);
        pts.forEach(([x, y], k) => {
            const lit = b.lit && k < Math.round(pts.length * on);
            if (lit)
                s += `<circle cx="${n(x)}" cy="${n(y)}" r="4.6" fill="${b.base}" fill-opacity="0.3"/>`;
            s += `<circle cx="${n(x)}" cy="${n(y)}" r="2.6" fill="${lit ? b.base : !f.online ? P.crit : b.off ?? P.line}"${!f.online ? ' fill-opacity="0.6"' : ""}/>`;
        });
        const ic = iconInk(f, b, b.base);
        if (b.alone)
            return doc(s + IC(f.icon, 42, 42, 60, ic, 2) + badges$2(f, i, DARK, 12, true));
        const foot = i.icon;
        const col = column(f, o, b, { x: 72, anchor: "middle", top: b.bw ? 34 + eg("badges", 25) : 20, top0: b.bw ? 34 : 20, bottom: foot ? 108 - ig$2(16) : 124, maxW: 104, size: 21, nameFill: b.lit ? X.white : P.text, statFill: ink(f, b, b.base), unitFill: P.dim, subFill: P.dim, gap: 7, statSizes: [24, 22, 20, 18, 16] });
        s += col.svg;
        if (foot)
            s += IC(f.icon, 64, 108, 16, ic, 2.2, { ax: 72, ay: 124 });
        s += badges$2(f, i, DARK, 13, true);
        return doc(s);
    }
    /** Widget: a phone-widget card - an icon chip and the status at the top, the name big at the foot. */
    function widget(f, o) {
        const b = nf(f, o), i = b.i;
        const defs = b.lit ? grad("wg", b.base, 0.34, b.base, 0.1, 1, 1) : grad("wg", P.panel2, 1, P.panel, 1, 1, 1);
        let s = rect(0, 0, 144, 144, 0, X.night) + rect(4, 4, 136, 136, 22, P.bg) + rect(4, 4, 136, 136, 22, "url(#wg)", `${edge(f, b, b.c)} stroke-width="1.2"`);
        if (b.off)
            s += rect(4, 4, 136, 136, 22, b.off, 'fill-opacity="0.1"');
        const ic = iconInk(f, b, b.lit ? P.bg : b.base);
        if (b.alone)
            return doc(s + IC(f.icon, 50, 50, 44, ic, 2.2, { under: `<circle cx="72" cy="72" r="38" fill="${b.lit ? b.base : P.panel2}"/>`, box: { x: 34, y: 34, w: 76, h: 76 } }) + badges$2(f, i, DARK, 12, true), defs);
        let y = 14;
        if (i.icon) {
            s += IC(f.icon, 19, 19, 16, ic, 2.2, { under: `<circle cx="27" cy="27" r="14" fill="${b.lit ? b.base : P.panel2}"${!b.lit && b.off ? ` stroke="${b.off}" stroke-width="1.5"` : ""}/>`, box: { x: 13, y: 13, w: 28, h: 28 } });
            y = 44 + Math.max(ig$2(28), b.bw ? eg("badges", 25) : 0);
        }
        else if (b.bw)
            y = 36 + eg("badges", 25);
        const st = statOf(f, i, [20, 18, 17, 16, 15], 116, 40);
        const ns = fitName(b, o, 23, 120, 800, 134 - 8 - y - st.size * 0.74);
        // the name at the foot, the status over it
        const nameTop = 134 - nameH(ns);
        const sd = (st.subH ?? 18) - 18;
        const sub = st.sub && nameTop - 6 - (y + st.size * 0.74) >= 17 + sd ? st.sub : "";
        if (st.size) {
            const sy = Math.min(nameTop - 8 - (sub ? 17 + sd : 0), Math.max(y + st.size * 0.74, nameTop - 8 - (sub ? 17 + sd : 0)));
            s += statSvg(st, f, 16, sy, b.lit ? (f.stateColour ?? X.white) : f.stateColour ?? b.off ?? P.dim, b.lit ? P.text : P.muted, "start");
            if (sub)
                s += subSvg(sub, 16, sy + 16 + sd, 112, b.lit ? P.text : P.dim, "start", 12, undefined, st.subParts);
        }
        s += linesSvg(ns, 16, nameTop + (ns ? ns.size * 0.74 : 0), "start", b.lit ? X.white : P.text, 800);
        if (b.lv !== null)
            s += footBar(b, 16, 136, 112, 3);
        s += badges$2(f, i, DARK, 12, true);
        return doc(s, defs);
    }
    /** Sign: a road sign - in the accent with a dark inner border when on, grey when off - the name on it, the status under a rule. */
    function sign(f, o) {
        const b = nf(f, o), i = b.i;
        const fill = b.lit ? b.base : P.panel2;
        const fg = b.lit ? P.bg : P.text;
        let s = rect(0, 0, 144, 144, 0, X.night) + rect(3, 3, 138, 138, 16, fill);
        if (b.off)
            s += rect(3, 3, 138, 138, 16, b.off, 'fill-opacity="0.3"');
        s += rect(8, 8, 128, 128, 11, "none", f.online ? `stroke="${b.lit ? P.bg : b.off ?? P.dim}" stroke-width="2.5"` : `stroke="${P.crit}" stroke-width="2.5" stroke-dasharray="6 4"`);
        const ic = b.lit ? P.bg : !f.online ? P.crit : b.off ?? P.dim;
        if (b.alone)
            return doc(s + IC(f.icon, 42, 42, 60, ic, 2.2) + badges$2(f, i, DARK, 12, true));
        const st = statOf(f, i, [24, 22, 20, 18, 16], 112, 44);
        const lower = st.size ? st.size * 0.74 + (st.sub ? st.subH ?? 18 : 0) + 16 : 0;
        const rule = 130 - lower;
        if (i.icon)
            s += IC(f.icon, 62, 14, 20, ic, 2.2);
        // (1.3) down as far as the icon or the badges grew, while two small lines of the name still fit over the rule
        const top = i.icon || b.bw ? 36 + Math.min(nt(b, 20), Math.max(0, rule - 4 - 36 - 28)) : 16;
        const ns = fitName(b, o, 22, 112, 800, rule - 4 - top);
        s += linesSvg(ns, 72, top + Math.max(0, (rule - 4 - top - nameH(ns)) / 2) + (ns ? ns.size * 0.74 : 0), "middle", fg, 800);
        if (lower) {
            s += `<path d="M 16 ${n(rule)} H 128" stroke="${fg}" stroke-opacity="0.45" stroke-width="1.5"/>`;
            if (b.lv !== null)
                s += barEl(16, rule - 1.5, 112, 3, (_y, h) => `<path d="M 16 ${n(rule)} H ${n(16 + 112 * b.lv)}" stroke="${fg}" stroke-width="${n(h)}" stroke-linecap="round"/>`);
            s += statBlock(f, st, 72, "middle", rule + 8, 130, 112, b.lit ? P.bg : f.stateColour ?? b.off ?? P.text, b.lit ? P.panel2 : P.dim, b.lit ? P.panel2 : P.dim).svg;
        }
        s += badges$2(f, i, DARK, 12, true);
        return doc(s);
    }
    /** Note: a ruled index card with a red margin - the name in ink, the status marked with a highlighter when on. */
    function note(f, o) {
        const b = nf(f, o), i = b.i, ink2 = PAPER;
        let s = rect(0, 0, 144, 144, 0, X.paper2) + rect(3, 3, 138, 138, 6, X.paper, f.online ? `stroke="${b.lit ? b.c : greyOr(b, X.paperLine)}" stroke-width="${b.lit || b.off ? 2.5 : 1}"` : `stroke="${X.inkCrit}" stroke-width="2" stroke-dasharray="6 4"`);
        for (let y = 36; y < 140; y += 22)
            s += `<path d="M 4 ${y} H 140" stroke="${X.paperLine}" stroke-width="1"/>`;
        s += `<path d="M 16 4 V 140" stroke="${P.crit}" stroke-opacity="0.55" stroke-width="1.2"/>`;
        const ic = b.lit ? b.c : !f.online ? X.inkCrit : b.off ?? X.inkMuted;
        if (b.alone)
            return doc(s + IC(f.icon, 42, 40, 60, ic, 2) + badges$2(f, i, ink2, 12, true));
        const col = column(f, o, b, { x: 24, anchor: "start", top: b.bw ? 34 + eg("badges", 25) : 12, top0: b.bw ? 34 : 12, bottom: 136 - (i.icon && b.bw && ek("badges") > 1 ? 22 + ig$2(16) : 0), maxW: 112, size: 22, weight: 750, nameFill: X.ink, statFill: f.stateColour && b.lit ? f.stateColour : b.lit ? X.ink : b.off ?? X.inkDim, unitFill: X.inkDim, subFill: X.inkDim, crit: X.inkCrit, statSizes: [24, 22, 20, 18, 16], gap: 10 });
        // the highlighter behind the status
        if (col.st.size && f.online) {
            const tw = statW(col.st);
            const hl = b.lit ? b.base : b.off;
            if (hl)
                s += rect(20, col.statY - col.st.size * 0.62, Math.min(118, tw + 10), col.st.size * 0.72, 3, hl, `fill-opacity="${b.lit ? 0.42 : 0.3}"`);
            if (b.lv !== null)
                s += barEl(20, col.statY + 4, Math.min(118, tw + 10), 2.5, (y, h) => rect(20, y, Math.min(118, tw + 10) * b.lv, h, h * 0.48, b.lit ? b.base : greyOr(b, X.inkMuted)), "bar", "top");
        }
        s += col.svg;
        if (i.icon)
            s += IC(f.icon, 118, 114, 16, ic, 2);
        s += badges$2(f, i, ink2, 10, true);
        return doc(s);
    }
    /** Pass: a lanyard pass - a slot at the top, a coloured band with the status, the name big under it. */
    function pass(f, o) {
        const b = nf(f, o), i = b.i;
        let s = rect(0, 0, 144, 144, 0, X.night) + rect(8, 4, 128, 136, 12, P.panel, `${edge(f, b, b.c)} stroke-width="1.2"`);
        s += rect(58, 10, 28, 6, 3, X.night);
        const ic = iconInk(f, b, b.lit ? P.bg : b.base);
        const st = b.alone ? null : statOf(f, i, [22, 20, 18, 16], i.icon ? 84 - ig$2(18) : 108);
        const bandH = st && st.size ? 36 : 14;
        s += rect(9, 22, 126, bandH, 0, b.lit ? b.base : P.panel2);
        if (b.off)
            s += rect(9, 22, 126, bandH, 0, b.off, 'fill-opacity="0.35"');
        if (b.lv !== null)
            s += barEl(9, 22 + bandH - 3, 126, 3, (y, h) => rect(9, y, 126 * b.lv, h, 0, b.lit ? P.bg : greyOr(b, P.muted), b.lit ? 'fill-opacity="0.35"' : ""), "bar", "foot");
        if (b.alone)
            return doc(s + IC(f.icon, 44, 66, 56, iconInk(f, b, b.base), 2) + badges$2(f, i, DARK, 2, true));
        if (i.icon)
            s += IC(f.icon, 17, 22 + bandH / 2 - 9, 18, ic, 2.2);
        if (st && st.size)
            s += statSvg(st, f, i.icon ? 42 + ig$2(18) : 72, 22 + bandH / 2 + st.size * 0.36, b.lit ? P.bg : f.stateColour ?? b.off ?? P.text, b.lit ? P.panel2 : P.dim, i.icon ? "start" : "middle");
        const top = 22 + bandH + 6;
        const ns = fitName(b, o, 22, 116, 800, 134 - top - (st?.sub ? st.subH ?? 18 : 0));
        const sub = st?.sub ?? "";
        const roomOk = b.room && ns && ns.lines.length === 1;
        const sd = (st?.subH ?? 18) - 18;
        const extra = (sub ? 17 + sd : 0) + (roomOk ? 16 + roomD() : 0);
        const avail = 134 - top;
        const H = nameH(ns) + extra;
        let y = top + Math.max(0, (avail - Math.min(H, avail)) / 2);
        s += linesSvg(ns, 72, y + (ns ? ns.size * 0.74 : 0), "middle", P.text, 800);
        y += nameH(ns);
        if (roomOk && y + 16 + roomD() <= 134) {
            s += roomSvg(b.room, 72, y + 12 + roomD(), 112, P.dim, 12.5, "middle");
            y += 16 + roomD();
        }
        if (sub && y + 15 + sd <= 138)
            s += subSvg(sub, 72, y + 14 + sd, 112, b.lit ? b.base : P.dim, "middle", 12, undefined, st?.subParts);
        s += badges$2(f, i, DARK, 2, true);
        return doc(s);
    }
    /** Glow: the name itself glows in the accent when on, the status under it in the accent. */
    function glow(f, o) {
        const b = nf(f, o), i = b.i;
        const defs = radial("gw", [[0, b.base, 0.22], [1, b.base, 0]], 0.5, 0.42, 0.6);
        let s = rect(0, 0, 144, 144, 0, X.night);
        if (b.lit)
            s += rect(0, 0, 144, 144, 0, "url(#gw)");
        s += f.online && b.lv !== null ? footBar(b, 30, 137.5, 84, 3) : rect(30, 138, 84, 2, 1, f.online ? (b.lit ? b.c : greyOr(b, P.line)) : P.crit);
        const ic = iconInk(f, b, b.base);
        if (b.alone)
            return doc(s + IC(f.icon, 40, 40, 64, ic, 2) + badges$2(f, i, DARK, 12, true), defs);
        if (i.icon)
            s += IC(f.icon, 64, b.bw ? 34 : 10, 16, ic, 2.2);
        const halo = b.lit ? `stroke="${b.base}" stroke-opacity="0.3" stroke-width="4" stroke-linejoin="round"` : "";
        const st = statOf(f, i, [22, 20, 18, 16, 15], 124, 40);
        const lowerH = st.size ? 8 + st.size * 0.74 + (st.sub ? st.subH ?? 18 : 0) : 0;
        // (1.3) down as far as the icon or the badges grew, while the name still fits as it is
        const top0 = i.icon ? (b.bw ? 54 : 30) : b.bw ? 34 : 12;
        const ns0 = fitName(b, o, 22, 124, 750, 132 - top0 - lowerH);
        const top = top0 + Math.min(nt(b, 16), Math.max(0, 132 - top0 - lowerH - nameH(ns0)));
        // (1.3) bigger text than the key holds: the name smaller first
        const ns = top === top0 ? ns0 : fitName(b, o, 22, 124, 750, 132 - top - lowerH);
        const H = nameH(ns) + lowerH;
        let y = top + Math.max(0, (132 - top - H) / 2);
        const ny = y + (ns ? ns.size * 0.74 : 0);
        if (halo)
            s += linesSvg(ns, 72, ny, "middle", b.base, 750, undefined, 1.1, halo);
        s += linesSvg(ns, 72, ny, "middle", b.lit ? X.white : b.off ?? P.text);
        y += nameH(ns);
        if (st.size) {
            const sy = y + 8 + st.size * 0.74;
            s += statSvg(st, f, 72, sy, ink(f, b, b.base), P.dim, "middle");
            if (st.sub && sy + (st.subH ?? 18) <= 140)
                s += subSvg(st.sub, 72, sy + 17 + ((st.subH ?? 18) - 18), 124, P.dim, "middle", 12, undefined, st.subParts);
        }
        s += badges$2(f, i, DARK, 10, true);
        return doc(s, defs);
    }
    const LOOKS = {
        minimal, bigvalue, fill: solid, neon, ring, split, glass, label, dot, light, contrast,
        huge, pill, orb, tile: tile$2, gauge, bars, wave, aurora, outline, mono,
        diagonal, hex, stripe, switch: toggle, lcd, dial, ticket, bubble, frame: brackets, shadow, line, tube, stamp, pastel, carbon, grid, tab: tab$1, rise, spot, button,
        namebar, caption: captionLook, led, tworows, plate, ticker, card, halves, stacked, corner, lined, terminal, marquee, widget, sign, note, pass, glow,
    };
    /** A key in one of the looks (not Classic, which render.ts draws as 1.0 did). */
    function renderLook(theme, f, o) {
        const draw = LOOKS[theme] ?? bigvalue;
        const i = o.info;
        // nothing at all would be a blank key: the icon at least
        const info = i.icon || i.name || i.state || i.room || i.detail || i.mode || i.graph ? i : { ...i, icon: true };
        const was = T;
        T = o.ts ?? ONE;
        try {
            // (1.3) the elements at their sizes, placed once the rest is drawn
            return withElems(o.es, () => {
                const svg = draw(f, { ...o, info });
                return f.badge ? svg.replace(/<\/svg>$/, unreadPill(f, f.badge, 8, T.badge) + "</svg>") : svg;
            });
        }
        finally {
            T = was;
        }
    }
    /** (1.3) The unread pill: the count on the accent, left of any lock or hand badge, ringed in the key's dark. */
    function unreadPill(f, count, top = 8, k = 1) {
        const t = count > 99 ? "99+" : String(Math.max(0, Math.round(count)));
        // (1.3) the count in the badge's own size, the pill round it
        const z = grow(13, k, 13 * CAPF$1.badge), d = z - 13;
        const w = Math.max(24 + d, textWidth(t, z, 800) + 14);
        // (1.3) left of the other badges at their size
        const shift = ((f.allowed ? 0 : 22) + (f.online ? 0 : 22) + (f.hold ? 22 : 0)) * ek("badges");
        const x = 136 - shift - w;
        // (1.3) one of the badges: their size, grown from its top right
        return scaled("badges", rect(x - 2, top - 2, w + 4, 26 + d, 13 + d / 2, P.bg)
            + rect(x, top, w, 22 + d, 11 + d / 2, f.online ? f.accent : P.crit)
            + text(x + w / 2, top + 15.5 + d * 0.75, t, { size: z, weight: 800, fill: P.bg, anchor: "middle", role: "badge" }), { x: x - 2, y: top - 2, w: w + 4, h: 26 + d }, { ax: 136 - shift, ay: top - 2 });
    }
    /** The short card a press can show on a thermostat: its mode, the target, what it measures and where. */
    function renderDetails(title, rows, accent) {
        let b = rect(0, 0, 144, 144, 0, P.bg) + `<rect x="3" y="3" width="138" height="138" rx="20" fill="${P.panel}" stroke="${accent}" stroke-width="2.2"/>`;
        b += text(72, 26, fit(title, 13.5, 124, 700), { size: 13.5, weight: 700, fill: P.text, anchor: "middle" });
        b += `<path d="M 16 35 H 128" stroke="${P.line}" stroke-width="1.5"/>`;
        rows.slice(0, 4).forEach(([k, v], j) => {
            const y = 56 + j * 25;
            b += text(16, y - 9, fit(k, 9.5, 112, 700).toUpperCase(), { size: 9.5, weight: 700, fill: P.muted, spacing: 0.6 });
            b += text(16, y + 6, fit(v || "—", 14, 114, 700), { size: 14, weight: 700, fill: j === 0 ? accent : P.text });
        });
        return svgDoc(144, 144, b);
    }

    /**
     * The keys, drawn as 144x144 SVG in ZIGMon's dashboard style: a dark panel, one accent colour
     * per kind of thing, a stroke icon in a tinted tile, the state big, the name and room small.
     * Only plain SVG (rect, circle, path, text, linear gradients) - what Stream Deck's renderer draws.
     * Every piece of text passes through esc(); colours and icons come from our own tables only.
     */
    const SHOW_ALL = { icon: true, name: true, room: true, state: true, detail: true, mode: true, graph: true, battery: true, scale: false, target: false };
    /** (1.3) How far a size may grow where Classic has fixed places: the role's own limit on its size. */
    const CAPF = { value: 1.4, name: 1.45, room: 1.5, detail: 1.5, mode: 1.5, unit: 1.6, badge: 1.4 };
    /** A size in its role at these factors, held to `cap` px (else the role's own limit). */
    function sized(t, role, size, cap) {
        return grow(size, t[role], cap ?? size * CAPF[role]);
    }
    /** fitSize over candidates in their role's size (smaller, never bigger than that times the size at 100 %). */
    function fitSized(t, role, text, sizes, maxW, weight, cap) {
        return fitSizeK(text, sizes, t[role], maxW, weight, (z) => cap ?? z * CAPF[role]);
    }
    /** The largest size whose capitals stay below `top`, on a baseline at y. */
    const roomAbove = (y, top) => (y - top) / 0.74;
    const KEY = 144;
    const MONO = "Cascadia Mono, Consolas, JetBrains Mono, DejaVu Sans Mono, monospace";
    /** (1.3) The word for on / off: a lock says Unlocked / Locked (its "on" is unlocked), the rest On / Off. */
    function onOffWord(kind, on) {
        return kind === "lock" ? (on ? "Unlocked" : "Locked") : on ? "On" : "Off";
    }
    /** The accent and icon of a kind of item; the item's own dashboard icon name wins when we know it. */
    function lookFor(kind, iconName, on) {
        const by = {
            light: { accent: P.warn, icon: on ? "bulbOn" : "bulb" },
            dimmer: { accent: P.warn, icon: on ? "bulbOn" : "bulb" },
            socket: { accent: P.ok, icon: "plug" },
            switch: { accent: P.ok, icon: "power" },
            thermostat: { accent: P.orange, icon: "thermostat" },
            cover: { accent: P.purple, icon: "blinds" },
            scene: { accent: P.purple, icon: "scene" },
            sequence: { accent: P.purple, icon: "sequence" },
            group: { accent: P.purple, icon: "layers" },
            rule: { accent: P.pink, icon: "rule" },
            schedule: { accent: P.pink, icon: "clock" },
            message: { accent: P.info, icon: "message" },
            system: { accent: P.crit, icon: "gear" },
            sensor: { accent: P.water, icon: "sensor" },
            reading: { accent: P.water, icon: "gauge" },
            status: { accent: P.ok, icon: "heart" },
            lock: { accent: P.purple, icon: on ? "unlock" : "lock" }, // (1.3) an ESP32 gateway's lock; on = unlocked
            tv: { accent: P.purple, icon: "tv" }, // (1.3.2) a Samsung TV
        };
        const l = by[kind] ?? { accent: P.info, icon: "sensor" };
        // keep the light's own on/off bulb; otherwise prefer the dashboard's icon for the item
        if (iconName && kind !== "light" && kind !== "dimmer" && kind !== "lock")
            return { accent: l.accent, icon: iconName };
        return l;
    }
    /** The accent a reading gets from what it measures. */
    function readingAccent(key, unit) {
        const k = (key + " " + unit).toLowerCase();
        if (/temp|°c|°f|°/.test(k))
            return { accent: P.orange, icon: "thermo" };
        if (/humid|%rh|moist|water|leak/.test(k))
            return { accent: P.water, icon: "drop" };
        if (/power|watt|\bw\b|kwh|energy|current|volt|\ba\b|\bv\b/.test(k))
            return { accent: P.warn, icon: "bolt" };
        if (/batt/.test(k))
            return { accent: P.purple, icon: "battery" };
        if (/co2|voc|pm|air|ppm/.test(k))
            return { accent: P.ok, icon: "leaf" };
        if (/lux|illum|light/.test(k))
            return { accent: P.warn, icon: "sun" };
        if (/press|hpa/.test(k))
            return { accent: P.info, icon: "gauge" };
        if (/wind/.test(k))
            return { accent: P.info, icon: "wind" };
        return { accent: P.water, icon: "gauge" };
    }
    const BG_DEFS = `<linearGradient id="bg" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="${P.panel2}"/><stop offset="1" stop-color="${P.bg}"/></linearGradient>`;
    /** The frame every key is drawn in: the panel and its fine line; `glow` tints the top with the accent.
     * (1.3) `edge`: the fine line in that colour instead (an off key's Off colour), when there is no glow. */
    function keySvg(body, glow, extraDefs = "", edge, dash) {
        const defs = BG_DEFS
            + (glow ? `<linearGradient id="glow" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="${glow}" stop-opacity="0.26"/><stop offset="0.6" stop-color="${glow}" stop-opacity="0"/></linearGradient>` : "")
            + extraDefs;
        return svgDoc(KEY, KEY, `<rect width="144" height="144" fill="url(#bg)"/>`
            + (glow ? `<rect width="144" height="144" fill="url(#glow)"/>` : "")
            + `<rect x="3" y="3" width="138" height="138" rx="20" fill="none" stroke="${glow ?? edge ?? P.line}" stroke-opacity="${glow ? 0.55 : edge ? 0.45 : 1}" stroke-width="2"${dash ? ' stroke-dasharray="10 7"' : ""}/>`
            + body, defs);
    }
    /** (1.3) How much an icon `s` px big grows at its size (0 at 100 % and smaller): what lies beside it moves as much. */
    const ig$1 = (s) => (ek("icon") > 1 ? s * (ek("icon") - 1) : 0);
    /** The icon tile at the top left: tinted with the accent when active. (1.3) The icon element: the tile and its glyph. */
    function tile$1(iconName, accent, active, x = 14, y = 14, size = 46, off) {
        // (1.3) off, in the user's Off colour: tinted like a lit tile, only fainter
        if (!active && off) {
            return scaled("icon", rect(x, y, size, size, 14, off, `fill-opacity="0.1" stroke="${off}" stroke-opacity="0.45" stroke-width="1.5"`)
                + icon$1(iconName, x + (size - 28) / 2, y + (size - 28) / 2, 28, off, 1.9), { x, y, w: size, h: size });
        }
        return scaled("icon", rect(x, y, size, size, 14, active ? accent : P.panel, `fill-opacity="${active ? 0.18 : 1}" stroke="${active ? accent : P.line}" stroke-opacity="${active ? 0.5 : 1}" stroke-width="1.5"`)
            + icon$1(iconName, x + (size - 28) / 2, y + (size - 28) / 2, 28, active ? accent : P.dim, 1.9), { x, y, w: size, h: size });
    }
    /** A small badge at the top right: battery, offline, lock, hold. */
    function badges$1(o, showBattery = true) {
        let x = 128;
        let out = "";
        const put = (name, colour) => {
            out += icon$1(name, x - 18, 15, 18, colour, 2);
            x -= 22;
        };
        if (o.allowed === false)
            put("lock", P.crit);
        if (o.online === false)
            put("wifiOff", P.crit);
        if (showBattery && o.battery !== undefined && o.battery !== null && o.battery <= 20)
            put("battery", o.battery <= 10 ? P.crit : P.warn);
        if (o.hold)
            put("hand", P.dim);
        if (o.taken)
            put("person", P.warn);
        // (1.3) the row is an element of its own size, grown from its top right
        return scaled("badges", out, { x: x + 4, y: 15, w: 124 - x, h: 18 }, { ax: 128, ay: 15 });
    }
    function nameAndRoom(name, room, show, fitMode, showName = true, t = ONE) {
        const rs = sized(t, "room", 12.5), ns = sized(t, "name", 16);
        // (1.3) a bigger room lifts the name over it; a much bigger name keeps to one line
        const lift = (rs - 12.5) * 0.76;
        const one = ns > 16 * 1.25;
        const roomText = () => text(14, 132, fit(room, rs, 118, 500), { size: rs, weight: 500, fill: P.dim, role: "room" });
        if (!showName)
            return room && show ? roomText() : "";
        if (fitMode && fitMode !== "cut") {
            const nl = nameLines(name, fitMode, ns, 118, 650, room && show || one ? 1 : 2);
            let o2 = "";
            const base = room && show ? 114 - lift : 128;
            nl.lines.forEach((l, i) => (o2 += text(14, base - (nl.lines.length - 1 - i) * nl.size * 1.12, l, { size: nl.size, weight: 650, fill: P.text, role: "name" })));
            if (room && show)
                o2 += roomText();
            return o2;
        }
        const lines = room && show || one ? [fit(name, ns, 118, 650)] : wrap2(name, ns, 118, 650);
        let out = "";
        if (room && show) {
            out += text(14, 114 - lift, lines[0], { size: ns, weight: 650, fill: P.text, role: "name" });
            out += roomText();
        }
        else if (lines.length === 2) {
            out += text(14, 113 - (ns - 16) * 1.12, lines[0], { size: ns, weight: 650, fill: P.text, role: "name" });
            out += text(14, 131, lines[1], { size: ns, weight: 650, fill: P.text, role: "name" });
        }
        else {
            out += text(14, 128, lines[0], { size: ns, weight: 650, fill: P.text, role: "name" });
        }
        return out;
    }
    /** (1.3.4) The colour a key waiting for its command is drawn in, unless the user chose one: amber. */
    const BUSY_COLOUR = P.warn;
    function controlBody(m, o = {}) {
        const i = o.info ?? SHOW_ALL;
        const T = o.ts ?? ONE;
        const l0 = lookFor(m.kind, m.icon, m.on);
        // (1.3.4) waiting for the command: lit in the Working colour, the word says what is under way
        const busy = m.busy && m.online ? m.busy : undefined;
        const look = { ...l0, accent: busy?.colour ?? (m.alarm && m.online ? P.crit : undefined) ?? o.accent ?? l0.accent };
        const active = (m.on === true && m.online) || !!busy || (!!m.alarm && m.online);
        const word = busy ? busy.word : !m.online ? "Offline" : m.word ?? (m.on === true || m.on === false ? onOffWord(m.kind, m.on) : m.valueText || "—");
        // a lock's "locked" / "unlocked" is already the word: not said twice - (1.3.6) its battery goes there
        const value = busy || !i.detail || !m.online || m.kind === "lock" ? "" : m.on !== null && m.valueText ? m.valueText : "";
        const off = !active && m.online ? o.offAccent : undefined;
        // (1.3.5) the glyph: the key's own icon when one is chosen (glyphs.ts), else its kind's
        // (1.3.6) a lock's battery: at the top right, always (its own battery badge only when low)
        const lockBat = m.kind === "lock" && !!m.detail && m.online && i.battery;
        let body = (i.icon ? tile$1(keyGlyph(look.icon, active), look.accent, active, 14, 14, 46, off) : "") + badges$1({ online: m.online, battery: lockBat ? null : m.battery, hold: m.hold, allowed: m.allowed, taken: m.taken }, i.battery);
        if (lockBat)
            body += lockBattery$1(m.detail, m.hold || !m.allowed);
        // the state: a pill with a dot, then the value if there is one
        if (i.state || value) {
            const both = !!value && i.state;
            const wrole = i.state ? "value" : "detail";
            // (1.3) bigger words sit a little lower, into the room over the name
            // (where the name over the foot begins, at its size now: two lines unless the room is under it)
            const nz = sized(T, "name", 16), withRoom = !!(m.room && m.showRoom && i.room);
            const nameTop = !i.name ? 132 - sized(T, "room", 12.5) * 0.74 : withRoom ? 114 - (sized(T, "room", 12.5) - 12.5) * 0.76 - nz * 0.74 : nz > 20 ? 128 - nz * 0.74 : 113 - (nz - 16) * 1.12 - nz * 0.74;
            const tshift = T[wrole] > 1 ? Math.max(0, Math.min(8, (T[wrole] - 1) * 16, nameTop - 4 - (both ? 84 : 90))) : 0;
            // (1.3) a bigger tile pushes the words down, as far as the name under them leaves room
            const ishift = i.icon ? Math.min(ig$1(46), Math.max(0, nameTop - 4 - (both ? 84 : 90))) : 0;
            const shift = Math.max(tshift, ishift);
            const wy = (both ? 84 : 90) + shift;
            const wordFit = fitSized(T, wrole, i.state ? word : value, [26, 22, 18], T[wrole] === 1 ? 116 : 104, 750, i.icon ? roomAbove(wy, 62 + Math.min(ig$1(46), shift)) : undefined);
            const cy = (both ? 76 : 82) + (shift ? shift - (wordFit.size - 26) * 0.3 : 0);
            body += `<circle cx="20" cy="${n(cy)}" r="5" fill="${active ? look.accent : !m.online ? P.crit : off ?? P.muted}"/>`;
            body += text(32, wy, wordFit.text, { size: wordFit.size, weight: 750, fill: active ? P.text : P.dim, role: wrole });
            const ds = sized(T, "detail", 15, 19);
            const dx = 32 + Math.min(70, wordFit.text.length * wordFit.size * 0.62) + 6;
            const dw = T.detail === 1 && shift === 0 ? 60 : Math.max(24, Math.min(60, 140 - dx));
            // (1.3.6) watts with "W small, grey" carry their unit mark: text() draws the unit small and grey (svg.ts)
            if (both)
                body += text(dx, wy, fit(value, ds, dw, 600), { size: ds, weight: 600, fill: active ? look.accent : off ?? P.muted, role: "detail" });
        }
        body += nameAndRoom(m.name, m.room, m.showRoom && i.room, o.fit, i.name, T);
        // (1.3.4) waiting: the frame dashed, so the key reads as "on its way", not as a state
        return { body, glow: active ? look.accent : undefined, edge: off, ...(busy ? { dash: true } : {}) };
    }
    /** (1.3.6) A lock's battery at the top right: its glyph and the share, red when low (20 % or less); left of a hold or lock badge. */
    function lockBattery$1(pct, badge) {
        const low = parseInt(pct, 10) <= 20;
        const c = low ? P.crit : P.dim;
        const right = badge ? 106 : 130;
        const w = textWidth(pct, 14, 700);
        return text(right, 33, pct, { size: 14, weight: 700, fill: c, anchor: "end" }) + icon$1(low ? "batteryLow" : "battery", right - w - 20, 20, 18, c, 1.8);
    }
    function renderControl(m, o = {}) {
        const b = controlBody(m, o);
        return keySvg(b.body, b.glow, "", b.edge, b.dash);
    }
    /**
     * A sparkline of the last values, filled underneath - (1.3) on an honest scale (scale.ts): the
     * quantity's range, from 0, or a sensible span for its unit; 1.0 stretched it from min to max.
     */
    function sparkline(values, x, y, w, h, colour, id, q) {
        const g = sparkAt(values, x, y, w, h, colour, id, q);
        // (1.3) the graph element: its height at its size, from the key edge it is nearer
        const up = y + h / 2 > 72;
        return { defs: g.defs, body: element("graph", (k) => {
                const hk = h * k, yk = up ? y + h - hk : y;
                return { svg: k === 1 ? g.body : sparkAt(values, x, yk, w, hk, colour, id, q).body, box: { x, y: yk, w, h: hk } };
            }) };
    }
    function sparkAt(values, x, y, w, h, colour, id, q) {
        const v = values.filter((a) => Number.isFinite(a)).slice(-40);
        if (v.length < 2) {
            return { defs: "", body: `<path d="M ${n(x)} ${n(y + h - 1)} H ${n(x + w)}" stroke="${P.line}" stroke-width="2" stroke-linecap="round" stroke-dasharray="2 5"/>` };
        }
        const { lo, hi } = seriesScale(v, q);
        const pts = v.map((a, i) => [x + (i / (v.length - 1)) * w, y + h - ((a - lo) / (hi - lo)) * (h - 4) - 2]);
        const line = pts.map((p, i) => (i ? "L " : "M ") + n(p[0]) + " " + n(p[1])).join(" ");
        const area = line + ` L ${n(x + w)} ${n(y + h)} L ${n(x)} ${n(y + h)} Z`;
        const last = pts[pts.length - 1];
        return {
            defs: `<linearGradient id="${id}" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="${colour}" stop-opacity="0.38"/><stop offset="1" stop-color="${colour}" stop-opacity="0"/></linearGradient>`,
            body: `<path d="${area}" fill="url(#${id})"/>`
                + `<path d="${line}" fill="none" stroke="${colour}" stroke-width="2.4" stroke-linecap="round" stroke-linejoin="round"/>`
                + `<circle cx="${n(last[0])}" cy="${n(last[1])}" r="3.6" fill="${colour}" stroke="${P.bg}" stroke-width="1.5"/>`,
        };
    }
    function renderReading(m, o = {}) {
        const i = o.info ?? SHOW_ALL;
        const T = o.ts ?? ONE;
        if (!i.detail)
            m = { ...m, trend: null };
        let body = i.icon ? iconEl(keyGlyph(m.icon, m.lit === true), 14, 14, 20, m.accent, 2) : "";
        const ls = sized(T, "name", 13.5, 18), ly = 29 + (ls - 13.5) * 0.6;
        // (1.3) a bigger icon moves the name over
        const nx = i.icon ? 40 + ig$1(20) : 14;
        if (i.name)
            body += text(nx, ly, fit(m.label, ls, (m.trend && m.online ? 66 : 92) + (i.icon ? 0 : 26) - (nx - (i.icon ? 40 : 14)), 600), { size: ls, weight: 600, fill: P.dim, role: "name" });
        const v = m.online ? m.value || "—" : "Offline";
        const us = sized(T, "unit", 16), uk = us / 16;
        const vf = fitSized(T, "value", v, [44, 38, 32, 26, 20], m.unit ? 118 - 26 * uk : 118, 750, roomAbove(82, i.name ? ly + 6 : 14));
        const unit = m.unit && m.online ? `<tspan dx="4" font-size="${us}" font-weight="600" fill="${P.dim}" letter-spacing="0"${roleAttr()}>${esc(fit(m.unit, us, 40 * uk, 600))}</tspan>` : "";
        if (i.state)
            body += text(14, 82, vf.text, { size: vf.size, weight: 750, fill: m.online ? m.colour : P.crit, spacing: -0.5, role: "value" }).replace(/<\/text>$/, unit + "</text>");
        if (m.trend && m.online) {
            const t = m.trend === "up" ? "trendUp" : m.trend === "down" ? "trendDown" : "trendFlat";
            body += icon$1(t, 110, 13, 20, m.trend === "flat" ? P.muted : m.colour, 2.2);
        }
        if (m.note && m.online && i.detail) {
            const ns = sized(T, "detail", 14);
            body += text(14, 116 + (ns - 14) * 0.5, fit(m.note, ns, 116, 600), { size: ns, weight: 600, fill: P.dim, role: "detail" });
            return keySvg(body);
        }
        if (!i.graph)
            return keySvg(body);
        if (i.scale) {
            const g = graph(seriesFace(m.history, null, m.scale), i, 14, 98, 116, 30, m.colour, CLASSIC_INK, "spark", T.detail);
            return keySvg(body + g.body, undefined, g.defs);
        }
        const sp = sparkline(m.history, 14, 98, 116, 30, m.colour, "spark", m.scale);
        body += sp.body;
        return keySvg(body, undefined, sp.defs);
    }
    const CLASSIC_INK = { bg: P.bg, line: P.line, dim: P.dim, muted: P.muted};
    function seriesFace(series, target, scale) {
        return {
            kind: "reading", name: "", room: null, icon: "", accent: P.info, active: false, state: "", unit: "", stateColour: null, detail: "", mode: "",
            level: null, series, target, online: true, allowed: true, hold: false, battery: null, scale: scale ?? null,
        };
    }
    function fmtTemp(v) {
        if (v === null)
            return "—";
        return (Math.round(v * 10) / 10).toFixed(1);
    }
    function renderThermostat(m, o = {}) {
        const i = o.info ?? SHOW_ALL;
        const T = o.ts ?? ONE;
        const graphed = !!o.info && i.graph && (m.history?.length ?? 0) >= 2;
        const heat = o.accent ?? P.orange;
        const cx = 72, cy = 70, r = 50;
        const span = Math.max(0.5, m.max - m.min);
        const f = (v) => (v === null ? 0 : Math.max(0, Math.min(1, (v - m.min) / span)));
        const a0 = -135, a1 = 135;
        const cool = !!m.cooling && !m.heating;
        const off = !m.heating && !cool && m.online ? o.offAccent : undefined;
        const accent = m.heating ? heat : off ?? P.info;
        // (1.3) the arc is the gauge: its stroke at the gauge's size
        let body = ringEl(cx, cy, r, 9, (r, sw) => {
            let m2 = `<path d="${arcPath(cx, cy, r, a0, a1)}" fill="none" stroke="${P.line}" stroke-width="${n(sw)}" stroke-linecap="round"/>`;
            if (m.target !== null && m.online) {
                m2 += `<path d="${arcPath(cx, cy, r, a0, a0 + (a1 - a0) * f(m.target))}" fill="none" stroke="url(#arc)" stroke-width="${n(sw)}" stroke-linecap="round"/>`;
                const ang = ((a0 + (a1 - a0) * f(m.target) - 90) * Math.PI) / 180;
                m2 += `<circle cx="${n(cx + r * Math.cos(ang))}" cy="${n(cy + r * Math.sin(ang))}" r="${n(7.5 * (sw / 9))}" fill="${P.text}" stroke="${accent}" stroke-width="3"/>`;
            }
            return m2;
        }, false, a0, a1);
        if (m.current !== null && m.online) {
            const ang = ((a0 + (a1 - a0) * f(m.current) - 90) * Math.PI) / 180;
            body += `<circle cx="${n(cx + (r - 15) * Math.cos(ang))}" cy="${n(cy + (r - 15) * Math.sin(ang))}" r="2.6" fill="${P.dim}"/>`;
        }
        if (i.icon)
            body += m.heating ? iconEl(keyGlyph("flame", true), 62, 26, 20, heat, 2) : cool ? iconEl(keyGlyph("snow", true), 62, 26, 20, P.info, 2) : iconEl(keyGlyph("thermo"), 62, 26, 20, off ?? P.muted, 2);
        const big = m.online ? fmtTemp(m.current) : "Offline";
        const bf = fitSized(T, "value", big, [34, 28, 22], 86, 750, roomAbove(80, i.icon ? 48 + ig$1(20) / 2 : 22));
        if (i.state)
            body += text(cx, 80, bf.text, { size: bf.size, weight: 750, fill: m.online ? P.text : P.crit, anchor: "middle", spacing: -0.5, role: "value" });
        const ds = sized(T, "detail", 14, 19);
        if (m.online && i.detail) {
            const d = "→ " + fmtTemp(m.target) + (m.unit ? " " + m.unit : "");
            body += text(cx, 99 + (ds - 14) * 0.6, T.detail === 1 ? d : fit(d, ds, 124, 700), { size: ds, weight: 700, fill: accent, anchor: "middle", role: "detail" });
        }
        let gdefs = "";
        if (graphed) {
            const g = graph(seriesFace(m.history, m.target, { unit: m.unit }), i, 34, 104, 76, 14, m.heating ? heat : off ?? P.water, CLASSIC_INK, "hist", T.detail);
            body += g.body;
            gdefs = g.defs;
        }
        // (1.3) the name and the mode, each in its own size
        const nz = sized(T, "name", 13), mz = sized(T, "mode", 13);
        const nm = i.name ? m.name : "", md = i.mode ? m.mode : "";
        let bottom = nm && md ? [[nm, "name"], [" · " + md, "mode"]] : nm ? [[nm, "name"]] : md ? [[md, "mode"]] : [];
        if (m.modeFirst && i.name && i.mode && m.mode) {
            const room = 124 - textWidth(" · " + m.mode, mz, 600);
            // too little left for the name: the mode alone ("By hand until 14:30")
            bottom = room < 48 ? [[m.mode, "mode"]] : [[fit(m.name, nz, room, 600), "name"], [" · " + m.mode, "mode"]];
        }
        // (1.4.2) the mode asked bigger than the line's own limit: it grows on (a third more than asked, so 200 % reads from
        // across the room) and the dial above it shrinks a little, from the top, to make the room
        const modeBig = md && bottom.some((b) => b[1] === "mode") ? thermoModeSize(T.mode) : 0;
        if (modeBig)
            body = `<g transform="translate(72 4) scale(${n(thermoShrink(modeBig))}) translate(-72 -4)">${body}</g>`;
        const capOf = modeBig ? (z) => z * Math.max(CAPF.name, modeBig / 13) : (z) => z * CAPF.name;
        if (bottom.length)
            body += mixLine(cx, 134, bottom, [13], 124, { weight: modeBig ? 700 : 600, fill: modeBig ? P.text : P.dim, anchor: "middle" }, modeBig ? { ...T, mode: modeBig / 13 } : T, capOf).svg;
        body += badges$1({ hold: m.hold, allowed: m.allowed });
        const defs = `<linearGradient id="arc" x1="0" y1="1" x2="1" y2="0"><stop offset="0" stop-color="${off ?? P.info}"/><stop offset="1" stop-color="${m.heating ? heat : off ?? P.water}"/></linearGradient>` + gdefs;
        return keySvg(body, m.heating && m.online ? heat : cool && m.online ? P.info : undefined, defs, off);
    }
    /** (1.4.2) A heated room's mode, in a colour of its own (Pick, hold to set; the key showing its mode). */
    function modeColour(mode) {
        return { plan: P.info, comfort: P.warn, eco: P.ok, night: P.purple, max: P.orange, off: P.dim, manual: P.water }[mode] ?? P.info;
    }
    const MODE_GLYPH = { plan: "calendar", comfort: "sun", eco: "leaf", night: "moon", max: "flame", off: "power", manual: "hand" };
    function renderPick(m) {
        const c = modeColour(m.value);
        let o = `<rect width="144" height="144" fill="${P.bg}"/>`;
        o += `<rect x="3" y="3" width="138" height="138" rx="20" fill="${P.panel}" stroke="${c}" stroke-width="2.5"/>`;
        o += icon$1(MODE_GLYPH[m.value] ?? "thermo", 14, 13, 18, c, 2);
        if (m.name)
            o += text(132, 27, fit(m.name, 12, 92, 600), { size: 12, weight: 600, fill: P.dim, anchor: "end" });
        const k = Math.max(0.6, Math.min(2, m.k ?? 1));
        const f = fitSize(m.word, [44, 38, 32, 27, 22, 18].map((z) => Math.round(z * Math.min(k, 1.25))), 116, 800);
        o += text(72, 84 + (f.size - 38) * 0.3, f.text, { size: f.size, weight: 800, fill: c, anchor: "middle", spacing: -0.5 });
        // where it is in the round: a dot per mode, this one long
        const n0 = Math.max(1, Math.min(9, m.count)), w = 8, gap = 6, wide = 20;
        let x = 72 - (n0 * w + (n0 - 1) * gap + (wide - w)) / 2;
        for (let i = 0; i < n0; i++) {
            const on = i === m.index;
            o += `<rect x="${n(x)}" y="104" width="${on ? wide : w}" height="6" rx="3" fill="${on ? c : P.line}"/>`;
            x += (on ? wide : w) + gap;
        }
        const held = m.held !== null && m.held > 0;
        o += text(72, 125, held ? (m.held >= 1 ? "Set ✓" : "Keep holding…") : "Hold to set", { size: 12, weight: 700, fill: held ? P.text : P.dim, anchor: "middle" });
        o += `<rect x="22" y="131" width="100" height="5" rx="2.5" fill="${P.line}"/>`;
        const frac = held ? Math.min(1, m.held) : Math.max(0, Math.min(1, m.left));
        if (frac > 0)
            o += `<rect x="22" y="131" width="${n(100 * frac)}" height="5" rx="2.5" fill="${held ? c : P.muted}"/>`;
        return svgDoc(KEY, KEY, o);
    }
    /** (1.4.2) A thermostat's mode asked past its line's limit (13 px × 1.5): its size then, a third more than asked
     * (200 % → 30 px); 0 while the limit holds it (as before). */
    function thermoModeSize(k) {
        return 13 * k > 13 * CAPF.mode ? Math.round(13 * k * 1.15 * 10) / 10 : 0;
    }
    /** (1.4.2) How much the dial above a mode of `size` px shrinks (from the key's top), so the two never touch. */
    function thermoShrink(size) {
        const top = 134 - 0.74 * size - 3;
        return Math.max(0.6, Math.min(1, (top - 4) / (124 - 4)));
    }
    function renderDimmer(m, o = {}) {
        const i = o.info ?? SHOW_ALL;
        const T = o.ts ?? ONE;
        const A = o.accent ?? P.warn;
        const active = m.on === true && m.online;
        let body = "";
        if (active && i.icon) {
            // a soft halo around the bulb, stronger the brighter it is
            const op = 0.12 + 0.3 * (m.level ?? 1);
            body += `<circle cx="37" cy="37" r="30" fill="url(#halo)" fill-opacity="${n(op * 2.4)}"/>`;
        }
        const off = !active && m.online ? o.offAccent : undefined;
        if (i.icon)
            body += tile$1(keyGlyph(active ? "bulbOn" : "bulb", active), A, active, 14, 14, 46, off);
        body += badges$1({ online: m.online, hold: m.hold, allowed: m.allowed, taken: m.taken });
        const big = !m.online ? "Offline" : m.on === false ? "Off" : m.levelText || (m.on ? "On" : "—");
        const bf = fitSized(T, "value", big, [32, 26, 20], 120, 750, roomAbove(88, i.icon ? 62 + ig$1(46) : 14));
        if (i.state)
            body += text(14, 88, bf.text, { size: bf.size, weight: 750, fill: active ? P.text : P.dim, role: "value" });
        // the level bar
        const w = 116;
        if (i.graph) {
            body += barEl(14, 97, w, 7, (y, h) => rect(14, y, w, h, h / 2, P.line)
                + (m.level !== null && m.online ? rect(14, y, Math.max(h, w * m.level), h, h / 2, active ? "url(#lvl)" : off ?? P.muted) : ""));
        }
        const nmName = i.name ? m.name : "", nmRoom = m.room && m.showRoom && i.room ? m.room : "";
        const nm = [nmName, nmRoom].filter(Boolean).join(" · ");
        if (nm) {
            // (1.3) the name and the room in one size while theirs agree; else each its own, on one line
            const role = nmName ? "name" : "room";
            const tagged = (svg) => (svg);
            if (nmName && nmRoom && T.name !== T.room) {
                body += mixLine(14, 129, [[nmName, "name"], [" · " + nmRoom, "room"]], [14.5], 118, { weight: 650, fill: P.text }, T, (z) => z * CAPF.name).svg;
            }
            else if (o.fit && o.fit !== "cut") {
                const z = sized(T, role, 14.5);
                const nl = nameLines(nm, o.fit, z, 118, 650, z > 14.5 * 1.25 ? 1 : 2);
                nl.lines.forEach((l, k) => (body += tagged(text(14, 129 - (nl.lines.length - 1 - k) * nl.size * 1.1 + (nl.lines.length > 1 ? 6 : 0), l, { size: nl.size, weight: 650, fill: P.text, role }))));
            }
            else
                body += tagged(text(14, 129, fit(nm, sized(T, role, 14.5), 118, 650), { size: sized(T, role, 14.5), weight: 650, fill: P.text, role }));
        }
        const defs = `<radialGradient id="halo"><stop offset="0" stop-color="${A}" stop-opacity="0.55"/><stop offset="1" stop-color="${A}" stop-opacity="0"/></radialGradient>`
            + `<linearGradient id="lvl" x1="0" y1="0" x2="1" y2="0"><stop offset="0" stop-color="${o.accent ?? P.orange}"/><stop offset="1" stop-color="${o.accent ?? "#F2CC60"}"/></linearGradient>`;
        return keySvg(body, active ? A : undefined, defs, off);
    }
    /** A window with its blind let down to the position; (1.3) with no position known (or offline), an empty frame - 1.0 drew it half down. */
    function blindsArt(x, y, w, h, position, accent) {
        let s = rect(x, y, w, h, 6, P.bg, `stroke="${P.line}" stroke-width="2"`);
        if (position === null)
            return s + `<path d="M ${n(x - 3)} ${n(y + 1)} H ${n(x + w + 3)}" stroke="${P.dim}" stroke-width="3" stroke-linecap="round"/>`;
        const open = Math.max(0, Math.min(1, position / 100));
        // the sky behind
        s += rect(x + 4, y + 4, w - 8, h - 8, 3, "url(#sky)");
        const cover = (h - 8) * (1 - open);
        if (cover > 0.5) {
            s += rect(x + 4, y + 4, w - 8, cover, 2, accent, `fill-opacity="0.85"`);
            for (let ly = y + 4 + 6; ly < y + 4 + cover - 2; ly += 6) {
                s += `<path d="M ${n(x + 6)} ${n(ly)} H ${n(x + w - 6)}" stroke="${P.bg}" stroke-opacity="0.45" stroke-width="1.2"/>`;
            }
        }
        s += `<path d="M ${n(x - 3)} ${n(y + 1)} H ${n(x + w + 3)}" stroke="${P.dim}" stroke-width="3" stroke-linecap="round"/>`;
        return s;
    }
    function renderBlinds(m, o = {}) {
        const i = o.info ?? SHOW_ALL;
        const T = o.ts ?? ONE;
        const accent = o.accent ?? P.purple;
        const off = m.online && !m.moving && m.position !== null && m.position <= 0.5 ? o.offAccent : undefined;
        let body = `<defs><linearGradient id="sky" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="#1F3A5F"/><stop offset="1" stop-color="#2D4F6E"/></linearGradient></defs>`;
        // (1.3) the window is the gauge: its size, from the top right; the words beside it give way
        if (i.graph)
            body += scaled("meter", blindsArt(84, 18, 44, 64, m.online ? m.position : null, off ?? accent), { x: 81, y: 17, w: 50, h: 65 }, { ax: 131, ay: 17 });
        const gw = i.graph && ek("meter") > 1 ? 50 * (ek("meter") - 1) : 0;
        if (i.icon)
            body += iconEl(keyGlyph(m.moving === "up" ? "up" : m.moving === "down" ? "down" : "blinds", !!m.moving || (m.position ?? 0) > 0.5), 14, 16, 24, m.moving ? accent : off ?? P.dim, 2);
        const big = !m.online ? "Offline" : m.position === null ? "—" : m.position >= 99.5 ? "Open" : m.position <= 0.5 ? "Closed" : Math.round(m.position) + "%";
        const bf = fitSized(T, "value", big, [30, 24, 18], i.graph ? 70 - gw : 116, 750, roomAbove(76, i.icon ? 42 + ig$1(24) : 14));
        if (i.state)
            body += text(14, 76, bf.text, { size: bf.size, weight: 750, fill: m.online ? P.text : P.crit, role: "value" });
        const ms = sized(T, "detail", 12.5, 17);
        if (m.moving && i.detail) {
            const w = m.moving === "up" ? "Opening…" : "Closing…";
            body += text(14, 96 + (ms - 12.5) * 0.5, T.detail === 1 && !gw ? w : fit(w, ms, i.graph ? 70 - gw : 116, 600), { size: ms, weight: 600, fill: accent, role: "detail" });
        }
        body += nameAndRoom(m.name, m.room, m.showRoom && i.room, o.fit, i.name, T).replace(/y="113"/, 'y="115"');
        body += badges$1({ hold: m.hold, allowed: m.allowed });
        return keySvg(body, m.moving ? accent : undefined, "", off);
    }
    function renderScene(m, o = {}) {
        const i = o.info ?? SHOW_ALL;
        const T = o.ts ?? ONE;
        const look = lookFor(m.kind, m.icon);
        const accent = m.flash === "fail" ? P.crit : m.flash === "ok" ? P.ok : o.accent ?? look.accent;
        const lit = !m.flash && m.on === true;
        let body;
        if (m.power && !m.flash)
            body = scenePower(m.power, look.icon, accent, lit, m.state ? { ...i, state: false } : i, T);
        else {
            let disc = `<circle cx="72" cy="56" r="34" fill="${accent}" fill-opacity="${m.flash ? 0.22 : lit ? 0.32 : 0.13}" stroke="${accent}" stroke-opacity="${lit ? 0.95 : 0.55}" stroke-width="${lit ? 3 : 2}"/>`;
            if (m.flash === "ok")
                disc += icon$1("check", 52, 36, 40, P.ok, 2.4);
            else if (m.flash === "fail")
                disc += icon$1("close", 52, 36, 40, P.crit, 2.4);
            else if (i.icon)
                disc += icon$1(keyGlyph(look.icon, lit), 52, 36, 40, accent, 1.9);
            // (1.3) the disc and its glyph are the icon element
            body = scaled("icon", disc, { x: 37, y: 21, w: 70, h: 70 }, { ax: 72, ay: 56 });
            if (!m.flash && i.state)
                body += `<circle cx="98" cy="82" r="11" fill="${lit ? accent : P.bg}" stroke="${accent}" stroke-width="1.8"/>` + icon$1(lit ? "check" : "play", 92.2, 76.2, 11.6, lit ? P.bg : accent, 2);
        }
        if (!i.name) {
            const rz = sized(T, "room", 13);
            if (m.room && i.room)
                body += text(72, 128, fit(m.room, rz, 124, 500), { size: rz, weight: 500, fill: P.dim, anchor: "middle", role: "room" });
            body += badges$1({ hold: m.hold, allowed: m.allowed });
            return keySvg(body, m.flash || lit ? accent : undefined);
        }
        const ns = sized(T, "name", 15.5), rs = sized(T, "room", 12, 15);
        const two = ns <= 15.5 * 1.25;
        const nl = o.fit && o.fit !== "cut" ? nameLines(m.name, o.fit, ns, 124, 650, two ? 2 : 1) : null;
        const lines = nl ? nl.lines : two ? wrap2(m.name, ns, 124, 650) : [fit(m.name, ns, 124, 650)];
        // (1.3) drawn at the size the lines were made for (at 100 % as before: the name's own size)
        const lz = T.name === 1 || !nl ? ns : nl.size;
        if (lines.length === 2) {
            body += text(72, 117 - (ns - 15.5) * 1.16, lines[0], { size: lz, weight: 650, fill: P.text, anchor: "middle", role: "name" });
            body += text(72, 135, lines[1], { size: lz, weight: 650, fill: P.text, anchor: "middle", role: "name" });
        }
        else {
            body += text(72, 121 - (m.room && i.room ? (rs - 12) * 0.76 : 0), lines[0], { size: lz, weight: 650, fill: P.text, anchor: "middle", role: "name" });
            if (m.room && i.room)
                body += text(72, 137, fit(m.room, rs, 124, 500), { size: rs, weight: 500, fill: P.dim, anchor: "middle", role: "room" });
        }
        body += badges$1({ hold: m.hold, allowed: m.allowed });
        return keySvg(body, m.flash || lit ? accent : undefined);
    }
    /**
     * (1.3.5) A Scene key's middle as the watts its devices draw: the number big (its unit beside it),
     * the icon small at the top left, the scene's state (as set: a tick, else a play) at the top right.
     */
    function scenePower(p, glyph, accent, lit, i, T) {
        let body = i.icon ? iconEl(keyGlyph(glyph, lit), 14, 14, 24, accent, 2) : "";
        if (i.state)
            body += `<circle cx="120" cy="26" r="10" fill="${lit ? accent : P.bg}" stroke="${accent}" stroke-width="1.8"/>` + icon$1(lit ? "check" : "play", 114.6, 20.6, 10.8, lit ? P.bg : accent, 2);
        const us = sized(T, "unit", 16, 22);
        const uw = p.unit ? textWidth(p.unit, us, 650) + 4 : 0;
        const vf = fitSized(T, "value", p.num, [42, 36, 30, 24], 120 - uw, 750, roomAbove(82, i.icon ? 40 + ig$1(24) : 14));
        const x0 = 72 - (textWidth(vf.text, vf.size, 750) + uw) / 2;
        body += text(x0, 82, vf.text, { size: vf.size, weight: 750, fill: p.num === "—" ? P.dim : P.text, role: "value" });
        // (1.3.6) the unit small and grey, as on every key that says watts
        if (p.unit)
            body += text(x0 + textWidth(vf.text, vf.size, 750) + 4, 82, p.unit, { size: us, weight: 650, fill: P.dim, role: "unit" });
        return body;
    }
    function renderStatus(m, o = {}) {
        const i = o.info ?? SHOW_ALL;
        const T = o.ts ?? ONE;
        const c = m.level === "ok" ? o.accent ?? P.ok : m.level === "warn" ? P.warn : m.level === "crit" ? P.crit : P.muted;
        let body = i.icon ? iconEl(keyGlyph(m.icon, m.level === "warn" || m.level === "crit"), 14, 14, 26, c, 2) : "";
        body += `<circle cx="122" cy="24" r="6" fill="${c}"/>`;
        if (m.level === "crit")
            body += `<circle cx="122" cy="24" r="10.5" fill="none" stroke="${c}" stroke-opacity="0.45" stroke-width="2"/>`;
        const vf = fitSized(T, "value", m.value, [44, 36, 28, 22], 118, 750, roomAbove(90, i.icon ? 44 + ig$1(26) : 14));
        if (i.state)
            body += text(14, 90, vf.text, { size: vf.size, weight: 750, fill: m.level === "unknown" ? P.dim : P.text, spacing: -0.5, role: "value" });
        const ds = sized(T, "detail", 12.5, 16), ns = sized(T, "name", 14, 18);
        if (i.detail)
            body += text(14, 113 + (ds - 12.5) * 0.3 - (ns - 14) * 0.5, fit(m.detail, ds, 118, 500), { size: ds, weight: 500, fill: c, role: "detail" });
        if (i.name)
            body += text(14, 132, o.fit && o.fit !== "cut" ? nameLines(m.label, "fit", ns, 118, 650, 1).lines[0] : fit(m.label, ns, 118, 650), { size: ns, weight: 650, fill: P.dim, role: "name" });
        return keySvg(body, m.level === "crit" || m.level === "warn" ? c : undefined);
    }
    function renderNotice(m) {
        const c = m.tone === "info" ? P.info : m.tone === "warn" ? P.warn : m.tone === "crit" ? P.crit : m.tone === "ok" ? P.ok : P.dim;
        let body = `<circle cx="72" cy="44" r="24" fill="${c}" fill-opacity="0.13" stroke="${c}" stroke-opacity="0.45" stroke-width="1.6"/>`;
        body += icon$1(m.icon, 58, 30, 28, c, 2);
        body += text(72, 92, fit(m.title, 17, 126, 700), { size: 17, weight: 700, fill: P.text, anchor: "middle" });
        m.lines.slice(0, 2).forEach((l, i) => {
            body += text(72, 112 + i * 17, fit(l, 13, 128, 500), { size: 13, weight: 500, fill: P.dim, anchor: "middle" });
        });
        return keySvg(body);
    }
    /** Pairing: the code, big, on every ZIGMon key - the same code ZIGMon shows to approve. */
    function renderPair(code) {
        const [a, b] = code.includes("-") ? code.split("-") : [code.slice(0, 3), code.slice(3)];
        let body = text(72, 30, "PAIR WITH ZIGMON", { size: 11.5, weight: 700, fill: P.info, anchor: "middle", spacing: 1.2 });
        body += rect(16, 40, 112, 88, 16, P.bg, `stroke="${P.info}" stroke-opacity="0.5" stroke-width="1.6"`);
        body += text(72, 79, a ?? "", { size: 34, weight: 800, fill: P.text, anchor: "middle", family: MONO, spacing: 3 });
        body += text(72, 116, b ?? "", { size: 34, weight: 800, fill: P.text, anchor: "middle", family: MONO, spacing: 3 });
        return keySvg(body, P.info);
    }
    // ------------------------------------------------------------------ hold to confirm
    /** The press-and-hold ring over a key: the key dims, the ring fills from the top. */
    function renderHold(base, progress, accent) {
        const p = Math.max(0, Math.min(1, progress));
        const inner = base.replace(/^<svg[^>]*>/, "").replace(/<\/svg>$/, "");
        let o = `<g>${inner}</g><rect width="144" height="144" fill="${P.bg}" fill-opacity="0.96"/>`;
        o += `<circle cx="72" cy="66" r="40" fill="none" stroke="${P.line}" stroke-width="9"/>`;
        if (p > 0)
            o += p >= 1
                ? `<circle cx="72" cy="66" r="40" fill="none" stroke="${accent}" stroke-width="9"/>`
                : `<path d="${arcPath(72, 66, 40, 0, 360 * p)}" fill="none" stroke="${accent}" stroke-width="9" stroke-linecap="round"/>`;
        o += p >= 1 ? icon$1("check", 56, 50, 32, accent, 2.6) : icon$1("hand", 58, 52, 28, P.text, 1.9);
        o += text(72, 130, p >= 1 ? "Confirmed" : "Keep holding…", { size: 14, weight: 700, fill: p >= 1 ? accent : P.text, anchor: "middle" });
        return svgDoc(KEY, KEY, o);
    }
    /** A short word over the key after a refused press ("Hold to confirm", "Not allowed"...). */
    function renderToast(base, title, line, tone, iconName) {
        const c = tone === "warn" ? P.warn : tone === "crit" ? P.crit : P.ok;
        const inner = base.replace(/^<svg[^>]*>/, "").replace(/<\/svg>$/, "");
        let o = `<g>${inner}</g><rect width="144" height="144" fill="${P.bg}" fill-opacity="0.95"/>`;
        o += `<rect x="3" y="3" width="138" height="138" rx="20" fill="none" stroke="${c}" stroke-width="2.5"/>`;
        o += icon$1(iconName ?? (tone === "ok" ? "check" : tone === "warn" ? "hand" : "alert"), 56, 22, 32, c, 2.2);
        const lines = wrap2(title, 16, 124, 700);
        lines.forEach((l, i) => (o += text(72, 82 + i * 19, l, { size: 16, weight: 700, fill: P.text, anchor: "middle" })));
        if (line)
            o += text(72, 82 + lines.length * 19 + 6, fit(line, 12, 128, 500), { size: 12, weight: 500, fill: P.dim, anchor: "middle" });
        return svgDoc(KEY, KEY, o);
    }

    /**
     * What each dial shows on the Stream Deck + touch strip: setFeedback payloads for the layouts
     * in layouts.ts. Text values are plain strings (Stream Deck draws them); pictures are SVG
     * pixmaps drawn here at their rect's size. Server text is cleaned and escaped like on the keys.
     */
    /** (1.3) What each text of the strip's layouts is, for its size. */
    const STRIP_ROLES = { name: "name", top: "name", value: "value", sub: "detail", target: "detail", mode: "mode", span: "mode" };
    /** (1.3) An element's factor on the strip, held to what its place there holds (`most`). */
    const sk = (role, most) => Math.min(ek(role), most);
    function iconPix(name, colour, size, tint) {
        // (1.3) the glyph at the icon's size, as far as its square holds it
        const pad = ek("icon") === 1 ? Math.round(size * 0.18) : (size - (size - 2 * Math.round(size * 0.18)) * sk("icon", 1 / 0.64)) / 2;
        const body = (tint ? rect(0, 0, size, size, size * 0.3, tint, `fill-opacity="0.18" stroke="${tint}" stroke-opacity="0.5" stroke-width="1.2"`) : "")
            + icon$1(name, pad, pad, size - 2 * pad, colour, 1.9);
        return dataUri(svgDoc(size, size, body));
    }
    /** A slider: track, fill, knob - for brightness and positions. (1.3) `off`: the user's Off colour for an unlit one. */
    function sliderArt(w, h, f, colour, active, label = "", off) {
        const y = h / 2;
        const grey = !active && off ? off : P.muted;
        // (1.3) the track as thick as the level bar's size
        const t = ek("bar") === 1 ? 8 : 8 * sk("bar", (h - 2) / 8), r = t / 2;
        let s = rect(0, y - r, w, t, r, P.line);
        if (f !== null) {
            const x = Math.max(t, w * f);
            s += rect(0, y - r, x, t, r, active ? "url(#fill)" : grey);
            s += `<circle cx="${n(Math.min(w - 9, Math.max(9, x)))}" cy="${n(y)}" r="9" fill="${P.text}" stroke="${active ? colour : grey}" stroke-width="3"/>`;
        }
        if (label)
            s += text(w, y - 9, label, { size: 10, weight: 600, fill: P.dim, anchor: "end" });
        const defs = `<linearGradient id="fill" x1="0" y1="0" x2="1" y2="0"><stop offset="0" stop-color="${colour}" stop-opacity="0.55"/><stop offset="1" stop-color="${colour}"/></linearGradient>`;
        return dataUri(svgDoc(w, h, s, defs));
    }
    /** On/off as a pill: a dot and the word, tinted. (1.3) `off`: an unlit pill tinted with the user's Off colour. */
    function pillArt(w, h, word, colour, active, off) {
        const o = !active && off ? off : undefined;
        const s = (o ? rect(0, 2, w, h - 4, (h - 4) / 2, o, `fill-opacity="0.12" stroke="${o}" stroke-opacity="0.6" stroke-width="1.5"`)
            : rect(0, 2, w, h - 4, (h - 4) / 2, active ? colour : P.panel2, `fill-opacity="${active ? 0.2 : 1}" stroke="${active ? colour : P.line}" stroke-width="1.5"`))
            + `<circle cx="${n(h / 2 + 4)}" cy="${n(h / 2)}" r="5" fill="${active ? colour : o ?? P.muted}"/>`
            + text(h / 2 + 16, h / 2 + 5, word, { size: 14, weight: 700, fill: active ? P.text : P.dim });
        return dataUri(svgDoc(w, h, s));
    }
    /** The hold-to-confirm progress across the bottom of a strip. */
    function holdArt(w, h, p, colour) {
        const s = rect(0, h / 2 - 5, w, 10, 5, P.line)
            + rect(0, h / 2 - 5, Math.max(10, w * Math.max(0, Math.min(1, p))), 10, 5, colour)
            + text(w / 2, h / 2 - 9, p >= 1 ? "Confirmed" : "Keep holding…", { size: 10, weight: 700, fill: P.text, anchor: "middle" });
        return dataUri(svgDoc(w, h, s));
    }
    function controlFeedback(m0, mainFraction, mainText, hint = "", accent, offAccent) {
        // (1.3.6) the strip's words are plain text, drawn by Stream Deck: the watts' small unit said as "4.3 W"
        const m = { ...m0, valueText: plainUnit(m0.valueText) };
        const l0 = lookFor(m.kind, m.icon, m.on);
        const look = { ...l0, accent: accent ?? l0.accent };
        const active = m.on === true && m.online;
        const off = !active && m.online ? offAccent : undefined;
        const word = !m.allowed ? "Not allowed" : !m.online ? "Offline" : m.on === true ? "On" : m.on === false ? "Off" : m.valueText || "—";
        return {
            icon: iconPix(keyGlyph(look.icon, active), active ? look.accent : off ?? P.dim, 40, active ? look.accent : off),
            name: { value: m.name + (m.room && m.showRoom ? " · " + m.room : "") },
            value: { value: mainText || (m.valueText && m.on !== null && m.online && m.allowed ? word + " \u00b7 " + m.valueText : word), color: !m.online || !m.allowed ? P.crit : active ? P.text : P.dim },
            art: mainFraction !== null ? sliderArt(176, 30, mainFraction, look.accent, active || m.on === null, "", off) : pillArt(176, 30, hint || word, look.accent, active, off),
        };
    }
    function readingFeedback(m, info) {
        // (1.3) the graph as tall as its size, on the same foot (at most up to the trend)
        const gh = ek("graph") === 1 ? 30 : 30 * sk("graph", 2), gy = 96 - gh;
        const sp = info?.scale ? graph(seriesFace(m.history, null, m.scale), info, 0, gy, 200, gh, m.colour, STRIP_INK, "sp") : sparkline(m.history, 0, gy, 200, gh, m.colour, "sp", m.scale);
        let art = sp.body;
        if (m.trend && m.online) {
            const t = m.trend === "up" ? "trendUp" : m.trend === "down" ? "trendDown" : "trendFlat";
            art += icon$1(t, 170, 10, 20, m.trend === "flat" ? P.muted : m.colour, 2.2);
        }
        return {
            art: dataUri(svgDoc(200, 100, art, sp.defs)),
            icon: iconPix(keyGlyph(m.icon, m.lit === true), m.accent, 22),
            name: { value: m.label },
            value: { value: m.online ? (m.value || "—") + (m.unit ? " " + m.unit : "") : "Offline", color: m.online ? m.colour : P.crit },
        };
    }
    const STRIP_INK = { bg: P.bg, line: P.line, dim: P.dim, muted: P.muted};
    function thermoFeedback(m, accent, info, offAccent) {
        const cx = 158, cy = 54, r = 32;
        const span = Math.max(0.5, m.max - m.min);
        const f = (v) => (v === null ? 0 : Math.max(0, Math.min(1, (v - m.min) / span)));
        const a0 = -135, a1 = 135;
        const heat = accent ?? P.orange;
        const cool = !!m.cooling && !m.heating;
        const off = !m.heating && !cool && m.online ? offAccent : undefined;
        accent = m.heating ? heat : off ?? P.info;
        let s = "";
        let gdefs = "";
        if (info?.graph && (m.history?.length ?? 0) >= 2) {
            // the measured temperature behind the words, the target dashed across it
            const gh = ek("graph") === 1 ? 34 : 34 * sk("graph", 2.5), gy = 96 - gh;
            const g = graph(seriesFace(m.history, m.target, { unit: m.unit }), info, 4, gy, 116, gh, m.heating ? heat : off ?? P.water, STRIP_INK, "hist");
            s += `<g opacity="0.55">${g.body}</g>`;
            gdefs = g.defs;
        }
        // (1.3) the arc's stroke at the gauge's size
        const sw = ek("meter") === 1 ? "7" : n(7 * sk("meter", 12 / 7));
        s += `<path d="${arcPath(cx, cy, r, a0, a1)}" fill="none" stroke="${P.line}" stroke-width="${sw}" stroke-linecap="round"/>`;
        if (m.target !== null && m.online) {
            s += `<path d="${arcPath(cx, cy, r, a0, a0 + (a1 - a0) * f(m.target))}" fill="none" stroke="url(#arc)" stroke-width="${sw}" stroke-linecap="round"/>`;
            const ang = ((a0 + (a1 - a0) * f(m.target) - 90) * Math.PI) / 180;
            s += `<circle cx="${n(cx + r * Math.cos(ang))}" cy="${n(cy + r * Math.sin(ang))}" r="6" fill="${P.text}" stroke="${accent}" stroke-width="2.5"/>`;
        }
        // (1.3) the icon inside the arc at its size, as far as the arc holds it
        const ik = sk("icon", 1.5);
        if (info?.icon !== false)
            s += m.heating ? icon$1(keyGlyph("flame", true), cx - 12 * ik, cy - 13 * ik, 24 * ik, heat, 2)
                : cool ? icon$1(keyGlyph("snow", true), cx - 12 * ik, cy - 12 * ik, 24 * ik, P.info, 2) : icon$1(keyGlyph("thermo"), cx - 11 * ik, cy - 12 * ik, 22 * ik, off ?? P.muted, 2);
        const defs = `<linearGradient id="arc" x1="0" y1="1" x2="1" y2="0"><stop offset="0" stop-color="${off ?? P.info}"/><stop offset="1" stop-color="${m.heating ? heat : off ?? P.water}"/></linearGradient>` + gdefs;
        return {
            art: dataUri(svgDoc(200, 100, s, defs)),
            name: { value: m.name },
            value: { value: m.online ? fmtTemp(m.current) + (m.unit ? " " + m.unit : "") : "Offline", color: m.online ? P.text : P.crit },
            target: { value: m.online ? "→ " + fmtTemp(m.target) + (m.unit ? " " + m.unit : "") : "", color: accent },
            mode: { value: m.mode ? m.mode + (m.heating ? " · heating" : cool ? " · cooling" : "") : m.heating ? "heating" : cool ? "cooling" : "" },
        };
    }
    /** (1.3.3) A Light's dial turning its colour temperature (warm to cold) or its colour (round the wheel): the
     * scale drawn as the colours themselves - an honest scale, its ends the light's own range - and where it stands. */
    function spectrumArt(w, h, f, mode, active, knob) {
        const y = h / 2, t = 8, r = t / 2;
        const stops = mode === "ct"
            ? [["0", "#FFA750"], ["0.5", "#FFF1DC"], ["1", "#CFE0FF"]]
            : [["0", "#FF0000"], ["0.17", "#FFFF00"], ["0.33", "#00FF00"], ["0.5", "#00FFFF"], ["0.67", "#0000FF"], ["0.83", "#FF00FF"], ["1", "#FF0000"]];
        let s = rect(0, y - r, w, t, r, "url(#spec)", active ? "" : `fill-opacity="0.45"`);
        if (f !== null) {
            const x = Math.min(w - 9, Math.max(9, w * f));
            s += `<circle cx="${n(x)}" cy="${n(y)}" r="9" fill="${knob ?? P.text}" stroke="${P.text}" stroke-width="3"/>`;
        }
        const defs = `<linearGradient id="spec" x1="0" y1="0" x2="1" y2="0">${stops.map(([o, c]) => `<stop offset="${o}" stop-color="${c}"/>`).join("")}</linearGradient>`;
        return dataUri(svgDoc(w, h, s, defs));
    }
    function dimmerFeedback(m, accent = P.warn, offAccent) {
        const active = m.on === true && m.online;
        const off = !active && m.online ? offAccent : undefined;
        if (m.dialMode && m.online && m.allowed) {
            // (1.3.3) the dial on the colour temperature or the colour: its value and its colour scale
            return {
                icon: iconPix(keyGlyph(active ? "bulbOn" : "bulb", active), active ? (m.dialColour ?? accent) : off ?? P.dim, 36, active ? accent : off),
                name: { value: m.name + (m.dialMode === "ct" ? " \u00b7 white" : " \u00b7 colour") },
                value: { value: (m.assumed ? "~" : "") + (m.dialText ?? "—"), color: active ? P.text : P.dim },
                art: spectrumArt(176, 32, m.dialLevel ?? null, m.dialMode, active, m.dialColour),
            };
        }
        const big = !m.allowed ? "Not allowed" : !m.online ? "Offline" : m.on === false ? "Off" : m.levelText || (m.on ? "On" : "—");
        return {
            icon: iconPix(keyGlyph(active ? "bulbOn" : "bulb", active), active ? accent : off ?? P.dim, 36, active ? accent : off),
            name: { value: m.name },
            value: { value: big, color: !m.online || !m.allowed ? P.crit : active ? P.text : P.dim },
            art: sliderArt(176, 32, m.level, accent, active, "", off),
        };
    }
    function blindsFeedback(m, accent = P.purple, offAccent) {
        // (1.3) closed and still: the blind in the user's Off colour
        if (offAccent && m.online && !m.moving && m.position !== null && m.position <= 0.5)
            accent = offAccent;
        const body = `<defs><linearGradient id="sky" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="#1F3A5F"/><stop offset="1" stop-color="#2D4F6E"/></linearGradient></defs>`
            + blindsArt(4, 6, 44, 74, m.online ? m.position : null, accent);
        const big = !m.allowed ? "Not allowed" : !m.online ? "Offline" : m.position === null ? "—" : m.position >= 99.5 ? "Open" : m.position <= 0.5 ? "Closed" : Math.round(m.position) + "%";
        return {
            art: dataUri(svgDoc(52, 84, body)),
            name: { value: m.name },
            value: { value: big, color: !m.online || !m.allowed ? P.crit : P.text },
            sub: { value: m.moving === "up" ? "Opening…" : m.moving === "down" ? "Closing…" : m.position !== null && m.online ? "turn \u00b7 push: stop" : "" },
        };
    }
    /** A dial with nothing to show yet: the notice in words, the art cleared. */
    function noticeFeedback(layout, title, line, tone) {
        const c = tone === "info" ? P.info : tone === "warn" ? P.warn : tone === "crit" ? P.crit : P.dim;
        const fb = { name: { value: line }, value: { value: title, color: c } };
        const blank = dataUri(svgDoc(4, 4, ""));
        if (layout === "control" || layout === "dimmer") {
            fb.icon = iconPix(tone === "crit" ? "alert" : tone === "warn" ? "lock" : "zigmon", c, layout === "dimmer" ? 36 : 40);
            fb.art = blank;
        }
        else if (layout === "reading") {
            fb.icon = iconPix("zigmon", c, 22);
            fb.art = blank;
        }
        else if (layout === "thermostat") {
            fb.art = blank;
            fb.target = { value: "" };
            fb.mode = { value: "" };
        }
        else if (layout === "blinds") {
            fb.art = blank;
            fb.sub = { value: "" };
        }
        return fb;
    }
    /** The pairing code on a dial. */
    function pairFeedback(layout, code) {
        const fb = noticeFeedback(layout, code, "Pair with ZIGMon", "info");
        fb.value.color = P.text;
        return fb;
    }

    /**
     * (1.3, ZIGMon 5.59.4) What the ten new actions have to say, worked out once from an item's state
     * and the key's settings: a Summary. The Classic drawing (extra-render.ts), every other look (a
     * Face, themes.ts), the touch strip and the property inspector's "Now" rows are all made from it,
     * so they say the same thing in the same words. Server text is only ever text here; colours come
     * from palette.ts or the user's own settings.
     */
    /** (1.3) The house's power series is in watts and stands on 0: its graph's honest scale. */
    const POWER_SCALE = { unit: "W", min: 0 };
    // ------------------------------------------------------------------ small readers
    const numOf$2 = (v) => (typeof v === "number" && Number.isFinite(v) ? v : null);
    const strOf$2 = (v) => (typeof v === "string" ? v : "");
    const listOf$1 = (v) => (Array.isArray(v) ? v : []);
    const intOf$1 = (v) => Math.max(0, Math.round(numOf$2(v) ?? 0));
    /** "14:30" on this computer's clock. */
    function hhmm(unix) {
        const d = new Date(unix * 1000);
        return String(d.getHours()).padStart(2, "0") + ":" + String(d.getMinutes()).padStart(2, "0");
    }
    /** "14:30" today, "Mon 14:30" this week, else "3 Nov". */
    function when(unix, now) {
        if (unix === null || unix <= 0)
            return "";
        const d = new Date(unix * 1000), n = new Date(now * 1000);
        if (d.toDateString() === n.toDateString())
            return hhmm(unix);
        if (now - unix < 6 * 86400 && now >= unix)
            return ["Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"][d.getDay()] + " " + hhmm(unix);
        return d.getDate() + " " + ["Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"][d.getMonth()];
    }
    /** The watts as a key says them - (1.3.6) by the one formatter every key uses (power-format.ts), in the key's
     * style: the number and the unit to draw beside it ("" when the unit is in the number, or hidden). */
    function fmtPower(w, style = POWER_STYLE_DEFAULT) {
        const p = wattsParts(w, style);
        return { num: p.value, unit: p.unit };
    }
    function fmtDeg(v) {
        return v === null ? "—" : (Math.round(v * 10) / 10).toFixed(1);
    }
    const MODE_WORD = {
        plan: "Plan", comfort: "Comfort", eco: "Eco", night: "Night", max: "Max", off: "Off", manual: "By hand", mixed: "Mixed",
    };
    /**
     * A recipient as the key and the inspector name it: "Family" for group:Family, "…456" for a number,
     * and (1.3) a contact by its name from ZIGMon's address book - "missing contact" when the book no
     * longer has it, "contact" when ZIGMon sent no book.
     */
    function recipientWord(r, book = null) {
        if (r.startsWith("group:"))
            return r.slice(6);
        if (r.startsWith("contact:")) {
            if (!book)
                return "contact";
            const id = r.slice(8);
            return book.contacts.find((c) => c.id === id)?.name ?? "missing contact";
        }
        return "…" + r.replace(/\D/g, "").slice(-3);
    }
    // ------------------------------------------------------------------ the summaries
    function summaryOf(c) {
        const s = summaryRaw(c);
        // all good is said in green - unless the user chose an Off colour, which then wins
        return !s.active && s.offAccent && s.stateColour === P.ok ? { ...s, stateColour: null } : s;
    }
    function summaryRaw(c) {
        const { it, st } = c;
        const a = st.attrs;
        const f = c.forced;
        const base = {
            kind: c.kind, name: c.label, room: it.room, icon: "sensor", accent: c.accent ?? P.info, tone: "idle", active: false,
            online: f ? true : st.online, state: "", unit: "", stateColour: null, detail: "", mode: "", level: null, series: [], hold: c.hold,
            allowed: c.allowed, battery: st.battery, taken: st.held === true, badge: null, offAccent: c.offAccent ?? null, x: {},
        };
        switch (c.kind) {
            case "power": {
                const w = f === "off" ? 0 : st.value ?? numOf$2(a.power);
                const p = fmtPower(w, c.power ?? POWER_STYLE_DEFAULT);
                const kwh = numOf$2(a.kwh_today);
                const on = f ? f === "on" : (w ?? 0) > 0;
                return {
                    ...base, room: null, icon: "bolt", accent: c.accent ?? P.warn, tone: on ? "info" : "idle", active: on && base.online, state: p.num, unit: p.unit,
                    detail: kwh !== null ? (kwh >= 100 ? Math.round(kwh) : Math.round(kwh * 10) / 10).toString() + " kWh today" : "", mode: spanWord(c.span),
                    // (1.3) no level: the watts have no top, and "a share of the highest seen" made one up
                    series: c.series, level: null,
                    x: { kwh, socketsW: numOf$2(a.sockets_w), lightsW: numOf$2(a.lights_w), socketsOn: numOf$2(a.sockets_on), lightsOn: numOf$2(a.lights_on), span: spanWord(c.span) },
                };
            }
            case "security": {
                const alerts = f ? (f === "on" ? 2 : 0) : intOf$1(a.alerts ?? st.value);
                const blocked = numOf$2(a.blocked), b24 = numOf$2(a.blocked_24h);
                const lit = alerts > 0;
                const guard = a.guarding !== false;
                const det = [blocked !== null ? blocked + " blocked" : "", b24 !== null && b24 > 0 ? b24 + " in 24 h" : ""].filter(Boolean).join(" · ");
                return {
                    ...base, room: null, icon: lit ? "shieldAlert" : "shieldOk", accent: c.accent ?? P.crit, tone: lit ? "crit" : "ok", active: lit && base.online,
                    state: lit ? String(alerts) : "Quiet", unit: lit ? (alerts === 1 ? "alert" : "alerts") : "", stateColour: lit ? null : P.ok,
                    detail: guard ? det || "nothing blocked" : "guard off", mode: lit && numOf$2(a.alerts_24h) ? intOf$1(a.alerts_24h) + " new today" : "",
                    x: { alerts, blocked, blocked24: b24, guarding: guard, latest: strOf$2(a.latest), latestAt: numOf$2(a.latest_at) },
                };
            }
            case "heatgroup": {
                const rooms = intOf$1(a.rooms), calling = f ? (f === "on" ? Math.max(1, Math.ceil(rooms / 2)) : 0) : intOf$1(a.calling);
                const mode = c.cycle ?? (strOf$2(a.mode) || strOf$2(st.value) || st.valueText || "mixed");
                const lo = numOf$2(a.min_temperature), hi = numOf$2(a.max_temperature);
                const lit = calling > 0;
                const range = lo !== null && hi !== null ? (Math.abs(hi - lo) < 0.05 ? fmtDeg(lo) + "°" : fmtDeg(lo) + "–" + fmtDeg(hi) + "°") : lo !== null ? fmtDeg(lo) + "°" : "";
                return {
                    ...base, room: null, icon: lit ? "flame" : "thermostat", accent: c.accent ?? P.orange, tone: lit ? "info" : "idle", active: lit && base.online,
                    state: rooms ? calling + "/" + rooms : "—", unit: "", detail: range, mode: MODE_WORD[mode] ?? mode, level: rooms ? calling / rooms : null,
                    x: { rooms, calling, mode, lo, hi, pending: c.cycle !== null },
                };
            }
            case "away": {
                const away = f ? f === "on" : a.away === true || (a.away === undefined && st.on === true);
                const byDates = !away && a.away_now === true;
                const lights = intOf$1(a.lights_on), sockets = intOf$1(a.sockets_on), heating = intOf$1(a.rooms_heating);
                const det = [lights + (lights === 1 ? " light on" : " lights on"), heating ? heating + " heating" : ""].filter(Boolean).join(" · ");
                return {
                    ...base, room: null, icon: away || byDates ? "suitcase" : "home", accent: c.accent ?? A.indigo, tone: away ? "info" : "ok", active: (away || byDates) && base.online,
                    state: away || byDates ? "Away" : "Home", unit: "", stateColour: away || byDates ? null : P.ok, detail: det, mode: byDates ? "by the dates" : "",
                    x: { away, byDates, lights, sockets, heating },
                };
            }
            case "openings": {
                const open = f ? (f === "on" ? 1 : 0) : intOf$1(a.open ?? st.value);
                const sensors = intOf$1(a.sensors);
                const names = f === "on" ? ["Window"] : f === "off" ? [] : listOf$1(a.names);
                const loss = f ? false : a.heating_loss === true;
                const lit = open > 0;
                return {
                    ...base, room: null, icon: lit ? "windowOpen" : "window", accent: loss ? P.crit : c.accent ?? P.warn, tone: loss ? "crit" : lit ? "warn" : "ok", active: lit && base.online,
                    state: lit ? String(open) : "Closed", unit: lit ? "open" : "", stateColour: lit ? (loss ? P.crit : null) : P.ok,
                    detail: lit ? names.slice(0, 2).join(", ") + (open > 2 ? " +" + (open - 2) : "") : sensors ? sensors + (sensors === 1 ? " sensor" : " sensors") : "",
                    mode: loss ? "heat escaping" : "", level: sensors ? open / sensors : null,
                    x: { open, sensors, names, loss },
                };
            }
            case "batteries": {
                const low = f ? (f === "on" ? 2 : 0) : intOf$1(a.below_20);
                const crit = f ? f === "on" : intOf$1(a.below_10) > 0 || strOf$2(a.level) === "crit";
                const pct = f === "off" ? 100 : f === "on" ? 5 : numOf$2(a.lowest_pct) ?? st.value;
                const who = f ? (f === "on" ? "Door sensor" : "") : strOf$2(a.lowest_name);
                const lit = low > 0;
                const tone = !lit ? "ok" : crit ? "crit" : "warn";
                return {
                    ...base, room: null, icon: lit ? "batteryLow" : "battery", accent: c.accent ?? (crit ? P.crit : P.warn), tone, active: lit && base.online,
                    state: lit ? String(low) : "All OK", unit: lit ? "low" : "", stateColour: lit ? null : P.ok,
                    // the level is the lowest battery's - drawn only when the key says whose, and how much
                    detail: who && pct !== null ? who + " " + Math.round(pct) + " %" : "", level: who && pct !== null ? Math.max(0, Math.min(1, pct / 100)) : null,
                    x: { low, crit, pct, who, below10: intOf$1(a.below_10) },
                };
            }
            case "zigbee": {
                const on = f ? 12 : intOf$1(a.online_n ?? st.value), off = f ? (f === "on" ? 1 : 0) : intOf$1(a.offline_n);
                const who = f ? (f === "on" ? "Radiator head" : "") : strOf$2(a.dropped_name);
                const at = f ? null : numOf$2(a.dropped_at);
                const lit = off > 0;
                return {
                    ...base, room: null, icon: "mesh", accent: c.accent ?? P.warn, tone: lit ? "warn" : "ok", active: lit && base.online,
                    state: lit ? String(off) : String(on), unit: lit ? "offline" : "online", stateColour: lit ? null : P.ok,
                    detail: who ? (lit ? who + " dropped" : "last: " + who) + (at ? " " + when(at, c.now) : "") : "", level: on + off ? on / (on + off) : null,
                    x: { online: on, offline: off, who, at },
                };
            }
            case "timer": {
                const offAt = numOf$2(a.off_at);
                const left = offAt !== null ? offAt - c.now : 0;
                const forcedRun = f === "on";
                const running = forcedRun || (offAt !== null && left > 0 && st.on !== false);
                const total = forcedRun ? c.minutes * 60 : Math.max(left, c.total ?? c.minutes * 60);
                const rem = forcedRun ? total * 0.62 : left;
                const swOn = f ? f === "on" : st.on === true;
                return {
                    ...base, icon: "stopwatch", accent: c.accent ?? P.water, tone: running ? "info" : "idle", active: running && base.online,
                    state: running ? countdown(rem) : String(c.minutes), unit: running ? "" : "min",
                    detail: running ? "off at " + hhmm(Math.round(c.now + rem)) : swOn ? "on now" : "off now", mode: running ? minutesWord(Math.round(total / 60)) : "",
                    level: running ? Math.max(0, Math.min(1, rem / Math.max(1, total))) : null,
                    x: { running, rem, total, minutes: c.minutes, swOn, offAt },
                };
            }
            case "room": {
                const t = f ? 21.5 : numOf$2(a.temperature) ?? st.value;
                const h = f ? 48 : numOf$2(a.humidity);
                const sOn = intOf$1(a.switches_on), sAll = intOf$1(a.switches), lOn = intOf$1(a.lights_on), lAll = intOf$1(a.lights);
                const heated = a.heated === true, mode = strOf$2(a.heat_mode), target = numOf$2(a.heat_target);
                const calling = f ? f === "on" : a.calling === true;
                const anyOn = f ? f === "on" : st.on === true;
                const det = [h !== null ? Math.round(h) + " %" : "", sAll ? sOn + "/" + sAll + " on" : ""].filter(Boolean).join(" · ");
                const hm = heated || f ? [MODE_WORD[mode] ?? (mode || (f ? "Comfort" : "")), target !== null ? "→ " + (Number.isInteger(target) ? target : fmtDeg(target)) + "°" : f ? "→ 21°" : ""].filter(Boolean).join(" ") : "";
                return {
                    ...base, room: null, icon: calling ? "flame" : "sofa", accent: c.accent ?? (calling ? P.orange : P.info), tone: calling ? "info" : "idle", active: (calling || anyOn) && base.online,
                    state: fmtDeg(t), unit: t !== null ? "°C" : "", detail: det, mode: hm,
                    x: { t, h, sOn, sAll, lOn, lAll, heated, mode, target, calling, anyOn, members: intOf$1(a.members_n) },
                };
            }
            case "sms":
                return smsSummary(c, base);
            // Security alerts, Power & cost, Gateway health: filled in by house-status.ts
            case "alerts":
            case "energy":
            case "gateways":
            case "radio":
            case "smoke":
                return base;
            case "tvpower":
            case "tvkey":
            case "tvapp":
            case "tvremote":
                return tvSummary(c, base);
        }
    }
    /** (1.3.2) A TV action: the TV's power, the key or app it sends, the app in front. */
    function tvSummary(c, base) {
        const { st } = c;
        const a = st.attrs;
        const f = c.forced;
        const t = c.tv ?? {};
        const power = f ? (f === "on" ? "on" : "off") : strOf$2(a.power) || (st.on === true ? "on" : st.on === false ? "off" : "");
        const on = power === "on";
        const app = f === "on" ? "Netflix" : on ? strOf$2(a.app) : "";
        const brand = c.it.tv?.brand ?? (strOf$2(a.brand) || "samsung");
        const pw = powerWord(power, brand);
        const x = { power, app, appId: strOf$2(a.app_id), canWake: a.can_wake !== false, certBad: a.cert_bad === true, paired: a.paired !== false, brand };
        // not usable: not paired, or another certificate - offline, said why
        const online = f ? true : st.online && !x.certBad;
        const acc = c.accent ?? P.purple;
        const tone = on ? "info" : "idle";
        switch (c.kind) {
            case "tvpower": {
                const press = t.press === "on" ? "on" : t.press === "off" ? "off" : "toggle";
                return {
                    ...base, online, icon: "power", accent: acc, tone, active: on && online, state: pw, unit: "",
                    detail: on ? app || "on" : power === "standby" ? (brand === "apple" ? "press: wake" : "in standby") : power === "off" ? (x.canWake ? "press: on" : brand === "apple" ? "not reachable" : "cannot wake it") : "",
                    mode: press === "toggle" ? "" : "press: " + press, x: { ...x, press },
                };
            }
            case "tvkey": {
                const k = tvKeyFor(t.key, c.it.tv);
                const colour = KEY_COLOUR[k.code];
                return {
                    ...base, online, icon: k.icon, accent: c.accent ?? colour ?? acc, tone, active: on && online, state: k.short, unit: "",
                    detail: on ? app || "TV on" : "TV " + pw.toLowerCase(), mode: "", x: { ...x, key: k.code, keyName: k.name, repeat: k.repeat === true },
                };
            }
            case "tvapp": {
                const name = t.appName || t.app || "App";
                const front = f ? f === "on" : on && !!t.app && x.appId === t.app;
                return {
                    ...base, online, icon: "apps", accent: acc, tone: front ? "info" : tone, active: front && online, state: name, unit: "",
                    detail: front ? "on screen" : on ? (app ? "now: " + app : "TV on") : "TV " + pw.toLowerCase(), mode: "", x: { ...x, appName: name, front },
                };
            }
            case "tvremote": {
                if (t.dial) {
                    const pk = dialPushKey(t.push, c.it.tv);
                    const push = pk === "KEY_ENTER" ? (brand === "apple" ? "Select" : "OK") : pk === "KEY_HOME" ? "Home" : pk === "KEY_PLAY" ? "Play" : pk === "KEY_PLAYPAUSE" ? "Play/Pause" : "Mute";
                    return {
                        ...base, online, icon: "remote", accent: acc, tone, active: on && online, state: on ? app || "On" : pw, unit: "",
                        detail: on ? "turn: volume" : "touch: power", mode: "", x: { ...x, push },
                    };
                }
                const place = (t.pad ?? "ok");
                const k = tvKeyFor(PAD_KEY[place] ?? "KEY_ENTER", c.it.tv);
                return {
                    ...base, online, icon: k.icon, accent: acc, tone, active: on && online, state: k.short, unit: "",
                    detail: on ? app || "TV on" : "TV " + pw.toLowerCase(), mode: "", x: { ...x, key: k.code, keyName: k.name, pad: place, ring: PAD_RING.has(place) },
                };
            }
            default:
                return base;
        }
    }
    function smsSummary(c, base) {
        const { it, st } = c;
        const a = st.attrs;
        const f = c.forced;
        const unread = f === "on" ? 2 : f === "off" ? 0 : intOf$1(a.unread);
        const today = f ? 3 : intOf$1(a.today ?? st.value);
        const from = f ? "…123" : strOf$2(a.last_person) || strOf$2(a.last_from);
        const at = f ? null : numOf$2(a.last_at);
        const fromLine = from ? from + (at ? " · " + when(at, c.now) : "") : today ? "" : "nothing yet";
        if (it.id === "status:sms") {
            const muted = f ? f === "on" : (numOf$2(a.muted_until) ?? 0) > c.now;
            const until = numOf$2(a.muted_until);
            const modemDown = !f && (a.modem_online === false || strOf$2(a.level) === "crit");
            return {
                ...base, room: null, icon: muted ? "bellOff" : "message", accent: c.accent ?? A.indigo, tone: modemDown ? "crit" : muted ? "info" : "ok", active: muted && base.online,
                state: muted ? "Muted" : String(today), unit: muted ? "" : "today", stateColour: modemDown ? P.crit : null,
                detail: muted ? (until ? "until " + hhmm(until) : "for a while") : modemDown ? "modem offline" : fromLine, mode: "",
                x: { mode: "status", muted, until, today, from, at, modemDown, text: f ? "" : strOf$2(a.last_text) },
            };
        }
        if (it.id === "sms:compose") {
            const to = c.to.map((r) => recipientWord(r, c.book ?? null));
            return {
                ...base, room: null, icon: "send", accent: c.accent ?? P.info, tone: "info", active: unread > 0 && base.online, state: "Write", unit: "",
                detail: to.length ? "to " + to.join(", ") : "to anyone", mode: unread ? unread + " unread" : "", badge: unread || null,
                x: { mode: "compose", to, unread, today },
            };
        }
        return {
            ...base, room: null, icon: unread ? "inbox" : "message", accent: c.accent ?? P.info, tone: unread ? "info" : "idle", active: unread > 0 && base.online,
            state: String(today), unit: "today", detail: fromLine, mode: unread ? unread + " unread" : "", badge: unread || null,
            x: { mode: "last", unread, today, from, at },
        };
    }
    // ------------------------------------------------------------------ for the other looks
    /** A long unit word as the 41 other looks say it beside a giant number (Classic keeps the word). */
    const SHORT_UNIT = { alerts: "", alert: "", today: "", offline: "off", online: "on" };
    /** A summary as the 41 looks other than Classic draw it. */
    function faceOfSummary(s) {
        // the looks draw a unit beside the big words at almost half their size: only a short one fits there
        const unit = SHORT_UNIT[s.unit] ?? s.unit;
        return {
            kind: s.kind, name: s.name, room: s.room, icon: s.icon, accent: s.accent, active: s.active, state: s.state, unit,
            stateColour: s.stateColour, detail: s.detail, mode: s.mode, level: s.level, series: s.series, target: null, online: s.online, scale: s.kind === "power" || s.kind === "energy" ? POWER_SCALE : null,
            allowed: s.allowed, hold: s.hold, battery: s.battery, taken: s.taken, offAccent: s.offAccent, badge: s.badge,
        };
    }
    // ------------------------------------------------------------------ the property inspector's "Now"
    /** What the inspector shows of the item now: every name, the whole latest alert, the room's members. */
    function factsOf(c, s, members = []) {
        const a = c.st.attrs;
        const rows = [];
        const add = (k, v) => {
            if (v !== null && v !== undefined && String(v) !== "")
                rows.push([k, String(v)]);
        };
        switch (c.kind) {
            case "power":
                add("Now", s.state + (s.unit ? " " + s.unit : ""));
                add("Today", s.x.kwh !== null ? s.x.kwh + " kWh" : "not counted yet");
                add("Sockets", s.x.socketsW !== null ? wattsText(s.x.socketsW) + (s.x.socketsOn !== null ? " · " + s.x.socketsOn + " on" : "") : null);
                add("Lights", s.x.lightsW !== null ? wattsText(s.x.lightsW) + (s.x.lightsOn !== null ? " · " + s.x.lightsOn + " on" : "") : null);
                break;
            case "security":
                add("Alerts standing", String(s.x.alerts) + (numOf$2(a.alerts_24h) !== null ? " (" + intOf$1(a.alerts_24h) + " in 24 h)" : ""));
                add("Latest alert", s.x.latest || "none");
                add("Raised", when(s.x.latestAt, c.now));
                add("Blocked now", s.x.blocked);
                add("Blocked in 24 h", s.x.blocked24);
                add("Guard", s.x.guarding ? "on" : "off");
                break;
            case "heatgroup":
                add("Mode", s.mode);
                add("Rooms heating", s.state);
                add("Temperatures", s.detail ? s.detail.replace(/°$/, " °C") : null);
                break;
            case "away":
                add("Now", s.state + (s.mode ? " (" + s.mode + ")" : ""));
                add("Lights on", s.x.lights);
                add("Sockets on", s.x.sockets);
                add("Rooms heating", s.x.heating);
                break;
            case "openings":
                add("Open", String(s.x.open) + (s.x.sensors ? " of " + s.x.sensors : ""));
                for (const n of s.x.names)
                    add("·", n);
                if (s.x.loss)
                    add("Heating", "an open one is in a room calling for heat");
                break;
            case "batteries":
                add("Below 20 %", s.x.low);
                add("Below 10 %", s.x.below10);
                add("Lowest", s.detail || null);
                break;
            case "zigbee":
                add("Online", s.x.online);
                add("Offline", s.x.offline);
                add("Last dropped", s.x.who ? s.x.who + (s.x.at ? " · " + when(s.x.at, c.now) : "") : null);
                break;
            case "timer":
                add("Switch", s.x.swOn ? "on" : "off");
                add("Timer", s.x.running ? countdown(s.x.rem) + " left · " + s.detail : "none running");
                add("A press", s.x.running ? "cancels it (off)" : "on for " + minutesWord(c.minutes));
                break;
            case "room": {
                add("Temperature", s.state !== "—" ? s.state + " °C" : null);
                add("Humidity", s.x.h !== null ? Math.round(s.x.h) + " %" : null);
                add("Switches on", s.x.sAll ? s.x.sOn + " of " + s.x.sAll : null);
                add("Lights on", s.x.lAll ? s.x.lOn + " of " + s.x.lAll : null);
                add("Heating", s.mode || null);
                for (const m of members.slice(0, 40))
                    add("·", m.name);
                break;
            }
            case "tvpower":
            case "tvkey":
            case "tvapp":
            case "tvremote":
                add("Power", powerWord(s.x.power) + (s.x.power === "on" && s.x.app ? " · " + s.x.app : ""));
                if (s.x.certBad)
                    add("Certificate", "not the one paired with - pair it again in ZIGMon");
                else if (!s.x.paired)
                    add("Paired", "not yet - in ZIGMon, Settings → Devices → TVs");
                if (c.kind === "tvpower")
                    add("A press", s.x.press === "toggle" ? "on or off, the other way" : "turns it " + s.x.press);
                if (c.kind === "tvkey" || (c.kind === "tvremote" && !c.tv?.dial))
                    add("Key", s.x.keyName + " (" + s.x.key + ")" + (s.x.repeat ? " · repeats while held" : ""));
                if (c.kind === "tvapp")
                    add("App", s.x.appName + (s.x.front ? " · on screen" : ""));
                if (c.kind === "tvremote" && c.tv?.dial)
                    add("Dial", "turn: volume · push: " + String(s.x.push).toLowerCase() + " · touch: power");
                if (s.x.power !== "on" && c.kind !== "tvpower")
                    add("While off", s.x.canWake ? "TV Power turns it on (Wake-on-LAN)" : "ZIGMon cannot wake it (no MAC known)");
                add("Apps", c.it.tv ? c.it.tv.apps.length + (c.it.tv.apps.some((x) => x.fav) ? " · " + c.it.tv.apps.filter((x) => x.fav).length + " favourites" : "") : null);
                break;
            case "sms":
                if (s.x.mode === "status") {
                    add("Today", s.x.today);
                    add("Latest from", s.x.from || null);
                    add("Latest", s.x.text || null);
                    add("Modem", s.x.modemDown ? "offline" : "online");
                    add("Alerts", s.x.muted ? "hushed " + s.detail : "not hushed");
                }
                else if (s.x.mode === "compose") {
                    add("To", s.x.to.length ? s.x.to.join(", ") : "anyone - chosen in the desktop app");
                    add("Unread", s.x.unread);
                }
                else {
                    add("Today", s.x.today);
                    add("Latest from", s.x.from || null);
                    add("Unread", s.x.unread);
                }
                break;
        }
        return rows.slice(0, 48);
    }

    /**
     * (1.3, ZIGMon 5.59.4) The Classic drawing of the ten new actions, in the dashboard's style of the
     * other keys (a dark panel, one accent, a stroke icon in a tinted tile, the one thing that matters
     * big), and their touch strips. Each is drawn from a Summary (extra.ts); the other 41 looks draw
     * the same Summary as a Face. Every piece of text passes through text() (escaped), every colour
     * comes from palette.ts or the user's own setting.
     */
    const SHOW = { icon: true, name: true, room: true, state: true, detail: true, mode: true, graph: true, battery: true, scale: false, target: false };
    const INK = { bg: P.bg, line: P.line, dim: P.dim, muted: P.muted};
    /** The colour of a tone: lit ones the summary's accent, all good green, idle grey (or the user's Off colour). */
    function toneColour(s) {
        if (!s.online)
            return P.crit;
        if (s.active)
            return s.accent;
        if (s.offAccent)
            return s.offAccent;
        const t = { ok: P.ok, warn: P.warn, crit: P.crit, info: s.accent, idle: P.muted };
        return t[s.tone];
    }
    /** (1.3) How much an icon `s` px big grows at its size (0 at 100 % and smaller): what lies beside it moves as much. */
    const ig = (s) => (ek("icon") > 1 ? s * (ek("icon") - 1) : 0);
    /** The icon tile: tinted with its colour when lit, in the Off colour when one is set, else a quiet panel. (1.3) The icon element, at most `max` times its size. */
    function tile(s, x = 14, y = 14, size = 46, iconName = s.icon, max) {
        const c = toneColour(s);
        const lit = s.active && s.online;
        const tinted = lit || !!s.offAccent || s.tone === "ok" || !s.online;
        const fillOp = lit ? 0.2 : tinted ? 0.08 : 1;
        const ic = Math.round(size * 0.6);
        return scaled("icon", rect(x, y, size, size, 14, tinted ? c : P.panel, `fill-opacity="${fillOp}" stroke="${tinted ? c : P.line}" stroke-opacity="${lit ? 0.6 : tinted ? 0.4 : 1}" stroke-width="1.5"`)
            + icon$1(iconName, x + (size - ic) / 2, y + (size - ic) / 2, ic, lit ? c : tinted ? c : P.dim, 1.9), { x, y, w: size, h: size }, { max });
    }
    /** The badges at the top right: lock, offline, low battery, hold, taken over. Returns how many. */
    function badges(s, i) {
        let x = 128, out = "", count = 0;
        const put = (name, colour) => {
            out += icon$1(name, x - 18, 15, 18, colour, 2);
            x -= 22;
            count++;
        };
        if (!s.allowed)
            put("lock", P.crit);
        if (!s.online)
            put("wifiOff", P.crit);
        if (i.battery && s.battery !== null && s.battery <= 20)
            put("battery", s.battery <= 10 ? P.crit : P.warn);
        if (s.hold)
            put("hand", P.dim);
        if (s.taken)
            put("person", P.warn);
        // (1.3) the row is an element of its own size, grown from its top right; `count` as wide as it is drawn
        return { svg: scaled("badges", out, { x: x + 4, y: 15, w: 124 - x, h: 18 }, { ax: 128, ay: 15 }), count: count * ek("badges") };
    }
    /** The unread count on the corner of the tile, as an app's badge. */
    function cornerBadge(s, cx, cy, T = ONE) {
        if (!s.badge)
            return "";
        const t = s.badge > 99 ? "99+" : String(s.badge);
        // (1.3) the count in the badge's own size, the pill round it
        const z = sized(T, "badge", 12), d = z - 12;
        const w = Math.max(20 + d, textWidth(t, z, 800) + 11);
        // (1.3) one of the badges: their size, about its middle
        return scaled("badges", rect(cx - w / 2 - 2, cy - 12 - d / 2, w + 4, 24 + d, 12 + d / 2, P.bg) + rect(cx - w / 2, cy - 10 - d / 2, w, 20 + d, 10 + d / 2, s.online ? s.accent : P.crit)
            + text(cx, cy + 4.3 + d * 0.36, t, { size: z, weight: 800, fill: P.bg, anchor: "middle", role: "badge" }), { x: cx - w / 2 - 2, y: cy - 12 - d / 2, w: w + 4, h: 24 + d }, { ax: cx, ay: cy });
    }
    /** The big words with their unit as a smaller tspan. */
    function big(s, x, y, sizes, maxW, fill, anchor = "start", T = ONE, cap) {
        const words = s.online ? s.state || "—" : "Offline";
        const unit = s.online && s.unit ? s.unit : "";
        const us = sized(T, "unit", 15), uk = us / 15;
        const uw = unit ? textWidth(unit, us, 600) + 5 : 0;
        const vf = fitSized(T, "value", words, sizes, maxW - uw, 750, cap);
        const u = unit ? `<tspan dx="4" font-size="${n(us)}" font-weight="600" fill="${P.dim}" letter-spacing="0"${roleAttr()}>${escTspan(unit, uk)}</tspan>` : "";
        return text(x, y, vf.text, { size: vf.size, weight: 750, fill: s.online ? fill : P.crit, anchor, spacing: -0.5, role: "value" }).replace(/<\/text>$/, u + "</text>");
    }
    function escTspan(t, k = 1) {
        return text(0, 0, fit(t, 15 * k, 50 * k, 600), { size: 1, fill: P.text }).replace(/^<text[^>]*>/, "").replace(/<\/text>$/, "");
    }
    /** A bar of `n` segments, `lit` of them coloured (rooms heating, windows open). */
    function segments(x, y, w, h, total, lit, colour, rest = P.line) {
        // (1.3) the level bar: as thick as its size
        return barEl(x, y, w, h, (y, h) => segmentsAt(x, y, w, h, total, lit, colour, rest));
    }
    function segmentsAt(x, y, w, h, total, lit, colour, rest) {
        const k = Math.max(1, Math.min(16, total));
        const gap = k > 10 ? 2 : 3;
        const sw = (w - gap * (k - 1)) / k;
        let out = "";
        const on = total > 16 ? Math.round((lit / total) * k) : lit;
        for (let j = 0; j < k; j++)
            out += rect(x + j * (sw + gap), y, sw, h, Math.min(h / 2, sw / 2), j < on ? colour : rest);
        return out;
    }
    /** A level bar: track, then the share in colour. */
    function bar(x, y, w, h, f, colour, rest = P.line) {
        // (1.3) the level bar: as thick as its size
        return barEl(x, y, w, h, (y, h) => rect(x, y, w, h, h / 2, rest) + (f !== null ? rect(x, y, Math.max(h, w * Math.max(0, Math.min(1, f))), h, h / 2, colour) : ""));
    }
    /** The name at the foot of the key: one line, shrunk or cut as the key's setting says. */
    function footName(s, o, i, y = 132) {
        if (!i.name || !s.name)
            return "";
        const l = nameLines(s.name, o.fit && o.fit !== "cut" ? "fit" : "cut", sized(o.ts ?? ONE, "name", 13.5, 18), 118, 650, 1);
        return text(14, y, l.lines[0], { size: l.size, weight: 650, fill: P.dim, role: "name" });
    }
    /**
     * The family frame most of them share: the tile at the top left with its small picture beside it,
     * the big words, a detail line, and the name at the foot.
     */
    function summaryKey(s, o, mini, detailFill, detailSvg, corner = "") {
        const i = o.info ?? SHOW;
        const T = o.ts ?? ONE;
        const c = toneColour(s);
        const b = badges(s, i);
        // (1.3) a bigger tile moves the small picture over (to half its width at most) and the words down
        const gx = Math.min(ig(46), 30);
        let body = i.icon ? tile(s, 14, 14, 46, s.icon, (52 + gx) / 46) + corner + cornerBadge(s, 58 + gx, 16, T) : "";
        body += b.svg;
        if (s.online)
            body += mini(i, c, i.icon ? { x: 72 + gx, w: 58 - gx } : { x: 14, w: 116 });
        if (i.state)
            body += big(s, 14, 93, [38, 32, 27, 22], 118, s.active && s.online ? P.text : s.stateColour ?? (s.offAccent ?? P.dim), "start", T, (93 - (i.icon ? 63 + Math.min(ig(46), gx) : 30)) / 0.74);
        const dz = sized(T, "detail", 13, 17);
        if (detailSvg)
            body += detailSvg(i, c);
        else if (i.detail && s.detail && s.online)
            body += text(14, 113 + (dz - 13) * 0.4, fit(s.detail, dz, 118, 600), { size: dz, weight: 600, fill: detailFill ?? (s.active ? c : P.dim), role: "detail" });
        body += footName(s, o, i);
        const glow = s.active && s.online ? s.accent : undefined;
        return keySvg(body, glow, "", !glow && s.online && s.offAccent ? s.offAccent : undefined);
    }
    // ------------------------------------------------------------------ the keys
    function renderExtra(s, o = {}) {
        switch (s.kind) {
            // (1.3.2) the TV actions
            case "tvremote":
                if (s.x.ring === true)
                    return padKey(s, o);
                return summaryKey(s, o, (i, c, m) => tvMini(s, o, i, c, m));
            case "tvpower":
            case "tvkey":
            case "tvapp":
                return summaryKey(s, o, (i, c, m) => tvMini(s, o, i, c, m));
            case "power":
                return powerKey(s, o);
            case "away":
                return awayKey(s, o);
            case "timer":
                return timerKey(s, o);
            case "room":
                return roomKey(s, o);
            case "sms":
                if (s.x.mode === "compose")
                    return composeKey(s, o);
                return summaryKey(s, o, (i, c, m) => {
                    if (s.x.mode === "status") {
                        // the modem: a lamp and a word
                        if (!i.graph)
                            return "";
                        const down = s.x.modemDown === true;
                        const z = sized(o.ts ?? ONE, "mode", 11.5, 14);
                        return `<circle cx="${n(m.x + 5)}" cy="51" r="4.5" fill="${down ? P.crit : P.ok}"/>` + text(m.x + 14, 55, (o.ts ?? ONE).mode === 1 && m.w >= 58 ? (down ? "modem off" : "modem") : fit(down ? "modem off" : "modem", z, m.w - 14, 650), { size: z, weight: 650, fill: down ? P.crit : P.muted, role: "mode" });
                    }
                    const mz = sized(o.ts ?? ONE, "mode", 12, 15);
                    return i.mode && s.mode ? text(m.x, 55, fit(s.mode, mz, m.w, 750), { size: mz, weight: 750, fill: s.badge ? s.accent : c, role: "mode" }) : "";
                });
            case "security":
                return summaryKey(s, o, (i, c, m) => {
                    // the alerts as a row of dots; quiet, a small "guarding"
                    const al = Number(s.x.alerts) || 0;
                    if (i.graph && al > 0) {
                        const k = Math.min(Math.floor((m.w + 3) / 11), al);
                        let out = "";
                        for (let j = 0; j < k; j++)
                            out += `<circle cx="${n(m.x + 4 + j * 11)}" cy="50" r="4" fill="${c}"/>`;
                        return out;
                    }
                    const mz = sized(o.ts ?? ONE, "mode", 11.5, 14);
                    if (i.mode && s.mode)
                        return text(m.x, 55, fit(s.mode, mz, m.w, 700), { size: mz, weight: 700, fill: c, role: "mode" });
                    if (i.graph && s.x.guarding)
                        return icon$1("shieldOk", m.x, 43, 14, s.offAccent ?? P.ok, 2) + text(m.x + 17, 55, fit("guard", mz, m.w - 17, 650), { size: mz, weight: 650, fill: P.muted, role: "mode" });
                    return "";
                }, s.active ? P.dim : undefined);
            case "heatgroup":
                return summaryKey(s, o, (i, c, m) => {
                    const rooms = Number(s.x.rooms) || 0;
                    return i.graph && rooms ? segments(m.x, 46, m.w, 8, rooms, Number(s.x.calling) || 0, s.active ? c : s.offAccent ?? P.orange, P.line) : "";
                }, undefined, (i, c) => {
                    // the common mode in its colour (Mixed in grey), the temperatures beside it
                    const md = i.mode ? s.mode : "";
                    const d = i.detail ? s.detail : "";
                    if (!s.online || (!md && !d))
                        return "";
                    const T = o.ts ?? ONE;
                    const mz = sized(T, "mode", 13.5, 17), dz = sized(T, "detail", 12, 15);
                    const mw = md ? Math.min(80, textWidth(md, mz, 750)) : 0;
                    let out = md ? text(14, 113, fit(md, mz, 80, 750), { size: mz, weight: 750, fill: s.x.mode === "mixed" ? P.dim : s.active ? c : s.offAccent ?? P.orange, role: "mode" }) : "";
                    if (d)
                        out += text(md ? 14 + mw + 8 : 14, 113, fit(d, dz, 118 - (md ? mw + 8 : 0), 600), { size: dz, weight: 600, fill: P.dim, role: "detail" });
                    return out;
                });
            case "openings": {
                // heat escaping: a red flame on the tile's corner
                const loss = s.x.loss === true && s.online && (o.info ?? SHOW).mode;
                const corner = loss ? `<circle cx="58" cy="16" r="11" fill="${P.bg}"/><circle cx="58" cy="16" r="9" fill="${P.crit}"/>` + icon$1("flame", 51.5, 9.5, 13, P.bg, 2.2) : "";
                return summaryKey(s, o, (i, c, m) => {
                    const sensors = Number(s.x.sensors) || 0;
                    return i.graph && sensors ? segments(m.x, 46, m.w, 8, sensors, Number(s.x.open) || 0, c, s.active ? P.line : s.tone === "ok" && !s.offAccent ? P.ok : P.line) : "";
                }, s.x.loss ? P.crit : s.active ? P.text : undefined, undefined, corner);
            }
            case "batteries":
                return summaryKey(s, o, (i, c, m) => (i.graph && s.level !== null ? batteryBar(m.x, 43, m.w, 15, s.level, s.active ? c : s.offAccent ?? P.ok) : ""), s.active ? P.text : undefined);
            // Security alerts, Power & cost, Gateway health: house-render.ts draws them (views.ts asks it first)
            case "alerts":
            case "energy":
            case "gateways":
            case "radio":
            case "smoke":
                return summaryKey(s, o, () => "");
            case "zigbee":
                return summaryKey(s, o, (i, c, m) => {
                    if (!i.graph)
                        return "";
                    const on = Number(s.x.online) || 0, off = Number(s.x.offline) || 0;
                    if (!on && !off)
                        return "";
                    const f = on / (on + off);
                    return barEl(m.x, 46, m.w, 8, (y, h) => rect(m.x, y, m.w, h, h / 2, s.active ? c : P.line) + rect(m.x, y, Math.max(h, m.w * f), h, h / 2, s.offAccent && !s.active ? s.offAccent : P.ok));
                }, s.active ? P.text : undefined);
        }
    }
    /** (1.3.2) Beside a TV key's tile: the TV's power as a small screen, lit while it is on, and what it says. */
    function tvMini(s, o, i, c, m) {
        const on = s.x.power === "on";
        const z = sized(o.ts ?? ONE, "mode", 11.5, 14);
        let out = "";
        if (i.graph) {
            // the TV itself, small: a screen and its foot
            const w = Math.min(28, m.w), h = Math.round(w * 0.62);
            out += rect(m.x, 37, w, h, 3, on ? c : P.panel2, `fill-opacity="${on ? 0.25 : 1}" stroke="${on ? c : P.muted}" stroke-width="1.6"`)
                + rect(m.x + w / 2 - 4, 37 + h + 2, 8, 2, 1, on ? c : P.muted);
        }
        // the power is the small TV's light (and the detail line says it): only a chosen press is said beside it
        const word = s.mode;
        if (i.mode && word) {
            const dx = i.graph ? Math.min(28, m.w) + 6 : 0;
            out += text(m.x + dx, i.graph ? 50 : 55, fit(word, z, m.w - dx, 700), { size: z, weight: 700, fill: on ? c : P.muted, role: "mode" });
        }
        return out;
    }
    /** (1.3.2) TV Remote on a key, a place of the d-pad: the pad's ring, the place lit, its arrow in it. Five keys in a cross make one pad. */
    function padKey(s, o) {
        const i = o.info ?? SHOW;
        const T = o.ts ?? ONE;
        const c = toneColour(s);
        const lit = s.active && s.online;
        const place = String(s.x.pad || "ok");
        const cx = 72, cy = 62, r = 42, ri = 17;
        const ink = s.online ? c : P.crit;
        let body = "";
        if (i.icon) {
            // the ring, its four quarters, the chosen one in its colour
            const q = { up: 0, right: 90, down: 180, left: 270 };
            const sw = 22;
            let ring = `<circle cx="${cx}" cy="${cy}" r="${r - sw / 2}" fill="none" stroke="${P.panel2}" stroke-width="${sw}"/>`;
            ring += `<circle cx="${cx}" cy="${cy}" r="${r}" fill="none" stroke="${P.line}" stroke-width="1.5"/>`;
            if (place in q) {
                const a = q[place];
                ring += `<path d="${arcPath(cx, cy, r - sw / 2, a - 42, a + 42)}" fill="none" stroke="${ink}" stroke-opacity="${lit ? 0.9 : 0.5}" stroke-width="${sw}"/>`;
            }
            ring += `<circle cx="${cx}" cy="${cy}" r="${ri}" fill="${place === "ok" ? ink : P.panel}" fill-opacity="${place === "ok" ? (lit ? 0.9 : 0.5) : 1}" stroke="${place === "ok" ? ink : P.line}" stroke-width="1.5"/>`;
            // the arrows of the other places, quietly; the chosen one bright
            const arrow = (dir, x, y) => {
                const on = dir === place;
                const name = dir === "up" ? "up" : dir === "down" ? "down" : dir === "left" ? "left" : "right";
                return icon$1(name, x - 8, y - 8, 16, on ? (lit ? P.bg : P.text) : P.muted, on ? 2.6 : 2);
            };
            ring += arrow("up", cx, cy - r + 11) + arrow("down", cx, cy + r - 11) + arrow("left", cx - r + 11, cy) + arrow("right", cx + r - 11, cy);
            ring += place === "ok" ? text(cx, cy + 4.5, "OK", { size: 12.5, weight: 800, fill: lit ? P.bg : P.text, anchor: "middle" }) : "";
            body += scaled("icon", ring, { x: cx - r, y: cy - r, w: 2 * r, h: 2 * r }, { max: 1.25 });
        }
        body += badges(s, i).svg;
        if (i.state && !s.online)
            body += text(cx, 128, "Offline", { size: sized(T, "value", 15, 20), weight: 750, fill: P.crit, anchor: "middle", role: "value" });
        else
            body += footName(s, o, i, 132);
        return keySvg(body, lit ? s.accent : undefined, "", !lit && s.online && s.offAccent ? s.offAccent : undefined);
    }
    /** A battery drawn lying down, filled to its level. */
    function batteryBar(x, y, w, h, f, colour) {
        const bw = w - 5;
        // (1.3) the level bar: as tall as its size
        return barEl(x, y, w, h, (y, h) => rect(x, y, bw, h, 3.5, "none", `stroke="${P.dim}" stroke-opacity="0.7" stroke-width="1.6"`)
            + rect(x + bw + 1, y + h * 0.3, 3, h * 0.4, 1.2, P.dim)
            + rect(x + 2.5, y + 2.5, Math.max(3, (bw - 5) * f), h - 5, 2, colour));
    }
    /** House power: the figure big, today's kWh under it, the graph over its span at the foot. */
    function powerKey(s, o) {
        const i = o.info ?? SHOW;
        const T = o.ts ?? ONE;
        const lit = s.active && s.online;
        const c = lit ? s.accent : s.offAccent && s.online ? s.offAccent : P.muted;
        const b = badges(s, i);
        let body = i.icon ? iconEl(s.icon, 13, 13, 22, s.online ? (lit ? s.accent : c) : P.crit, 2.1) : "";
        const nameW = 116 - (i.icon ? 26 + ig(22) : 0) - b.count * 22;
        if (i.name && s.name) {
            const l = nameLines(s.name, o.fit && o.fit !== "cut" ? "fit" : "cut", sized(T, "name", 13.5, 18), nameW, 600, 1);
            body += text(i.icon ? 40 + ig(22) : 14, 29 + (sized(T, "name", 13.5, 18) - 13.5) * 0.6, l.lines[0], { size: l.size, weight: 600, fill: P.dim, role: "name" });
        }
        body += b.svg;
        const gOn = i.graph && s.online;
        if (i.state)
            body += big(s, 14, gOn ? 74 : 86, gOn ? [42, 36, 30, 24] : [48, 42, 36, 28], 118, lit ? P.text : s.online ? P.dim : P.crit, "start", T, ((gOn ? 74 : 86) - 40) / 0.74);
        const det = i.detail && s.detail && s.online;
        const span = gOn && i.mode ? s.mode : "";
        if (det) {
            // "12.4 kWh today", or just "12.4 kWh" beside the span
            const w = span ? 92 : 118;
            const dz = sized(T, "detail", 13, 16);
            const d = textWidth(s.detail, dz, 650) <= w ? s.detail : s.detail.replace(/ today$/, "");
            body += text(14, gOn ? 93 : 110, fit(d, dz, w, 650), { size: dz, weight: 650, fill: lit ? s.accent : P.dim, role: "detail" });
        }
        // the graph's span at the right of the line over it
        const sz = sized(T, "mode", 11, 14);
        if (span)
            body += text(130, 93, T.mode === 1 ? span : fit(span, sz, 24, 700), { size: sz, weight: 700, fill: P.muted, anchor: "end", role: "mode" });
        let defs = "";
        if (gOn) {
            const top = det || span ? 100 : 92;
            const g = i.scale ? graph({ ...faceLite(s), kind: "reading" }, i, 14, top, 116, 128 - top, c, INK, "pw", T.detail) : sparkline(s.series, 14, top, 116, 128 - top, c, "pw", POWER_SCALE);
            body += g.body;
            defs = g.defs;
        }
        return keySvg(body, lit ? s.accent : undefined, defs, !lit && s.online && s.offAccent ? s.offAccent : undefined);
    }
    function faceLite(s) {
        return {
            kind: s.kind, name: "", room: null, icon: "", accent: s.accent, active: false, state: "", unit: "", stateColour: null, detail: "", mode: "",
            level: null, series: s.series, target: null, online: true, allowed: true, hold: false, battery: null, scale: POWER_SCALE,
        };
    }
    /** Away / Home: the house (or the suitcase) big in a ring, the word under it, what is still on below. */
    function awayKey(s, o) {
        const i = o.info ?? SHOW;
        const T = o.ts ?? ONE;
        const lit = s.active && s.online;
        const c = toneColour(s);
        const b = badges(s, i);
        const hasName = i.name && !!s.name;
        const cy = hasName ? 44 : 48;
        let body = "";
        if (i.icon) {
            let disc = `<circle cx="72" cy="${cy}" r="30" fill="${c}" fill-opacity="${lit ? 0.24 : 0.1}" stroke="${c}" stroke-opacity="${lit ? 0.9 : 0.5}" stroke-width="${lit ? 2.6 : 1.8}"/>`;
            if (lit)
                disc += `<circle cx="72" cy="${cy}" r="37" fill="none" stroke="${c}" stroke-opacity="0.22" stroke-width="2"/>`;
            body += iconEl(s.icon, 54, cy - 18, 36, c, 2, { under: disc, box: { x: 41, y: cy - 31, w: 62, h: 62 }, ax: 72, ay: cy });
        }
        // (1.3) a bigger ring pushes the words down, as far as they have room
        const top = i.icon ? cy + 50 + Math.min(ig(62) / 2, 14) : 70;
        if (i.state) {
            const words = s.online ? s.state : "Offline";
            const vf = fitSized(T, "value", words, [26, 22, 18], 124, 750, i.icon ? (top - cy - 32) / 0.74 : undefined);
            body += text(72, top, vf.text, { size: vf.size, weight: 750, fill: !s.online ? P.crit : lit ? P.text : s.stateColour ?? P.dim, anchor: "middle", role: "value" });
        }
        if (i.detail && s.online) {
            // what is still on: a bulb and its count, a flame and its count
            const lights = Number(s.x.lights) || 0, heat = Number(s.x.heating) || 0;
            const parts = [["bulbOn", String(lights), lights ? P.warn : P.muted], ["flame", String(heat), heat ? P.orange : P.muted]];
            const dz = sized(T, "detail", 13, 16), mz = sized(T, "mode", 11, 13);
            const y = top + 19 + (dz - 13) * 0.4;
            const widths = parts.map(([, t]) => 15 + textWidth(t, dz, 700));
            const total = widths.reduce((a, w) => a + w, 0) + 14 * (parts.length - 1);
            let x = 72 - total / 2;
            parts.forEach(([ic, t, col], k) => {
                body += icon$1(ic, x, y - 11, 14, col, 2) + text(x + 16, y, t, { size: dz, weight: 700, fill: col === P.muted ? P.muted : P.text, role: "detail" });
                x += widths[k] + 14;
            });
            if (s.mode)
                body += text(72, Math.min(140, y + 15 + (mz - 11) * 0.5), fit(s.mode, mz, 120, 600), { size: mz, weight: 600, fill: c, anchor: "middle", role: "mode" });
        }
        const nz = sized(T, "name", 12, 15);
        if (hasName && !(i.detail && s.mode && s.online))
            body += text(72, 137, fit(s.name, nz, 124, 600), { size: nz, weight: 600, fill: P.muted, anchor: "middle", role: "name" });
        body += b.svg;
        return keySvg(body, lit ? s.accent : undefined, "", !lit && s.online && s.offAccent ? s.offAccent : undefined);
    }
    /** Timer: a ring that drains as the minutes go, the countdown in it; idle, the minutes a press starts. */
    function timerKey(s, o) {
        const i = o.info ?? SHOW;
        const T = o.ts ?? ONE;
        const run = s.x.running === true && s.online;
        const c = run ? s.accent : s.online && s.offAccent ? s.offAccent : P.muted;
        const hasName = (i.name && !!s.name) || (i.room && !!s.room);
        const cx = 72, cy = hasName ? 60 : 68, r = hasName ? 44 : 50;
        let body = "";
        if (i.graph) {
            // (1.3) the ring is the gauge: its stroke at the gauge's size (the minute marks inside it stay)
            const f = run ? s.level ?? 0 : 0;
            body += ringEl(cx, cy, r, 8, (rr, sw) => {
                let m = `<circle cx="${cx}" cy="${cy}" r="${n(rr)}" fill="none" stroke="${P.line}" stroke-width="${n(sw)}"/>`;
                // the minute marks, every 5 minutes of an hour
                for (let k = 0; k < 12; k++) {
                    const a = (k * 30 - 90) * Math.PI / 180;
                    m += `<path d="M ${n(cx + (r - 11) * Math.cos(a))} ${n(cy + (r - 11) * Math.sin(a))} L ${n(cx + (r - 14) * Math.cos(a))} ${n(cy + (r - 14) * Math.sin(a))}" stroke="${P.muted}" stroke-opacity="${k % 3 ? 0.5 : 0.9}" stroke-width="1.6" stroke-linecap="round"/>`;
                }
                if (run && f > 0.002)
                    m += f >= 0.999 ? `<circle cx="${cx}" cy="${cy}" r="${n(rr)}" fill="none" stroke="url(#tr)" stroke-width="${n(sw)}"/>`
                        : `<path d="${arcPath(cx, cy, rr, 0, 360 * f)}" fill="none" stroke="url(#tr)" stroke-width="${n(sw)}" stroke-linecap="round"/>`;
                if (run) {
                    const a = ((360 * f) - 90) * Math.PI / 180;
                    m += `<circle cx="${n(cx + rr * Math.cos(a))}" cy="${n(cy + rr * Math.sin(a))}" r="${n(5.5 * (sw / 8))}" fill="${P.text}" stroke="${c}" stroke-width="2.5"/>`;
                }
                else {
                    // idle: the share of two hours the press would start, faint
                    const share = Math.min(1, (Number(s.x.minutes) || 0) / 120);
                    m += `<path d="${arcPath(cx, cy, rr, 0, 360 * share)}" fill="none" stroke="${c}" stroke-opacity="0.35" stroke-width="${n(sw)}" stroke-linecap="round"/>`;
                }
                return m;
            });
        }
        if (i.icon)
            body += iconEl(s.icon, cx - 9, cy - (i.state ? 33 : 12), 18, run ? c : s.online ? c : P.crit, 2, { ax: cx, ay: cy - (i.state ? 33 : 3) });
        if (i.state) {
            const words = s.online ? s.state : "Offline";
            const vy = cy + (run ? 9 : 10);
            const vf = fitSized(T, "value", words, run ? [28, 24, 20, 17] : [34, 28, 22], r * 1.62, 750, (vy - (i.icon ? cy - 14 + ig(18) : cy - r + 14)) / 0.74);
            body += text(cx, vy, vf.text, { size: vf.size, weight: 750, fill: !s.online ? P.crit : run ? P.text : P.dim, anchor: "middle", spacing: -0.5, role: "value" });
            if (s.online && (run ? i.detail : true)) {
                // running, the time it goes off (a detail); idle, "min" - the unit of the minutes over it
                const sub = run ? s.detail.replace(/^off at /, "→ ") : "min";
                const role = run ? "detail" : "unit";
                const z = sized(T, role, 12, 16);
                body += text(cx, cy + 26 + (z - 12) * 0.6, fit(sub, z, r * 1.4, 650), { size: z, weight: 650, fill: run ? c : P.muted, anchor: "middle", role });
            }
        }
        else if (i.detail && s.online) {
            const z = sized(T, "detail", 12, 16);
            body += text(cx, cy + 6, fit(s.detail, z, r * 1.5, 650), { size: z, weight: 650, fill: run ? c : P.dim, anchor: "middle", role: "detail" });
        }
        if (hasName) {
            // the switch's name (its room only when the name is not shown: the key has one line for it)
            const t = i.name && s.name ? s.name : s.room ?? "";
            const role = i.name && s.name ? "name" : "room";
            const l = nameLines(t, o.fit && o.fit !== "cut" ? "fit" : "cut", sized(T, role, 13.5, 17), 124, 650, 1);
            body += text(72, 136, l.lines[0], { size: l.size, weight: 650, fill: P.text, anchor: "middle", role });
        }
        body += badges(s, i).svg;
        if (!run && s.online && s.x.swOn)
            body += `<circle cx="20" cy="20" r="5" fill="${P.ok}"/>`;
        const defs = `<linearGradient id="tr" x1="0" y1="0" x2="1" y2="1"><stop offset="0" stop-color="${c}"/><stop offset="1" stop-color="${c}" stop-opacity="0.6"/></linearGradient>`;
        return keySvg(body, run ? s.accent : undefined, defs, !run && s.online && s.offAccent ? s.offAccent : undefined);
    }
    /** Room: its name, the temperature big, humidity and what is on, its heating at the foot. */
    function roomKey(s, o) {
        const i = o.info ?? SHOW;
        const T = o.ts ?? ONE;
        const lit = s.active && s.online;
        const calling = s.x.calling === true;
        const c = lit ? s.accent : s.online && s.offAccent ? s.offAccent : P.info;
        const b = badges(s, i);
        let body = i.icon ? iconEl(s.icon, 13, 12, 22, s.online ? c : P.crit, 2) : "";
        if (i.name && s.name) {
            const nz = sized(T, "name", 14, 18);
            const l = nameLines(s.name, o.fit && o.fit !== "cut" ? "fit" : "cut", nz, 116 - (i.icon ? 26 + ig(22) : 0) - b.count * 22, 650, 1);
            body += text(i.icon ? 40 + ig(22) : 14, 29 + (nz - 14) * 0.6, l.lines[0], { size: l.size, weight: 650, fill: P.text, role: "name" });
        }
        body += b.svg;
        if (i.state)
            body += big({ ...s, unit: s.unit ? "°C" : "" }, 14, 76, [44, 38, 32, 26], 118, s.online ? P.text : P.crit, "start", T, (76 - 38) / 0.74);
        const dz = sized(T, "detail", 13, 16);
        let y = 99 + (dz - 13) * 0.5;
        if (i.detail && s.online) {
            let x = 14;
            const h = s.x.h;
            if (h !== null) {
                body += icon$1("drop", x, y - 12, 15, P.water, 2) + text(x + 17, y, Math.round(h) + " %", { size: dz, weight: 650, fill: P.text, role: "detail" });
                x += 17 + textWidth(Math.round(h) + " %", dz, 650) + 12;
            }
            const sAll = Number(s.x.sAll) || 0;
            if (sAll) {
                const on = Number(s.x.sOn) || 0;
                body += icon$1(on ? "bulbOn" : "bulb", x, y - 12, 15, on ? P.warn : P.muted, 2) + text(x + 17, y, on + "/" + sAll, { size: dz, weight: 650, fill: on ? P.text : P.dim, role: "detail" });
            }
            y += 20;
        }
        if (i.mode && s.mode && s.online) {
            const fy = i.detail ? 126 : 112;
            body += rect(14, fy - 15, 116, 22, 11, calling ? P.orange : P.panel2, `fill-opacity="${calling ? 0.18 : 1}" stroke="${calling ? P.orange : P.line}" stroke-opacity="${calling ? 0.6 : 1}" stroke-width="1.2"`)
                + icon$1(calling ? "flame" : "thermostat", 20, fy - 11.5, 15, calling ? P.orange : P.muted, 2)
                + text(39, fy + 0.5, fitSized(T, "mode", s.mode, [12.5, 11.5, 10.5], 88, 650, 15).text, { size: fitSized(T, "mode", s.mode, [12.5, 11.5, 10.5], 88, 650, 15).size, weight: 650, fill: calling ? P.text : P.dim, role: "mode" });
        }
        return keySvg(body, lit ? s.accent : undefined, "", !lit && s.online && s.offAccent ? s.offAccent : undefined);
    }
    /** SMS, Write new: the send mark big in a ring, "New SMS", and whom to. */
    function composeKey(s, o) {
        const i = o.info ?? SHOW;
        const T = o.ts ?? ONE;
        const c = !s.online ? P.crit : s.active || !s.offAccent ? s.accent : s.offAccent;
        const lit = s.active && s.online;
        let body = "";
        if (i.icon) {
            const disc = `<circle cx="72" cy="50" r="32" fill="${c}" fill-opacity="${lit ? 0.3 : 0.14}" stroke="${c}" stroke-opacity="${lit ? 0.95 : 0.55}" stroke-width="2"/>`;
            body += iconEl(s.icon, 52, 30, 40, c, 1.9, { under: disc, box: { x: 39, y: 17, w: 66, h: 66 }, ax: 72, ay: 50 });
            // (the unread count on the ring's corner, as far out as the ring)
            body += cornerBadge(s, 98 + Math.min(ig(66), 30) * 0.4, 26 - Math.min(ig(66), 30) * 0.4, T);
        }
        const lines = [];
        if (i.name && s.name)
            lines.push([s.name, "name"]);
        if (i.detail && s.detail && s.online)
            lines.push([s.detail, "detail"]);
        if (!s.online)
            lines.unshift(["Offline", "value"]);
        const y0 = i.icon ? 108 + Math.min(ig(66) / 2, 8) : 72;
        const z0 = lines[0] ? sized(T, lines[0][1], 15.5, 20) : 15.5;
        lines.slice(0, 2).forEach(([l, role], k) => {
            const z = k === 0 ? z0 : sized(T, role, 12.5, 16);
            body += text(72, y0 + k * 19 + (k === 0 ? (z0 - 15.5) * 0.3 : (z0 - 15.5) * 0.5 + (z - 12.5) * 0.6), fit(l, z, 126, k === 0 ? 700 : 600), { size: z, weight: k === 0 ? 700 : 600, fill: k === 0 ? (s.online ? P.text : P.crit) : P.dim, anchor: "middle", role });
        });
        body += badges(s, i).svg;
        return keySvg(body, lit ? c : undefined, "", !lit && s.online && s.offAccent ? s.offAccent : undefined);
    }
    // ------------------------------------------------------------------ the touch strip
    /** The words for a strip's "value" and colours, the same as the key's. */
    function stripValue(s) {
        return { value: s.online ? (s.state || "—") + (s.unit ? " " + s.unit : "") : "Offline", color: !s.online ? P.crit : s.active ? P.text : s.stateColour ?? (s.offAccent ?? P.dim) };
    }
    function iconPx(name, colour, size, tint) {
        // (1.3) the glyph at the icon's size, as far as its square holds it
        const pad = ek("icon") === 1 ? Math.round(size * 0.18) : (size - (size - 2 * Math.round(size * 0.18)) * Math.min(ek("icon"), 1 / 0.64)) / 2;
        const body = (tint ? rect(0, 0, size, size, size * 0.3, tint, `fill-opacity="0.18" stroke="${tint}" stroke-opacity="0.5" stroke-width="1.2"`) : "")
            + icon$1(name, pad, pad, size - 2 * pad, colour, 1.9);
        return dataUri(svgDoc(size, size, body));
    }
    /** What each new action's dial shows on the Stream Deck + strip (layouts.ts: power, summary, timer, room). */
    function extraFeedback(s, hint, member) {
        const c = toneColour(s);
        const lit = s.active && s.online;
        const ic = (name, size) => iconPx(name, s.online ? c : P.crit, size, lit || s.tone === "ok" || !!s.offAccent ? c : undefined);
        switch (s.kind) {
            case "power": {
                // (1.3) the graph as tall as its size, on the same foot
                const gh = ek("graph") === 1 ? 24 : 24 * Math.min(ek("graph"), 3), gy = 98 - gh;
                const g = sparkline(s.series, 0, gy, 200, gh, lit ? s.accent : c, "sp", POWER_SCALE);
                return {
                    art: dataUri(svgDoc(200, 100, `<g opacity="0.9">${g.body}</g>`, g.defs)),
                    icon: ic(s.icon, 22),
                    name: { value: s.name },
                    span: { value: s.mode, color: lit ? s.accent : P.muted },
                    value: stripValue(s),
                    sub: { value: s.detail || hint, color: lit ? s.accent : P.dim },
                };
            }
            case "timer": {
                const run = s.x.running === true && s.online;
                const cx = 160, cy = 50, r = 34;
                // (1.3) the ring's stroke at the gauge's size, the icon in it at the icon's
                const sw = ek("meter") === 1 ? "7" : n(7 * Math.min(ek("meter"), 12 / 7)), is = 22 * Math.min(ek("icon"), 1.6);
                let art = `<circle cx="${cx}" cy="${cy}" r="${r}" fill="none" stroke="${P.line}" stroke-width="${sw}"/>`;
                const f = run ? s.level ?? 0 : Math.min(1, (Number(s.x.minutes) || 0) / 120);
                if (f > 0.002)
                    art += f >= 0.999 ? `<circle cx="${cx}" cy="${cy}" r="${r}" fill="none" stroke="${c}" stroke-width="${sw}"/>`
                        : `<path d="${arcPath(cx, cy, r, 0, 360 * f)}" fill="none" stroke="${c}" stroke-opacity="${run ? 1 : 0.45}" stroke-width="${sw}" stroke-linecap="round"/>`;
                art += icon$1(s.icon, cx - is / 2, cy - is / 2, is, run ? c : P.muted, 2);
                return {
                    art: dataUri(svgDoc(200, 100, art)),
                    name: { value: s.name },
                    value: { value: s.online ? (run ? s.state : s.state + " min") : "Offline", color: !s.online ? P.crit : run ? P.text : P.dim },
                    sub: { value: run ? s.detail : s.x.swOn ? "on now" : "off now", color: run ? c : P.dim },
                    mode: { value: hint, color: P.dim },
                };
            }
            case "room": {
                const top = [s.name, s.state !== "—" ? s.state + " °C" : "", s.x.h !== null ? Math.round(s.x.h) + " %" : ""].filter(Boolean).join(" · ");
                if (!member) {
                    return {
                        top: { value: top },
                        icon: ic(s.icon, 36),
                        name: { value: s.mode || s.detail || "No items here", color: P.text },
                        value: { value: s.detail && s.mode ? s.detail : s.online ? "" : "Offline", color: s.online ? P.dim : P.crit },
                        art: dataUri(svgDoc(176, 16, "")),
                    };
                }
                // the pager: a dot per member (a window of them round the one chosen), the count at the right
                const k = Math.min(member.count, 13);
                const startAt = Math.max(0, Math.min(member.count - k, member.index - Math.floor(k / 2)));
                const label = member.index + 1 + "/" + member.count;
                const lw = textWidth(label, 11, 700) + 8;
                const span = 176 - lw;
                let dots = "";
                for (let j = 0; j < k; j++) {
                    const sel = startAt + j === member.index;
                    const x = 8 + (k === 1 ? 0 : (j * (span - 16)) / Math.max(1, k - 1));
                    dots += sel ? rect(x - 7, 4, 14, 8, 4, member.colour) : `<circle cx="${n(x)}" cy="8" r="3" fill="${P.muted}"/>`;
                }
                dots += text(176, 12, label, { size: 11, weight: 700, fill: P.dim, anchor: "end" });
                return {
                    top: { value: top },
                    icon: iconPx(member.icon, member.lit ? member.colour : P.dim, 36, member.lit ? member.colour : undefined),
                    name: { value: member.name, color: P.text },
                    value: { value: member.state, color: member.lit ? P.text : P.dim },
                    art: dataUri(svgDoc(176, 16, dots)),
                };
            }
            default: {
                // the summary layout: the icon, the name, the big words, a detail, and a bar of its own
                let art = "";
                const W = 176, H = 16;
                if (s.online) {
                    if (s.kind === "heatgroup" && Number(s.x.rooms))
                        art = segments(0, 4, W, 8, Number(s.x.rooms), Number(s.x.calling) || 0, lit ? c : P.orange);
                    else if (s.kind === "openings" && Number(s.x.sensors))
                        art = segments(0, 4, W, 8, Number(s.x.sensors), Number(s.x.open) || 0, c, lit ? P.line : P.ok);
                    else if (s.kind === "batteries" && s.level !== null)
                        art = batteryBar(0, 2, W, 12, s.level, lit ? c : P.ok);
                    else if (s.kind === "zigbee" && s.level !== null)
                        art = rect(0, 4, W, 8, 4, lit ? c : P.line) + rect(0, 4, Math.max(8, W * s.level), 8, 4, P.ok);
                    else if (s.kind === "security") {
                        const al = Number(s.x.alerts) || 0;
                        if (al)
                            for (let j = 0; j < Math.min(14, al); j++)
                                art += `<circle cx="${n(6 + j * 12.5)}" cy="8" r="4" fill="${c}"/>`;
                        else
                            art = bar(0, 4, W, 8, 1, P.ok, P.line);
                    }
                    else if (s.kind === "away")
                        art = bar(0, 4, W, 8, lit ? 1 : null, c, P.line);
                    else if (s.kind === "gateways" && Number(s.x.total))
                        art = segments(0, 4, W, 8, Number(s.x.total), Number(s.x.ok) || 0, P.ok, lit ? c : P.line);
                    else if (s.kind === "alerts")
                        art = segments(0, 4, W, 8, 3, ["none", "low", "medium", "high"].indexOf(String(s.x.severity)), c, P.line);
                    else if (s.kind === "sms")
                        art = s.badge ? segments(0, 4, W, 8, Math.min(16, Math.max(s.badge, 1)), Math.min(16, s.badge), s.accent) : bar(0, 4, W, 8, s.x.muted ? 1 : null, c, P.line);
                }
                return {
                    icon: ic(s.icon, 40),
                    name: { value: s.name },
                    value: stripValue(s),
                    sub: { value: s.online ? [s.detail, s.mode].filter(Boolean).join(" · ") || hint : "", color: lit ? c : P.dim },
                    art: dataUri(svgDoc(W, H, art)),
                };
            }
        }
    }

    /**
     * The house's own health on three keys (ZIGMon with "house-status" in hello):
     *
     *   Security alerts  (security:alerts)  the open security alerts - the IDS on the server in front and the
     *                    ESP32 gateways' Wi-Fi and (1.6.1) Bluetooth sniffers, raised in the last 24 hours - coloured by the most
     *                    serious: none green, low blue, medium orange, high red. A press opens that alert in
     *                    ZIGMon (its link, e.g. #alerts/<id>); a long press hushes the alert notifications for an
     *                    hour (again: heard again) - "Hush the alerts" granted for this deck, always held.
     *   Power & cost     (house:energy)     the house's power now with the last hour's graph; a press shows
     *                    today: kWh since midnight and its cost (ZIGMon's price per kWh), a press again goes back.
     *   Gateway health   (status:gateways)  green / orange / red over the ESP32 gateways and their radios, "2/3";
     *                    a press shows the problem gateways one by one, by name and a short reason, for ~5 s.
     *
     * What each says is worked out here from the item's state (a Summary, as extra.ts makes for the others); the
     * Classic drawing is house-render.ts; every other look draws the Summary as a Face. Server words are only
     * ever text; colours come from palette.ts or the user's own.
     */
    /** How long a long press hushes the alerts (ZIGMon takes 15-240 minutes). */
    const ALERT_MUTE_MINUTES = 60;
    /** Gateway health: each problem gateway on the key this long, the whole round at least GW_SHOW_MS. */
    const GW_STEP_MS = 1700;
    const GW_SHOW_MS = 5000;
    /** The severities, least first, and the colour each is drawn in. */
    const SEVERITIES = ["none", "low", "medium", "high"];
    const SEVERITY_COLOUR = { none: P.ok, low: P.info, medium: P.orange, high: P.crit };
    const SEVERITY_TONE = { none: "ok", low: "info", medium: "warn", high: "crit" };
    const SEVERITY_WORD = { none: "None", low: "Low", medium: "Medium", high: "High" };
    /** Beside the severity bars there is room for four letters. */
    const SEVERITY_SHORT = { none: "", low: "Low", medium: "Med", high: "High" };
    const LEVEL_COLOUR = { ok: P.ok, warn: P.orange, crit: P.crit };
    const numOf$1 = (v) => (typeof v === "number" && Number.isFinite(v) ? v : null);
    const strOf$1 = (v) => (typeof v === "string" ? v : "");
    const listOf = (v) => (Array.isArray(v) ? v : []);
    const intOf = (v) => Math.max(0, Math.round(numOf$1(v) ?? 0));
    function severityOf(v) {
        return SEVERITIES.includes(v) ? v : "none";
    }
    /**
     * A link ZIGMon sent, as the plugin will open it: a hash route of the dashboard ("#alerts/5f3a9c01",
     * "#approvals/blocked") and nothing else - never a host, a scheme or a path of its own.
     */
    function safeLink(v) {
        return typeof v === "string" && /^#[a-z]{2,24}(\/[A-Za-z0-9_-]{1,40}){0,2}$/.test(v) ? v : null;
    }
    /** "52 min", "1 h", "1 h 5" left of a hush ending at `until`. */
    function leftWord(until, now) {
        return minutesWord(Math.max(1, Math.ceil((until - now) / 60)));
    }
    /** kWh as the key says them: "0.42", "12.4", "124". */
    function fmtKwh(v) {
        const a = Math.abs(v);
        return a < 10 ? v.toFixed(2) : a < 100 ? v.toFixed(1) : String(Math.round(v));
    }
    /** A cost as the key says it: "15.60 CZK", "1 240 Kč". */
    function fmtMoney(v, currency) {
        const num = Math.abs(v) < 1000 ? v.toFixed(2) : String(Math.round(v)).replace(/\B(?=(\d{3})+(?!\d))/g, " ");
        return currency ? num + " " + currency : num;
    }
    /** The Summary of one of the three keys: all good said in green - unless the user chose an Off colour, which then wins. */
    function houseSummary(c) {
        const s = houseRaw(c);
        return !s.active && s.offAccent && s.stateColour === P.ok ? { ...s, stateColour: null } : s;
    }
    function houseRaw(c) {
        const base = summaryOf(c);
        const { st } = c;
        const a = st.attrs;
        const f = c.forced;
        switch (c.kind) {
            case "alerts": {
                const open = f ? (f === "on" ? 3 : 0) : intOf(a.open ?? st.value);
                const sev = f === "on" ? "high" : f === "off" ? "none" : open ? (severityOf(a.severity) === "none" ? "medium" : severityOf(a.severity)) : "none";
                const until = numOf$1(a.muted_until);
                const muted = !f && until !== null && until > c.now;
                const lit = open > 0;
                // (1.6.1, ZIGMon 5.87) the Bluetooth sniffers' beside the Wi-Fi sniffers'
                const wifi = intOf(a.wifi), ble = numOf$1(a.ble) === null ? null : intOf(a.ble), ids = intOf(a.ids);
                const from = [wifi ? wifi + " Wi-Fi" : "", ble ? ble + " BT" : "", ids ? ids + " IDS" : ""].filter(Boolean).join(" · ");
                return {
                    ...base, room: null, icon: lit ? "shieldAlert" : "shieldOk", accent: c.accent ?? SEVERITY_COLOUR[sev], tone: SEVERITY_TONE[sev], active: lit && base.online,
                    // "alerts" in Classic; the other looks put the count alone beside a giant number (SHORT_UNIT)
                    state: lit ? String(open) : "Quiet", unit: lit ? (open === 1 ? "alert" : "alerts") : "", stateColour: lit ? null : P.ok,
                    detail: muted ? "Muted · " + leftWord(until, c.now) : lit ? from || SEVERITY_WORD[sev] + " severity" : "no open alerts",
                    mode: lit ? SEVERITY_SHORT[sev] : "", hold: false, allowed: true,
                    x: { open, severity: sev, muted, until: muted ? until : null, wifi, ble, ids, latest: strOf$1(a.latest), latestAt: numOf$1(a.latest_at), link: safeLink(a.link) },
                };
            }
            case "energy": {
                const today = c.flip === 1;
                const w = f === "off" ? 0 : st.value ?? numOf$1(a.power);
                const kwh = f ? 4.82 : numOf$1(a.kwh_today);
                const cost = f ? 29.88 : numOf$1(a.cost_today);
                const cur = f ? "CZK" : strOf$1(a.currency);
                const on = f ? f === "on" : (w ?? 0) > 0;
                const p = fmtPower(w);
                const money = cost !== null ? fmtMoney(cost, cur) : null;
                const x = { today, kwh, cost, currency: cur, money, power: w, meters: intOf(a.meters) };
                if (today) {
                    return {
                        ...base, room: null, icon: "bolt", accent: c.accent ?? P.warn, tone: "info", active: base.online, hold: false, allowed: true,
                        state: kwh !== null ? fmtKwh(kwh) : "—", unit: kwh !== null ? "kWh" : "", detail: kwh === null ? "counting…" : money ?? "no price set",
                        mode: "today", series: [], level: null, x,
                    };
                }
                return {
                    ...base, room: null, icon: "bolt", accent: c.accent ?? P.warn, tone: on ? "info" : "idle", active: on && base.online, hold: false, allowed: true,
                    state: p.num, unit: p.unit, detail: "", mode: "1 h", series: c.series, level: null, x,
                };
            }
            case "gateways": {
                const total = f ? 3 : intOf(a.total);
                const ok = f ? (f === "on" ? 2 : 3) : Math.min(total, intOf(a.ok_n ?? st.value));
                const level = f === "on" ? "crit" : f === "off" ? "ok" : strOf$1(a.level) in LEVEL_COLOUR ? strOf$1(a.level) : "ok";
                const problems = f === "on" ? ["Garage · offline"] : f === "off" ? [] : listOf(a.problems);
                const levels = f === "on" ? ["crit"] : listOf(a.problem_levels);
                const lit = level !== "ok";
                const at = c.flip !== null && problems.length ? c.flip % problems.length : null;
                const tone = level === "crit" ? "crit" : level === "warn" ? "warn" : "ok";
                // one problem: its name and reason; more: their names (the colour says how bad, a press says why)
                const names = problems.map((p) => (p.lastIndexOf(" · ") > 0 ? p.slice(0, p.lastIndexOf(" · ")) : p));
                const shown = problems.length === 1 ? problems[0] : problems.length ? names.join(", ") : total ? "all fine" : "";
                if (at !== null) {
                    // a press: the problem gateways one by one - its name big, the reason under it in its colour
                    const one = problems[at];
                    const cut = one.lastIndexOf(" · ");
                    const lv = levels[at] ?? level;
                    return {
                        ...base, room: null, icon: "router", accent: c.accent ?? LEVEL_COLOUR[lv] ?? P.crit, tone: lv === "crit" ? "crit" : "warn", active: base.online, hold: false, allowed: true,
                        state: cut > 0 ? one.slice(0, cut) : one, unit: "", detail: cut > 0 ? one.slice(cut + 3) : "", mode: at + 1 + " of " + problems.length, level: total ? ok / total : null,
                        x: { ok, total, level, problems, levels, at, shownLevel: lv },
                    };
                }
                return {
                    ...base, room: null, icon: "router", accent: c.accent ?? LEVEL_COLOUR[level], tone, active: lit && base.online, hold: false, allowed: true,
                    state: total ? ok + "/" + total : "—", unit: "", stateColour: lit ? null : P.ok, detail: shown,
                    mode: "", level: total ? ok / total : null,
                    x: { ok, total, level, problems, levels, at: null, shownLevel: level },
                };
            }
            case "radio": {
                // (1.5.0) the EFR32 radios' Zigbee monitor and Interference guard: the worst state, the devices heard, the noise
                const RSTATES = ["jamming", "interference", "open", "unknown", "quiet"];
                const state = f === "on" ? "interference" : f === "off" ? "quiet" : RSTATES.includes(strOf$1(a.state)) ? strOf$1(a.state) : "quiet";
                const level = state === "jamming" ? "crit" : state === "quiet" ? "ok" : "warn";
                const devices = f ? 14 : intOf(a.devices ?? st.value);
                const unknown = f ? 0 : intOf(a.unknown);
                const noise = f === "on" ? -71 : f === "off" ? -94 : numOf$1(a.noise);
                const baseline = f ? -94 : numOf$1(a.baseline);
                const ch = f ? 15 : numOf$1(a.channel);
                const best = f === "on" ? 25 : f ? 15 : numOf$1(a.best);
                const gain = f === "on" ? 9 : f ? 0 : numOf$1(a.gain);
                // the big word fits the key; the line under says the rest
                const WORD = { jamming: "Jammed", interference: "Noisy", open: "Open", unknown: "New", quiet: "Quiet" };
                const lit = level !== "ok";
                const tone = level === "crit" ? "crit" : level === "warn" ? "warn" : "ok";
                // the line under: the noise against its baseline, else the devices
                const above = noise !== null && baseline !== null ? Math.round(noise - baseline) : null;
                const noisy = noise !== null ? Math.round(noise) + " dBm" + (above !== null && above > 0 ? " · +" + above + " dB" : "") : "";
                const detail = state === "open" ? "open to join" : state === "unknown" ? (unknown > 1 ? unknown + " unknown devices" : "a device not known")
                    : lit ? noisy : devices === 1 ? "1 Zigbee device" : devices + " Zigbee devices";
                return {
                    ...base, room: null, icon: "radar", accent: c.accent ?? LEVEL_COLOUR[level], tone, active: lit && base.online, hold: false, allowed: true,
                    state: WORD[state], unit: "", stateColour: lit ? null : P.ok, detail,
                    mode: ch !== null ? "ch " + ch : "", level: null,
                    x: { state, level, devices, unknown, noise, baseline, channel: ch, best, gain, gateways: intOf(a.gateways), perMin: numOf$1(a.per_min) },
                };
            }
            case "smoke": {
                // (1.6.0) the smoke, gas and CO detectors: all clear in green, an alarm in red with the detector's name
                const alarm = f === "on" ? 1 : f === "off" ? 0 : numOf$1(a.alarm) !== null ? intOf(a.alarm) : intOf(st.value);
                const total = f ? 3 : intOf(a.detectors);
                const offline = f ? 0 : intOf(a.offline);
                const testing = f ? 0 : intOf(a.testing);
                const names = f === "on" ? ["Smoke-Kuchyne"] : f ? [] : listOf(a.names);
                const level = alarm ? "crit" : offline ? "warn" : "ok";
                const lit = level !== "ok";
                const tone = level === "crit" ? "crit" : level === "warn" ? "warn" : "ok";
                const word = alarm ? "ALARM" : offline ? (offline === 1 ? "1 offline" : offline + " offline") : testing ? "Testing" : "Clear";
                const detail = alarm ? (names.length ? names.join(", ") : alarm + " in alarm")
                    : total === 1 ? "1 detector" : total + " detectors";
                return {
                    ...base, room: null, icon: "detector", accent: c.accent ?? LEVEL_COLOUR[level], tone, active: lit && base.online, hold: false, allowed: true,
                    state: word, unit: "", stateColour: lit ? null : P.ok, detail, mode: "", level: total ? (total - alarm - offline) / total : null,
                    x: { alarm, total, offline, testing, names, level },
                };
            }
        }
        return base;
    }
    /** The inspector's "Now" rows of the three. */
    function houseFacts(kind, it, st, s, now) {
        const rows = [];
        const add = (k, v) => {
            if (v !== null && v !== undefined && String(v) !== "")
                rows.push([k, String(v)]);
        };
        const a = st.attrs;
        switch (kind) {
            case "alerts":
                add("Open", String(s.x.open) + (s.x.open ? " · " + SEVERITY_WORD[s.x.severity].toLowerCase() + " severity" : ""));
                add("Wi-Fi sniffers", s.x.wifi);
                add("Bluetooth sniffers", s.x.ble);
                add("IDS (24 h)", s.x.ids);
                add("Latest", s.x.latest || null);
                add("Raised", numOf$1(a.latest_at) !== null ? hhmm(numOf$1(a.latest_at)) : null);
                add("Notifications", s.x.muted ? "hushed until " + hhmm(s.x.until) : "heard");
                add("A press", "opens the alert in ZIGMon");
                add("A long press", (it.act?.mute?.allowed ? "" : "(not allowed here) ") + (s.x.muted ? "lets them be heard again" : "hushes them for 1 hour"));
                break;
            case "energy":
                add("Now", fmtPower(s.x.power).num + " " + fmtPower(s.x.power).unit);
                add("Today", s.x.kwh !== null ? fmtKwh(s.x.kwh) + " kWh" : "not counted yet");
                add("Cost today", s.x.money ?? "no price set in ZIGMon");
                add("Meters", s.x.meters);
                add("A press", s.x.today ? "back to the power now" : "today's kWh and cost");
                break;
            case "radio": {
                const x = s.x;
                add("State", { jamming: "jamming", interference: "interference on the channel", open: "the network is open to join", unknown: "a device it does not know", quiet: "quiet" }[String(x.state)]);
                add("Zigbee devices", x.devices);
                add("Channel", x.channel);
                add("Noise", x.noise !== null ? x.noise + " dBm" + (x.baseline !== null ? " (usually " + x.baseline + ")" : "") : null);
                add("Frames / min", x.perMin);
                add("Quietest", x.best !== null && x.best !== x.channel ? "channel " + x.best + (x.gain > 0 ? ", " + x.gain + " dB quieter" : "") : x.best !== null ? "this one" : null);
                add("Gateways", x.gateways);
                add("A press", "shows the quietest channel");
                break;
            }
            case "smoke": {
                const x = s.x;
                add("Detectors", x.total);
                add("In alarm", x.alarm ? x.names.join(", ") || String(x.alarm) : "none");
                add("Offline", x.offline || null);
                add("Testing now", x.testing || null);
                add("A press", "asks again");
                break;
            }
            case "gateways":
                add("Fine", s.state);
                for (const p of s.x.problems)
                    add("·", p);
                add("A press", s.x.problems.length ? "shows each problem on the key" : "says all is fine");
                break;
        }
        return rows;
    }
    /** How long a Gateway health press keeps the problems on the key, for `count` of them. */
    function gatewayShowMs(count) {
        return Math.max(GW_SHOW_MS, count * GW_STEP_MS);
    }

    /**
     * The Classic drawing of Security alerts, Power & cost and Gateway health (house-status.ts), in the frame
     * the other summaries share (extra-render.ts: the tile, a small picture beside it, the big words, a detail,
     * the name at the foot) and House power's frame for the power with its graph. Every text through text(),
     * every colour from palette.ts or the user's own.
     */
    function renderHouse(s, o = {}) {
        switch (s.kind) {
            case "alerts":
                return alertsKey(s, o);
            case "energy":
                return s.x.today ? todayKey(s, o) : powerKey(s, o);
            case "gateways":
                return gatewaysKey(s, o);
            case "radio":
                return radioKey(s, o);
            case "smoke":
                return smokeKey(s, o);
            default:
                return summaryKey(s, o, () => "");
        }
    }
    /** Security alerts: a three-step severity meter beside the shield, lit up to the most serious; muted, a bell struck through on the tile. */
    function alertsKey(s, o) {
        const sev = s.x.severity ?? "none";
        const step = SEVERITIES.indexOf(sev);
        const muted = s.x.muted === true && s.online && (o.info?.mode ?? true);
        // the hush: a small round badge on the tile's corner, as Windows & doors marks heat escaping
        const corner = muted ? `<circle cx="58" cy="16" r="11.5" fill="${P.bg}"/><circle cx="58" cy="16" r="9.5" fill="${P.panel2}" stroke="${P.dim}" stroke-width="1.4"/>`
            + icon$1("bellOff", 52, 10, 12, P.text, 2.1) : "";
        return summaryKey(s, o, (i, c, m) => {
            if (!i.graph && !i.mode)
                return "";
            let out = "";
            // a bigger icon leaves less beside it: the bars need 24 px, the word 22 more
            const bars = i.graph && m.w >= 24;
            if (bars) {
                // three bars rising, the ones up to the severity in its colour (none: one quiet green bar)
                for (let k = 0; k < 3; k++) {
                    const h = 7 + k * 4.5, x = m.x + k * 8.5;
                    const on = step >= k + 1 || (step === 0 && k === 0);
                    out += rect(x, 56 - h, 6, h, 2, on ? (step === 0 ? (s.offAccent ?? P.ok) : c) : P.line, on ? "" : `fill-opacity="0.9"`);
                }
            }
            const word = i.mode ? s.mode : "";
            const dx = bars ? 30 : 0;
            if (word && m.w - dx >= 22) {
                const z = sized(o.ts ?? ONE, "mode", 11.5, 14);
                out += text(m.x + dx, 55, fit(word.toUpperCase(), z, m.w - dx, 750), { size: z, weight: 750, fill: c, spacing: 0.6, role: "mode" });
            }
            return out;
        }, muted ? P.dim : s.active ? s.accent : undefined, undefined, corner);
    }
    /** Power & cost, today: the kWh since midnight big, the cost under it, "TODAY" beside the tile. */
    function todayKey(s, o) {
        return summaryKey(s, o, (i, c, m) => {
            if (!i.mode || m.w < 40)
                return "";
            const z = sized(o.ts ?? ONE, "mode", 11.5, 14);
            return icon$1("calendar", m.x, 42, 14, c, 2) + text(m.x + 18, 54, fit("Today", z, m.w - 18, 750), { size: z, weight: 750, fill: c, role: "mode" });
        }, s.x.money ? P.text : P.dim);
    }
    /** Gateway health: a segment for each gateway beside the router (the fine ones green); a press: "1 of 2" and each one's name and reason. */
    function gatewaysKey(s, o) {
        const cycling = s.x.at !== null && s.x.at !== undefined;
        return summaryKey(s, o, (i, c, m) => {
            const total = Number(s.x.total) || 0;
            if (cycling && i.mode && m.w >= 22) {
                const z = sized(o.ts ?? ONE, "mode", 12, 15);
                return text(m.x, 55, fit(s.mode, z, m.w, 750), { size: z, weight: 750, fill: c, role: "mode" });
            }
            if (!i.graph || !total || cycling || m.w < 16)
                return "";
            return segments(m.x, 46, m.w, 8, total, Number(s.x.ok) || 0, s.offAccent && !s.active ? s.offAccent : P.ok, s.active ? c : P.line);
        }, s.active ? toneColour(s) : undefined, (i, c) => {
            // the reason or the names, whole: a smaller size before it is ever cut
            if (!i.detail || !s.detail || !s.online)
                return "";
            const T = o.ts ?? ONE;
            // "Sklep · radio update due" too long for the key even smaller: the reason alone, which matters more
            const cut = s.detail.lastIndexOf(" · ");
            let f = fitSized(T, "detail", s.detail, [13, 12, 11], 118, 650);
            if (f.text !== s.detail && cut > 0)
                f = fitSized(T, "detail", s.detail.slice(cut + 3), [13, 12, 11], 118, 650);
            return text(14, 113 + (f.size - 13) * 0.4, f.text, { size: f.size, weight: cycling ? 650 : 600, fill: s.active ? c : P.dim, role: "detail" });
        });
    }
    /**
     * (1.5.0) Zigbee & radio: beside the radar a noise meter - five bars from the floor (-100 dBm) up to the channel's
     * noise, the ones above its usual level in the state's colour - and the channel under it; the devices heard or the
     * trouble big, the noise against its baseline under.
     */
    function radioKey(s, o) {
        const noise = typeof s.x.noise === "number" ? s.x.noise : null;
        const baseline = typeof s.x.baseline === "number" ? s.x.baseline : null;
        return summaryKey(s, o, (i, c, m) => {
            let out = "";
            const bars = i.graph && noise !== null && m.w >= 22;
            if (bars) {
                // -100 dBm no bar, -50 dBm all five; lit to the noise, those past the baseline in the state's colour
                const lit = Math.max(1, Math.min(5, Math.round((noise + 100) / 10)));
                const usual = baseline !== null ? Math.max(0, Math.min(5, Math.round((baseline + 100) / 10))) : lit;
                for (let k = 0; k < 5; k++) {
                    const h = 5 + k * 3.2, x = m.x + k * 4.6;
                    const on = k < lit;
                    const col = !on ? P.line : k >= usual && s.active ? c : s.offAccent && !s.active ? s.offAccent : P.ok;
                    out += rect(x, 56 - h, 3.2, h, 1.2, col, on ? "" : `fill-opacity="0.9"`);
                }
            }
            const dx = bars ? 26 : 0;
            const ch = typeof s.x.channel === "number" ? String(s.x.channel) : "";
            if (i.mode && ch && m.w - dx >= 16) {
                // the channel: its number, "CH" small over it
                const z = sized(o.ts ?? ONE, "mode", 13, 16);
                out += text(m.x + dx, 41, "CH", { size: sized(o.ts ?? ONE, "unit", 8, 10), weight: 750, fill: P.muted, spacing: 0.8, role: "unit" })
                    + text(m.x + dx, 56, fit(ch, z, m.w - dx, 750), { size: z, weight: 750, fill: s.active ? c : P.text, role: "mode" });
            }
            return out;
        }, s.active ? toneColour(s) : undefined, (i, c) => {
            // the line under, whole: a smaller size before it is ever cut, then its first part alone
            if (!i.detail || !s.detail || !s.online)
                return "";
            const T = o.ts ?? ONE;
            let f = fitSized(T, "detail", s.detail, [13, 12, 11], 118, 650);
            const cut = s.detail.indexOf(" · ");
            if (f.text !== s.detail && cut > 0)
                f = fitSized(T, "detail", s.detail.slice(0, cut), [13, 12, 11], 118, 650);
            return text(14, 113 + (f.size - 13) * 0.4, f.text, { size: f.size, weight: 600, fill: s.active ? c : P.dim, role: "detail" });
        });
    }
    /**
     * (1.6.0) Smoke detectors: a segment for each detector beside the detector icon (the clear ones green, the rest in the
     * state's colour); ALARM big in red with the detector's name under it, else Clear and how many.
     */
    function smokeKey(s, o) {
        return summaryKey(s, o, (i, c, m) => {
            const total = Number(s.x.total) || 0;
            if (!i.graph || !total || m.w < 16)
                return "";
            const fine = total - (Number(s.x.alarm) || 0) - (Number(s.x.offline) || 0);
            return segments(m.x, 46, m.w, 8, total, Math.max(0, fine), s.offAccent && !s.active ? s.offAccent : P.ok, s.active ? c : P.line);
        }, s.active ? toneColour(s) : undefined, (i, c) => {
            if (!i.detail || !s.detail || !s.online)
                return "";
            const f = fitSized(o.ts ?? ONE, "detail", s.detail, [13, 12, 11], 118, 650);
            return text(14, 113 + (f.size - 13) * 0.4, f.text, { size: f.size, weight: s.active ? 650 : 600, fill: s.active ? c : P.dim, role: "detail" });
        });
    }

    /**
     * (1.3.6) A lock's key (a Control key on a gateway's lock, e.g. a Yeelock): what it says - locked,
     * unlocked, jammed or unknown, and its battery - and the two presses unlocking asks for.
     *
     * Unlock and open are pressed twice within UNLOCK_WINDOW_MS: the first press shows "Press again to
     * unlock" for the window and (with a ZIGMon that arms it, feature "unlock-twice") tells ZIGMon, which
     * unlocks only on the second; the second press within the window is the real one. With an older
     * ZIGMon the first press sends nothing at all. Locking is one press.
     */
    const UNLOCK_WINDOW_MS = 1500;
    /** The actions of a lock that open it - the ones pressed twice. */
    const UNLOCKS = ["unlock", "open"];
    const isUnlock = (a) => UNLOCKS.includes(a);
    /** The lock's state in one word: ZIGMon's lock_state (1.3.6), else its on (on = unlocked). */
    function lockState(st) {
        const w = st?.attrs.lock_state;
        if (w === "locked" || w === "unlocked" || w === "jammed" || w === "unknown")
            return w;
        if (st?.attrs.jammed === true)
            return "jammed";
        return st?.on === true ? "unlocked" : st?.on === false ? "locked" : "unknown";
    }
    const LOCK_WORDS = { locked: "Locked", unlocked: "Unlocked", jammed: "Jammed", unknown: "Unknown" };
    /** The battery, as a key says it ("87%"), or "" when the lock does not say. */
    function lockBattery(st) {
        const b = typeof st?.battery === "number" ? st.battery : typeof st?.attrs.battery === "number" ? st.attrs.battery : null;
        return b === null || !Number.isFinite(b) ? "" : Math.max(0, Math.min(100, Math.round(b))) + "%";
    }
    /** What a lock's key shows: the word, the battery beside it, and whether that battery is low (≤ 20 %). */
    function lockFace(st) {
        const state = lockState(st);
        const battery = lockBattery(st);
        return { state, word: LOCK_WORDS[state], battery, low: battery !== "" && parseInt(battery, 10) <= 20 };
    }
    /** Whether this item is a lock whose unlock this deck may ask: its own grant of "unlock", where ZIGMon says one. */
    function unlockGranted(it, action) {
        const g = it.act?.[action];
        return g ? g.allowed : it.allowed;
    }
    /**
     * The two presses: press() says what this press is - "arm" (the first: show the prompt, the window
     * starts) or "confirm" (the second, within the window). A press after the window arms again.
     */
    class DoublePress {
        onExpire;
        windowMs;
        now;
        armedAt = null;
        timer = null;
        constructor(onExpire = () => undefined, windowMs = UNLOCK_WINDOW_MS, now = Date.now) {
            this.onExpire = onExpire;
            this.windowMs = windowMs;
            this.now = now;
        }
        get armed() {
            return this.armedAt !== null && this.now() - this.armedAt <= this.windowMs;
        }
        press() {
            const t = this.now();
            if (this.armedAt !== null && t - this.armedAt <= this.windowMs) {
                this.reset();
                return "confirm";
            }
            this.armedAt = t;
            if (this.timer)
                clearTimeout(this.timer);
            this.timer = setTimeout(() => {
                this.timer = null;
                this.armedAt = null;
                this.onExpire();
            }, this.windowMs);
            this.timer.unref?.();
            return "arm";
        }
        reset() {
            this.armedAt = null;
            if (this.timer)
                clearTimeout(this.timer);
            this.timer = null;
        }
    }

    /**
     * (1.3.6, ZIGMon 5.63) A switch's way to off, on its key: ZIGMon tells when a light or socket goes
     * off by itself (off_due / off_total / off_by - a sensor rule's "then wait", an "on for N" timer,
     * the socket's own auto-off), or that a rule will once its sensor clears (off_held / off_held_wait).
     * Drawn over whatever the key's look drew, so every look and every action that shows a switch
     * gets it alike:
     *  - the frame: the key's border as a countdown - the part still to go in the key's colour,
     *    swept away clockwise from the top centre, the part gone a faint track; "held" is the whole
     *    frame with a small hourglass on a tab at the top;
     *  - the time: "0:12" on that tab (and the hourglass's wait, "0:15", while held).
     * Each of the two may be switched off per key (or for every key); with both off nothing changes.
     * The plugin counts down by itself from off_due - ZIGMon sends nothing more until it changes.
     *
     * (after ZIGMon 5.63) off_by "sensor" with off_est: an estimate - a rule that switches it off when
     * its motion sensor clears by itself, from the sensor's hold time (as it says it, or as ZIGMon
     * learned it) after its last motion: the same frame, the time as "≈0:42"; once the estimate has run
     * out (the sensor late, somebody still there) it is "held" with off_held_wait. A held light with no
     * wait of its own (0) shows the hourglass alone, never a "0:00" that does not move.
     */
    /** The border the countdown runs round: the 144-px key's own frame (x 3..141, corners of 20). */
    const E = 3, R = 20;
    /**
     * A frame as one path from the top centre, ANTI-clockwise round the key: a dash of length L from
     * its start is the part from the clock hand (swept clockwise) back up to twelve.
     */
    function framePath(e, r) {
        const a = e, b = 144 - e, c = 72;
        return `M${c} ${a}H${a + r}A${r} ${r} 0 0 0 ${a} ${a + r}V${b - r}A${r} ${r} 0 0 0 ${a + r} ${b}H${b - r}`
            + `A${r} ${r} 0 0 0 ${b} ${b - r}V${a + r}A${r} ${r} 0 0 0 ${b - r} ${a}Z`;
    }
    const EDGE = { e: E, r: R, width: 3.5 };
    const RINGS = {
        outline: { e: 8, r: 26, width: 9, own: /<rect x="8" y="8" width="128" height="128" rx="26" fill="none"[^>]*\/>/g },
    };
    function num(v) {
        return typeof v === "number" && Number.isFinite(v) ? v : null;
    }
    /** The countdown in a state (ZIGMon 5.63), only while the switch is on and the time still to come. */
    function countdownOf(st, now) {
        if (!st || st.on !== true)
            return null;
        const a = st.attrs ?? {};
        const due = num(a.off_due);
        const est = a.off_est === true;
        if (due !== null) {
            // an estimate run out: still on, so held - for its rule's own wait once the sensor clears
            if (due <= now)
                return est ? { held: true, wait: Math.max(0, num(a.off_held_wait) ?? 0) } : null;
            // (a total of nothing, from any ZIGMon: what is left, so the frame drains rather than stays full)
            const t = num(a.off_total);
            const total = Math.max(1, t !== null && t > 0 ? t : due - now);
            return est ? { due, total, by: typeof a.off_by === "string" ? a.off_by : "", est: true } : { due, total, by: typeof a.off_by === "string" ? a.off_by : "" };
        }
        if (a.off_held === true)
            return { held: true, wait: Math.max(0, num(a.off_held_wait) ?? 0) };
        return null;
    }
    /** How much of the frame is left: 1 at the start, 0 when it goes off. */
    function frameFraction(cd, now) {
        if ("held" in cd)
            return 1;
        return Math.max(0, Math.min(1, (cd.due - now) / cd.total));
    }
    /** "0:12", "4:05", "1:02:03" - what is left ("≈0:42" when it is an estimate); a held light's own
     * wait the same way - none when it has none (it goes off as the sensor clears: a "0:00" would never move). */
    function countdownText(cd, now) {
        if ("held" in cd)
            return cd.wait > 0 ? countdown(cd.wait) : "";
        return (cd.est ? "≈" : "") + countdown(cd.due - now);
    }
    /** The looks drawn on a light ground or filled with the key's colour: the track and tab in dark ink. */
    const LIGHT_GROUND = new Set(["light", "pastel", "note"]);
    const FILLED = new Set(["fill", "aurora", "wave", "sign"]);
    /** The tab's place for a look whose top centre holds something of its own: its name from the very top
     * (then the top right corner, the name being centred), or a band along the top (then the bottom edge). */
    const TAB_BOTTOM = new Set(["tab", "namebar", "marquee"]);
    const TAB_CORNER = new Set(["tworows", "halves", "glow", "ticker"]);
    /** Where the tab goes on a look. */
    function tabPlace(theme) {
        return TAB_BOTTOM.has(theme ?? "") ? "bottom" : TAB_CORNER.has(theme ?? "") ? "corner" : "top";
    }
    /**
     * A key's SVG with its countdown over it. The original is kept whole (wrapped as it is), so a look
     * draws exactly what it drew; nothing is added when neither part is shown.
     */
    function withCountdown(svg, cd, o) {
        if (!cd || (!o.show.frame && !o.show.text))
            return svg;
        const ring = RINGS[o.theme ?? ""] ?? EDGE;
        let inner = svg.replace(/^<svg[^>]*>/, "").replace(/<\/svg>$/, "");
        // the look's own border goes where the countdown takes its place
        if (o.show.frame && ring.own)
            inner = inner.replace(ring.own, "");
        const head = svg.match(/^<svg[^>]*>/)?.[0] ?? `<svg xmlns="http://www.w3.org/2000/svg" width="144" height="144" viewBox="0 0 144 144">`;
        const light = LIGHT_GROUND.has(o.theme ?? "");
        const filled = FILLED.has(o.theme ?? "");
        const acc = colourOf(o.accent) ?? o.accent;
        // the colour still to go: the key's own, white on a key filled with it, ink on paper
        const ink = filled ? X.white : light ? X.ink : acc;
        let out = "";
        let tag = "";
        if (o.show.frame) {
            const f = frameFraction(cd, o.now);
            const d = framePath(ring.e, ring.r);
            const len = 4 * (144 - 2 * ring.e - 2 * ring.r) + 2 * Math.PI * ring.r;
            const left = f * len;
            tag = ` data-left="${n(left)}" data-len="${n(len)}"`;
            if (ring.own) {
                // the look's own track: its colour, faint, as it draws a level
                out += `<path d="${d}" fill="none" stroke="${ink}" stroke-opacity="0.22" stroke-width="${ring.width}"/>`;
            }
            else {
                // the track: what is gone, faint - over the look's own frame, which it covers
                out += `<path d="${d}" fill="none" stroke="${light ? X.paperLine : P.bg}" stroke-opacity="${light ? 1 : 0.85}" stroke-width="5"/>`;
                out += `<path d="${d}" fill="none" stroke="${light ? X.ink : P.line}" stroke-opacity="${light ? 0.18 : 1}" stroke-width="2"/>`;
            }
            if (left >= len - 0.01) {
                out += `<path d="${d}" fill="none" stroke="${ink}" stroke-width="${ring.width}"/>`;
            }
            else if (left > 0.5) {
                out += `<path d="${d}" fill="none" stroke="${ink}" stroke-width="${ring.width}" stroke-linecap="round" stroke-dasharray="${n(left)} ${n(len)}"/>`;
            }
        }
        out += tab(cd, o, ink, light, filled);
        return head + inner + `<g class="countdown"${tag}>${out}</g></svg>`;
    }
    /** The tab at the frame's top centre (or bottom): the hourglass while held, the time when shown. */
    function tab(cd, o, ink, light, filled) {
        const held = "held" in cd;
        const words = o.show.text ? countdownText(cd, o.now) : "";
        if (!held && !words)
            return "";
        // (at most 130 %: bigger, it would reach what the look has below and beside it)
        const k = Math.max(0.6, Math.min(1.3, o.scale ?? 1));
        const size = 11.5 * k;
        const glyph = held ? 11 * k : 0;
        // the words' width in Segoe UI semibold digits (tabular: every digit alike), the colon narrower
        const tw = [...words].reduce((w, ch) => w + (ch === ":" ? 0.3 : ch === "≈" ? 0.5 : 0.56) * size, 0);
        const pad = 7, gap = held && words ? 3 : 0;
        const w = Math.max(held && !words ? 22 : 34, pad * 2 + glyph + gap + tw);
        // 14 px at 100 %: inside the 14 px margin every look keeps at its top
        const h = 14 * k;
        const place = o.place ?? tabPlace(o.theme);
        let x = place === "corner" ? 144 - 14 - w : 72 - w / 2;
        // taller than that margin (a bigger time): moved clear of the icon at the top left, as far as the right allows
        if (place === "top" && h > 14.5)
            x = Math.min(144 - 14 - w, Math.max(x, 64));
        const y = place === "bottom" ? 144 - h : 0;
        const ground = light ? X.paper : filled ? P.bg : P.bg;
        let g = `<rect x="${n(x)}" y="${n(y)}" width="${n(w)}" height="${n(h)}" rx="${n(h / 2)}" fill="${ground}" fill-opacity="${light ? 1 : 0.92}"`
            + ` stroke="${ink}" stroke-opacity="${light ? 0.5 : 0.6}" stroke-width="1.2"/>`;
        let cx = x + pad;
        if (held) {
            g += icon$1("hourglass", cx - 1, y + (h - glyph) / 2, glyph, ink, 2.2);
            cx += glyph + gap;
        }
        if (words) {
            g += `<text x="${n(cx + tw / 2)}" y="${n(y + h / 2 + size * 0.36)}" font-family="Segoe UI, Inter, Arial, sans-serif" font-size="${n(size)}" font-weight="700"`
                + ` fill="${light ? X.ink : P.text}" text-anchor="middle"${roleAttr()}>${esc(words)}</text>`;
        }
        return g;
    }

    /** (1.3.6) A Control key with "Long press: on for N minutes": held this long, it starts (or calls off) ZIGMon's timer. */
    const LONG_PRESS_MS = 600;
    /** (1.3.2) A TV key held down: sent again after this long, then every TV_REPEAT_MS until it is let go. */
    const TV_REPEAT_DELAY_MS = 450;
    const TV_REPEAT_MS = 200;
    /** (1.3) Reading and Computed: one face, one model, one strip - a computed value is drawn exactly as a reading. */
    function readsLike(kind) {
        return kind === "reading" || kind === "computed";
    }
    /** (1.3) The summaries' kinds: they only tell, so a Control key is not offered them. */
    const SUMMARY_KINDS = new Set(["power", "security", "heatgroup", "openings", "batteries", "zigbee", "room", "sms", "alerts", "energy", "gateways", "radio"]);
    /** Which items fit which action, for the property inspector's picker. */
    function fits(kind, it) {
        switch (kind) {
            case "control":
                return it.actions.length > 0 && it.kind !== "status" && !SUMMARY_KINDS.has(it.kind);
            case "reading":
                // (1.3) and what is on or off: a scene (as it leaves things, or not), a rule, a group, a switch
                // (1.3) a computed value is Computed's, picked by its builder, not one of hundreds in this list
                return it.kind !== "status" && it.kind !== "calc" && (it.state.value !== null || it.state.on !== null || it.kind === "scene" || it.kind === "reading" || it.kind === "sensor" || it.attrs.some((a) => a.type === "number"));
            case "thermostat":
                return it.kind === "thermostat" || it.cap === "climate";
            case "dimmer":
                return it.kind === "dimmer" || it.kind === "light" || it.cap === "dim";
            case "blinds":
                return it.kind === "cover" || it.cap === "cover";
            case "scene":
                return it.actions.includes("run") || ["scene", "sequence", "group", "rule", "schedule", "message", "system"].includes(it.kind);
            case "status":
                return it.kind === "status" || it.cap === "status";
            // (1.3, ZIGMon 5.59.4)
            case "power":
            case "security":
            case "heatgroup":
            case "away":
            case "openings":
            case "batteries":
            case "zigbee":
            case "room":
            case "sms":
            case "alerts":
            case "energy":
            case "gateways":
            case "radio":
            case "smoke":
                return it.kind === kind;
            case "timer":
                return it.cap === "switch" && (it.actions.includes("timer") || it.actions.includes("toggle"));
            case "computed":
                return it.kind === "calc" && !!it.calc;
            // (1.3.2) the TV actions: a TV
            case "tvpower":
            case "tvkey":
            case "tvapp":
            case "tvremote":
                return it.kind === "tv";
        }
    }
    const NOT_CHOSEN = {
        control: "Pick what it switches",
        reading: "Pick a reading",
        thermostat: "Pick a thermostat",
        dimmer: "Pick a light",
        blinds: "Pick the blinds",
        scene: "Pick a scene",
        status: "Pick what to watch",
        power: "", security: "", heatgroup: "", away: "", openings: "", batteries: "", zigbee: "", sms: "",
        alerts: "", energy: "", gateways: "", radio: "", smoke: "",
        timer: "Pick a switch",
        room: "Pick a room",
        computed: "Pick a value",
        tvpower: "Pick a TV", tvkey: "Pick a TV", tvapp: "Pick a TV", tvremote: "Pick a TV",
    };
    const LAYOUT_OF = {
        control: "control", reading: "reading", thermostat: "thermostat", dimmer: "dimmer", blinds: "blinds", scene: "control", status: "control",
        power: "power", security: "summary", heatgroup: "summary", away: "summary", openings: "summary", batteries: "summary", zigbee: "summary",
        timer: "timer", room: "room", sms: "summary", computed: "reading", alerts: "summary", energy: "summary", gateways: "summary", radio: "summary", smoke: "summary",
        tvpower: "summary", tvkey: "summary", tvapp: "summary", tvremote: "summary",
    };
    /** (1.3) A summary ZIGMon has none of here: why, in its words. */
    const NONE_HERE = {
        heatgroup: ["no heated room", "in ZIGMon"],
        away: ["no heated room", "in ZIGMon"],
        openings: ["no window or door", "sensor reports yet"],
        smoke: ["no smoke detector", "reports yet"],
        batteries: ["no device", "reports a battery"],
        sms: ["SMS is not set up", "or not allowed here"],
        computed: ["ZIGMon computes", "no such value now"],
    };
    const STATUS_LOOK = {
        "status:alerts": { label: "Alerts", icon: "bell", count: "crit" },
        "status:blocked": { label: "Blocked addresses", icon: "wall", count: "warn" },
        "status:proxy": { label: "Proxy", icon: "globe", count: null },
        "status:health": { label: "Health", icon: "heart", count: null },
        "status:gateway": { label: "Zigbee gateway", icon: "router", count: null },
        // (1.3, ZIGMon 5.59.4) also on a ZIGMon status key
        "status:security": { label: "Network security", icon: "shield", count: "crit" },
        "status:zigbee": { label: "Zigbee network", icon: "mesh", count: null },
        "status:sms": { label: "Text messages", icon: "message", count: null },
    };
    /** The modes of a heated room as the dashboard words them. */
    const MODE_WORDS = {
        plan: "Plan", comfort: "Comfort", eco: "Eco", night: "Night", max: "Max", off: "Off", manual: "By hand",
    };
    /** How long a press that shows a thermostat's details keeps them on the key. */
    const DETAILS_MS = 3000;
    /** The actions that do something - the hold switch is theirs; Reading and ZIGMon status only look. */
    function acts(kind) {
        return !readsLike(kind) && kind !== "status" && kind !== "power" && kind !== "openings" && kind !== "batteries" && kind !== "zigbee" && kind !== "energy" && kind !== "gateways" && kind !== "radio" && kind !== "smoke";
    }
    /** (1.3) The new actions that only look: a press asks again, as a Reading's does. */
    function looksOnly(kind) {
        return kind === "power" || kind === "openings" || kind === "batteries" || kind === "zigbee" || kind === "smoke";
    }
    /** "14:30" for a unix time, on this computer's clock. */
    function clockOf(unix) {
        const d = new Date(unix * 1000);
        return String(d.getHours()).padStart(2, "0") + ":" + String(d.getMinutes()).padStart(2, "0");
    }
    function formatNumber(v, decimals) {
        return decimals >= 0 ? v.toFixed(decimals) : String(Math.round(v * 100) / 100);
    }
    /** (1.2) How long after the last "Next mode" press the mode it reached is sent. */
    const CYCLE_SETTLE_MS = 1200;
    /** (1.3.4) How long a lock's key waits, drawn as working, for its new state before it shows the last one known again. */
    const BUSY_TIMEOUT_MS = 25_000;
    /** (1.3.4) Where a command leaves a lock: true unlocked, false locked, null not known (toggle of an unknown state, refresh...). */
    function busyTarget(action, from) {
        if (action === "unlock" || action === "open" || action === "on")
            return true;
        if (action === "lock" || action === "off" || action === "close")
            return false;
        if (action === "toggle" && from !== null)
            return !from;
        return null;
    }
    /** (1.3) The value after `cur` among `values`, going round only the chosen ones (a comma list) when some
     * of them are the item's; all of them otherwise, as before. */
    function nextInRing(values, cur, only) {
        const chosen = (only ?? "").split(",").filter((w) => w && values.includes(w));
        const i = values.indexOf(cur);
        if (chosen.length === 0)
            return values[(i + 1) % values.length];
        for (let k = 1; k <= values.length; k++) {
            const v = values[(Math.max(i, -1) + k + values.length) % values.length];
            if (chosen.includes(v) && (v !== cur || chosen.length === 1))
                return v;
        }
        return chosen[0];
    }
    class ActionView {
        kind;
        hub;
        surface;
        settings;
        press = null;
        toast = null;
        /** (1.3.6) A lock's unlock: the two presses it asks for. */
        unlockGate = null;
        toastTimer = null;
        holdProgress = null;
        flash = null;
        flashTimer = null;
        dial;
        lastImage = "";
        lastFeedback = "";
        disposed = false;
        /** (1.1) The details card a press shows on a thermostat, until then. */
        detailsUntil = 0;
        detailsTimer = null;
        /** The previews draw the key as another look, or lit / unlit. */
        themeOverride = null;
        /** (1.4.3) A heating look drawn for the property inspector's previews, whatever the key is set to. */
        heatOverride = null;
        forced = null;
        /** (1.3.3) A Light's dial: what it turns now (a push set to "cycle" moves it on), and the attribute a turn went to. */
        lightDialNow = null;
        dialKey = null;
        /** A look other than Classic was drawn on this dial's strip: Classic must put its colours back. */
        styledStrip = false;
        /** (1.3) Text sizes other than 100 % were sent to this dial's strip: going back, the layout's own are sent once. */
        sizedStrip = false;
        /** (1.2) "Next mode" pressed round: the mode stepped to so far, shown at once and sent only once
         * the presses stop - going round to Max no longer switches the room through Off on the way. */
        cycle = null;
        cycleTimer = null;
        /** (1.4.2) Pick, hold to set: the mode offered on the key, until when, and a press of the key held to set it. */
        pick = null;
        pickTimer = null;
        pickHold = null;
        /** The press that put the mode on the key: let go, it does nothing more. */
        pickOpening = false;
        /** (1.3) House power's span as the dial set it (until the key is set up again). */
        spanTurned = null;
        /** (1.3) The Timer's minutes as the dial set them. */
        minutesTurned = null;
        /** (1.3) A timer's whole length, by its off_at, so its ring drains from full. */
        timerLength = new Map();
        timerStarted = null;
        /** (1.3) A countdown ticking on the key, once a second. */
        ticker = null;
        /** (1.3) The Room dial's member scrolled to. */
        memberAt = 0;
        /** (1.3.5) The inspector's icon picker: the key drawn with another icon (null = Automatic) for its preview. */
        glyphOverride = undefined;
        /** (1.3.2) A TV key held down, sent again and again; a TV dial's volume steps still to send. */
        repeatWait = null;
        repeatTimer = null;
        /** (1.3.6) A press waiting to see whether it is a long one (Long press: on for N minutes). */
        longWait = null;
        longShort = null;
        volSteps = 0;
        volBusy = false;
        /** (1.3.4) A lock's command on its way: the state it was in, the one it goes to, whether ZIGMon answered. */
        busy = null;
        busyTimer = null;
        /** (1.3.4) How long the key waits for the new state (tests shorten it). */
        busyMs = BUSY_TIMEOUT_MS;
        /** (1.3.4) When this key's last press was taken (Ignore repeated presses). */
        lastPressAt = Number.NEGATIVE_INFINITY;
        /** (1.3.6) A key set to open its window in the desktop app follows the app's "open" file while it is shown. */
        unlistenOpen = null;
        /** Power & cost: today's kWh and cost shown (a press), else the power now. */
        energyToday = false;
        /** Gateway health: the problem gateways shown one by one since a press, and the timer stepping them. */
        gwShow = null;
        constructor(kind, hub, surface, settings) {
            this.kind = kind;
            this.hub = hub;
            this.surface = surface;
            this.settings = normalizeAction(settings);
            this.dial = new DialAccumulator((delta) => this.sendDelta(delta));
            if (surface.controller === "Encoder")
                void surface.setTriggerDescription?.(this.triggers());
            this.syncOpenListen();
        }
        /** (1.3.6) Whether this key opens a window of the desktop app (its own choice; off unless chosen). */
        opensAppWindow() {
            return this.settings.onPress === "app" && opensApp(this.kind);
        }
        syncOpenListen() {
            const want = !this.disposed && this.opensAppWindow();
            if (want && !this.unlistenOpen)
                this.unlistenOpen = listenOpen(() => { if (!this.disposed)
                    this.draw(); });
            else if (!want && this.unlistenOpen) {
                this.unlistenOpen();
                this.unlistenOpen = null;
            }
        }
        /** (1.3.6) A press that opens (or closes) the key's window in the desktop app; false when the key does what it always did. */
        appPress() {
            if (!this.opensAppWindow())
                return false;
            const uri = appPressUri(this.kind, this.settings, this.itemId());
            if (!uri) {
                void this.surface.showAlert();
                this.showToast("No TV", "pick the TV first", "warn");
                return true;
            }
            if (!launchApp()) {
                void this.surface.showAlert();
                this.showToast("Not here", "the app opens on Windows", "warn");
            }
            return true;
        }
        // ------------------------------------------------------------------ HubView
        ids() {
            const id = this.itemId();
            if (!id)
                return [];
            // (1.3) a Room dial watches the member it shows as well
            const m = this.kind === "room" && this.surface.controller === "Encoder" ? this.member() : null;
            return m ? [id, m.item.id] : [id];
        }
        /** The item this key shows: (1.3) a new action's fixed summary or SMS mode's item, else the one picked. */
        itemId() {
            return isExtraKind(this.kind) ? itemFor(this.kind, this.settings) : this.settings.item;
        }
        refresh() {
            if (this.disposed)
                return;
            this.draw();
        }
        setSettings(s) {
            const before = this.itemId();
            this.settings = normalizeAction(s);
            this.syncOpenListen();
            if (this.busy && this.busy.id !== this.itemId())
                this.endBusy();
            this.dial.cancel();
            this.spanTurned = null;
            this.minutesTurned = null;
            // a new item, or a graph of another span: the hub asks again (it only restarts the wait for a new item)
            if (before !== this.itemId() || this.series().length)
                this.hub.resubscribe();
            if (this.surface.controller === "Encoder")
                void this.surface.setTriggerDescription?.(this.triggers());
            this.draw(true);
        }
        dispose() {
            this.disposed = true;
            this.syncOpenListen();
            this.press?.cancel();
            this.dial.cancel();
            if (this.toastTimer)
                clearTimeout(this.toastTimer);
            if (this.flashTimer)
                clearTimeout(this.flashTimer);
            if (this.detailsTimer)
                clearTimeout(this.detailsTimer);
            if (this.cycleTimer)
                clearTimeout(this.cycleTimer);
            this.closePick();
            this.unlockGate?.reset();
            if (this.busyTimer)
                clearTimeout(this.busyTimer);
            this.busyTimer = null;
            this.busy = null;
            if (this.ticker)
                clearInterval(this.ticker);
            this.ticker = null;
            this.stopGateways();
            if (this.longWait)
                clearTimeout(this.longWait);
            this.longWait = null;
            this.longShort = null;
            this.cycle = null;
            this.stopRepeat();
            this.volSteps = 0;
        }
        /** (1.1) The series this key draws, for the hub to ask ZIGMon for. */
        series() {
            const id = this.itemId();
            if (!id || (!readsLike(this.kind) && this.kind !== "thermostat" && this.kind !== "power" && this.kind !== "energy"))
                return [];
            // (1.4.3) a heating look draws the temperature behind, whatever the key's own Graph says
            return this.info().graph || this.heatLook() ? [{ id, span: this.span() }] : [];
        }
        span() {
            if (this.kind === "energy")
                return 3600; // Power & cost: the last hour, minute by minute
            return this.spanTurned ?? this.settings.span ?? 86400;
        }
        // ------------------------------------------------------------------ the item
        get item() {
            return this.hub.item(this.itemId());
        }
        get st() {
            const st = this.hub.state(this.itemId());
            const c = this.cycle;
            if (!st || !c || c.id !== this.itemId())
                return st;
            // the mode stepped to, until it is sent and ZIGMon says where the room is
            return { ...st, attrs: { ...st.attrs, [c.attr]: c.value, by_hand: false } };
        }
        /** Hold to confirm: when ZIGMon asks for it, or when this key's own switch says so. */
        needsHold(it) {
            return !!it && (it.hold || (this.settings.hold === true && acts(this.kind)));
        }
        // ------------------------------------------------------------------ the look
        get theme() {
            return this.themeOverride ?? this.settings.theme ?? "classic";
        }
        /** What this key shows (each choice on unless switched off; a thermostat's graph off unless switched on). */
        info() {
            const s = this.settings;
            return {
                icon: s.showIcon ?? true, name: s.showName ?? true, room: s.showRoom ?? true, state: s.showState ?? true, detail: s.showDetail ?? true,
                mode: s.showMode ?? true, graph: s.showGraph ?? this.kind !== "thermostat", battery: s.showBattery ?? true,
                scale: s.showScale ?? false, target: s.showTarget ?? ALL_INFO.target,
            };
        }
        /** Nothing chosen beyond 1.0's settings: Classic draws exactly as 1.0 did. */
        plain() {
            const s = this.settings;
            if (this.theme !== "classic" || s.accent || s.accentOff || s.nameFit || s.span)
                return false;
            for (const k of ["showIcon", "showName", "showState", "showDetail", "showMode", "showGraph", "showBattery", "showScale", "showTarget"])
                if (s[k] !== undefined)
                    return false;
            return !(s.label && !readsLike(this.kind));
        }
        classicOpts() {
            const ts = this.textScale();
            if (this.plain())
                return ts ? { ts } : {};
            return { info: this.info(), accent: this.accentOverride(), fit: this.settings.nameFit ?? "cut", offAccent: this.offOverride(), ...(ts ? { ts } : {}) };
        }
        /** (1.3) The size of each kind of text: this key's own, else its action type's default; undefined when all are 100 %. */
        textScale() {
            const t = textScaleOf(this.settings, this.hub.sizeDefaults?.(this.kind));
            return unscaled(t) ? undefined : t;
        }
        /** (1.3) The size of each element (icon, badges, graph, gauge, level bar): this key's own, else its type's default; undefined when all are 100 %. */
        elemScale() {
            const e = elemScaleOf(this.settings, this.hub.sizeDefaults?.(this.kind));
            return elemsUnscaled(e) ? undefined : e;
        }
        /**
         * (1.3) The elements this key draws in its look, lit and unlit - the inspector shows a size row for
         * each (the badges always: every look draws them when the key is locked, offline or held).
         */
        elems() {
            if (this.notice())
                return [];
            const keep = this.forced;
            try {
                const got = new Set(["badges"]);
                for (const f of [null, "on", "off"]) {
                    this.forced = f;
                    for (const r of elemsDrawn(() => this.keyImage()))
                        got.add(r);
                }
                return ["icon", "badges", "graph", "meter", "bar"].filter((r) => got.has(r));
            }
            finally {
                this.forced = keep;
            }
        }
        /** The On colour the user chose (by name, or their own #RRGGBB); none = the item's own. */
        accentOverride() {
            return colourOf(this.settings.accent);
        }
        /** (1.3) The Off colour the user chose; none = the look's own off style. */
        offOverride() {
            return colourOf(this.settings.accentOff);
        }
        nameFit() {
            return this.settings.nameFit ?? (this.theme === "classic" ? "cut" : "fit");
        }
        // ------------------------------------------------------------------ drawing
        /** A notice instead of the item: not connected, pairing, switched off, not approved... */
        notice() {
            const ph = this.hub.currentPhase;
            const code = this.hub.pairCode;
            if (code)
                return { pair: code };
            switch (ph) {
                case "setup":
                case "unpaired":
                    return { icon: "zigmon", title: "Connect", lines: ["to ZIGMon in this", "key's settings"], tone: "info" };
                case "pairing":
                    return { icon: "hourglass", title: "Pairing…", lines: ["asking ZIGMon"], tone: "info" };
                case "cert":
                    return { icon: "shieldAlert", title: "Certificate", lines: ["check it in the", "key's settings"], tone: "warn" };
                case "off":
                    return { icon: "lock", title: "Switched off", lines: ["allow it in ZIGMon", "Settings → Stream Deck"], tone: "warn" };
                case "revoked":
                    return { icon: "unlink", title: "Disconnected", lines: ["pair again in the", "key's settings"], tone: "crit" };
                case "denied":
                    return { icon: "close", title: "Denied", lines: ["ZIGMon refused", "this Stream Deck"], tone: "crit" };
                case "connecting":
                    if (!this.item)
                        return { icon: "refresh", title: "Connecting…", lines: [], tone: "muted" };
                    break;
                case "offline":
                    return { icon: "wifiOff", title: "ZIGMon offline", lines: ["reconnecting…"], tone: "crit" };
            }
            if (this.hub.deckIsApproved(this.surface.deckId) === false) {
                return { icon: "deck", title: "Approve deck", lines: ["in ZIGMon →", "Settings → Stream Deck"], tone: "warn" };
            }
            // (1.3) the new actions need a ZIGMon that offers them; an older one is never asked
            if (isExtraKind(this.kind) && ph === "online" && this.hub.supports) {
                for (const f of needs(this.kind))
                    if (this.hub.supports(f) === false)
                        return { icon: "download", title: "Needs ZIGMon", lines: [needsWords(this.kind)], tone: "warn" };
            }
            // (1.3) Computed, likewise: a ZIGMon whose hello does not say "calc" computes nothing
            if (this.kind === "computed" && ph === "online" && this.hub.supports) {
                for (const f of CALC_NEEDS)
                    if (this.hub.supports(f) === false)
                        return { icon: "download", title: "Needs ZIGMon", lines: [NEEDS_ZIGMON + " or newer"], tone: "warn" };
            }
            if (!this.itemId())
                return { icon: "search", title: "Choose", lines: [NOT_CHOSEN[this.kind]], tone: "muted" };
            if (!this.item)
                return { icon: "search", title: "Not found", lines: NONE_HERE[this.kind] ?? ["ZIGMon does not", "show it to this deck"], tone: "muted" };
            // (1.3.2) a TV key or app key with nothing chosen yet
            if (this.kind === "tvkey" && !this.settings.tvKey)
                return { icon: "remote", title: "Choose", lines: ["Pick a key"], tone: "muted" };
            if (this.kind === "tvapp" && !this.settings.tvApp)
                return { icon: "apps", title: "Choose", lines: ["Pick an app"], tone: "muted" };
            return null;
        }
        draw(force = false) {
            this.settleBusy();
            const n = this.notice();
            if (this.surface.controller === "Encoder") {
                const layout = LAYOUT_OF[this.kind];
                let fb;
                if (n && "pair" in n)
                    fb = pairFeedback(layout, n.pair);
                else if (n)
                    fb = noticeFeedback(layout, n.title, n.lines.join(" "), n.tone === "ok" ? "info" : n.tone);
                // (1.3) the strip's pictures at the elements' sizes
                else
                    fb = withGlyph(this.glyphChoice(), () => withFactors(this.elemScale(), () => this.feedback()));
                if (!n)
                    fb = this.styleStrip(fb, layout);
                else if (this.styledStrip)
                    fb = this.unstyleStrip(fb, layout);
                if (!n && this.detailsUntil > Date.now() && this.kind === "thermostat") {
                    const d = this.detailRows();
                    fb = { ...fb, value: { value: d[0][1], color: P.text } };
                    if ("name" in fb)
                        fb.name = { value: d.slice(1, 3).map((r) => r[1]).filter((v) => v && v !== "—").join(" · ") };
                }
                const pk = n ? null : this.pickModel();
                if (pk) {
                    fb = { ...fb, value: { value: pk.word, color: modeColour(pk.value) } };
                    if ("name" in fb)
                        fb.name = { value: pk.held !== null && pk.held > 0 ? (pk.held >= 1 ? "Set ✓" : "Keep holding…") : "Hold to set · " + Math.ceil(pk.left * this.pickSeconds()) + " s" };
                }
                if (this.toast && this.toast.until > Date.now()) {
                    fb = { ...fb, value: { value: this.toast.title, color: this.toast.tone === "ok" ? P.ok : this.toast.tone === "warn" ? P.warn : P.crit } };
                    if ("name" in fb)
                        fb.name = { value: this.toast.line };
                }
                if (this.holdProgress !== null && "art" in fb && (layout === "control" || layout === "dimmer")) {
                    fb.art = holdArt(176, 30, this.holdProgress, lookFor(this.item?.kind ?? "", "").accent);
                    fb.value = { value: this.holdProgress >= 1 ? "Confirmed" : "Hold…", color: P.text };
                }
                else if (this.holdProgress !== null) {
                    fb.value = { value: this.holdProgress >= 1 ? "Confirmed" : "Hold… " + Math.round(this.holdProgress * 100) + "%", color: P.text };
                }
                fb = this.sizeStrip(fb, layout);
                const key = JSON.stringify(fb);
                if (force || key !== this.lastFeedback) {
                    this.lastFeedback = key;
                    void this.surface.setFeedback(fb);
                }
                this.syncTicker(!n);
                return;
            }
            let svg;
            if (n && "pair" in n)
                svg = renderPair(n.pair);
            else if (n)
                svg = renderNotice(n);
            else
                svg = this.countdownOver(this.keyImage());
            if (!n && this.detailsUntil > Date.now() && this.kind === "thermostat")
                svg = renderDetails(this.item?.name ?? "", this.detailRows(), this.accent());
            const pm = n ? null : this.pickModel();
            if (pm)
                svg = renderPick(pm);
            if (this.holdProgress !== null && !pm)
                svg = renderHold(svg, this.holdProgress, this.accent());
            else if (this.toast && this.toast.until > Date.now())
                svg = renderToast(svg, this.toast.title, this.toast.line, this.toast.tone, this.toast.icon);
            // (1.3.6) its window open in the desktop app: a small mark in the corner
            if (!n && this.opensAppWindow() && appOpenNow(this.kind, this.settings, this.itemId(), openWindows()))
                svg = openMark(svg);
            const img = dataUri(svg);
            if (force || img !== this.lastImage) {
                this.lastImage = img;
                void this.surface.setImage(img);
            }
            this.syncTicker(!n);
        }
        /** (1.3) A timer counting down redraws its key every second; none, no ticking. */
        syncTicker(shown) {
            const want = shown && !this.disposed && this.counting();
            if (want && !this.ticker) {
                this.ticker = setInterval(() => this.draw(), 1000);
                this.ticker.unref?.();
            }
            else if (!want && this.ticker) {
                clearInterval(this.ticker);
                this.ticker = null;
            }
        }
        /** (1.3) Whether a way back to off is pending on this key's switch (its off_at is still to come).
         * (1.3.6) Or a countdown is drawn on the key (ZIGMon 5.63's off_due): redrawn each second while it runs. */
        counting() {
            const cd = this.surface.controller === "Keypad" ? this.countdownNow() : null;
            if (cd && "due" in cd) {
                const show = this.countdownShow();
                if (show.frame || show.text)
                    return true;
            }
            if (this.kind !== "timer" && this.kind !== "control")
                return false;
            const st = this.st;
            const t = st && typeof st.attrs.off_at === "number" ? st.attrs.off_at : null;
            return t !== null && t > Date.now() / 1000 && st.on !== false;
        }
        /** (1.3.6) The switch's way to off as ZIGMon tells it (countdown.ts) - not on the Timer, which has its own ring,
         * nor on a preview drawn lit or unlit on purpose. */
        countdownNow() {
            if (this.kind === "timer" || this.forced || !this.item)
                return null;
            return countdownOf(this.st ?? this.item.state, Date.now() / 1000);
        }
        /** (1.3.6) Which of the countdown's parts this key shows: its own choice, else every key's (both on as they come). */
        countdownShow() {
            const d = this.hub.countdownDefaults?.() ?? { frame: true, text: true };
            return { frame: this.settings.countdownFrame ?? d.frame, text: this.settings.countdownText ?? d.text };
        }
        /** (1.3.6) The key with its countdown over it, in its own colour and look. */
        countdownOver(svg) {
            const cd = this.countdownNow();
            if (!cd)
                return svg;
            // a Reading of a switch's watts draws in the reading's colour: its frame in the same
            const accent = readsLike(this.kind) ? this.readingModel().accent : this.accent();
            return withCountdown(svg, cd, { accent, theme: this.theme, show: this.countdownShow(), now: Date.now() / 1000, scale: this.textScale()?.badge });
        }
        /** The key as it looks now, for the property inspector's preview (keys and dials alike). */
        previewImage() {
            const n = this.notice();
            return dataUri(n && "pair" in n ? renderPair(n.pair) : n ? renderNotice(n) : this.keyImage());
        }
        /**
         * (1.1) The property inspector's Look section: this key drawn now in every look, and lit and
         * unlit in its own - all from the item's real state, by the same code that draws the key.
         */
        previewSet() {
            if (this.notice())
                return null;
            const keep = [this.themeOverride, this.forced];
            try {
                const themes = THEMES.map((t) => {
                    this.themeOverride = t.id;
                    return { id: t.id, name: t.name, image: dataUri(this.keyImage()) };
                });
                this.themeOverride = keep[0];
                this.forced = "on";
                const on = dataUri(this.keyImage());
                this.forced = "off";
                const off = dataUri(this.keyImage());
                this.forced = keep[1];
                // (1.4.3) a heated room's key: the twenty heating looks too, drawn with it as it is now
                const heat = [];
                if (this.heatable()) {
                    for (let k = 1; k <= HEAT_LOOK_MAX; k++) {
                        this.heatOverride = k;
                        heat.push({ id: k, image: dataUri(this.drawKey()) });
                    }
                }
                return { themes, on, off, words: this.kind === "sms" ? SMS_WORDS[this.smsMode()] : ON_OFF_WORDS[this.kind], ...(heat.length ? { heat } : {}) };
            }
            finally {
                this.themeOverride = keep[0];
                this.forced = keep[1];
                this.heatOverride = null;
            }
        }
        accent() {
            const it = this.item;
            const o = this.accentOverride();
            if (o)
                return o;
            if (this.kind === "dimmer")
                return P.warn;
            if (this.kind === "thermostat")
                return P.orange;
            if (this.kind === "blinds")
                return P.purple;
            if (isExtraKind(this.kind) && it)
                return this.summary().accent;
            return it ? lookFor(it.kind, it.icon).accent : P.info;
        }
        /** (1.3.6) How this key says watts: its own choices, else every key's (the plugin's), else the default. */
        powerStyle() {
            const s = this.settings;
            const own = {};
            if (s.powerDecimals)
                own.decimals = s.powerDecimals;
            if (s.powerUnit)
                own.unit = s.powerUnit;
            if (s.powerKw)
                own.kw = s.powerKw;
            return powerStyleOf(own, this.hub.powerDefaults?.() ?? null);
        }
        /**
         * (1.3.6) A switch's own watts: its value when ZIGMon says it in watts ("42 W"), else what its words say
         * ("4.3 W" with no number beside them); null for anything that is not watts (a brightness, "on", a temperature).
         */
        switchWatts(st) {
            if (!saysWatts(st.valueText))
                return null;
            return st.value !== null && Number.isFinite(st.value) ? st.value : wattsIn(st.valueText);
        }
        /** (1.3.6) A Scene key's state: as chosen, else Run / done - or Hidden for a key whose "Run / done" was switched off. */
        sceneState() {
            const v = this.settings.sceneState;
            if (v === "run" || v === "control" || v === "hidden")
                return v;
            return this.settings.showState === false ? "hidden" : "run";
        }
        showRoom() {
            return this.settings.showRoom !== false;
        }
        label(it) {
            return this.settings.label || it.name;
        }
        controlModel() {
            const it = this.item, st = this.st ?? it.state;
            const m = {
                name: this.label(it), room: it.room, showRoom: this.showRoom(), kind: it.kind, icon: it.icon,
                on: st.on, valueText: st.valueText, online: st.online, battery: st.battery, hold: this.needsHold(it), allowed: it.allowed,
                taken: st.held === true,
            };
            // (1.3.6) a lock: locked, unlocked, jammed or unknown, its battery beside the word
            if (it.kind === "lock") {
                const lf = lockFace(st);
                m.word = lf.word;
                m.detail = lf.battery;
                if (lf.state === "jammed")
                    m.alarm = true;
            }
            // (1.3.6) a socket's or light's watts, said as every key says them - "W small, grey" carries the unit mark
            // (svg.ts), so every look draws the W small and grey after the number, wherever it puts the value
            const w = this.switchWatts(st);
            // (1.3.10) switched off - by this key a moment ago, or as ZIGMon says -: nothing goes through it, so 0 W at once,
            // not the watts it drew until the socket's next report
            const off = this.forced === "off" || (!this.forced && st.on === false);
            if (w !== null)
                m.valueText = wattsLabel(off ? 0 : w, this.powerStyle());
            // (1.3) a timer running on the switch: its countdown by the state
            const offAt = numOf(st.attrs.off_at);
            // (1.3.6) ...unless the countdown's own time is on the key already
            const told = this.countdownNow() !== null && this.countdownShow().text;
            if (offAt !== null && st.on === true && offAt > Date.now() / 1000 && !told)
                m.valueText = "⏱ " + countdown(offAt - Date.now() / 1000);
            if (this.forced) {
                m.on = this.forced === "on";
                m.online = true;
            }
            else {
                const b = this.busyLook();
                if (b)
                    m.busy = b;
            }
            return m;
        }
        readingModel() {
            const it = this.item, st = this.st ?? it.state;
            const attr = it.attrs.find((a) => a.type === "number");
            const unit = attr?.unit ?? "";
            // (1.3) a computed value looks like the reading of its metric
            const look = this.kind === "computed" ? calcLook(it.calc) : readingAccent(attr?.key ?? it.id, unit || st.valueText);
            const v = st.value;
            const s = this.settings;
            look.accent = this.accentOverride() ?? look.accent;
            let colour = look.accent;
            if (this.forced)
                colour = this.forced === "on" ? P.crit : look.accent;
            else if (v !== null) {
                if ((s.critAbove !== undefined && s.critAbove !== null && v >= s.critAbove) || (s.critBelow !== undefined && s.critBelow !== null && v <= s.critBelow))
                    colour = P.crit;
                else if ((s.warnAbove !== undefined && s.warnAbove !== null && v >= s.warnAbove) || (s.warnBelow !== undefined && s.warnBelow !== null && v <= s.warnBelow))
                    colour = P.warn;
            }
            let value;
            // (1.3.6) watts - a power reading, or a socket's own - said as every key says them
            // (a socket's words alone, "4.3 W" with no number beside them, are its watts too)
            const wv = v ?? (!attr && saysWatts(st.valueText) ? wattsIn(st.valueText) : null);
            const watts = wv !== null && (s.decimals === undefined || s.decimals < 0) && (unit === "W" || (!attr && saysWatts(st.valueText)));
            let wattsUnit = null;
            if (watts) {
                const p = wattsParts(wv, this.powerStyle());
                value = p.value;
                wattsUnit = p.unit;
            }
            else if (v !== null && s.decimals !== undefined && s.decimals >= 0)
                value = formatNumber(v, s.decimals);
            else if (st.valueText)
                value = unit && st.valueText.endsWith(unit) ? st.valueText.slice(0, -unit.length).trim() : st.valueText;
            else
                value = v !== null ? formatNumber(v, -1) : st.on === true ? "On" : st.on === false ? "Off" : "";
            // (1.3) a word (a room's mode "max", On, Off) is no number: no unit after it, no history or level under it -
            // a room's series is its temperature, which drew a random-looking graph under its mode
            const numeric = v !== null || /^[-+−]?\d/.test(value);
            const showUnit = wattsUnit !== null ? wattsUnit : numeric && unit && !value.endsWith(unit) ? unit : "";
            // (1.3) a thing with no number - a scene, a rule, a group: its state as the value, a word under it
            if (v === null && !attr && !watts && (st.on !== null || it.kind === "scene")) {
                const lk = lookFor(it.kind, it.icon);
                const acc = this.accentOverride() ?? lk.accent;
                const n = numOf(st.attrs.members), k = numOf(st.attrs.as_set);
                const note = it.kind === "scene" && n !== null && n > 0 && k !== null ? `${k}/${n} as set` : st.valueText && !/^(on|off)$/i.test(st.valueText) ? st.valueText : "";
                return {
                    label: s.label || it.name, value: st.on === true ? "On" : st.on === false ? "Off" : "—", unit: "",
                    colour: this.forced === "off" || (!this.forced && st.on !== true) ? P.dim : acc, accent: acc, icon: lk.icon, trend: null, history: [],
                    online: this.forced ? true : st.online, lit: this.forced ? this.forced === "on" : st.on === true, ...(note ? { note } : {}),
                };
            }
            // the attribute's range is the value's only when it is that attribute (a radiator's value is its temperature, its number its set point)
            const own = attr ? numOf(st.attrs[attr.key]) : null;
            const q = quantityOf(attr, own === null || own === v);
            const h = numeric ? this.historyOf(it.id) : [];
            let trend = null;
            if (h.length >= 3 && v !== null) {
                const ref = h[Math.max(0, h.length - 6)];
                // (1.3) steady within 8 % of the graph's honest scale, not of the lowest to the highest value
                const sc = seriesScale(h, q);
                const d = v - ref;
                trend = Math.abs(d) <= Math.max(1e-9, (sc.hi - sc.lo) * 0.08) ? "flat" : d > 0 ? "up" : "down";
            }
            const m = {
                label: s.label || it.name, value, unit: showUnit, colour, accent: look.accent, icon: look.icon, trend, history: h, online: this.forced ? true : st.online,
                scale: q, level: v !== null ? readingLevel(v, q) : null,
                // (1.3.6) watts with "W small, grey": the looks that draw a unit as big as its value draw this one small
                ...(wattsUnit ? { unitSmall: true } : {}),
            };
            if (!numeric && st.on !== null)
                m.lit = this.forced ? this.forced === "on" : st.on === true;
            return m;
        }
        /** The values to draw: the series ZIGMon sent (with live values since), else the few this plugin saw. */
        historyOf(id) {
            const hub = this.hub;
            const se = typeof hub.series === "function" ? hub.series(id, this.span()) : null;
            return se && se.length >= 2 ? se : this.hub.history(id);
        }
        setpointAttr() {
            return dialAttr(this.item, "thermostat");
        }
        thermoModel() {
            const it = this.item, st = this.st ?? it.state;
            const sp = this.setpointAttr();
            const target = sp ? numOf(st.attrs[sp.key]) : null;
            const curKey = Object.keys(st.attrs).find((k) => /local_temp|current_temp|^temperature$/i.test(k));
            const current = st.value ?? (curKey ? numOf(st.attrs[curKey]) : null);
            const mode = enumAttr(it, /mode/i), preset = enumAttr(it, /preset/i);
            // (1.3) what says it heats: a room's "calling", a head's running state or demand - never a set point
            // (current_heating_setpoint matched "heating", so a head read as heating whatever it did)
            const keys = Object.keys(st.attrs).filter((k) => !/setpoint|target|temp/i.test(k));
            const pick = (re) => keys.find((k) => re.test(k));
            const rk = pick(/^calling$/) ?? pick(/running/i) ?? pick(/demand/i) ?? pick(/heating/i) ?? pick(/valve/i);
            const run = rk !== undefined ? [rk, st.attrs[rk]] : undefined;
            let heating = run ? run[1] === true || run[1] === "heat" || run[1] === "heating" || (typeof run[1] === "number" && run[1] > 0) : st.on === true;
            let modeText = [mode ? strOf(st.attrs[mode.key]) : "", preset ? strOf(st.attrs[preset.key]) : ""].filter(Boolean).join(" · ");
            // (1.3.2) an air conditioner (ZIGMon 5.60: an ESP32 gateway's climate): it heats only in heat, cools in
            // cool and dry, and says its fan beside its mode ("Cool · fan auto")
            let cooling = false;
            if (mode && mode.values.includes("cool") && !run) {
                const mv = strOf(st.attrs[mode.key]);
                heating = st.on === true && /heat/i.test(mv) && !/cool/i.test(mv);
                cooling = st.on === true && /^(cool|dry)$/i.test(mv);
                const fan = enumAttr(it, /^fan/i);
                const fv = fan ? strOf(st.attrs[fan.key]) : "";
                modeText = [mv ? mv.charAt(0).toUpperCase() + mv.slice(1) : "", fv ? "fan " + fv : ""].filter(Boolean).join(" · ");
            }
            const room = this.isRoom();
            if (room)
                modeText = this.roomModeWord();
            const m = {
                name: this.label(it), current, target, unit: sp?.unit || "°C", mode: modeText, heating: heating && st.online, cooling: cooling && st.online,
                min: sp?.min ?? 5, max: sp?.max ?? 30, online: st.online, hold: this.needsHold(it), allowed: it.allowed,
            };
            if (room)
                m.modeFirst = true;
            // the history is of the temperature shown: none without one (a room with no thermometer says its mode)
            if (this.info().graph && current !== null)
                m.history = this.historyOf(it.id);
            const src = st.attrs.thermometer;
            if (typeof src === "string" && src)
                m.source = src;
            if (this.forced) {
                m.heating = this.forced === "on";
                m.cooling = false;
                m.online = true;
            }
            return m;
        }
        /** (1.4.2) A thermostat key set to show its mode (on a key; a dial's strip keeps its own). */
        showsMode() {
            return this.kind === "thermostat" && this.settings.thermoShow === "mode" && this.surface.controller !== "Encoder";
        }
        /** (1.4.2) The thermostat's mode as a Reading of it shows it: the word big ("max", "eco"), in the mode's colour. */
        modeReading() {
            const it = this.item, st = this.st ?? it.state;
            const m = this.thermoModel();
            const raw = this.isRoom() ? strOf(st.attrs.mode) : "";
            const word = this.isRoom() ? (st.attrs.by_hand === true ? "by hand" : raw === "manual" ? "by hand" : raw) : (m.mode.split(" · ")[0] ?? "").toLowerCase();
            const accent = this.accentOverride() ?? (m.heating ? P.orange : modeColour(raw));
            return {
                label: this.label(it), value: word || "—", unit: "", colour: this.forced === "off" ? P.dim : accent, accent, icon: m.heating ? "flame" : "thermo",
                trend: null, history: [], online: this.forced ? true : st.online, lit: this.forced ? this.forced === "on" : m.heating,
            };
        }
        /** (1.4.3) A key a heating look can draw: a Reading or Thermostat key on a key (not a dial), of a heating item. */
        heatable() {
            const it = this.item;
            return !!it && it.kind === "thermostat" && (this.kind === "reading" || this.kind === "thermostat") && this.surface.controller !== "Encoder";
        }
        /** (1.4.3) The heating look this key draws (1..20), 0 for its usual one. */
        heatLook() {
            if (!this.heatable())
                return 0;
            return this.heatOverride ?? heatLookOf(this.settings.heatLook);
        }
        /** (1.4.3) What a heating look draws: the room, the mode on now, how far its valves are open, its temperature. */
        heatModel() {
            const it = this.item, st = this.st ?? it.state;
            let mode, wanted, valve;
            if (this.isRoom()) {
                const raw = strOf(st.attrs.mode), level = strOf(st.attrs.level);
                // what holds now: plan's step ("eco"), by hand, or the mode itself
                mode = st.attrs.by_hand === true || raw === "manual" ? "by hand" : raw === "plan" && level ? level : raw;
                wanted = numOf(st.attrs.target);
                valve = numOf(st.attrs.valve);
            }
            else {
                const m = this.thermoModel();
                mode = (m.mode.split(" · ").pop() ?? "").toLowerCase();
                wanted = m.target;
                const vk = ["position", "pi_heating_demand", "valve_position"].find((k) => numOf(st.attrs[k]) !== null);
                valve = vk ? numOf(st.attrs[vk]) : null;
            }
            return {
                name: this.settings.label || it.room || it.name, mode, valve, wanted,
                history: this.historyOf(it.id), online: this.forced ? true : st.online,
                allowed: it.allowed, hold: this.kind === "thermostat" && this.needsHold(it), battery: st.battery ?? null, taken: st.held === true,
            };
        }
        /** A heated room of ZIGMon's (heat:room / heat:temp), which says why it holds what it holds. */
        isRoom() {
            const st = this.st;
            return !!st && typeof st.attrs.why === "string" && typeof st.attrs.mode === "string";
        }
        /** Comfort, Eco, Plan... and "By hand until 14:30" while a hand-set temperature holds. */
        roomModeWord() {
            const a = this.st?.attrs ?? {};
            if (a.by_hand === true)
                return typeof a.hold_until === "number" && a.hold_until > 0 ? "By hand until " + clockOf(a.hold_until) : "By hand";
            const m = strOf(a.mode);
            return MODE_WORDS[m] ?? m;
        }
        /** The details card: mode, target, what it measures, and where. */
        detailRows() {
            const m = this.thermoModel();
            const u = m.unit ? " " + m.unit : "";
            return [
                ["Mode", m.mode || "—"],
                ["Target", m.target !== null ? fmtTemp(m.target) + u : "—"],
                ["Measured", m.current !== null ? fmtTemp(m.current) + u : "—"],
                ["Thermometer", m.source ?? ""],
            ];
        }
        brightnessAttr() {
            return dialAttr(this.item, "dimmer");
        }
        dimmerModel() {
            const it = this.item, st = this.st ?? it.state;
            const b = this.brightnessAttr();
            // (1.3.3) on a dial: what it turns now - the brightness, the colour temperature or the colour
            const t = this.surface.controller === "Encoder" ? dialTarget(it, this.lightDialNow ?? this.settings.lightDial) : null;
            const other = t && t.dial !== "brightness" ? t : null;
            const shown = other ? null : this.dial.shown;
            const raw = shown ?? (b ? numOf(st.attrs[b.key]) : null);
            const f = raw === null || !b ? (st.on === true ? 1 : st.on === false ? 0 : null) : fraction(raw, b.min ?? 0, b.max ?? 100);
            // an assumed state (the lamp does not report) says so, quietly: "~47%"
            const assumed = isAssumed(st);
            const pct = f === null ? "" : (assumed ? "~" : "") + Math.round(f * 100) + "%";
            const m = {
                name: this.label(it), room: it.room, showRoom: this.showRoom(), on: shown !== null ? shown > (b?.min ?? 0) : st.on, level: f,
                levelText: st.on === false && shown === null ? "Off" : pct, online: st.online, hold: this.needsHold(it), allowed: it.allowed,
                taken: st.held === true, assumed,
            };
            if (other) {
                const v = this.dial.shown ?? numOf(st.attrs[other.attr.key]);
                m.dialMode = other.dial === "ct" ? "ct" : "hue";
                m.dialText = dialWords(other.dial, v, other.attr);
                m.dialLevel = dialLevel(other.dial, v, other.attr);
                if (other.dial === "hue" && v !== null)
                    m.dialColour = hexOfHue(v);
            }
            if (this.forced === "on")
                Object.assign(m, { on: true, online: true, level: f && f > 0 ? f : 0.8, levelText: Math.round((f && f > 0 ? f : 0.8) * 100) + "%" });
            if (this.forced === "off")
                Object.assign(m, { on: false, online: true, levelText: "Off" });
            return m;
        }
        positionAttr() {
            return dialAttr(this.item, "blinds");
        }
        blindsModel() {
            const it = this.item, st = this.st ?? it.state;
            const p = this.positionAttr();
            const shown = this.dial.shown;
            let pos = shown ?? (p ? numOf(st.attrs[p.key]) : null);
            if (pos !== null && p)
                pos = fraction(pos, p.min ?? 0, p.max ?? 100) * 100;
            if (pos === null && st.value !== null)
                pos = Math.max(0, Math.min(100, st.value));
            if (pos === null && st.on !== null)
                pos = st.on ? 100 : 0;
            const mv = Object.entries(st.attrs).find(([k]) => /moving|motor|running|state/i.test(k))?.[1];
            const moving = mv === "opening" || mv === "up" ? "up" : mv === "closing" || mv === "down" ? "down" : null;
            const m = { name: this.label(it), room: it.room, showRoom: this.showRoom(), position: pos, moving, online: st.online, hold: this.needsHold(it), allowed: it.allowed };
            if (this.forced)
                Object.assign(m, { position: this.forced === "on" ? 100 : 0, moving: null, online: true });
            return m;
        }
        statusModel() {
            const it = this.item, st = this.st ?? it.state;
            const look = STATUS_LOOK[it.id] ?? { label: it.name, icon: "heart", count: null };
            let level = "unknown";
            let value = st.valueText || (st.value !== null ? String(st.value) : st.on === true ? "OK" : st.on === false ? "Down" : "—");
            let detail = "";
            if (look.count) {
                const c = st.value ?? 0;
                level = c > 0 ? look.count : "ok";
                value = String(Math.round(c));
                detail = c > 0 ? (st.valueText || (look.count === "crit" ? "need attention" : "blocked now")) : look.count === "crit" ? "All clear" : "Nothing blocked";
                if (detail === value)
                    detail = look.count === "crit" ? "need attention" : "blocked now";
            }
            else {
                level = !st.online || st.on === false ? "crit" : st.on === true ? "ok" : "unknown";
                if (st.valueText && st.valueText.length > 8) {
                    detail = st.valueText;
                    value = level === "ok" ? "OK" : level === "crit" ? "Down" : "—";
                }
                else
                    detail = level === "ok" ? "all good" : level === "crit" ? "needs a look" : "";
            }
            if (this.forced) {
                level = this.forced === "on" ? "crit" : "ok";
                if (!look.count)
                    value = level === "ok" ? "OK" : "Down";
            }
            return { label: this.settings.label || (it.id in STATUS_LOOK ? look.label : it.name), value, detail, level, icon: look.icon };
        }
        sceneFlash() {
            // (1.3.5) the icon picker's preview of a lit scene is the scene on, not a run's tick (it would hide the icon)
            if (this.forced === "on" && this.glyphOverride !== undefined)
                return null;
            return this.forced === "on" ? "ok" : this.forced === "off" ? null : this.flash;
        }
        keyImage() {
            // (1.3) the elements at their sizes: placed once the rest of the key is drawn
            // (1.3.5) and with the key's icon: every look takes its glyph from the one resolver (glyphs.ts)
            return withGlyph(this.glyphChoice(), () => withElems(this.elemScale(), () => this.drawKey()));
        }
        /** (1.3.5) The icon this key is drawn with: its setting (none = Automatic), or the one the inspector previews. */
        glyphChoice() {
            return this.glyphOverride === undefined ? this.settings.glyph : this.glyphOverride ?? undefined;
        }
        /**
         * (1.3.5) The inspector's icon picker: this key in its look, lit and unlit, drawn with `glyph`
         * (null = Automatic) - by the same code that draws the key; null while the key shows a notice.
         */
        glyphPreview(glyph) {
            if (this.notice())
                return null;
            const keep = [this.glyphOverride, this.forced];
            try {
                this.glyphOverride = glyph;
                this.forced = "on";
                const on = dataUri(this.keyImage());
                this.forced = "off";
                return { on, off: dataUri(this.keyImage()) };
            }
            finally {
                this.glyphOverride = keep[0];
                this.forced = keep[1];
            }
        }
        /** (1.3.5) A Scene key set to show what its devices draw: the watts (ZIGMon's power_w; "—" when none says), else null. */
        scenePower() {
            if (this.kind !== "scene" || this.settings.sceneShow !== "power")
                return null;
            const it = this.item;
            const w = it ? numOf((this.st ?? it.state).attrs.power_w) : null;
            return fmtPower(w, this.powerStyle());
        }
        drawKey() {
            // (1.4.3) a heating look: the whole key, in every look the key is set to
            const hl = this.heatLook();
            // (1.4.4) with everything the key is set to: its sizes, what it shows, its colours, how its name is laid
            if (hl) {
                const ts = this.textScale(), es = this.elemScale(), acc = this.accentOverride(), off = this.offOverride();
                return renderHeatLook(hl, this.heatModel(), {
                    // the graph is the look's: shown unless the key turns it off (a Thermostat's usual look leaves it out)
                    info: { ...this.info(), graph: this.settings.showGraph ?? true }, fit: this.settings.nameFit ?? "cut",
                    ...(ts ? { ts } : {}), ...(es ? { es } : {}), ...(acc ? { accent: acc } : {}), ...(off ? { offAccent: off } : {}),
                });
            }
            if (this.theme !== "classic")
                return renderLook(this.theme, this.face(), { info: this.info(), fit: this.nameFit(), ts: this.textScale() });
            const o = this.classicOpts();
            if (isHouseKind(this.kind))
                return renderHouse(this.summary(), o);
            if (isExtraKind(this.kind))
                return renderExtra(this.summary(), o);
            switch (this.kind) {
                case "control":
                    return renderControl(this.controlModel(), o);
                case "reading":
                case "computed":
                    return renderReading(this.readingModel(), o);
                case "thermostat":
                    // (1.4.2) set to show the mode: the room's mode big, as a Reading of it draws it
                    if (this.showsMode())
                        return renderReading(this.modeReading(), o);
                    return renderThermostat(this.thermoModel(), o);
                case "dimmer":
                    return renderDimmer(this.dimmerModel(), o);
                case "blinds":
                    return renderBlinds(this.blindsModel(), o);
                case "scene": {
                    const it = this.item;
                    const on = it.kind !== "scene" ? null : this.forced ? this.forced === "on" : (this.st ?? it.state).on;
                    const power = this.scenePower();
                    const mode = this.sceneState();
                    if (mode === "control") {
                        // (1.3.6) on / off as a Control key: lit while on (a run-only scene: while its run is acknowledged)
                        const f = this.sceneFlash();
                        const lit = f === "ok" || (f === null && on === true);
                        if (power)
                            return renderScene({ name: this.label(it), room: it.room, kind: it.kind, icon: it.icon, flash: null, hold: this.needsHold(it), allowed: it.allowed, on: lit, power, state: "control" }, { ...o, accent: o.accent ?? P.ok });
                        return renderControl({ name: this.label(it), room: it.room, showRoom: this.showRoom(), kind: "switch", icon: lookFor(it.kind, it.icon).icon, on: lit, valueText: "", online: true, battery: null, hold: this.needsHold(it), allowed: it.allowed }, o);
                    }
                    if (mode === "hidden") {
                        return renderScene({ name: this.label(it), room: it.room, kind: it.kind, icon: it.icon, flash: null, hold: this.needsHold(it), allowed: it.allowed, ...(power ? { power } : {}), state: "hidden" }, { ...o, info: { ...(o.info ?? this.info()), state: false } });
                    }
                    return renderScene({ name: this.label(it), room: it.room, kind: it.kind, icon: it.icon, flash: this.sceneFlash(), hold: this.needsHold(it), allowed: it.allowed,
                        ...(on === true || on === false ? { on } : {}), ...(power ? { power } : {}) }, o);
                }
                case "status":
                    return renderStatus(this.statusModel(), o);
            }
        }
        // ------------------------------------------------------------------ (1.3) the new actions
        smsMode() {
            const m = this.settings.smsMode;
            return m === "compose" || m === "status" ? m : "last";
        }
        /** The Timer's minutes: as the dial set them, else the key's setting, else half an hour. */
        minutes() {
            return this.minutesTurned ?? this.settings.minutes ?? 30;
        }
        /** The press of a new action: its item's grant for that action (an `act` grant where there is one). */
        grantFor(id, action) {
            const it = this.hub.item(id);
            if (!it)
                return { allowed: false, hold: false };
            const g = it.act?.[action];
            const own = this.settings.hold === true && acts(this.kind);
            return g ? { allowed: g.allowed, hold: g.hold || own } : { allowed: it.allowed, hold: it.hold || own };
        }
        /** Whether a press must be held: its own grant, and (Away) the switches it then turns off. */
        holdFor(cmd) {
            let h = this.grantFor(cmd.id, cmd.action).hold;
            if (this.kind === "away" && this.goingAway())
                for (const id of this.settings.awayOff ?? [])
                    h ||= this.hub.item(id)?.hold === true;
            return h;
        }
        goingAway() {
            const st = this.st;
            return !!st && !(st.attrs.away === true || (st.attrs.away === undefined && st.on === true));
        }
        /** The room's members this deck may see and the plugin knows, in the catalogue's order. */
        members() {
            const it = this.item;
            if (!it?.members)
                return [];
            return it.members.map((id) => this.hub.item(id)).filter((m) => !!m);
        }
        member() {
            const ms = this.members();
            if (!ms.length)
                return null;
            const i = ((this.memberAt % ms.length) + ms.length) % ms.length;
            const m = ms[i];
            return { item: m, state: this.hub.state(m.id) ?? m.state, index: i, count: ms.length };
        }
        /** The timer's whole length (s), to drain its ring from: as started here, else what was left when first seen. */
        timerTotal(st) {
            const offAt = numOf(st.attrs.off_at);
            if (offAt === null)
                return null;
            const known = this.timerLength.get(offAt);
            if (known !== undefined)
                return known;
            const now = Date.now() / 1000;
            const s = this.timerStarted;
            const total = s && Math.abs(offAt - (s.at + s.minutes * 60)) < 15 ? s.minutes * 60 : Math.max(60, Math.ceil((offAt - now) / 60) * 60);
            if (this.timerLength.size > 8)
                this.timerLength.clear();
            this.timerLength.set(offAt, total);
            return total;
        }
        /** (1.3) What a new action has to say now (extra.ts), for every look, the strip and the inspector. */
        summary() {
            const s = this.summaryRaw();
            // (1.3.5) the key's own icon, if one is chosen: every look, Classic and the strip draw s.icon
            return { ...s, icon: resolveGlyph(this.glyphChoice(), s.icon, s.active && s.online) };
        }
        summaryRaw() {
            const it = this.item;
            const st = this.st ?? it.state;
            const cmd = this.keyCommand();
            const g = cmd ? this.grantFor(cmd.id, cmd.action) : { allowed: it.allowed};
            const hold = cmd ? this.holdFor(cmd) : this.settings.hold === true && acts(this.kind);
            const ctx = {
                kind: this.kind, it, st, label: this.settings.label || it.name, accent: this.accentOverride(), offAccent: this.offOverride(),
                forced: this.forced, now: Date.now() / 1000, series: this.kind === "power" || this.kind === "energy" ? this.historyOf(it.id) : [], span: this.span(),
                hold: looksOnly(this.kind) ? false : hold, allowed: looksOnly(this.kind) || this.kind === "room" ? true : g.allowed,
                minutes: this.minutes(), total: this.timerTotal(st), cycle: this.cycle && this.cycle.id === it.id ? this.cycle.value : null,
                member: this.kind === "room" ? this.member() : null, to: this.settings.smsTo ?? [], book: this.hub.smsBook?.() ?? null, muteMinutes: this.settings.muteMinutes ?? 60,
                power: this.powerStyle(),
                ...(isTvKind(this.kind) ? { tv: this.tvCtx() } : {}),
            };
            // Security alerts, Power & cost, Gateway health: house-status.ts, with what the key itself shows now
            return isHouseKind(this.kind) ? houseSummary({ ...ctx, flip: this.houseFlip() }) : summaryOf(ctx);
        }
        /** Power & cost: 1 while today is shown; Gateway health: the problem gateway shown since a press; else null. */
        houseFlip() {
            if (this.forced)
                return null;
            if (this.kind === "energy")
                return this.energyToday ? 1 : null;
            if (this.kind === "gateways" && this.gwShow)
                return Math.floor((Date.now() - this.gwShow.at) / GW_STEP_MS);
            return null;
        }
        /** Gateway health pressed: each problem gateway on the key in turn, by name and reason, for about 5 s. */
        showGateways() {
            const st = this.st;
            const problems = st && Array.isArray(st.attrs.problems) ? st.attrs.problems.length : 0;
            if (!problems) {
                const total = numOf(st?.attrs.total) ?? 0;
                this.showToast("All fine", total ? total + (total === 1 ? " gateway OK" : " gateways OK") : "no gateway", "ok");
                return;
            }
            this.stopGateways();
            const at = Date.now();
            const timer = setInterval(() => {
                if (this.disposed || Date.now() - at >= gatewayShowMs(problems))
                    this.stopGateways();
                this.draw();
            }, GW_STEP_MS);
            timer.unref?.();
            this.gwShow = { at, timer };
            this.draw();
        }
        /** (1.5.0) Zigbee & radio pressed: the channel to move to (or that the one in use is the quietest), for a moment. */
        showRadio() {
            const a = this.st?.attrs ?? {};
            const best = numOf(a.best), gain = numOf(a.gain), ch = numOf(a.channel);
            if (best !== null && ch !== null && best !== ch && (gain ?? 0) >= 3)
                this.showToast("Channel " + best, (gain ?? 0) + " dB quieter than " + ch, "ok", 3200);
            else if (ch !== null)
                this.showToast("Channel " + ch, best !== null ? "is the quietest" : "being measured", "ok", 2600);
            else
                this.showToast("Zigbee", "no channel known yet", "warn");
        }
        stopGateways() {
            if (this.gwShow)
                clearInterval(this.gwShow.timer);
            this.gwShow = null;
        }
        /**
         * Security alerts, Power & cost, Gateway health: a press. Security alerts: let go at once, the alert opens in
         * ZIGMon (the browser); held 1.5 s - a ring fills once it is clearly held - the alert notifications are hushed
         * for an hour (again: heard again), only where ZIGMon grants it ("Not allowed" otherwise, for a moment).
         */
        pressHouse() {
            if (this.notice()) {
                void this.surface.showAlert();
                return;
            }
            if (this.ignored())
                return;
            switch (this.kind) {
                case "energy":
                    this.energyToday = !this.energyToday;
                    this.draw(true);
                    return;
                case "gateways":
                    if (this.gwShow)
                        this.stopGateways();
                    else
                        this.showGateways();
                    this.draw(true);
                    return;
                case "radio":
                    this.showRadio();
                    return;
            }
            this.press?.cancel();
            this.press = new HoldPress(true, {
                // the ring only once the key is clearly held: a quick press shows nothing but the alert opening
                progress: (p) => {
                    const shown = p >= 0.2 ? p : null;
                    if (shown === this.holdProgress)
                        return;
                    this.holdProgress = shown;
                    this.draw();
                },
                fire: (ms) => {
                    const cmd = this.extraCommand();
                    if (!cmd || !this.grantFor(cmd.id, cmd.action).allowed) {
                        // refused here, at once: no "Confirmed", a short Not allowed
                        this.holdProgress = null;
                        void this.surface.showAlert();
                        if (!cmd)
                            this.showToast("Not here", "ZIGMon cannot hush", "warn");
                        else
                            this.showToast("Not allowed", "grant Hush in ZIGMon", "crit", 1800);
                        return;
                    }
                    setTimeout(() => {
                        this.holdProgress = null;
                        this.draw();
                    }, 350);
                    void this.run(ms === undefined ? cmd : { ...cmd, held_ms: Math.round(ms) }).then((r) => {
                        if (r.ok)
                            this.showToast(cmd.action === "mute" ? "Alerts muted" : "Alerts on", cmd.action === "mute" ? "for 1 hour" : "heard again", "ok", 1600);
                    });
                },
                tooShort: () => {
                    this.holdProgress = null;
                    this.openAlert();
                },
            });
            this.press.down();
        }
        /** Security alerts: the newest of the most serious open alerts in ZIGMon (its link), else the list. */
        openAlert() {
            const link = this.summary().x.link;
            const ok = this.hub.openDashboard?.(typeof link === "string" ? link : "#alerts") ?? false;
            if (!ok)
                this.showToast("Cannot open", "no ZIGMon address", "warn");
            else
                this.draw();
        }
        /** (1.3.2) What a TV action's key or dial is set to, for its summary. */
        tvCtx() {
            const s = this.settings;
            const app = typeof s.tvApp === "string" ? s.tvApp : undefined;
            const known = app ? this.item?.tv?.apps.find((a) => a.id === app)?.name : undefined;
            return {
                ...(s.tvKey ? { key: s.tvKey } : {}), ...(app ? { app, appName: known ?? s.tvAppName ?? app } : {}),
                press: s.tvPower ?? "toggle", pad: s.tvPad ?? "ok", push: s.tvPush ?? "mute", dial: this.surface.controller === "Encoder",
            };
        }
        /** (1.3) The inspector's "Now": what the item says beyond the key (every window open, the whole latest alert...). */
        facts() {
            if (this.kind === "computed" && !this.notice())
                return calcFacts(this.item, this.st ?? this.item.state);
            if (!isExtraKind(this.kind) || this.notice())
                return null;
            const it = this.item;
            if (isHouseKind(this.kind))
                return houseFacts(this.kind, it, this.st ?? it.state, this.summary());
            const s = this.summary();
            return factsOf({ kind: this.kind, it, st: this.st ?? it.state, label: s.name, now: Date.now() / 1000, span: this.span(),
                hold: s.hold, allowed: s.allowed, minutes: this.minutes(), to: this.settings.smsTo ?? [], book: this.hub.smsBook?.() ?? null, ...(isTvKind(this.kind) ? { tv: this.tvCtx() } : {}) }, s, this.members());
        }
        /** The strip of a new action: its own layout, with what a push does. */
        extraStrip() {
            const s = this.summary();
            const m = this.kind === "room" ? this.member() : null;
            const hint = this.kind === "timer" ? (s.x.running ? "push = off" : "turn · push = on")
                : this.kind === "power" ? "turn: " + POWER_SPANS.map(spanWord).join(" / ") : "";
            let mem = null;
            if (m) {
                const look = lookFor(m.item.kind, m.item.icon, m.state.on);
                const word = !m.state.online ? "Offline" : m.state.on === true || m.state.on === false ? onOffWord(m.item.kind, m.state.on) : m.state.valueText || "—";
                const val = m.state.on !== null && m.state.valueText && m.state.online && m.item.kind !== "lock" ? word + " · " + m.state.valueText : word;
                mem = { name: m.item.name, icon: look.icon, colour: look.accent, state: m.item.allowed ? val : val + " · locked", lit: m.state.on === true && m.state.online, index: m.index, count: m.count };
            }
            return extraFeedback(s, hint, mem);
        }
        /** (1.3) What a press of a new action sends. */
        extraCommand() {
            const it = this.item;
            if (!it)
                return null;
            const st = this.st ?? it.state;
            switch (this.kind) {
                // (1.3.2) the TV actions: a power, a key, an app - the dial's push and a d-pad place a key too
                case "tvpower":
                    return it.actions.includes("power") ? { id: it.id, action: "power", value: this.settings.tvPower ?? "toggle" } : null;
                case "tvkey":
                    return this.settings.tvKey && it.actions.includes("key") ? { id: it.id, action: "key", value: this.settings.tvKey } : null;
                case "tvapp":
                    return this.settings.tvApp && it.actions.includes("app") ? { id: it.id, action: "app", value: this.settings.tvApp } : null;
                case "tvremote": {
                    if (this.surface.controller === "Encoder") {
                        return it.actions.includes("key") ? { id: it.id, action: "key", value: dialPushKey(this.settings.tvPush, it.tv) } : null;
                    }
                    const place = (this.settings.tvPad ?? "ok");
                    if (place === "power")
                        return it.actions.includes("power") ? { id: it.id, action: "power", value: "toggle" } : null;
                    return it.actions.includes("key") ? { id: it.id, action: "key", value: PAD_KEY[place] ?? "KEY_ENTER" } : null;
                }
                case "security":
                    return it.actions.includes("ack") ? { id: it.id, action: "ack" } : null;
                case "alerts": {
                    // the long press: hush the alert notifications for an hour, or let them be heard again
                    const muted = (numOf(st.attrs.muted_until) ?? 0) > Date.now() / 1000;
                    if (muted)
                        return it.actions.includes("unmute") ? { id: it.id, action: "unmute" } : null;
                    return it.actions.includes("mute") ? { id: it.id, action: "mute", minutes: ALERT_MUTE_MINUTES } : null;
                }
                case "heatgroup": {
                    const want = this.settings.press ?? "mode";
                    const e = enumAttr(it, /^mode$/) ?? enumAttr(it, /mode/i);
                    if (!it.actions.includes("set"))
                        return null;
                    if (want.startsWith("set:")) {
                        const m = want.slice(4);
                        return ROOM_MODES.includes(m) && (!e || e.values.includes(m)) ? { id: it.id, action: "set", attr: e?.key ?? "mode", value: m } : null;
                    }
                    const values = e?.values.length ? e.values : [...ROOM_MODES];
                    const cur = strOf(st.attrs[e?.key ?? "mode"]);
                    return { id: it.id, action: "set", attr: e?.key ?? "mode", value: nextInRing(values, cur, this.settings.cycleOnly) };
                }
                case "away":
                    return it.actions.includes("toggle") ? { id: it.id, action: "toggle" } : null;
                case "timer":
                    return this.timerCommand(it);
                case "sms": {
                    const mode = this.smsMode();
                    if (mode === "status") {
                        const muted = (numOf(st.attrs.muted_until) ?? 0) > Date.now() / 1000;
                        if (muted)
                            return it.actions.includes("unmute") ? { id: it.id, action: "unmute" } : null;
                        return it.actions.includes("mute") ? { id: it.id, action: "mute", minutes: this.settings.muteMinutes ?? 60 } : null;
                    }
                    const to = this.settings.smsTo ?? [];
                    return mode === "compose" && to.length ? { id: it.id, action: "run", to: to.slice(0, 20) } : { id: it.id, action: "run" };
                }
                case "room": {
                    const m = this.member();
                    return m ? memberCommand(m.item, m.state) : null;
                }
                default:
                    return null;
            }
        }
        /** A switch's timer: on for the minutes, or (one running) off, which cancels it. */
        timerCommand(it) {
            if (!it.actions.includes("timer") && !it.actions.includes("toggle"))
                return null;
            if (this.counting())
                return it.actions.includes("off") || it.actions.includes("toggle") ? { id: it.id, action: it.actions.includes("off") ? "off" : "toggle" } : null;
            const cmd = { id: it.id, action: "timer", minutes: Math.max(1, Math.min(720, Math.round(this.minutes()))) };
            return this.settings.byHand === true && it.cap === "switch" ? { ...cmd, by_hand: true } : cmd;
        }
        /** After a press went through: Away turns off the chosen switches too; a timer remembers its length. */
        async afterPress(cmd, r, held) {
            if (!r.ok)
                return;
            if (cmd.action === "timer" && cmd.minutes)
                this.timerStarted = { at: Date.now() / 1000, minutes: cmd.minutes };
            if (this.kind !== "away" || !cmd.id)
                return;
            const st = r.state ?? this.hub.state(cmd.id);
            const away = !!st && (st.attrs.away === true || (st.attrs.away === undefined && st.on === true));
            const extra = this.settings.awayOff ?? [];
            if (!away || !extra.length)
                return;
            let off = 0, refused = 0, missing = 0;
            for (const id of extra) {
                const x = this.hub.item(id);
                if (!x || !x.actions.includes("off")) {
                    missing++;
                    continue;
                }
                if (!x.allowed) {
                    refused++;
                    continue;
                }
                const c = { id, action: "off" };
                if (held !== undefined && x.hold)
                    c.held_ms = Math.round(held);
                const rr = await this.hub.command({ deck: this.surface.deckId, ...c });
                if (rr.ok)
                    off++;
                else
                    refused++;
            }
            if (refused || missing)
                this.showToast("Away", off + " off · " + (refused + missing) + " not", "warn", 2400);
            else
                this.showToast("Away", off + (off === 1 ? " switch off" : " switches off"), "ok", 1800);
        }
        /** (1.1) What the key has to say, for the looks other than Classic. */
        face() {
            const f = this.faceRaw();
            // (1.3.5) the key's own icon, if one is chosen - but a scene's tick or cross after a run stays
            if (this.kind === "scene" && this.sceneFlash())
                return f;
            return isExtraKind(this.kind) ? f : { ...f, icon: resolveGlyph(this.glyphChoice(), f.icon, f.active && f.online) };
        }
        faceRaw() {
            if (isExtraKind(this.kind))
                return faceOfSummary(this.summary());
            const it = this.item;
            const st = this.st ?? it.state;
            const base = {
                kind: this.kind, room: it.room, unit: "", stateColour: null, detail: "", mode: "", level: null,
                series: [], target: null, battery: st.battery, allowed: it.allowed, hold: this.needsHold(it),
                taken: st.held === true, offAccent: this.offOverride() ?? null,
            };
            const acc = this.accentOverride();
            switch (this.kind) {
                case "control": {
                    const m = this.controlModel();
                    const look = lookFor(it.kind, it.icon, m.on);
                    const a = dialAttr(it, "control");
                    const raw = this.dial.shown ?? (a ? numOf(st.attrs[a.key]) : null);
                    const f = {
                        ...base, name: m.name, icon: look.icon, accent: acc ?? look.accent, active: m.on === true && m.online, online: m.online,
                        state: m.word ?? (m.on === true || m.on === false ? onOffWord(m.kind, m.on) : m.valueText || "—"), detail: m.kind === "lock" ? m.detail ?? "" : m.on !== null ? m.valueText : "",
                        // (1.3) within the attribute's real range (a percentage: 0..100), else no level - 0..100 was assumed
                        level: a && raw !== null ? levelIn(raw, a.min, a.max) ?? (a.unit === "%" ? levelIn(raw, 0, 100) : null) : null,
                    };
                    // (1.3.6) a jammed lock: red in every look
                    if (m.alarm && m.online && !m.busy)
                        return { ...f, accent: P.crit, active: true, stateColour: P.crit };
                    // (1.3.4) waiting for the command: every look draws it lit in the Working colour, saying what is under way
                    if (m.busy && m.online)
                        return { ...f, accent: m.busy.colour, active: true, state: m.busy.word, detail: "", offAccent: null };
                    return f;
                }
                case "reading":
                case "computed": {
                    const m = this.readingModel();
                    const t = m.trend === "up" ? "↑ rising" : m.trend === "down" ? "↓ falling" : m.trend === "flat" ? "→ steady" : "";
                    return {
                        // (1.3) the looks draw a computed value as the reading it is
                        ...base, kind: "reading", name: m.label, icon: m.icon, accent: m.accent, active: m.lit ?? m.colour !== m.accent, online: m.online, state: m.value, unit: m.unit, unitSmall: m.unitSmall === true,
                        stateColour: m.colour, detail: m.note ?? t, series: m.history, scale: m.scale ?? null, level: m.level ?? null,
                    };
                }
                case "thermostat": {
                    const m = this.thermoModel();
                    const u = m.unit ? " " + m.unit : "";
                    if (this.showsMode()) {
                        const r = this.modeReading();
                        return { ...base, name: r.label, icon: r.icon, accent: acc ?? r.accent, active: m.heating || !!m.cooling, online: m.online, state: r.value, stateColour: r.colour,
                            detail: m.current !== null ? fmtTemp(m.current) + u : "", mode: "" };
                    }
                    // (1.3) the level is the temperature the key shows big, within the set point's range; the target is
                    // marked on it (it was the target, under the current temperature); no temperature, no graph
                    return {
                        ...base, name: m.name, icon: m.heating ? "flame" : m.cooling ? "snow" : "thermostat", accent: acc ?? (m.heating ? P.orange : P.info), active: m.heating || !!m.cooling, online: m.online,
                        state: fmtTemp(m.current), unit: m.current !== null ? m.unit : "", detail: m.target !== null ? "→ " + fmtTemp(m.target) + u : "", mode: m.mode,
                        level: levelIn(m.current, m.min, m.max), mark: levelIn(m.target, m.min, m.max),
                        series: m.current !== null ? m.history ?? [] : [], target: m.target, scale: { unit: m.unit },
                    };
                }
                case "dimmer": {
                    const m = this.dimmerModel();
                    const on = m.on === true && m.online;
                    return {
                        ...base, name: m.name, icon: on ? "bulbOn" : "bulb", accent: acc ?? P.warn, active: on, online: m.online,
                        state: m.on === true ? "On" : m.on === false ? "Off" : "—", detail: m.on === true && m.levelText !== "Off" ? m.levelText : "", level: m.level,
                    };
                }
                case "blinds": {
                    const m = this.blindsModel();
                    const p = m.position;
                    const word = p === null ? "—" : p >= 99.5 ? "Open" : p <= 0.5 ? "Closed" : Math.round(p) + "%";
                    return {
                        ...base, name: m.name, icon: m.moving === "up" ? "blindsUp" : m.moving === "down" ? "blindsDown" : "blinds", accent: acc ?? P.purple,
                        active: (p !== null && p > 0.5) || m.moving !== null, online: m.online, state: word,
                        detail: m.moving === "up" ? "Opening…" : m.moving === "down" ? "Closing…" : p !== null && word !== Math.round(p) + "%" ? "" : "",
                        level: p === null ? null : p / 100,
                    };
                }
                case "scene": {
                    const look = lookFor(it.kind, it.icon);
                    const f = this.sceneFlash();
                    const sceneOn = it.kind !== "scene" ? null : this.forced ? this.forced === "on" : st.on; // (1.3) a scene says whether all is as it leaves it
                    const mode = this.sceneState();
                    // (1.3.6) on / off as a Control key, or nothing of its state
                    if (mode !== "run") {
                        const lit = mode === "control" && (f === "ok" || (!f && sceneOn === true));
                        const pw = this.scenePower();
                        const sw = lookFor("switch", "");
                        return {
                            ...base, name: this.label(it), icon: look.icon, accent: acc ?? (mode === "control" ? sw.accent : look.accent), active: lit, online: true,
                            state: pw ? pw.num : mode === "control" ? (lit ? "On" : "Off") : "\u2009", unit: pw ? pw.unit : "", unitSmall: !!pw?.unit, detail: "", stateColour: pw && pw.num === "—" ? P.dim : null,
                        };
                    }
                    const power = f ? null : this.scenePower();
                    // (1.3.5) set to show what its devices draw: the watts are its value, its state the word under them
                    if (power) {
                        return {
                            ...base, name: this.label(it), icon: look.icon, accent: acc ?? look.accent, active: sceneOn === true, online: true,
                            state: power.num, unit: power.unit, unitSmall: !!power.unit, detail: sceneOn === true ? "On" : sceneOn === false ? "Off" : "", stateColour: power.num === "—" ? P.dim : null,
                        };
                    }
                    return {
                        ...base, name: this.label(it), icon: f === "ok" ? "check" : f === "fail" ? "close" : look.icon, accent: f === "fail" ? P.crit : f === "ok" ? P.ok : acc ?? look.accent,
                        active: f === "ok" || (!f && sceneOn === true), online: true,
                        state: f === "ok" ? "Done" : f === "fail" ? "Failed" : sceneOn === true ? "On" : sceneOn === false ? "Off" : "Run", stateColour: f === "fail" ? P.crit : null,
                    };
                }
                case "status": {
                    const m = this.statusModel();
                    const c = m.level === "ok" ? acc ?? P.ok : m.level === "warn" ? P.warn : m.level === "crit" ? P.crit : P.dim;
                    return {
                        ...base, name: m.label, room: null, icon: m.icon, accent: c, active: m.level === "warn" || m.level === "crit", online: true,
                        state: m.value, stateColour: c, detail: m.detail,
                    };
                }
            }
        }
        // ------------------------------------------------------------------ the look on the touch strip
        /**
         * The choices on a dial's strip, as far as its layout goes: what is shown (a hidden part is
         * left empty), the accent (given to the feedback builders), and the look's paper behind it all,
         * its ink on the words and its tile round the icon.
         */
        styleStrip(fb, layout) {
            if (this.plain())
                return this.styledStrip ? this.unstyleStrip(fb, layout) : fb;
            const i = this.info();
            const f = this.face();
            const blank = dataUri(svgDoc(4, 4, ""));
            const out = { ...fb };
            const val = (k) => {
                const v = out[k];
                return typeof v === "object" && v !== null ? v : { value: v };
            };
            // (1.3) a Room dial's "name" is the member it shows; its own name is on the top line
            if (this.kind === "room" && !i.name && "top" in out)
                out.top = { ...val("top"), value: "" };
            else if (this.kind === "room") ;
            else if (!i.name && "name" in out)
                out.name = { ...val("name"), value: !i.room || !f.room || readsLike(this.kind) ? "" : f.room };
            else if ("name" in out && (this.kind === "control" || this.kind === "dimmer" || this.kind === "blinds")) {
                out.name = { ...val("name"), value: f.name + (i.room && f.room && this.showRoom() ? " · " + f.room : "") };
            }
            if (!i.state && "value" in out) {
                const alt = [i.detail ? f.detail : "", i.mode ? f.mode : ""].filter(Boolean).join(" · ");
                out.value = { ...val("value"), value: this.kind === "thermostat" ? "" : alt };
            }
            else if (!i.detail && this.kind === "control" && "value" in out)
                out.value = { ...val("value"), value: f.online && f.allowed ? f.state : String(val("value").value ?? "") };
            if (!i.detail && "target" in out)
                out.target = { ...val("target"), value: "" };
            if (!i.detail && "sub" in out)
                out.sub = { ...val("sub"), value: "" };
            if (!i.mode && "mode" in out)
                out.mode = { ...val("mode"), value: "" };
            if (!i.icon && "icon" in out)
                out.icon = blank;
            if (!i.graph && "art" in out && this.kind !== "thermostat")
                out.art = blank;
            const t = this.theme;
            if (t === "classic") {
                if (this.styledStrip) {
                    out.bg = blank;
                    this.recolour(out, layout, (c) => c);
                }
                return out;
            }
            this.styledStrip = true;
            const lit = f.active && f.online;
            const c = f.online ? f.accent : P.crit;
            const off = !lit && f.online && f.offAccent ? f.offAccent : undefined;
            const paperInk = t === "light" || (t === "contrast" && lit) || (t === "fill" && lit);
            const inkOf = (col) => {
                if (t === "light")
                    return col === P.text ? X.ink : col === P.dim ? X.inkDim : col === P.crit ? X.inkCrit : col === P.muted ? X.inkMuted : col;
                if (paperInk)
                    return col === P.crit ? P.bg : t === "fill" ? P.bg : X.black;
                if (t === "contrast")
                    return col === P.dim || col === P.muted ? X.white : col === P.crit ? X.hcRed : col;
                return col;
            };
            this.recolour(out, layout, inkOf);
            out.bg = dataUri(stripPaper(t, lit, c));
            if (i.icon && "icon" in out && !(this.kind === "room" && this.member())) {
                const size = layout === "dimmer" || layout === "room" ? 36 : layout === "reading" || layout === "power" ? 22 : 40;
                out.icon = paperInk || t === "light"
                    ? iconPix(f.icon, t === "light" ? (lit ? c : X.inkDim) : P.bg, size, t === "light" && lit ? c : undefined)
                    : t === "contrast" ? iconPix(f.icon, off ?? X.white, size) : t === "minimal" || t === "mono" ? iconPix(f.icon, lit ? c : off ?? P.muted, size)
                        : t === "aurora" && lit ? iconPix(f.icon, X.white, size) : iconPix(f.icon, lit ? c : off ?? P.dim, size, lit ? c : off);
            }
            return out;
        }
        /**
         * (1.3) The text sizes on the strip: each text item of the layout in its role's size (Stream Deck
         * draws the text; a bigger size is held to the item's height and the rest is ellipsized there).
         * Never set, nothing is added; set and then all back to 100 %, the layout's sizes are sent once.
         */
        sizeStrip(fb, layout) {
            const t = this.textScale();
            if (!t && !this.sizedStrip)
                return fb;
            this.sizedStrip = !!t;
            const out = { ...fb };
            for (const it of LAYOUTS[layout].items) {
                if (it.type !== "text" || !it.font || !(it.key in out))
                    continue;
                const role = STRIP_ROLES[it.key] ?? "detail";
                const k = t ? t[role] : 1;
                const size = Math.max(6, Math.round(Math.min(it.font.size * k, k > 1 ? Math.max(it.font.size, it.rect[3]) : it.font.size * k)));
                const v = out[it.key];
                const o = typeof v === "object" && v !== null ? v : { value: v };
                out[it.key] = { ...o, font: { size, weight: it.font.weight } };
            }
            return out;
        }
        /** The text items given a colour each: their own (or the layout's), passed through the look's ink. */
        recolour(out, layout, ink) {
            for (const it of LAYOUTS[layout].items) {
                if (it.type !== "text" || !(it.key in out))
                    continue;
                const v = out[it.key];
                const o = typeof v === "object" && v !== null ? v : { value: v };
                out[it.key] = { ...o, color: ink(o.color ?? it.color ?? P.text) };
            }
        }
        /** Back to the layout's own colours and no paper, after a look had changed them. */
        unstyleStrip(fb, layout) {
            const out = { ...fb, bg: dataUri(svgDoc(4, 4, "")) };
            this.recolour(out, layout, (c) => c);
            return out;
        }
        feedback() {
            if (isExtraKind(this.kind))
                return this.extraStrip();
            switch (this.kind) {
                case "control": {
                    const m = this.controlModel();
                    const a = dialAttr(this.item, "control");
                    const st = this.st;
                    const raw = this.dial.shown ?? (a && st ? numOf(st.attrs[a.key]) : null);
                    const f = a && raw !== null ? fraction(raw, a.min, a.max) : null;
                    const txt = a && raw !== null ? formatNumber(raw, decimalsOf(a.step ?? 1)) + (a.unit ? " " + a.unit : "") : "";
                    const pa = this.pressAction();
                    const hint = !m.allowed ? "Not allowed" : !m.online ? "Offline" : pa === "toggle" ? (m.on ? "Push to turn off" : "Push to turn on") : pa ? "Push: " + pressWord(pa).toLowerCase() : "";
                    // (1.3.4) waiting for the command: the Working colour, saying what is under way
                    if (m.busy && m.online) {
                        const fb = controlFeedback({ ...m, on: true }, f, txt, m.busy.word, m.busy.colour, this.offOverride());
                        fb.value = { value: m.busy.word, color: m.busy.colour };
                        return fb;
                    }
                    return controlFeedback(m, f, txt, hint, this.accentOverride(), this.offOverride());
                }
                case "reading":
                case "computed":
                    return readingFeedback(this.readingModel(), this.plain() ? undefined : this.info());
                case "thermostat": {
                    const m = this.thermoModel();
                    if (this.dial.shown !== null)
                        m.target = this.dial.shown;
                    return thermoFeedback(m, this.accentOverride(), this.plain() ? undefined : this.info(), this.offOverride());
                }
                case "dimmer":
                    return dimmerFeedback(this.dimmerModel(), this.accentOverride(), this.offOverride());
                case "blinds":
                    return blindsFeedback(this.blindsModel(), this.accentOverride(), this.offOverride());
                case "scene": {
                    const it = this.item;
                    const fb = controlFeedback({ ...this.controlModel(), on: null, valueText: this.flash === "ok" ? "Done" : this.flash === "fail" ? "Failed" : "Push to run" }, null, "", "", this.accentOverride());
                    const power = this.flash ? null : this.scenePower();
                    fb.value = { value: this.flash === "ok" ? "Done ✓" : this.flash === "fail" ? "Failed" : power ? (power.num + " " + power.unit).trim() : this.label(it), color: this.flash === "ok" ? P.ok : this.flash === "fail" ? P.crit : P.text };
                    // (1.3.5) the watts as the value: the scene's name where its room was
                    fb.name = { value: power ? this.label(it) : it.room ?? "Scene" };
                    return fb;
                }
                case "status": {
                    const m = this.statusModel();
                    const c = m.level === "ok" ? P.ok : m.level === "warn" ? P.warn : m.level === "crit" ? P.crit : P.dim;
                    const words = { ok: "All good", warn: "Have a look", crit: "Needs attention", unknown: "Not known" };
                    return {
                        icon: iconPix(keyGlyph(m.icon, m.level === "warn" || m.level === "crit"), c, 40, m.level === "unknown" ? undefined : c),
                        name: { value: m.label },
                        value: { value: m.value, color: c },
                        art: pillArt(176, 30, m.detail ? m.detail.charAt(0).toUpperCase() + m.detail.slice(1) : words[m.level], c, m.level !== "unknown"),
                    };
                }
            }
        }
        triggers() {
            switch (this.kind) {
                case "control":
                    return { push: pressWord(this.pressAction()), rotate: "Adjust", touch: pressWord(this.pressAction()) };
                case "reading":
                case "computed":
                    return { push: "Refresh", touch: "Refresh" };
                case "thermostat": {
                    const p = this.settings.press ?? "mode";
                    const push = p === "details" ? "Details" : p.startsWith("set:") ? MODE_WORDS[p.slice(4)] ?? "Mode" : p === "boost" ? "Boost" : p === "preset" ? "Next preset" : "Next mode";
                    return { push: (this.needsHold(this.item) ? "Hold: " : "") + push, rotate: "Setpoint", touch: "Boost" };
                }
                case "dimmer": {
                    // (1.3.3) the dial turns the brightness, the colour temperature or the colour; a push as chosen
                    const t = dialTarget(this.item, this.lightDialNow ?? this.settings.lightDial);
                    const p = this.settings.lightPush ?? "toggle";
                    return { push: p === "cycle" ? "Brightness / colour" : p === "night" ? "Night light" : p === "full" ? "Full" : "On / off",
                        rotate: t?.dial === "ct" ? "Colour temperature" : t?.dial === "hue" ? "Colour" : "Brightness", touch: "On / off" };
                }
                case "blinds":
                    return { push: "Stop / open / close", rotate: "Position", touch: "Stop" };
                case "scene":
                    return { push: "Run", touch: "Run" };
                case "status":
                    return { push: "Refresh", touch: "Refresh" };
                // (1.3)
                case "power":
                    return { push: "Refresh", rotate: "Span", touch: "Refresh" };
                case "openings":
                case "batteries":
                case "zigbee":
                    return { push: "Refresh", touch: "Refresh" };
                case "security":
                    return { push: "Hold: acknowledge", touch: "Hold the dial" };
                case "heatgroup": {
                    const p = this.settings.press ?? "mode";
                    const push = p.startsWith("set:") ? MODE_WORDS[p.slice(4)] ?? "Mode" : "Next mode";
                    return { push: (this.needsHold(this.item) ? "Hold: " : "") + push, rotate: "Mode", touch: push };
                }
                case "away":
                    return { push: "Away / home", touch: "Away / home" };
                case "timer":
                    return { push: "Start / cancel", rotate: "Minutes", touch: "Start / cancel" };
                case "room":
                    return { push: "Switch it", rotate: "Scroll", touch: "Switch it" };
                case "sms": {
                    const m = this.smsMode();
                    return m === "status" ? { push: "Hold: mute / unmute", touch: "Hold the dial" } : m === "compose" ? { push: "Write", touch: "Write" } : { push: "Show", touch: "Show" };
                }
                case "alerts":
                    return { push: "Open · hold: mute", touch: "Open in ZIGMon" };
                case "energy":
                    return { push: "Now / today", touch: "Now / today" };
                case "gateways":
                    return { push: "Which one", touch: "Which one" };
                case "radio":
                    return { push: "Which channel", touch: "Which channel" };
                case "smoke":
                    return { push: "Ask again", touch: "Ask again" };
                // (1.3.2) the TV actions
                case "tvpower": {
                    const p = this.settings.tvPower ?? "toggle";
                    const w = p === "on" ? "Turn on" : p === "off" ? "Turn off" : "On / off";
                    return { push: (this.needsHold(this.item) ? "Hold: " : "") + w, touch: w };
                }
                case "tvkey": {
                    const w = this.settings.tvKey ? tvKeyFor(this.settings.tvKey, this.item?.tv).name : "Key";
                    return { push: (this.needsHold(this.item) ? "Hold: " : "") + w, touch: w };
                }
                case "tvapp":
                    return { push: (this.needsHold(this.item) ? "Hold: " : "") + "Start the app", touch: "Start the app" };
                case "tvremote": {
                    // (1.3.3) what the push sends on this TV: an Apple TV has no mute (its Select, Play / Pause)
                    const k = dialPushKey(this.settings.tvPush, this.item?.tv);
                    const apple = this.item?.tv?.brand === "apple";
                    return { push: k === "KEY_ENTER" ? (apple ? "Select" : "OK") : k === "KEY_HOME" ? "Home" : k === "KEY_PLAY" ? "Play" : k === "KEY_PLAYPAUSE" ? "Play/Pause" : "Mute",
                        rotate: "Volume", touch: apple ? "Wake / sleep" : "Power" };
                }
            }
        }
        // ------------------------------------------------------------------ (1.3.4) repeated presses
        /** Ignore repeated presses (off unless chosen): true for a press within the chosen ms of the last one taken, which is not sent. */
        ignored() {
            const ms = debounceOf(this.settings);
            if (ms === null)
                return false;
            const t = Date.now();
            if (t - this.lastPressAt < ms)
                return true;
            this.lastPressAt = t;
            return false;
        }
        /** The press just taken did not count (a hold let go too soon, an unlock's first press): the next one is not ignored. */
        untake() {
            this.lastPressAt = Number.NEGATIVE_INFINITY;
        }
        // ------------------------------------------------------------------ (1.3.4) a lock's command on its way
        /** Whether a press of this key waits drawn as working: a Control key on a lock. */
        waitsBusy(it) {
            return this.kind === "control" && it.kind === "lock";
        }
        /** The command is sent: the key drawn as working until the new state, an error or busyMs. */
        startBusy(it, cmd) {
            if (!this.waitsBusy(it) || this.disposed)
                return null;
            const from = (this.st ?? it.state).on;
            const to = busyTarget(cmd.action, from);
            const b = { id: it.id, from, to, answered: false, word: to === null ? "Working…" : to ? "Unlocking…" : "Locking…" };
            this.busy = b;
            if (this.busyTimer)
                clearTimeout(this.busyTimer);
            this.busyTimer = setTimeout(() => {
                this.busyTimer = null;
                if (this.busy !== b)
                    return;
                // no new state in time: the last one known again
                this.endBusy();
                this.draw();
            }, this.busyMs);
            this.busyTimer.unref?.();
            this.draw();
            return b;
        }
        /** ZIGMon answered the command: refused, the wait ends now (the toast says why); taken, it waits for the state. */
        answered(b, r) {
            if (!b || this.busy !== b || this.disposed)
                return;
            if (!r.ok)
                this.endBusy();
            else
                this.busy.answered = true;
            this.draw();
        }
        endBusy() {
            this.busy = null;
            if (this.busyTimer)
                clearTimeout(this.busyTimer);
            this.busyTimer = null;
        }
        /** Ends the wait once the state is there: the one it goes to, or (none known, or already there) ZIGMon's answer; offline ends it too. */
        settleBusy() {
            const b = this.busy;
            if (!b)
                return;
            const st = this.hub.state(b.id);
            if (!st || !st.online || b.id !== this.itemId())
                return this.endBusy();
            if (b.to !== null && b.to !== b.from ? st.on === b.to : b.answered)
                this.endBusy();
        }
        /** How the key looks while it waits: the Working colour (the user's, else amber) and the word. */
        busyLook() {
            const b = this.busy;
            if (!b || b.id !== this.itemId())
                return undefined;
            return { colour: colourOf(this.settings.accentBusy) ?? BUSY_COLOUR, word: b.word };
        }
        /** (1.3.4) Whether the key is drawn as working now. */
        isBusy() {
            this.settleBusy();
            return this.busy !== null;
        }
        // ------------------------------------------------------------------ feedback after a press
        showToast(title, line, tone, ms = 1800, icon) {
            this.toast = { title, line, tone, until: Date.now() + ms, ...(icon ? { icon } : {}) };
            if (this.toastTimer)
                clearTimeout(this.toastTimer);
            this.toastTimer = setTimeout(() => {
                this.toast = null;
                this.draw();
            }, ms);
            this.draw();
        }
        flashScene(f) {
            this.flash = f;
            if (this.flashTimer)
                clearTimeout(this.flashTimer);
            this.flashTimer = setTimeout(() => {
                this.flash = null;
                this.draw();
            }, 1500);
            this.draw();
        }
        async run(cmd) {
            const r = await this.hub.command({ deck: this.surface.deckId, ...cmd });
            if (r.ok) {
                if (this.kind === "scene")
                    this.flashScene("ok");
                return r;
            }
            // (1.3.6) the first press of an unlock: armed in ZIGMon, the key already asks for the second
            if (r.why === "again")
                return r;
            if (this.kind === "scene")
                this.flashScene("fail");
            void this.surface.showAlert();
            const words = {
                hold: ["Hold to confirm", "press and hold 1.5 s", "warn"],
                deck: ["Approve this deck", "in ZIGMon first", "warn"],
                denied: ["Not allowed", "grant it in ZIGMon", "crit"],
                off: ["Switched off", "in ZIGMon", "warn"],
                revoked: ["Disconnected", "pair again", "crit"],
                invalid: ["Refused", r.message, "crit"],
                rate: ["Too fast", "wait a moment", "warn"],
                net: ["No answer", r.message, "crit"],
                offline: ["Not connected", "", "crit"],
                // (1.3) the deck's SMS keys ask the desktop app linked to this Stream Deck (by the answer's flags):
                // none is running; the linked app's key may not; an entry of To names nothing
                noapp: ["Desktop app not running", "link one in ZIGMon", "warn"],
                notallowed: ["Not allowed in the app", "grant SMS to its key", "warn"],
                badto: ["Unknown recipient", r.bad?.length ? recipientWord(r.bad[0], this.hub.smsBook?.() ?? null) : "check the key's To", "warn"],
            };
            // (1.3) acknowledged with nothing standing: all is well, not a failure
            if (r.why === "nothing") {
                this.showToast("No alert", "nothing standing", "ok");
                return r;
            }
            const w = words[r.why] ?? ["Failed", r.message, "crit"];
            this.showToast(w[0], w[1], w[2], r.why === "noapp" || r.why === "notallowed" || r.why === "badto" ? 3200 : 1800);
            return r;
        }
        /** Only allowed items do anything; the rest explain why (no request is made). */
        guard() {
            if (this.notice()) {
                void this.surface.showAlert();
                return null;
            }
            const it = this.item;
            if (!it.allowed) {
                void this.surface.showAlert();
                this.showToast("Not allowed", "grant it in ZIGMon", "crit");
                return null;
            }
            return it;
        }
        /** A press of the key or the dial: what it does, through the hold ring when ZIGMon asks for it. */
        pressStart(what) {
            // (1.3.6) set to open the key's window in the desktop app: that, and nothing is sent to ZIGMon
            if (this.appPress())
                return;
            if (isHouseKind(this.kind))
                return this.pressHouse();
            if (readsLike(this.kind) || this.kind === "status" || looksOnly(this.kind) || (this.kind === "room" && this.surface.controller === "Keypad")) {
                this.hub.resubscribe();
                if (this.hub.currentPhase !== "online")
                    this.hub.retryNow();
                // (1.3) no Stream Deck green tick over the key any more: it covered it and looked out of place
                return;
            }
            // (1.3.4) Ignore repeated presses: one too soon after the last one taken does nothing (no alert)
            if (isExtraKind(this.kind)) {
                if (!this.ignored())
                    this.pressNew(what);
                return;
            }
            if (this.kind === "thermostat" && this.settings.press === "details" && !this.notice()) {
                this.showDetails();
                return;
            }
            if (this.kind === "thermostat" && this.settings.press === "pick")
                return this.pickDown();
            if (this.ignored())
                return;
            const it = this.guard();
            if (!it)
                return;
            const cmd = what();
            if (cmd && this.cycles(it) && cmd.attr && typeof cmd.value === "string") {
                // (1.2) stepped to at once, sent once the presses stop
                this.cycle = { attr: cmd.attr, value: cmd.value, id: it.id };
                if (this.cycleTimer)
                    clearTimeout(this.cycleTimer);
                this.cycleTimer = setTimeout(() => {
                    this.cycleTimer = null;
                    const c = this.cycle;
                    if (!c || this.disposed)
                        return;
                    void this.run({ id: c.id, action: "set", attr: c.attr, value: c.value }).finally(() => {
                        if (this.cycle === c)
                            this.cycle = null;
                        this.draw();
                    });
                }, CYCLE_SETTLE_MS);
                this.draw();
                return;
            }
            if (!cmd) {
                this.showToast("Nothing to do", "this item has no such action", "warn");
                return;
            }
            // (1.3.6) a lock's unlock or open: two presses - the first only asks for the second
            if (this.waitsBusy(it) && isUnlock(cmd.action) && !this.unlockPress(it, cmd))
                return;
            // (1.3.6) Long press: on for N minutes - the press waits to see how long it is (only on such a key)
            if (this.longPressOn(it)) {
                this.press?.cancel();
                if (this.longWait)
                    clearTimeout(this.longWait);
                this.longShort = () => {
                    const busy = this.startBusy(it, cmd);
                    void this.run(cmd).then((r) => this.answered(busy, r));
                };
                this.longWait = setTimeout(() => {
                    this.longWait = null;
                    this.longShort = null;
                    if (this.disposed)
                        return;
                    const lc = this.longCommand(it);
                    void this.run(lc).then((r) => {
                        if (!r.ok)
                            return;
                        if (lc.cancel)
                            this.showToast("Timer off", "stays on", "ok", 1400);
                        else
                            this.showToast("On for " + minutesWord(lc.minutes ?? 0), this.label(it), "ok", 1400);
                    });
                }, LONG_PRESS_MS);
                return;
            }
            this.press?.cancel();
            // an unlock's own grant may ask for the hold where the lock's does not (ZIGMon asks both: Locks' and Unlock locks')
            const hold = this.needsHold(it) || (isUnlock(cmd.action) && it.act?.[cmd.action]?.hold === true);
            this.press = new HoldPress(hold, {
                progress: (p) => {
                    this.holdProgress = p;
                    this.draw();
                },
                fire: (held) => {
                    // (1.3.4) a lock answers in seconds: its key shows at once that the command is on its way
                    const busy = this.startBusy(it, cmd);
                    setTimeout(() => {
                        this.holdProgress = null;
                        this.draw();
                    }, held === undefined ? 0 : 350);
                    void this.run(held === undefined ? cmd : { ...cmd, held_ms: Math.round(held) }).then((r) => {
                        this.answered(busy, r);
                        // (1.3.6) ZIGMon had not heard the first press (lost, or too late): this one is the first
                        if (!r.ok && r.why === "again" && isUnlock(cmd.action))
                            this.armUnlock();
                    });
                },
                tooShort: () => {
                    this.holdProgress = null;
                    // nothing was sent: the press that holds it properly, right after, is not "repeated"
                    this.untake();
                    this.showToast("Hold to confirm", "keep it pressed 1.5 s", "warn");
                },
            });
            this.press.down();
        }
        /** (1.3.6) The first or the second press of an unlock: true when this one unlocks (the second, within the window). */
        unlockPress(it, cmd) {
            if (!unlockGranted(it, cmd.action)) {
                void this.surface.showAlert();
                this.showToast("Unlock not allowed", "grant it in ZIGMon", "crit", 2400, "lock");
                return false;
            }
            // (1.3.9) one press, where an administrator chose it for this deck in ZIGMon (Unlock locks → One press unlocks)
            if (it.act?.[cmd.action]?.once === true)
                return true;
            if (this.unlockGate?.armed) {
                this.unlockGate.press();
                this.toast = null;
                return true;
            }
            this.armUnlock();
            // the second press is asked for within the window: Ignore repeated presses must not swallow it
            this.untake();
            // a ZIGMon that arms it hears the first press too, and unlocks only on the second; an older one hears nothing yet
            if (this.hub.supports?.("unlock-twice") === true)
                void this.run(cmd);
            return false;
        }
        /** (1.3.6) The window for the second press opens: the key says so until it closes. */
        armUnlock() {
            this.unlockGate ??= new DoublePress(() => {
                if (this.toast?.icon === "unlock")
                    this.toast = null;
                if (!this.disposed)
                    this.draw();
            });
            this.unlockGate.reset();
            this.unlockGate.press();
            this.showToast("Press again", "to unlock", "warn", this.unlockGate.windowMs, "unlock");
        }
        /** (1.3) A press of a new action: its own grant and hold (an `act` grant for ack / mute / unmute,
         * a Room member's own), Next mode stepped and sent once it stops, Away's switches after it. */
        pressNew(what) {
            if (this.notice()) {
                void this.surface.showAlert();
                return;
            }
            const cmd = what();
            if (!cmd) {
                void this.surface.showAlert();
                this.showToast(this.kind === "room" ? "Nothing here" : "Nothing to do", this.kind === "room" ? "turn to pick an item" : "this item has no such action", "warn");
                return;
            }
            const g = this.grantFor(cmd.id, cmd.action);
            if (!g.allowed) {
                void this.surface.showAlert();
                this.showToast("Not allowed", this.kind === "security" || this.kind === "sms" && this.smsMode() === "status" ? "needs System in ZIGMon" : "grant it in ZIGMon", "crit");
                return;
            }
            const held = this.holdFor(cmd);
            // (1.3.2) a TV's volume, channel or arrow key held down: sent now, then again and again until it is let go
            if (!held && this.repeats(cmd)) {
                this.stopRepeat();
                void this.run(cmd).then((r) => {
                    if (!r.ok)
                        this.stopRepeat();
                });
                this.repeatWait = setTimeout(() => {
                    this.repeatWait = null;
                    if (this.disposed)
                        return;
                    this.repeatTimer = setInterval(() => {
                        if (this.disposed)
                            return this.stopRepeat();
                        void this.run(cmd).then((r) => {
                            if (!r.ok)
                                this.stopRepeat();
                        });
                    }, TV_REPEAT_MS);
                    this.repeatTimer.unref?.();
                }, TV_REPEAT_DELAY_MS);
                this.repeatWait.unref?.();
                return;
            }
            if (this.kind === "heatgroup" && cmd.attr && typeof cmd.value === "string" && !(this.settings.press ?? "mode").startsWith("set:") && !held) {
                this.stepCycle(cmd.id, cmd.attr, cmd.value);
                return;
            }
            this.press?.cancel();
            this.press = new HoldPress(held, {
                progress: (p) => {
                    this.holdProgress = p;
                    this.draw();
                },
                fire: (ms) => {
                    setTimeout(() => {
                        this.holdProgress = null;
                        this.draw();
                    }, ms === undefined ? 0 : 350);
                    const c = ms === undefined ? cmd : { ...cmd, held_ms: Math.round(ms) };
                    void this.run(c).then((r) => this.afterPress(c, r, ms));
                },
                tooShort: () => {
                    this.holdProgress = null;
                    // nothing was sent: the press that holds it properly, right after, is not "repeated"
                    this.untake();
                    this.showToast("Hold to confirm", "keep it pressed 1.5 s", "warn");
                },
            });
            this.press.down();
        }
        /** (1.2) A mode stepped to at once, sent CYCLE_SETTLE_MS after the last press or turn. */
        stepCycle(id, attr, value) {
            this.cycle = { attr, value, id };
            if (this.cycleTimer)
                clearTimeout(this.cycleTimer);
            this.cycleTimer = setTimeout(() => {
                this.cycleTimer = null;
                const c = this.cycle;
                if (!c || this.disposed)
                    return;
                void this.run({ id: c.id, action: "set", attr: c.attr, value: c.value }).finally(() => {
                    if (this.cycle === c)
                        this.cycle = null;
                    this.draw();
                });
            }, CYCLE_SETTLE_MS);
            this.draw();
        }
        /** (1.2) A thermostat key that goes round its modes or presets - not one that sets one outright,
         * and not one held to confirm (each confirmed press is meant, and is sent). */
        cycles(it) {
            const p = this.settings.press ?? "mode";
            return this.kind === "thermostat" && (p === "mode" || p === "preset") && !this.needsHold(it);
        }
        pressEnd() {
            if (this.kind === "thermostat" && this.settings.press === "pick")
                return this.pickUp();
            // (1.3.6) let go before LONG_PRESS_MS: the key's own press, as it always was
            if (this.longWait) {
                clearTimeout(this.longWait);
                this.longWait = null;
                const short = this.longShort;
                this.longShort = null;
                short?.();
            }
            this.press?.up();
            this.stopRepeat();
        }
        /** (1.3.6) Whether a long press of this key starts ZIGMon's timer: chosen, a switch that takes one, no hold to confirm. */
        longPressOn(it) {
            return this.kind === "control" && typeof this.settings.longMinutes === "number" && it.cap === "switch"
                && (it.actions.includes("timer") || it.actions.includes("toggle")) && !this.needsHold(it) && this.surface.controller === "Keypad";
        }
        /** (1.3.6) A long press: ZIGMon's timer for the key's minutes, or - one running - called off, the switch left on. */
        longCommand(it) {
            const st = this.st ?? it.state;
            const offAt = numOf(st.attrs.off_at);
            if (offAt !== null && offAt > Date.now() / 1000 && st.on !== false)
                return { id: it.id, action: "timer", cancel: true };
            const cmd = { id: it.id, action: "timer", minutes: Math.max(1, Math.min(720, Math.round(this.settings.longMinutes ?? 30))) };
            if (cmd.minutes)
                this.timerStarted = { at: Date.now() / 1000, minutes: cmd.minutes };
            return this.settings.byHand === true ? { ...cmd, by_hand: true } : cmd;
        }
        /** (1.3.2) Whether a press repeats while held: a TV key that does (the volume, the channel, an arrow), on a key, unless switched off. */
        repeats(cmd) {
            if (this.kind !== "tvkey" && this.kind !== "tvremote")
                return false;
            if (this.surface.controller !== "Keypad" || this.settings.tvRepeat === false || cmd.action !== "key" || typeof cmd.value !== "string")
                return false;
            return tvKeyFor(cmd.value, this.item?.tv).repeat === true;
        }
        stopRepeat() {
            if (this.repeatWait)
                clearTimeout(this.repeatWait);
            if (this.repeatTimer)
                clearInterval(this.repeatTimer);
            this.repeatWait = null;
            this.repeatTimer = null;
        }
        /** (1.3.2) A TV Remote dial's turns: the volume, a step at a time, each sent once the one before is answered. */
        async pumpVolume(id) {
            if (this.volBusy)
                return;
            this.volBusy = true;
            try {
                while (this.volSteps !== 0 && !this.disposed) {
                    const up = this.volSteps > 0;
                    this.volSteps += up ? -1 : 1;
                    this.showToast(up ? "Volume +" : "Volume −", this.item?.name ?? "", "ok", 700);
                    const r = await this.run({ id, action: "volume", value: up ? "up" : "down" });
                    if (!r.ok) {
                        this.volSteps = 0;
                        break;
                    }
                }
            }
            finally {
                this.volBusy = false;
            }
        }
        // ------------------------------------------------------------------ (1.4.2) Pick, hold to set
        /** The seconds the mode offered stays on the key: this key's choice, else PICK_SECONDS. */
        pickSeconds() {
            return this.settings.pickSeconds ?? PICK_SECONDS;
        }
        /** What the key shows while a mode is offered; null when none is. */
        pickModel() {
            const p = this.pick;
            if (!p || this.kind !== "thermostat")
                return null;
            const ring = this.pickRing(p.values);
            const held = this.pickHold ? Math.min(1, (Date.now() - this.pickHold.at) / this.pickHold.ms) : null;
            return {
                name: this.item ? this.item.room || this.label(this.item) : "", value: p.value, word: MODE_WORDS[p.value] ?? p.value.charAt(0).toUpperCase() + p.value.slice(1),
                index: Math.max(0, ring.indexOf(p.value)), count: ring.length, left: Math.max(0, (p.until - Date.now()) / (this.pickSeconds() * 1000)), held,
                k: this.textScale()?.mode ?? 1,
            };
        }
        /** The modes a press goes round: the ticked ones (in the item's order), else all of them. */
        pickRing(values) {
            const chosen = (this.settings.cycleOnly ?? "").split(",").filter((w) => w && values.includes(w));
            return chosen.length ? values.filter((v) => chosen.includes(v)) : [...values];
        }
        /** The key goes down: the first press offers the mode after the room's; one while a mode is offered may be held to set it. */
        pickDown() {
            if (this.pick && !this.notice()) {
                if (this.pickTimer)
                    clearTimeout(this.pickTimer);
                this.pickTimer = null;
                const it = this.item;
                const needs = !!it && this.needsHold(it);
                if (this.pickHold)
                    clearInterval(this.pickHold.timer);
                const hold = { at: Date.now(), ms: needs ? Math.max(PICK_HOLD_MS, HOLD_MS) : PICK_HOLD_MS, needs, timer: setInterval(() => this.pickTick(), 60) };
                this.pickHold = hold;
                return;
            }
            const it = this.guard();
            if (!it)
                return;
            const e = enumAttr(it, /mode/i) ?? enumAttr(it, /preset/i);
            if (!e || !e.values.length || !it.actions.includes("set")) {
                this.showToast("Nothing to pick", "this thermostat has no modes", "warn");
                return;
            }
            const cur = strOf((this.st ?? it.state).attrs[e.key]);
            this.pick = { id: it.id, attr: e.key, values: [...e.values], value: nextInRing(e.values, cur, this.settings.cycleOnly), until: 0 };
            this.pickOpening = true;
            this.armPick();
        }
        /** Let go: a short press while a mode is offered offers the next one; the press that opened it, nothing more. */
        pickUp() {
            if (this.pickOpening) {
                this.pickOpening = false;
                return;
            }
            const h = this.pickHold;
            if (!h || !this.pick)
                return;
            clearInterval(h.timer);
            this.pickHold = null;
            if (Date.now() - h.at >= h.ms)
                return this.pickSet(Date.now() - h.at);
            this.pick.value = nextInRing(this.pick.values, this.pick.value, this.settings.cycleOnly);
            this.armPick();
        }
        /** Held: the bar fills; full, the mode is set (no need to let go). */
        pickTick() {
            const h = this.pickHold;
            if (!h || this.disposed)
                return;
            const held = Date.now() - h.at;
            if (held >= h.ms) {
                clearInterval(h.timer);
                this.pickHold = null;
                this.pickSet(held);
                return;
            }
            this.draw();
        }
        /** The mode offered, sent; the key says so and shows what it showed before. */
        pickSet(held) {
            const p = this.pick;
            if (!p)
                return;
            const needs = !!this.item && this.needsHold(this.item);
            const word = MODE_WORDS[p.value] ?? p.value;
            this.closePick();
            // a press let go after the set: nothing more (the next press offers the next mode again)
            this.pickOpening = true;
            void this.run({ id: p.id, action: "set", attr: p.attr, value: p.value, ...(needs ? { held_ms: Math.round(held) } : {}) }).then((r) => {
                if (r.ok)
                    this.showToast(word, "set", "ok", 1400);
            });
            this.draw();
        }
        /** The mode stays offered for the key's seconds from now; then the key shows what it showed before. */
        armPick() {
            if (!this.pick)
                return;
            const ms = this.pickSeconds() * 1000;
            this.pick.until = Date.now() + ms;
            if (this.pickTimer)
                clearTimeout(this.pickTimer);
            this.pickTimer = setTimeout(() => {
                this.pickTimer = null;
                if (this.pickHold)
                    return;
                this.closePick();
                this.draw();
            }, ms);
            // the bar drains: redrawn a few times a second while the mode is offered
            if (!this.pickDrain) {
                this.pickDrain = setInterval(() => {
                    if (!this.pick || this.disposed)
                        return;
                    this.draw();
                }, 250);
            }
            this.draw();
        }
        pickDrain = null;
        closePick() {
            this.pick = null;
            if (this.pickTimer)
                clearTimeout(this.pickTimer);
            this.pickTimer = null;
            if (this.pickHold)
                clearInterval(this.pickHold.timer);
            this.pickHold = null;
            if (this.pickDrain)
                clearInterval(this.pickDrain);
            this.pickDrain = null;
        }
        /** A thermostat's mode, target, measured temperature and thermometer, on the key for DETAILS_MS. */
        showDetails() {
            this.detailsUntil = Date.now() + DETAILS_MS;
            if (this.detailsTimer)
                clearTimeout(this.detailsTimer);
            this.detailsTimer = setTimeout(() => {
                this.detailsUntil = 0;
                this.draw();
            }, DETAILS_MS);
            this.draw();
        }
        pressAction() {
            const it = this.item;
            const want = this.settings.press;
            if (!it)
                return want ?? "toggle";
            if (want && it.actions.includes(want))
                return want;
            // (1.3) a scene now takes toggle / on / off as well: unless chosen, a press still runs it
            for (const a of (it.actions.includes("run") ? ["run", "toggle", "on"] : ["toggle", "run", "on"]))
                if (it.actions.includes(a))
                    return a;
            return it.actions[0] ?? null;
        }
        keyCommand() {
            const it = this.item;
            if (!it)
                return null;
            if (isExtraKind(this.kind))
                return this.extraCommand();
            switch (this.kind) {
                case "control": {
                    const a = this.pressAction();
                    if (!a || a === "set" || a === "step")
                        return null;
                    // (1.3) Timer: on for the minutes chosen, a press again cancels it
                    if (a === "timer")
                        return this.timerCommand(it);
                    // (1.2) "By hand": only a switch, and only a press that switches it, takes anything over
                    return this.settings.byHand === true && it.cap === "switch" && (a === "toggle" || a === "on" || a === "off")
                        ? { id: it.id, action: a, by_hand: true } : { id: it.id, action: a };
                }
                case "scene": {
                    // (1.3) a scene may be switched as a switch: Toggle, On or Off, if chosen; Run otherwise, as before
                    const want = this.settings.press;
                    if ((want === "toggle" || want === "on" || want === "off") && it.actions.includes(want))
                        return { id: it.id, action: want };
                    return it.actions.includes("run") ? { id: it.id, action: "run" } : it.actions.includes("on") ? { id: it.id, action: "on" } : null;
                }
                case "dimmer": {
                    // (1.3.3) a Light key may do more than switch it: brighter, warmer, night, one colour...
                    const want = this.surface.controller === "Encoder" ? this.settings.lightPush : this.settings.press;
                    if (want && LIGHT_PRESSES.includes(want))
                        return lightPressCommand(it, this.st ?? it.state, want, { step: this.surface.controller === "Encoder" ? undefined : this.settings.step,
                            bright: this.settings.lightBright, kelvin: this.settings.lightKelvin, color: this.settings.lightColor });
                    if ((want === "on" || want === "off") && it.actions.includes(want))
                        return { id: it.id, action: want };
                    const a = it.actions.includes("toggle") ? "toggle" : (this.st?.on ? "off" : "on");
                    // (1.3) "By hand" on the Light action too: a light that is a switch is taken over as a Control key's
                    return this.settings.byHand === true && it.cap === "switch" ? { id: it.id, action: a, by_hand: true } : { id: it.id, action: a };
                }
                case "blinds":
                    return this.blindsPush();
                case "thermostat":
                    return this.thermoPush(this.settings.press ?? "mode");
                default:
                    return null;
            }
        }
        blindsPush() {
            const it = this.item;
            const want = this.settings.press ?? "openclose";
            if (want === "stop" || want === "open" || want === "close")
                return it.actions.includes(want) ? { id: it.id, action: want } : null;
            const m = this.blindsModel();
            if (m.moving && it.actions.includes("stop"))
                return { id: it.id, action: "stop" };
            const a = m.position !== null && m.position >= 50 ? "close" : "open";
            return it.actions.includes(a) ? { id: it.id, action: a } : it.actions.includes("toggle") ? { id: it.id, action: "toggle" } : null;
        }
        thermoPush(what) {
            const it = this.item;
            const st = this.st ?? it.state;
            if (what.startsWith("set:")) {
                // one mode outright: Comfort, Eco, Night, Max, Off, Plan or By hand
                const want = what.slice(4);
                const e = enumAttr(it, /mode/i);
                if (!e || !e.values.includes(want) || !ROOM_MODES.includes(want))
                    return null;
                return { id: it.id, action: "set", attr: e.key, value: want };
            }
            if (what === "boost") {
                const b = boolAttr(it, /boost/i);
                if (b)
                    return { id: it.id, action: "set", attr: b.key, value: st.attrs[b.key] !== true };
                const pr = enumAttr(it, /preset/i);
                if (pr && pr.values.includes("boost"))
                    return { id: it.id, action: "set", attr: pr.key, value: "boost" };
                return null;
            }
            const e = what === "preset" ? enumAttr(it, /preset/i) ?? enumAttr(it, /mode/i) : enumAttr(it, /mode/i) ?? enumAttr(it, /preset/i);
            if (!e)
                return it.actions.includes("toggle") ? { id: it.id, action: "toggle" } : null;
            const cur = strOf(st.attrs[e.key]);
            return { id: it.id, action: "set", attr: e.key, value: nextInRing(e.values, cur, this.settings.cycleOnly) };
        }
        // ------------------------------------------------------------------ SDK events
        keyDown() {
            this.pressStart(() => this.keyCommand());
        }
        keyUp() {
            this.pressEnd();
        }
        dialDown() {
            if (this.kind === "dimmer" && this.item && this.settings.lightPush === "cycle") {
                // (1.3.3) a push moves what the dial turns on: brightness → colour temperature → colour
                const now = dialTarget(this.item, this.lightDialNow ?? this.settings.lightDial)?.dial ?? "brightness";
                this.lightDialNow = nextDial(this.item, now);
                this.dial.cancel();
                void this.surface.setTriggerDescription?.(this.triggers());
                this.draw();
                return;
            }
            this.pressStart(() => this.keyCommand());
        }
        dialUp() {
            this.pressEnd();
        }
        touch(_long) {
            const it = this.item;
            if (isHouseKind(this.kind)) {
                // a touch is a quick press: Security alerts opens its alert (hushing needs the dial held down)
                this.pressStart(() => null);
                this.pressEnd();
                return;
            }
            if (this.kind === "tvremote" && it) {
                // (1.3.2) a touch of a TV Remote's strip: the TV on or off
                const cmd = { id: it.id, action: "power", value: "toggle" };
                if (!this.notice() && this.grantFor(cmd.id, cmd.action).allowed && this.holdFor(cmd))
                    return this.showToast("Hold the dial", "to confirm", "warn");
                this.pressStart(() => cmd);
                this.pressEnd();
                return;
            }
            if (isExtraKind(this.kind) && !looksOnly(this.kind) && it) {
                // a quick press - one that must be held needs the dial itself held down
                const cmd = this.notice() ? null : this.keyCommand();
                if (cmd && this.grantFor(cmd.id, cmd.action).allowed && this.holdFor(cmd))
                    return this.showToast("Hold the dial", "to confirm", "warn");
                this.pressStart(() => this.keyCommand());
                this.pressEnd();
                return;
            }
            if (this.kind === "thermostat" && it) {
                if (this.ignored() || !this.guard())
                    return;
                const cmd = this.thermoPush("boost");
                if (!cmd)
                    return this.showToast("No boost", "this thermostat has none", "warn");
                if (this.needsHold(it))
                    return this.showToast("Hold the dial", "to confirm", "warn");
                void this.run(cmd);
                return;
            }
            if (this.kind === "blinds" && it) {
                if (this.ignored() || !this.guard())
                    return;
                if (this.needsHold(it))
                    return this.showToast("Hold the dial", "to confirm", "warn");
                if (it.actions.includes("stop"))
                    void this.run({ id: it.id, action: "stop" });
                return;
            }
            if (this.kind === "dimmer" && it) {
                // (1.3.3) a touch of a Light's strip: on or off, whatever its push does
                if (!this.guard())
                    return;
                if (this.needsHold(it))
                    return this.showToast("Hold the dial", "to confirm", "warn");
                const a = it.actions.includes("toggle") ? "toggle" : (this.st ?? it.state).on ? "off" : "on";
                void this.run({ id: it.id, action: a });
                return;
            }
            // elsewhere a touch is a quick press (a hold needs the dial itself held down)
            if (it && this.needsHold(it) && acts(this.kind))
                return this.showToast("Hold the dial", "to confirm", "warn");
            this.pressStart(() => this.keyCommand());
            this.pressEnd();
        }
        /** One turn of the dial: the value moves at once; ZIGMon gets the sum as a `delta`. */
        rotate(ticks) {
            if (readsLike(this.kind) || this.kind === "status" || this.kind === "scene")
                return;
            if (isExtraKind(this.kind))
                return this.rotateNew(ticks);
            // (1.4.2) a mode offered: the dial goes round the modes (it is set by holding the push)
            if (this.kind === "thermostat" && this.pick && ticks) {
                const ring = this.pickRing(this.pick.values);
                const i = Math.max(0, ring.indexOf(this.pick.value));
                this.pick.value = ring[(((i + ticks) % ring.length) + ring.length) % ring.length];
                this.armPick();
                return;
            }
            const it = this.guard();
            if (!it)
                return;
            if (it.hold) {
                this.showToast("Hold to confirm", "use the key / push", "warn");
                return;
            }
            const purpose = this.kind === "control" ? "control" : this.kind;
            let a = dialAttr(it, purpose);
            let turns = ticks;
            if (this.kind === "dimmer") {
                // (1.3.3) the brightness, the colour temperature (right = cooler: fewer mired) or the colour
                const t = dialTarget(it, this.lightDialNow ?? this.settings.lightDial);
                a = t?.attr ?? a;
                if (t?.dial === "ct")
                    turns = -ticks;
                if (a && this.dialKey !== a.key)
                    this.dial.cancel();
                this.dialKey = a?.key ?? null;
            }
            if (!a || !(it.actions.includes("set") || it.actions.includes("step"))) {
                this.showToast("Cannot adjust", "nothing to turn here", "warn");
                return;
            }
            const st = this.st ?? it.state;
            const current = numOf(st.attrs[a.key]) ?? a.min ?? 0;
            this.dial.turn(turns, current, this.stepFor(a), a);
            this.draw();
        }
        /** (1.3) A turn of a new action's dial: House power's span, the Timer's minutes, a Room's member, Heating's mode. */
        rotateNew(ticks) {
            if (this.notice() || !ticks)
                return;
            const it = this.item;
            switch (this.kind) {
                case "tvremote": {
                    // (1.3.2) the volume: a step a tick, at most ten waiting
                    if (!it.allowed)
                        return this.showToast("Not allowed", "grant it in ZIGMon", "crit");
                    if (this.needsHold(it))
                        return this.showToast("Hold to confirm", "use the key / push", "warn");
                    if (!it.actions.includes("volume"))
                        return this.showToast("Cannot adjust", "nothing to turn here", "warn");
                    this.volSteps = Math.max(-10, Math.min(10, this.volSteps + ticks));
                    void this.pumpVolume(it.id);
                    return;
                }
                case "power": {
                    const L = POWER_SPANS;
                    const i = Math.max(0, L.indexOf(this.span()));
                    const next = L[Math.max(0, Math.min(L.length - 1, i + Math.sign(ticks)))];
                    if (next !== this.span()) {
                        this.spanTurned = next;
                        this.hub.resubscribe();
                    }
                    break;
                }
                case "timer":
                    this.minutesTurned = stepMinutes(this.minutes(), ticks);
                    break;
                case "room": {
                    const n = this.members().length;
                    if (!n)
                        return this.showToast("Nothing here", "no items in this room", "warn");
                    this.memberAt = (((this.memberAt + ticks) % n) + n) % n;
                    this.hub.resubscribe();
                    break;
                }
                case "heatgroup": {
                    const e = enumAttr(it, /^mode$/) ?? enumAttr(it, /mode/i);
                    if (!it.actions.includes("set"))
                        return this.showToast("Cannot adjust", "nothing to turn here", "warn");
                    if (!it.allowed)
                        return this.showToast("Not allowed", "grant it in ZIGMon", "crit");
                    if (this.needsHold(it))
                        return this.showToast("Hold to confirm", "use the key / push", "warn");
                    const all = e?.values.length ? e.values : [...ROOM_MODES];
                    // (1.3) the dial too goes round only the chosen ones, when some are chosen
                    const only = (this.settings.cycleOnly ?? "").split(",").filter((w) => all.includes(w));
                    const values = only.length ? all.filter((w) => only.includes(w)) : all;
                    const st = this.st ?? it.state;
                    const cur = strOf(st.attrs[e?.key ?? "mode"]);
                    const i = values.indexOf(cur);
                    const j = i < 0 ? (ticks > 0 ? ticks - 1 : values.length + ticks) : i + ticks;
                    this.stepCycle(it.id, e?.key ?? "mode", values[((j % values.length) + values.length) % values.length]);
                    return;
                }
                default:
                    return;
            }
            this.draw();
        }
        stepFor(a) {
            // (1.3.3) a Light's colour temperature: a twentieth of its range a click; its colour: 10° a click
            if (this.kind === "dimmer" && /^colou?r_?temp/i.test(a.key))
                return Math.max(a.step ?? 1, Math.round(((a.max ?? 370) - (a.min ?? 153)) / 20));
            if (this.kind === "dimmer" && /^hue$/i.test(a.key))
                return 10;
            if (this.settings.step)
                return this.settings.step;
            if (this.kind === "thermostat")
                return a.step ?? 0.5;
            if (this.kind === "dimmer")
                return Math.max(a.step ?? 1, ((a.max ?? 100) - (a.min ?? 0)) / 20);
            if (this.kind === "blinds")
                return Math.max(a.step ?? 1, ((a.max ?? 100) - (a.min ?? 0)) / 10);
            const range = (a.max ?? 100) - (a.min ?? 0);
            return a.step ?? (range >= 50 ? 5 : 1);
        }
        async sendDelta(delta) {
            const it = this.item;
            if (!it)
                return;
            const purpose = this.kind === "control" ? "control" : this.kind;
            const a = this.kind === "dimmer" && this.dialKey ? it.attrs.find((x) => x.key === this.dialKey) ?? dialAttr(it, purpose) : dialAttr(it, purpose);
            if (!a)
                return;
            const action = it.actions.includes("set") ? "set" : "step";
            await this.run({ id: it.id, action, attr: a.key, delta });
            this.draw();
        }
    }
    const ON_OFF_WORDS = {
        control: ["On", "Off"], reading: ["Alert", "Normal"], thermostat: ["Heating", "Idle"], dimmer: ["On", "Off"], blinds: ["Open", "Closed"],
        scene: ["Done", "Ready"], status: ["Problem", "All good"],
        power: ["Using power", "Nothing on"], security: ["Alerts", "Quiet"], heatgroup: ["Heating", "Idle"], away: ["Away", "Home"], openings: ["Open", "Closed"],
        batteries: ["Low", "All OK"], zigbee: ["Offline", "All online"], timer: ["Running", "Idle"], room: ["Heating / on", "Quiet"], sms: ["Unread", "Read"],
        alerts: ["Alerts open", "Quiet"], energy: ["Using power", "Nothing on"], gateways: ["Problem", "All fine"], radio: ["Problem", "Quiet"], smoke: ["Alarm", "Clear"],
        computed: ["Alert", "Normal"],
        tvpower: ["On", "Off"], tvkey: ["TV on", "TV off"], tvapp: ["On screen", "Not shown"], tvremote: ["TV on", "TV off"],
    };
    const SMS_WORDS = { last: ["Unread", "Read"], compose: ["Pressed", "Ready"], status: ["Muted", "Listening"] };
    /** (1.3) A Room member's push: switched, run or turned on, by its own actions - or nothing. */
    function memberCommand(m, st) {
        if (m.actions.includes("toggle"))
            return { id: m.id, action: "toggle" };
        if (m.actions.includes("run"))
            return { id: m.id, action: "run" };
        if (m.actions.includes("on") && m.actions.includes("off"))
            return { id: m.id, action: st.on ? "off" : "on" };
        if (m.actions.includes("open") && m.actions.includes("close"))
            return { id: m.id, action: (st.value ?? 0) >= 50 ? "close" : "open" };
        return null;
    }
    /** The look's paper behind a dial's strip (200 x 100). */
    function stripPaper(theme, lit, c) {
        const g = (id, a, oa, b, ob) => `<linearGradient id="${id}" x1="0" y1="0" x2="1" y2="1"><stop offset="0" stop-color="${a}" stop-opacity="${oa}"/><stop offset="1" stop-color="${b}" stop-opacity="${ob}"/></linearGradient>`;
        switch (theme) {
            case "fill":
                return svgDoc(200, 100, `<rect width="200" height="100" rx="10" fill="${lit ? "url(#p)" : P.panel2}"/>`, g("p", c, 1, c, 0.72));
            case "neon":
                return svgDoc(200, 100, `<rect width="200" height="100" fill="${X.night}"/>` + (lit
                    ? `<rect x="5" y="5" width="190" height="90" rx="14" fill="none" stroke="${c}" stroke-opacity="0.15" stroke-width="8"/><rect x="5" y="5" width="190" height="90" rx="14" fill="none" stroke="${c}" stroke-width="2"/>`
                    : `<rect x="5" y="5" width="190" height="90" rx="14" fill="none" stroke="${P.muted}" stroke-opacity="0.5" stroke-width="1.4"/>`));
            case "split":
                return svgDoc(200, 100, `<rect width="200" height="100" fill="${P.bg}"/><rect width="200" height="8" fill="${lit ? c : P.panel2}"/>`);
            case "glass":
                return svgDoc(200, 100, `<rect width="200" height="100" fill="url(#p)"/><circle cx="30" cy="20" r="80" fill="${c}" fill-opacity="${lit ? 0.22 : 0.06}"/><rect x="3" y="3" width="194" height="94" rx="14" fill="${X.white}" fill-opacity="0.05" stroke="${X.white}" stroke-opacity="0.18"/>`, g("p", P.panel2, 1, X.night, 1));
            case "light":
                return svgDoc(200, 100, `<rect width="200" height="100" rx="10" fill="${X.paper}"/>` + (lit ? `<rect width="200" height="5" fill="${c}"/>` : ""));
            case "contrast":
                return svgDoc(200, 100, `<rect width="200" height="100" fill="${lit ? X.white : X.black}"/><rect x="3" y="3" width="194" height="94" rx="10" fill="none" stroke="${lit ? X.black : X.white}" stroke-width="4"/>`);
            case "dot":
                return svgDoc(200, 100, `<rect width="200" height="100" fill="${P.panel}"/><circle cx="192" cy="8" r="5" fill="${lit ? c : P.muted}"/>`);
            case "ring":
            case "bigvalue":
            case "label":
                return svgDoc(200, 100, `<rect width="200" height="100" fill="${P.bg}"/>` + (lit ? `<rect x="0" y="97" width="200" height="3" fill="${c}"/>` : ""));
            case "minimal":
                return svgDoc(200, 100, `<rect width="200" height="100" fill="${X.night}"/>`);
            // (1.2) the clear looks
            case "huge":
            case "gauge":
                return svgDoc(200, 100, `<rect width="200" height="100" fill="${X.night}"/>` + (lit ? `<ellipse cx="100" cy="100" rx="130" ry="60" fill="${c}" fill-opacity="0.16"/>` : ""));
            case "pill":
                return svgDoc(200, 100, `<rect width="200" height="100" fill="${P.bg}"/><rect x="3" y="3" width="194" height="94" rx="47" fill="${lit ? c : P.panel}" fill-opacity="${lit ? 0.2 : 1}" stroke="${lit ? c : P.line}" stroke-width="2"/>`);
            case "orb":
                return svgDoc(200, 100, `<rect width="200" height="100" fill="${X.night}"/>` + (lit ? `<circle cx="30" cy="50" r="70" fill="${c}" fill-opacity="0.18"/>` : ""));
            case "tile":
                return svgDoc(200, 100, `<rect width="200" height="100" fill="${P.bg}"/><rect x="3" y="3" width="194" height="94" rx="18" fill="${P.panel2}" stroke="${lit ? c : P.line}" stroke-width="2"/>`);
            case "bars":
                return svgDoc(200, 100, `<rect width="200" height="100" fill="${P.bg}"/>` + (lit ? `<rect x="0" y="60" width="200" height="40" fill="${c}" fill-opacity="0.12"/><rect x="0" y="96" width="200" height="4" fill="${c}"/>` : ""));
            case "wave":
                return svgDoc(200, 100, `<rect width="200" height="100" fill="${X.night}"/>` + (lit ? `<path d="M 0 72 Q 25 64 50 72 T 100 72 T 150 72 T 200 72 V 100 H 0 Z" fill="${c}" fill-opacity="0.3"/>` : ""));
            case "aurora":
                return svgDoc(200, 100, `<rect width="200" height="100" fill="${X.night}"/><rect width="200" height="100" fill="url(#p)"/>`, lit ? g("p", c, 0.55, X.night, 0.2) : g("p", P.panel2, 1, X.night, 1));
            case "outline":
                return svgDoc(200, 100, `<rect width="200" height="100" fill="${X.night}"/><rect x="4" y="4" width="192" height="92" rx="16" fill="none" stroke="${lit ? c : P.line}" stroke-width="${lit ? 5 : 2}"/>`);
            case "mono":
                return svgDoc(200, 100, `<rect width="200" height="100" fill="${X.night}"/>` + (lit ? `<rect width="200" height="100" fill="${c}" fill-opacity="0.12"/>` : ""));
            // (1.3) twenty more
            case "diagonal":
                return svgDoc(200, 100, `<rect width="200" height="100" fill="${P.bg}"/><path d="M 0 0 H 46 L 0 46 Z" fill="${lit ? c : P.panel2}"/>`);
            case "hex":
            case "bubble":
            case "ticket":
            case "tab":
                return svgDoc(200, 100, `<rect width="200" height="100" fill="${X.night}"/><rect x="4" y="4" width="192" height="92" rx="14" fill="${P.panel2}" stroke="${lit ? c : P.line}" stroke-width="2"/>`);
            case "stripe":
                return svgDoc(200, 100, `<rect width="200" height="100" fill="${P.bg}"/><rect width="8" height="100" fill="${lit ? c : P.panel2}"/>`);
            case "switch":
            case "line":
            case "stamp":
                return svgDoc(200, 100, `<rect width="200" height="100" fill="${theme === "line" ? X.night : P.bg}"/><rect x="0" y="97" width="200" height="3" fill="${lit ? c : P.line}"/>`);
            case "lcd":
                return svgDoc(200, 100, `<rect width="200" height="100" fill="${P.panel2}"/><rect x="4" y="4" width="192" height="92" rx="8" fill="${X.night}" stroke="${lit ? c : P.line}" stroke-width="2"/>`
                    + (lit ? `<rect x="5" y="5" width="190" height="90" rx="7" fill="${c}" fill-opacity="0.12"/>` : ""));
            case "dial":
            case "spot":
            case "rise":
                return svgDoc(200, 100, `<rect width="200" height="100" fill="${X.night}"/>` + (lit ? `<ellipse cx="100" cy="${theme === "spot" ? 0 : 100}" rx="120" ry="50" fill="${c}" fill-opacity="0.16"/>` : ""));
            case "frame":
                return svgDoc(200, 100, `<rect width="200" height="100" fill="${X.night}"/><path d="M 4 24 V 4 H 24 M 176 4 H 196 V 24 M 196 76 V 96 H 176 M 24 96 H 4 V 76" fill="none" stroke="${lit ? c : P.muted}" stroke-width="${lit ? 4 : 2}"/>`);
            case "shadow":
            case "button":
                return svgDoc(200, 100, `<rect width="200" height="100" fill="${P.bg}"/><rect x="8" y="8" width="188" height="88" rx="14" fill="${lit ? c : P.line}"${lit ? ' fill-opacity="0.5"' : ""}/><rect x="4" y="4" width="188" height="88" rx="14" fill="${P.panel2}"/>`);
            case "tube":
            case "grid":
            case "carbon":
                return svgDoc(200, 100, `<rect width="200" height="100" fill="${P.bg}"/><rect x="0" y="94" width="200" height="6" fill="${lit ? c : P.panel2}"/>`);
            case "pastel":
                // dark like the others: the strip's words keep their own (light) ink
                return svgDoc(200, 100, `<rect width="200" height="100" fill="${P.panel}"/><rect width="200" height="100" fill="${lit ? c : P.panel2}" fill-opacity="${lit ? 0.18 : 1}"/>`);
            // (1.3) the name-first looks
            case "namebar":
            case "ticker":
            case "halves":
                return svgDoc(200, 100, `<rect width="200" height="100" fill="${P.bg}"/><rect width="200" height="${theme === "namebar" ? 10 : 0}" fill="${lit ? c : P.panel2}"/><rect x="0" y="${theme === "namebar" ? 100 : theme === "ticker" ? 92 : 70}" width="200" height="30" fill="${lit ? c : P.panel2}"${theme === "halves" && lit ? ' fill-opacity="0.35"' : ""}/>`);
            case "caption":
            case "stacked":
            case "glow":
                return svgDoc(200, 100, `<rect width="200" height="100" fill="${X.night}"/>` + (lit ? `<ellipse cx="100" cy="${theme === "stacked" ? 0 : 40}" rx="120" ry="55" fill="${c}" fill-opacity="${theme === "glow" ? 0.12 : 0.18}"/>` : ""));
            case "led":
                return svgDoc(200, 100, `<rect width="200" height="100" fill="${P.panel2}"/><circle cx="190" cy="10" r="5" fill="${lit ? c : P.muted}"/>`);
            case "tworows":
            case "lined":
                return svgDoc(200, 100, `<rect width="200" height="100" fill="${theme === "lined" ? X.night : P.bg}"/><rect x="${theme === "lined" ? 0 : 20}" y="${theme === "lined" ? 96 : 50}" width="${theme === "lined" ? 60 : 160}" height="${lit ? 3 : 1.5}" fill="${lit ? c : P.line}"/>`);
            case "plate":
            case "sign":
                return svgDoc(200, 100, `<rect width="200" height="100" fill="${X.night}"/><rect x="3" y="3" width="194" height="94" rx="10" fill="${theme === "sign" && lit ? c : P.panel2}"${theme === "sign" && lit ? ' fill-opacity="0.35"' : ""} stroke="${lit ? c : P.line}" stroke-width="2"/>`);
            case "card":
            case "widget":
            case "pass":
                return svgDoc(200, 100, `<rect width="200" height="100" fill="${X.night}"/><rect x="3" y="3" width="194" height="94" rx="16" fill="${P.panel}" stroke="${lit ? c : P.line}" stroke-width="1.5"/><rect x="3" y="3" width="8" height="94" rx="4" fill="${lit ? c : P.panel2}"/>`);
            case "corner":
                return svgDoc(200, 100, `<rect width="200" height="100" fill="${P.bg}"/><path d="M 150 100 V 82 Q 150 70 162 70 H 200 V 100 Z" fill="${lit ? c : P.panel2}"/>`);
            case "terminal":
            case "marquee":
                return svgDoc(200, 100, `<rect width="200" height="100" fill="${X.night}"/><rect x="3" y="3" width="194" height="94" rx="10" fill="${P.bg}" stroke="${lit ? c : P.line}" stroke-width="1.5"${theme === "marquee" ? ' stroke-dasharray="2 6"' : ""}/>`);
            case "note":
                // dark like the others: the strip's words keep their own (light) ink
                return svgDoc(200, 100, `<rect width="200" height="100" fill="${P.panel}"/><path d="M 14 0 V 100" stroke="${P.crit}" stroke-opacity="0.5"/>` + (lit ? `<rect x="0" y="94" width="200" height="6" fill="${c}"/>` : ""));
            default:
                return svgDoc(4, 4, "");
        }
    }
    function pressWord(a) {
        const w = { toggle: "Toggle", on: "On", off: "Off", run: "Run", open: "Open", close: "Close", stop: "Stop", timer: "Timer" };
        return a ? w[a] ?? a : "";
    }
    function numOf(v) {
        return typeof v === "number" && Number.isFinite(v) ? v : null;
    }
    function strOf(v) {
        return typeof v === "string" ? v : typeof v === "number" || typeof v === "boolean" ? String(v) : "";
    }

    /** The roles each action draws, and what it calls them (the order is the rows'). */
    const TEXT_ROLES_OF = {
        control: [["value", "On / off"], ["detail", "Value (W…)"], ["name", "Name"], ["room", "Room"]],
        reading: [["value", "Value"], ["unit", "Unit"], ["name", "Name"], ["room", "Room"], ["detail", "Note, min / max"]],
        // (1.3) drawn exactly as a Reading
        computed: [["value", "Value"], ["unit", "Unit"], ["name", "Name"], ["room", "Room"], ["detail", "Trend, min / max"]],
        thermostat: [["value", "Measured"], ["unit", "Unit"], ["detail", "Target"], ["mode", "Mode / preset"], ["name", "Name"], ["room", "Room"]],
        dimmer: [["value", "Brightness"], ["detail", "On / off"], ["name", "Name"], ["room", "Room"]],
        blinds: [["value", "Position"], ["detail", "Moving"], ["name", "Name"], ["room", "Room"]],
        scene: [["name", "Name"], ["room", "Room"]],
        status: [["value", "Value"], ["detail", "Detail"], ["name", "Name"]],
        power: [["value", "Power now"], ["unit", "Unit"], ["detail", "kWh today"], ["mode", "Span"], ["name", "Name"]],
        security: [["value", "Alerts"], ["unit", "Unit"], ["detail", "Blocked"], ["mode", "New today"], ["name", "Name"]],
        heatgroup: [["value", "Rooms heating"], ["mode", "Mode"], ["detail", "Min – max °C"], ["name", "Name"]],
        away: [["value", "Away / Home"], ["detail", "Lights & heating"], ["mode", "By the dates"], ["name", "Name"]],
        openings: [["value", "How many open"], ["unit", "Unit"], ["detail", "Which"], ["mode", "Heat escaping"], ["name", "Name"]],
        batteries: [["value", "How many low"], ["unit", "Unit"], ["detail", "The lowest"], ["name", "Name"]],
        zigbee: [["value", "Online / offline"], ["unit", "Unit"], ["detail", "Last dropped"], ["name", "Name"]],
        alerts: [["value", "Open alerts"], ["unit", "open"], ["detail", "Where / muted"], ["mode", "Severity"], ["name", "Name"]],
        energy: [["value", "Power / kWh"], ["unit", "Unit"], ["detail", "Cost today"], ["mode", "Span / today"], ["name", "Name"]],
        gateways: [["value", "Fine / all"], ["detail", "The problem"], ["mode", "1 of 2"], ["name", "Name"]],
        smoke: [["value", "Alarm / clear"], ["detail", "Which / how many"], ["name", "Name"]],
        radio: [["value", "State / devices"], ["unit", "Unit"], ["detail", "Noise / channel"], ["mode", "Channel"], ["name", "Name"]],
        timer: [["value", "Countdown"], ["unit", "min"], ["detail", "Off at"], ["name", "Name"], ["room", "Room"]],
        room: [["value", "Temperature"], ["unit", "°C"], ["detail", "Humidity & on"], ["mode", "Heating"], ["name", "Name"]],
        sms: [["value", "Count / word"], ["unit", "Unit"], ["detail", "From / to"], ["mode", "Unread"], ["name", "Name"], ["badge", "Unread badge"]],
        tvpower: [["value", "On / off"], ["detail", "App"], ["mode", "Press"], ["name", "Name"]],
        tvkey: [["value", "Key"], ["detail", "App / power"], ["mode", "Power word"], ["name", "Name"]],
        tvapp: [["value", "App"], ["detail", "On screen"], ["mode", "Power word"], ["name", "Name"]],
        tvremote: [["value", "App / key"], ["detail", "Detail"], ["mode", "Push"], ["name", "Name"]],
    };
    /** (1.3.6) The action types that may draw a switch's countdown (the Timer has its own ring). */
    const COUNTDOWN_KINDS = new Set(["control", "reading", "computed", "dimmer", "scene"]);
    /** (1.3.6) The action types that may say watts. */
    const WATTS_KINDS = new Set(["control", "reading", "computed", "scene", "power"]);
    /**
     * (1.3.6) The text rows of this key as it is set up: a Scene key showing its devices' watts draws a value and a
     * unit, one drawn as a Control key draws On / off; every key that may show a switch's countdown draws its time.
     */
    function textRolesNow(kind, s) {
        let roles = [...TEXT_ROLES_OF[kind]];
        if (kind === "scene") {
            const state = s.sceneState ?? (s.showState === false ? "hidden" : "run");
            // (the other looks say the state big: Run, Done, On, Off - and under the watts, On / Off)
            const head = s.sceneShow === "power" ? [["value", "Power"], ["unit", "Unit"], ["detail", "On / off"]]
                : [["value", state === "control" ? "On / off" : state === "hidden" ? "State (other looks)" : "Run / done (other looks)"]];
            roles = [...head, ...roles];
        }
        if (COUNTDOWN_KINDS.has(kind) && s.countdownText !== false && !roles.some(([r]) => r === "badge"))
            roles.push(["badge", "Countdown time"]);
        return roles;
    }

    /** What each action calls its pieces of information, and which it has. */
    const INFO = {
        control: [["showIcon", "Icon", "grid"], ["showName", "Name", "edit"], ["showRoom", "Room", "door"], ["showState", "On / off", "power"], ["showDetail", "Value (W…)", "bolt"], ["showGraph", "Level bar", "dial"], ["showBattery", "Battery", "battery"]],
        reading: [["showIcon", "Icon", "grid"], ["showName", "Name", "edit"], ["showState", "Value", "gauge"], ["showDetail", "Trend", "trendUp"], ["showGraph", "Graph", "pulse"], ["showBattery", "Battery", "battery"]],
        thermostat: [["showIcon", "Icon", "grid"], ["showName", "Name", "edit"], ["showState", "Measured", "thermo"], ["showDetail", "Target", "thermostat"], ["showMode", "Mode / preset", "layers"], ["showGraph", "Temperature graph", "pulse"]],
        dimmer: [["showIcon", "Icon", "grid"], ["showName", "Name", "edit"], ["showRoom", "Room", "door"], ["showState", "On / off", "power"], ["showDetail", "Brightness %", "sun"], ["showGraph", "Level bar", "dial"]],
        blinds: [["showIcon", "Icon", "grid"], ["showName", "Name", "edit"], ["showRoom", "Room", "door"], ["showState", "Position", "blinds"], ["showDetail", "Moving", "down"], ["showGraph", "Window", "window"]],
        scene: [["showIcon", "Icon", "grid"], ["showName", "Name", "edit"], ["showRoom", "Room", "door"]],
        status: [["showIcon", "Icon", "grid"], ["showName", "Name", "edit"], ["showState", "Value", "heart"], ["showDetail", "Detail", "info"]],
        // (1.3, ZIGMon 5.59.4)
        power: [["showIcon", "Icon", "grid"], ["showName", "Name", "edit"], ["showState", "Power now", "bolt"], ["showDetail", "kWh today", "sun"], ["showGraph", "Graph", "pulse"], ["showMode", "Span", "clock"]],
        security: [["showIcon", "Shield", "shield"], ["showName", "Name", "edit"], ["showState", "Alerts", "bell"], ["showDetail", "Blocked", "wall"], ["showMode", "New today", "clock"], ["showGraph", "Alert dots", "grid"]],
        heatgroup: [["showIcon", "Icon", "grid"], ["showName", "Name", "edit"], ["showState", "Rooms heating", "flame"], ["showMode", "Mode", "layers"], ["showDetail", "Min – max °C", "thermo"], ["showGraph", "Rooms bar", "dial"]],
        away: [["showIcon", "Icon", "grid"], ["showName", "Name", "edit"], ["showState", "Away / Home", "home"], ["showDetail", "Lights & heating", "bulbOn"], ["showMode", "By the dates", "calendar"]],
        openings: [["showIcon", "Icon", "grid"], ["showName", "Name", "edit"], ["showState", "How many open", "windowOpen"], ["showDetail", "Which", "door"], ["showMode", "Heat escaping", "flame"], ["showGraph", "Sensors bar", "dial"]],
        batteries: [["showIcon", "Icon", "grid"], ["showName", "Name", "edit"], ["showState", "How many low", "batteryLow"], ["showDetail", "The lowest", "battery"], ["showGraph", "Its level", "dial"]],
        zigbee: [["showIcon", "Icon", "grid"], ["showName", "Name", "edit"], ["showState", "Online / offline", "mesh"], ["showDetail", "Last dropped", "wifiOff"], ["showGraph", "Online bar", "dial"]],
        alerts: [["showIcon", "Shield", "shield"], ["showName", "Name", "edit"], ["showState", "Open alerts", "bell"], ["showDetail", "Where / muted", "bellOff"], ["showMode", "Severity", "alert"], ["showGraph", "Severity bars", "gauge"]],
        energy: [["showIcon", "Icon", "grid"], ["showName", "Name", "edit"], ["showState", "Power / kWh", "bolt"], ["showDetail", "Cost today", "calendar"], ["showGraph", "Last hour", "pulse"], ["showMode", "Span / today", "clock"]],
        gateways: [["showIcon", "Icon", "grid"], ["showName", "Name", "edit"], ["showState", "Fine / all", "router"], ["showDetail", "The problem", "alert"], ["showGraph", "Gateways bar", "dial"]],
        smoke: [["showIcon", "Icon", "grid"], ["showName", "Name", "edit"], ["showState", "Alarm / clear", "alert"], ["showDetail", "Which / how many", "edit"], ["showGraph", "Detectors bar", "dial"]],
        radio: [["showIcon", "Icon", "grid"], ["showName", "Name", "edit"], ["showState", "State / devices", "radio"], ["showDetail", "Noise / channel", "alert"], ["showGraph", "Noise meter", "dial"], ["showMode", "Channel", "dial"]],
        timer: [["showIcon", "Icon", "grid"], ["showName", "Name", "edit"], ["showRoom", "Room", "door"], ["showState", "Countdown", "stopwatch"], ["showDetail", "Off at", "clock"], ["showGraph", "Ring", "dial"], ["showBattery", "Battery", "battery"]],
        room: [["showIcon", "Icon", "grid"], ["showName", "Name", "edit"], ["showState", "Temperature", "thermo"], ["showDetail", "Humidity & on", "drop"], ["showMode", "Heating", "flame"]],
        sms: [["showIcon", "Icon", "grid"], ["showName", "Name", "edit"], ["showState", "Count / word", "message"], ["showDetail", "From / to", "person"], ["showMode", "Unread", "inbox"]],
        computed: [["showIcon", "Icon", "grid"], ["showName", "Name", "edit"], ["showState", "Value", "sigma"], ["showDetail", "Trend", "trendUp"], ["showGraph", "Graph", "pulse"]],
        // (1.3.2) the Samsung TVs
        tvpower: [["showIcon", "Icon", "grid"], ["showName", "Name", "edit"], ["showState", "On / off", "power"], ["showDetail", "App", "apps"], ["showMode", "Press", "hand"], ["showGraph", "Small TV", "tv"]],
        tvkey: [["showIcon", "Key icon", "remote"], ["showName", "Name", "edit"], ["showState", "Key", "edit"], ["showDetail", "App / power", "apps"], ["showMode", "Power word", "power"], ["showGraph", "Small TV", "tv"]],
        tvapp: [["showIcon", "Icon", "apps"], ["showName", "Name", "edit"], ["showState", "App", "apps"], ["showDetail", "On screen", "tv"], ["showMode", "Power word", "power"], ["showGraph", "Small TV", "tv"]],
        tvremote: [["showIcon", "Pad / icon", "remote"], ["showName", "Name", "edit"], ["showState", "App / key", "apps"], ["showDetail", "Detail", "info"], ["showMode", "Push", "hand"], ["showGraph", "Small TV", "tv"]],
    };
    const SPAN_WORDS = [[3600, "1 h"], [21600, "6 h"], [86400, "24 h"], [604800, "7 d"]];
    /** What a key of each action type is called, for "every … key". */
    const ACTION_WORDS = {
        control: "Control", reading: "Reading", thermostat: "Thermostat", dimmer: "Dimmer", blinds: "Blinds", scene: "Scene", status: "ZIGMon status",
        power: "House power", security: "Security", heatgroup: "Heating", away: "Away / Home", openings: "Windows & doors", batteries: "Batteries",
        zigbee: "Zigbee", timer: "Timer", room: "Room", sms: "SMS", computed: "Computed", alerts: "Security alerts", energy: "Power & cost", gateways: "Gateway health", radio: "Zigbee & radio", smoke: "Smoke detectors",
        tvpower: "TV Power", tvkey: "TV Key", tvapp: "TV App", tvremote: "TV Remote",
    };
    /** What each element is called in the rows. */
    const ELEM_WORDS = { icon: "Icon", badges: "Badges", graph: "Graph", meter: "Gauge / ring", bar: "Level bar" };
    /** The named colours as the grid shows them: round the colour wheel, the quiet ones last. */
    const SWATCH_ORDER = ["red", "coral", "orange", "peach", "amber", "gold", "yellow", "lime", "green", "mint", "teal", "cyan", "sky", "blue",
        "indigo", "lavender", "purple", "magenta", "pink", "rose", "brown", "slate", "silver", "white"];
    const COLOUR_TAB_WORDS = { on: "On colour", off: "Off colour", busy: "Working colour" };
    /** (1.3.4) What Auto means on each tab, under the chip. */
    const AUTO_WORDS = { on: "the item's own", off: "the look's own", busy: "amber" };
    /** (1.3.4) The colour tabs a key has: a lock's Control key also the Working colour (drawn while its command is on its way). */
    function colourTabsOf(kind, itemKind) {
        return kind === "control" && itemKind === "lock" ? ["on", "off", "busy"] : ["on", "off"];
    }

    /** The plugin's version; build.sh checks manifest.json and package.json say the same. */
    const PLUGIN_VERSION = "1.6.2";

    /**
     * What a gateway's tile keeps of a key's settings: everything that changes how the key looks (the property inspector's
     * Look card, a Reading's decimals and colours, a Thermostat's "key shows", a Scene's state, the watts, the sizes); not
     * what a press does - the gateway runs the item's own action with the deck's grants.
     */
    const TILE_KEYS = ["theme", "accent", "accentOff", "accentBusy", "label", "nameFit",
        "showIcon", "showName", "showRoom", "showState", "showDetail", "showMode", "showGraph", "showBattery", "showScale", "showTarget",
        "countdownFrame", "countdownText", "span", "decimals", "warnBelow", "warnAbove", "critBelow", "critAbove",
        "glyph", "sceneShow", "sceneState", "thermoShow", "heatLook", "powerDecimals", "powerUnit", "powerKw", "smsMode", "minutes",
        ...SIZE_KEYS,
        // (5.96.3) what a press does, as a key's options: the gateway holds, ZIGMon runs the rest
        "hold", "byHand", "debounce", "debounceMs", "longMinutes"];
    class CaptureSurface {
        controller = "Keypad";
        deckId = "zigmon-gateway";
        image = "";
        setImage(i) {
            this.image = i;
        }
        setFeedback() { }
        showAlert() { }
        showOk() { }
    }
    /** The SVG inside a data: URI the plugin made (base64 under Node, URI-encoded in a browser). */
    function svgOfUri(uri) {
        const comma = uri.indexOf(",");
        if (comma < 0)
            return "";
        const head = uri.slice(0, comma), body = uri.slice(comma + 1);
        if (head.endsWith(";base64")) {
            const B = globalThis.Buffer;
            if (B)
                return B.from(body, "base64").toString("utf8");
            const bin = atob(body);
            const bytes = new Uint8Array(bin.length);
            for (let i = 0; i < bin.length; i++)
                bytes[i] = bin.charCodeAt(i);
            return new TextDecoder().decode(bytes);
        }
        return decodeURIComponent(body);
    }
    /** A hub that only answers: the items given, online, approved, every feature, no defaults of its own. */
    function stubHub(items, series) {
        return {
            currentPhase: "online", pairCode: null, currentMessage: "",
            item: (id) => (id ? items.get(id) : undefined),
            state: (id) => (id ? items.get(id)?.state : undefined),
            history: () => [],
            series: () => (series && series.length >= 2 ? series.slice() : null),
            supports: () => true,
            sizeDefaults: () => null,
            countdownDefaults: () => ({ frame: true, text: true }),
            powerDefaults: () => ({}),
            smsBook: () => null,
            deckIsApproved: () => true,
            resubscribe: () => undefined,
            retryNow: () => undefined,
            openDashboard: () => false,
            command: async () => ({ ok: true, said: "", state: null }),
        };
    }
    /** The action kinds a key of this item can be, the likeliest first. */
    function kindsFor(rawItem) {
        const it = parseItem(rawItem);
        const all = ACTION_KINDS.filter((k) => fits(k, it));
        const first = kindFor(rawItem);
        return [first, ...all.filter((k) => k !== first)];
    }
    /** The action a key of this item most likely is: its own summary, a TV's power, a thermostat, a light's dimmer... */
    function kindFor(rawItem) {
        const it = parseItem(rawItem);
        if (isExtraKind(it.kind) && it.kind !== "timer" && fits(it.kind, it))
            return it.kind;
        if (it.kind === "tv")
            return "tvpower";
        if (it.kind === "calc" && fits("computed", it))
            return "computed";
        if (fits("status", it))
            return "status";
        if (fits("thermostat", it))
            return "thermostat";
        if (fits("blinds", it))
            return "blinds";
        if (it.cap === "dim" && fits("dimmer", it))
            return "dimmer";
        if (["scene", "sequence", "group", "rule", "schedule", "message", "system"].includes(it.kind) && fits("scene", it))
            return "scene";
        if (fits("control", it))
            return "control";
        if (fits("reading", it))
            return "reading";
        return "control";
    }
    function keyed(inp) {
        const item = parseItem(inp.item);
        const map = new Map();
        for (const o of inp.items ?? []) {
            try {
                const x = parseItem(o);
                map.set(x.id, x);
            }
            catch {
                /* an item that does not parse is not there */
            }
        }
        map.set(item.id, item);
        const kinds = ACTION_KINDS;
        const kind = (typeof inp.kind === "string" && kinds.includes(inp.kind) ? inp.kind : kindFor(inp.item));
        const settings = { ...cleanSettings(inp.settings), item: item.id };
        const surface = new CaptureSurface();
        const view = new ActionView(kind, stubHub(map, inp.series), surface, settings);
        return { view, surface, item };
    }
    /** Runs `f` with Date.now() at `now` (the drawing is then the same each time for the same input). */
    function at(now, f) {
        if (now === undefined || !Number.isFinite(now))
            return f();
        const real = Date.now;
        Date.now = () => now;
        try {
            return f();
        }
        finally {
            Date.now = real;
        }
    }
    /** A tile's settings as a key keeps them: the plugin's own rules (normalizeAction), without its item (ZIGMon's slot has it). */
    function cleanSettings(raw) {
        const s = normalizeAction(raw);
        const out = {};
        for (const k of TILE_KEYS)
            if (s[k] !== undefined)
                out[k] = s[k];
        return out;
    }
    /** The key's SVG, exactly as the plugin draws it on a Stream Deck key (144 x 144). */
    function renderTile(inp) {
        return at(inp.now, () => {
            const k = keyed(inp);
            try {
                k.view.draw(true);
                return svgOfUri(k.surface.image);
            }
            finally {
                k.view.dispose();
            }
        });
    }
    /**
     * The property inspector's Look card for this tile: the key in every look, lit and unlit, the heating looks, which
     * size rows and chips it has - by the same code that draws the key (ActionView.previewSet, elems).
     */
    function tileLooks(inp) {
        return at(inp.now, () => {
            const k = keyed(inp);
            try {
                k.view.draw(true);
                const svg = svgOfUri(k.surface.image);
                const ps = k.view.previewSet();
                const s = k.view.settings;
                const kind = k.view.kind;
                const info = INFO[kind].map(([key, word, icon]) => {
                    const v = s[key];
                    return { key, word, icon, on: typeof v === "boolean" ? v : key === "showGraph" ? kind !== "thermostat" : key !== "showScale" };
                });
                return {
                    kind, svg,
                    themes: ps ? ps.themes.map((t) => ({ id: t.id, name: t.name, hint: THEMES.find((x) => x.id === t.id)?.hint ?? "", svg: svgOfUri(t.image) })) : [],
                    on: ps ? svgOfUri(ps.on) : "", off: ps ? svgOfUri(ps.off) : "", words: ps ? ps.words : ["On", "Off"],
                    heat: ps?.heat ? ps.heat.map((x) => ({ id: x.id, name: HEAT_LOOKS[x.id - 1] ?? String(x.id), svg: svgOfUri(x.image) })) : [],
                    elems: k.view.elems().map((r) => ({ role: r, key: ELEM_KEYS[r], word: ELEM_WORDS[r] })),
                    texts: textRolesNow(kind, s).map(([r, w]) => ({ role: r, key: TEXT_KEYS[r], word: w })),
                    info,
                    colourTabs: colourTabsOf(kind, k.item.kind),
                    autoOn: autoColour(kind, k.item),
                    countdown: COUNTDOWN_KINDS.has(kind),
                    watts: WATTS_KINDS.has(kind),
                };
            }
            finally {
                k.view.dispose();
            }
        });
    }
    /** The item's own On colour (what Auto means), as the inspector's chip shows it. */
    function autoColour(kind, it) {
        if (kind === "dimmer")
            return P.warn;
        if (kind === "thermostat")
            return P.orange;
        if (kind === "blinds")
            return P.purple;
        if (kind === "reading" || kind === "computed") {
            const a = it.attrs[0];
            return readingAccent(a?.key ?? "", a?.unit ?? "").accent;
        }
        return lookFor(it.kind, it.icon).accent;
    }
    /** The key drawn with another icon (null = Automatic), lit and unlit, for the icon picker. */
    function glyphLooks(inp, glyph) {
        return at(inp.now, () => {
            const k = keyed(inp);
            try {
                const g = k.view.glyphPreview(glyph);
                return g ? { on: svgOfUri(g.on), off: svgOfUri(g.off) } : null;
            }
            finally {
                k.view.dispose();
            }
        });
    }

    exports.ACCENTS = ACCENTS;
    exports.ACCENT_IDS = ACCENT_IDS;
    exports.ACTION_KINDS = ACTION_KINDS;
    exports.ACTION_WORDS = ACTION_WORDS;
    exports.AUTO_WORDS = AUTO_WORDS;
    exports.COLOUR_TAB_WORDS = COLOUR_TAB_WORDS;
    exports.COUNTDOWN_KINDS = COUNTDOWN_KINDS;
    exports.ELEM_KEYS = ELEM_KEYS;
    exports.ELEM_ROLES = ELEM_ROLES;
    exports.ELEM_WORDS = ELEM_WORDS;
    exports.FONT = FONT;
    exports.GLYPHS = GLYPHS;
    exports.GLYPH_GROUPS = GLYPH_GROUPS;
    exports.HEAT_LOOKS = HEAT_LOOKS;
    exports.INFO = INFO;
    exports.LABEL_MOST = LABEL_MOST;
    exports.NAME_FITS = NAME_FITS;
    exports.PLUGIN_VERSION = PLUGIN_VERSION;
    exports.POWER_DECIMALS = POWER_DECIMALS;
    exports.POWER_KWS = POWER_KWS;
    exports.POWER_UNITS = POWER_UNITS;
    exports.SCENE_STATES = SCENE_STATES;
    exports.SIZE_KEYS = SIZE_KEYS;
    exports.SMS_MODES = SMS_MODES;
    exports.SPANS = SPANS;
    exports.SPAN_WORDS = SPAN_WORDS;
    exports.SWATCH_ORDER = SWATCH_ORDER;
    exports.TEXT_KEYS = TEXT_KEYS;
    exports.TEXT_MAX = TEXT_MAX;
    exports.TEXT_MIN = TEXT_MIN;
    exports.TEXT_ROLES = TEXT_ROLES;
    exports.TEXT_STEP = TEXT_STEP;
    exports.THEMES = THEMES;
    exports.THEME_IDS = THEME_IDS;
    exports.TILE_KEYS = TILE_KEYS;
    exports.TIMER_MOST = TIMER_MOST;
    exports.WATTS_KINDS = WATTS_KINDS;
    exports.cleanColourSetting = cleanColourSetting;
    exports.cleanSettings = cleanSettings;
    exports.cleanSize = cleanSize;
    exports.colourOf = colourOf;
    exports.colourTabsOf = colourTabsOf;
    exports.glyphLooks = glyphLooks;
    exports.iconMarkup = iconMarkup;
    exports.kindFor = kindFor;
    exports.kindsFor = kindsFor;
    exports.renderTile = renderTile;
    exports.svgOfUri = svgOfUri;
    exports.textRolesNow = textRolesNow;
    exports.tileLooks = tileLooks;

    return exports;

})({});
