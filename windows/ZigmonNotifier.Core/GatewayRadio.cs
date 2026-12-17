using System;
using System.Collections.Generic;
using System.Globalization;
using System.Linq;
using System.Text.Json;

namespace ZigmonNotifier.Core;

// (1.9.0, ZIGMon 5.76) An ESP32 gateway's EFR32 radio: what its Zigbee monitor hears and how its Interference guard finds
// the channel - in the Gateways window (a panel on the gateway's card) and in the tray's overview ("Zigbee & radio").
// Numbers and words only, never an address.

/// <summary>One gateway's Zigbee monitor and Interference guard, as ZIGMon sends them ("zradio" / overview "radio").</summary>
public sealed record GatewayRadio
{
    public int? Devices { get; init; }
    public int Unknown { get; init; }
    public int? Channel { get; init; }
    public int? PerMin { get; init; }
    public int? Airtime { get; init; }
    public int? Acked { get; init; }
    public bool Open { get; init; }
    public bool Guard { get; init; }
    public int? Noise { get; init; }
    public int? Baseline { get; init; }
    public int? Best { get; init; }
    public int? Gain { get; init; }
    public int? GuardChannel { get; init; }
    public bool Interference { get; init; }
    public bool Jamming { get; init; }
    /// <summary>Its gateway's name (the overview's rows only).</summary>
    public string Name { get; init; } = "";

    public bool Monitor => Devices is not null || PerMin is not null;
}

/// <summary>A fact of the radio panel: a label, its value and its colour.</summary>
public sealed record RadioChip(string Label, string Value, string Tone);

/// <summary>The radio panel on a gateway's card: its state in a word (and colour), a line saying why, the facts.</summary>
public sealed record RadioPanelView(string State, string Tone, string Line, IReadOnlyList<RadioChip> Chips);

public static partial class ProtocolParser
{
    public const int RadioMost = 3;

    /// <summary>A "zradio" / overview "radio" object; null when it says nothing (no monitor, no guard). Every number bounded.</summary>
    internal static GatewayRadio? RadioOf(JsonElement o)
    {
        if (o.ValueKind != JsonValueKind.Object) return null;
        static int? Between(int? v, int lo, int hi) => v is { } x && x >= lo && x <= hi ? x : null;
        var r = new GatewayRadio
        {
            Devices = Between(Int(o, "devices"), 0, 100_000),
            Unknown = Between(Int(o, "unknown"), 0, 100_000) ?? 0,
            Channel = Between(Int(o, "channel"), 11, 26),
            PerMin = Between(Int(o, "per_min"), 0, 10_000_000),
            Airtime = Between(Int(o, "airtime"), 0, 100),
            Acked = Between(Int(o, "acked"), 0, 100),
            Open = Bool(o, "open") == true,
            Guard = Bool(o, "guard") == true,
            Noise = Between(Int(o, "noise"), -127, 20),
            Baseline = Between(Int(o, "baseline"), -127, 20),
            Best = Between(Int(o, "best"), 11, 26),
            Gain = Between(Int(o, "gain"), -100, 100),
            GuardChannel = Between(Int(o, "guard_channel"), 11, 26),
            Interference = Bool(o, "interference") == true,
            Jamming = Bool(o, "jamming") == true,
            Name = Str(o, "name", NameMax),
        };
        return r.Monitor || r.Guard ? r : null;
    }

    /// <summary>hello.overview.radio: up to three gateways' radios.</summary>
    internal static IReadOnlyList<GatewayRadio> RadiosOf(JsonElement overview)
    {
        var list = new List<GatewayRadio>();
        if (!overview.TryGetProperty("radio", out var a) || a.ValueKind != JsonValueKind.Array) return list;
        foreach (var x in a.EnumerateArray())
        {
            if (list.Count >= RadioMost) break;
            if (RadioOf(x) is { Name.Length: > 0 } r) list.Add(r);
        }
        return list;
    }
}

public static class RadioViews
{
    private static readonly CultureInfo Inv = CultureInfo.InvariantCulture;

