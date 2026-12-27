using System;
using System.Collections.Generic;

namespace ZigmonNotifier.Core;

/// <summary>What the key is, as ZIGMon tells it (hello.key).</summary>
public sealed record KeyInfo(string Name, int Devices, string Hint);

/// <summary>hello: who answers and where the event stream stands.</summary>
public sealed record HelloInfo(
    int Api, string Server, string Version, string House, KeyInfo Key, string Boot, long Seq)
{
    /// <summary>
    /// Whether hello carried an "app" field at all. ZIGMon from 5.58 always does (an
    /// object, or null when its package holds no app); older ones do not, and are
    /// then asked about updates only when the user asks.
    /// </summary>
    public bool AdvertisesApp { get; init; }

    /// <summary>The app version this ZIGMon offers (hello.app.version), when it offers one.</summary>
    public string? AppVersion { get; init; }

    /// <summary>(1.7.0) Whether ZIGMon wants a new key, and how often (hello.rotate, ZIGMon 5.67); none from an older ZIGMon.</summary>
    public KeyRotation Rotate { get; init; } = KeyRotation.None;

    /// <summary>(1.7.0) The mark of what this key may do (hello.perms, ZIGMon 5.67): the wait says it again, and a new one
    /// means a permission changed in ZIGMon - looked at at once. Null from an older ZIGMon.</summary>
    public string? Perms { get; init; }

    /// <summary>What the key may do with SMS (hello.sms, ZIGMon 5.59.4); <see cref="SmsPermissions.None"/> from an older ZIGMon.</summary>
    public SmsPermissions Sms { get; init; } = SmsPermissions.None;

    /// <summary>(1.4.4) What the key may do with the TVs (hello.tv, ZIGMon 5.62); <see cref="RemotePermissions.None"/> from an older ZIGMon.</summary>
    public RemotePermissions Remote { get; init; } = RemotePermissions.None;

    /// <summary>(1.4.7) What the key may do with the topic windows (hello.topics, ZIGMon 5.63); <see cref="TopicPermissions.None"/> from an older ZIGMon.</summary>
    public TopicPermissions Topics { get; init; } = TopicPermissions.None;
    /// <summary>(1.4.7) The house at a glance for the tray menu (hello.overview, ZIGMon 5.63) - null when the key is not granted it.</summary>
    public TrayOverview? Overview { get; init; }
    /// <summary>What the key may do from the windows - switch sockets, hush the alerts - and whether ZIGMon has the app's own
    /// windows (offline, alerts) at all (hello.controls); <see cref="ControlPermissions.None"/> from an older ZIGMon.</summary>
    public ControlPermissions Controls { get; init; } = ControlPermissions.None;
    /// <summary>(ZIGMon 5.90) What the key may do with the gateways' audio (hello.audio, ZIGMon 5.90); <see cref="AudioPermissions.None"/> from an older ZIGMon.</summary>
    public AudioPermissions Audio { get; init; } = AudioPermissions.None;
    /// <summary>(1.12.1, ZIGMon 5.93.1) The hardware tools this key may use (hello.hardware); none from an older ZIGMon.</summary>
    public HardwarePermissions Hardware { get; init; } = HardwarePermissions.None;
}

/// <summary>One sensor the key may see.</summary>
public sealed record SensorInfo(
    string Id, string Name, string? Room, string Kind, bool? Active, DateTimeOffset? At,
    int? Battery, bool Online)
{
    public SensorInfo WithState(bool? active, DateTimeOffset? at) => this with { Active = active, At = at };

    /// <summary>For a condition (kind "rule"): the condition in words, "temperature ≥ 25 °C".</summary>
    public string? RuleText { get; init; }
    /// <summary>For a condition: the value now, with its unit, "23.4 °C".</summary>
    public string? ValueText { get; init; }
    /// <summary>For a condition: the name of the device it watches.</summary>
    public string? DeviceName { get; init; }
}

public sealed record SensorsSnapshot(string Boot, long Seq, IReadOnlyList<SensorInfo> Sensors);

/// <summary>A trigger event (an edge) of one sensor.</summary>
public sealed record TriggerEvent(
    long Seq, DateTimeOffset At, string Device, string Name, string? Room, string Kind,
    string Key, bool? Active, string What)
{
    /// <summary>For kind "sms": the message that came in.</summary>
    public SmsMessage? Sms { get; init; }
    /// <summary>For kind "deck" (key "sms"): what the Stream Deck asks this app to show.</summary>
    public DeckAsk? Deck { get; init; }
    /// <summary>(1.4.7) For kind "alert": a standing alert of ZIGMon's, with where it is on the dashboard.</summary>
    public AlertInfo? Alert { get; init; }
}

public sealed record WaitResult(string Boot, long Seq, bool Reset, IReadOnlyList<TriggerEvent> Events)
{
    /// <summary>(1.7.0) The mark of what the key may do now (ZIGMon 5.67); null from an older ZIGMon.</summary>
    public string? Perms { get; init; }
}

/// <summary>(1.7.0) hello.rotate: how often ZIGMon has its keys changed (0 = never by itself), and whether this one is due.</summary>
public sealed record KeyRotation(int EveryDays, bool Due)
{
    public static readonly KeyRotation None = new(0, false);
}

/// <summary>The sensor kinds protocol v1 knows; anything else is shown as "other".</summary>
public static class SensorKinds
{
    public const string Motion = "motion";
    public const string Contact = "contact";
    public const string Leak = "leak";
    public const string Smoke = "smoke";
    public const string Gas = "gas";
    public const string Co = "co";
    public const string Tamper = "tamper";
    public const string Vibration = "vibration";
    public const string Button = "button";
    /// <summary>A condition an administrator set in ZIGMon on any attribute of any device (5.58).</summary>
    public const string Rule = "rule";
    /// <summary>A test alert sent from ZIGMon's dashboard (Settings - Desktop app - Test alert, 5.59.2).</summary>
    public const string Test = "test";
    public const string Other = "other";
    /// <summary>An SMS that came in (5.59.4): not a sensor, never an alert - the app's SMS card.</summary>
    public const string Sms = "sms";
    /// <summary>A Stream Deck key asking this app for something (5.59.4): not a sensor either.</summary>
    public const string Deck = "deck";
    /// <summary>(1.4.7) A standing alert of ZIGMon's (an evil twin of the Wi-Fi, ...): a card with a Show button, not a sensor.</summary>
    public const string Alert = "alert";

    public static readonly IReadOnlyList<string> All =
        new[] { Motion, Contact, Leak, Smoke, Gas, Co, Tamper, Vibration, Button, Rule, Test };

    public static string Normalize(string? kind)
    {
        string k = (kind ?? string.Empty).Trim().ToLowerInvariant();
        foreach (var known in All) if (known == k) return known;
        return Other;
    }
}