    /// <summary>The worst first: jamming, interference, an open network, devices not known, then all quiet.</summary>
    public static (string Word, string Tone) State(GatewayRadio r)
    {
        if (r.Jamming) return ("Jamming", Tones.Crit);
        if (r.Interference) return ("Interference", Tones.Warn);
        if (r.Open) return ("Open for joining", Tones.Warn);
        if (r.Unknown > 0) return (r.Unknown == 1 ? "1 device not known" : r.Unknown.ToString(Inv) + " not known", Tones.Warn);
        return ("Quiet", Tones.Ok);
    }

    public static RadioPanelView Panel(GatewayRadio r)
    {
        var (word, tone) = State(r);
        var chips = new List<RadioChip>();
        if (r.Devices is { } d)
            chips.Add(new RadioChip("Zigbee devices", d.ToString(Inv), r.Unknown > 0 ? Tones.Warn : Tones.Ok));
        if (r.PerMin is { } pm)
            chips.Add(new RadioChip("Traffic", pm.ToString(Inv) + "/min", Tones.Info));
        if (r.Acked is { } ak)
            chips.Add(new RadioChip("Delivered", ak.ToString(Inv) + " %", ak >= 95 ? Tones.Ok : ak >= 80 ? Tones.Warn : Tones.Crit));
        if (r.Noise is { } n)
        {
            int up = r.Baseline is { } b ? n - b : 0;
            chips.Add(new RadioChip("Noise" + (r.GuardChannel is { } gc ? " · ch " + gc.ToString(Inv) : ""), n.ToString(Inv) + " dBm" + (up > 0 ? " (+" + up.ToString(Inv) + ")" : ""),
                r.Jamming ? Tones.Crit : r.Interference ? Tones.Warn : Tones.Ok));
        }
        int ch = r.GuardChannel ?? r.Channel ?? 0;
        if (r.Best is { } best && best != ch && (r.Gain ?? 0) >= 3)
            chips.Add(new RadioChip("Quieter", "channel " + best.ToString(Inv) + " · " + (r.Gain ?? 0).ToString(Inv) + " dB", Tones.Info));
        string line = r.Jamming ? "The whole 2.4 GHz band is raised at once: something transmits across it."
            : r.Interference ? "The Zigbee channel is louder or busier than its baseline: its devices may miss messages."
            : r.Open ? "The network allows new devices to join right now."
            : r.Unknown > 0 ? "A device the monitor does not know talks on the network."
            : r.Channel is { } c ? "Channel " + c.ToString(Inv) + (r.Airtime is { } at ? " · busy " + at.ToString(Inv) + " % of the time" : "")
            : "Listening.";
        return new RadioPanelView(word, tone, line, chips);
    }

    /// <summary>The tray's "Zigbee & radio" group: a line a gateway, its worst state first.</summary>
    public static OverviewGroup? Group(IReadOnlyList<GatewayRadio> radios)
    {
        if (radios.Count == 0) return null;
        static int Rank(GatewayRadio r) => r.Jamming ? 0 : r.Interference ? 1 : r.Open || r.Unknown > 0 ? 2 : 3;
        var lines = radios.OrderBy(Rank).Select(r =>
        {
            var (word, tone) = State(r);
            string text = r.Name + (r.Devices is { } d ? " · " + d.ToString(Inv) + " Zigbee devices" : r.Noise is { } n ? " · " + n.ToString(Inv) + " dBm" : "");
            return new OverviewLine(text, word, ToneOf(tone), "#esp") { Topic = TopicNames.Gateways };
        }).ToList();
        int worst = radios.Min(Rank);
        var gt = worst == 0 ? OverviewTone.Crit : worst <= 2 ? OverviewTone.Warn : OverviewTone.Ok;
        int devices = radios.Sum(r => r.Devices ?? 0);
        return new OverviewGroup("radio", "Zigbee & radio", devices > 0 ? devices.ToString(Inv) : radios.Count.ToString(Inv), gt, "#esp", lines, "", 0);
    }

    private static OverviewTone ToneOf(string tone) => tone == Tones.Crit ? OverviewTone.Crit : tone == Tones.Warn ? OverviewTone.Warn
        : tone == Tones.Info ? OverviewTone.Info : OverviewTone.Ok;
}
