using System;
using System.Collections.Generic;
using System.Globalization;
using System.Linq;
using System.Text.Json;

namespace ZigmonNotifier.Core;

// ---- (1.7.0, ZIGMon 5.67) the Energy and prices window: what GET topic&name=energy answers --------------------------
// What the metered sockets and lights used and what it cost - today, yesterday, this month and last, this year and
// last - each one's share, thirty days and twelve months back, a typical day, where it is heading, and the spot prices
// with the cheapest hours ahead. Names only; every field checked; every list bounded.

public sealed record EnergyPeriod(double Kwh, double? Cost);

public sealed record EnergyDevice(string Name, string? Room, string Kind, double? W, bool On, double TodayKwh, double MonthKwh,
    double LastMonthKwh, double YearKwh, double? TodayCost, double? MonthCost, double? YearCost, double Share);

public sealed record EnergyPoint(DateTimeOffset At, double Kwh, double? Cost);

public sealed record EnergyForecast(double ADayKwh, double TodayKwh, double? TodayCost, double MonthKwh, double? MonthCost,
    double YearKwh, double? YearCost, double? VsLastMonth, double DaysIn, int DaysTotal);

public sealed record SpotSlot(DateTimeOffset Start, DateTimeOffset End, double Price);

public sealed record SpotWindow(int Hours, DateTimeOffset Start, DateTimeOffset End, double Price);

public sealed record SpotInfo(string Unit, double? Now, DateTimeOffset? Until, IReadOnlyList<SpotSlot> Today, IReadOnlyList<SpotSlot> Tomorrow,
    double? Low, double? High, double? Avg, IReadOnlyList<SpotWindow> Cheapest);

public sealed record EnergyData(string? Currency, double? Price, double? Standing, double? PowerW,
    IReadOnlyDictionary<string, EnergyPeriod> Periods, EnergyForecast Forecast, IReadOnlyList<EnergyDevice> Devices, int DevicesTotal,
    IReadOnlyList<EnergyPoint> Days, IReadOnlyList<EnergyPoint> Months, IReadOnlyList<double?> Typical, SpotInfo? Spot)
{
    public EnergyPeriod Period(string name) => Periods.TryGetValue(name, out var p) ? p : new EnergyPeriod(0, null);
}

public static partial class ProtocolParser
{
    public static readonly string[] EnergyPeriods = { "today", "yesterday", "month", "last_month", "year", "last_year" };

    private static double? Amount(JsonElement o, string name, double most = 1e8)
    {
        if (!o.TryGetProperty(name, out var v) || v.ValueKind != JsonValueKind.Number || !v.TryGetDouble(out double d)) return null;
        return double.IsFinite(d) && d >= 0 && d <= most ? d : null;
    }

    private static double? Signed(JsonElement o, string name, double most = 1e6)
    {
        if (!o.TryGetProperty(name, out var v) || v.ValueKind != JsonValueKind.Number || !v.TryGetDouble(out double d)) return null;
        return double.IsFinite(d) && Math.Abs(d) <= most ? d : null;
    }

    private static DateTimeOffset? Unix(JsonElement e)
    {
        if (e.ValueKind != JsonValueKind.Number || !e.TryGetDouble(out double t) || !double.IsFinite(t)) return null;
        return t is >= 978307200 and <= 7258118400 ? DateTimeOffset.FromUnixTimeSeconds((long)t) : null;
    }

    internal static EnergyData EnergyOf(JsonElement r)
    {
        var periods = new Dictionary<string, EnergyPeriod>(StringComparer.Ordinal);
        if (r.TryGetProperty("periods", out var ps) && ps.ValueKind == JsonValueKind.Object)
            foreach (var name in EnergyPeriods)
                if (ps.TryGetProperty(name, out var p) && p.ValueKind == JsonValueKind.Object && Amount(p, "kwh") is { } k)
                    periods[name] = new EnergyPeriod(k, Amount(p, "cost"));

        var devices = new List<EnergyDevice>();
        foreach (var d in Rows(r, "devices", 60))
        {
            if (d.ValueKind != JsonValueKind.Object || Str(d, "name", NameMax) is not { Length: > 0 } name) continue;
            devices.Add(new EnergyDevice(name, Opt(d, "room", RoomMax), OneOf(d, "kind", "socket", "socket", "light"),
                Signed(d, "w", 1e7), Bool(d, "on") == true, Amount(d, "today_kwh") ?? 0, Amount(d, "month_kwh") ?? 0,
                Amount(d, "last_month_kwh") ?? 0, Amount(d, "year_kwh") ?? 0, Amount(d, "today_cost"), Amount(d, "month_cost"),
                Amount(d, "year_cost"), Math.Clamp(Amount(d, "share") ?? 0, 0, 100)));
        }

        static List<EnergyPoint> Series(JsonElement r, string name, int most)
        {
            var list = new List<EnergyPoint>();
            foreach (var x in Rows(r, name, most))
            {
                if (x.ValueKind != JsonValueKind.Object || !x.TryGetProperty("ts", out var ts) || Unix(ts) is not { } at) continue;
                list.Add(new EnergyPoint(at, Amount(x, "kwh") ?? 0, Amount(x, "cost")));
            }
            list.Sort((a, b) => a.At.CompareTo(b.At));
            return list;
        }

        var typical = new List<double?>();
        if (r.TryGetProperty("typical", out var ty) && ty.ValueKind == JsonValueKind.Array && ty.GetArrayLength() == 24)
            foreach (var h in ty.EnumerateArray())
                typical.Add(h.ValueKind == JsonValueKind.Number && h.TryGetDouble(out double w) && double.IsFinite(w) && w is >= 0 and < 1e7 ? w : null);

        var f = r.TryGetProperty("forecast", out var fo) && fo.ValueKind == JsonValueKind.Object ? fo : default;
        bool hasF = f.ValueKind == JsonValueKind.Object;
        var forecast = new EnergyForecast(
            hasF ? Amount(f, "a_day_kwh") ?? 0 : 0, hasF ? Amount(f, "today_kwh") ?? 0 : 0, hasF ? Amount(f, "today_cost") : null,
            hasF ? Amount(f, "month_kwh") ?? 0 : 0, hasF ? Amount(f, "month_cost") : null,
            hasF ? Amount(f, "year_kwh") ?? 0 : 0, hasF ? Amount(f, "year_cost") : null,
            hasF ? Signed(f, "vs_last_month", 100000) : null, hasF ? Math.Clamp(Amount(f, "days_in") ?? 0, 0, 31) : 0,
            hasF && Int(f, "days_total") is { } dt && dt is >= 28 and <= 31 ? dt : 30);

        int total = Int(r, "devices_total") is { } t && t >= devices.Count && t < 100_000 ? t : devices.Count;
        return new EnergyData(Opt(r, "currency", 8), Amount(r, "price_per_kwh", 1e5), Amount(r, "standing", 1e7), Signed(r, "power_w", 1e7),
            periods, forecast, devices, total, Series(r, "days", 40), Series(r, "months", 24), typical, SpotOf(r));
    }

    private static SpotInfo? SpotOf(JsonElement r)
    {
        if (!r.TryGetProperty("spot", out var s) || s.ValueKind != JsonValueKind.Object) return null;

        static List<SpotSlot> Slots(JsonElement s, string name)
        {
            var list = new List<SpotSlot>();
            foreach (var x in Rows(s, name, 200))
            {
                if (x.ValueKind != JsonValueKind.Array || x.GetArrayLength() != 3) continue;
                if (Unix(x[0]) is not { } a || Unix(x[1]) is not { } b || b <= a || b - a > TimeSpan.FromHours(2)) continue;
                if (x[2].ValueKind != JsonValueKind.Number || !x[2].TryGetDouble(out double p) || !double.IsFinite(p) || Math.Abs(p) > 1e5) continue;
                list.Add(new SpotSlot(a, b, p));
            }
            list.Sort((a, b) => a.Start.CompareTo(b.Start));
            return list;
        }
        var cheap = new List<SpotWindow>();
        foreach (var c in Rows(s, "cheapest", 6))
        {
            if (c.ValueKind != JsonValueKind.Object || Int(c, "hours") is not { } h || h is < 1 or > 24) continue;
            if (!c.TryGetProperty("start", out var st) || Unix(st) is not { } a) continue;
            if (!c.TryGetProperty("end", out var en) || Unix(en) is not { } b || b <= a) continue;
            if (Signed(c, "price", 1e5) is not { } p) continue;
            cheap.Add(new SpotWindow(h, a, b, p));
        }
        DateTimeOffset? until = s.TryGetProperty("until", out var u) ? Unix(u) : null;
        return new SpotInfo(Str(s, "unit", 12), Signed(s, "now", 1e5), until, Slots(s, "today"), Slots(s, "tomorrow"),
            Signed(s, "low", 1e5), Signed(s, "high", 1e5), Signed(s, "avg", 1e5), cheap);
    }
}

// ---- the window's own words and figures --------------------------------------------------------------------------

public sealed record EnergyTile(string Label, string Value, string Sub, string Tone, string Delta = "", string DeltaTone = "");
public sealed record EnergyDeviceRow(string Name, string Sub, string Kind, string Kwh, string Cost, string Share, double Fraction, string Today,
    string Now, bool On, string Tone);
public sealed record EnergyBar(double Value, string Label, string Tip, bool Current);
public sealed record EnergyHeading(string Label, string Value, string Sub, double Progress, string Tone);
public sealed record EnergyWindowLine(string Hours, string When, string Price, string Saving);

public sealed record EnergyView(IReadOnlyList<TopicStat> Stats, string Summary, IReadOnlyList<EnergyTile> Tiles,
    IReadOnlyList<EnergyDeviceRow> Devices, string DevicesMore, IReadOnlyList<EnergyBar> DaysKwh, IReadOnlyList<EnergyBar> DaysCost,
    IReadOnlyList<EnergyBar> Months, IReadOnlyList<EnergyBar> Typical, string DaysAverage, string MonthsAverage, string TypicalPeak,
    IReadOnlyList<EnergyHeading> Heading, string HeadingNote, bool HasCost, bool HasSpot, string SpotNow, string SpotRange,
    IReadOnlyList<EnergyWindowLine> Cheapest, string PriceNote);

public static class EnergyViews
{
    private static readonly CultureInfo Inv = CultureInfo.InvariantCulture;

    public static string Money(double? v, string? cur) => v is { } x && double.IsFinite(x) ? NativeViews.Money(x, cur) : "—";

    public static string Price(double v, string unit) => v.ToString("0.00", Inv) + (unit.Length > 0 ? " " + unit : "");

    /// <summary>"↑ 12 %" / "↓ 4 %" / "≈ same" against what came before; the tone says whether it is good news.</summary>
    public static (string Text, string Tone) Delta(double now, double before)
    {
        if (before <= 0.05) return ("", "");
        double pct = 100.0 * (now - before) / before;
        if (Math.Abs(pct) < 3) return ("≈ same as before", Tones.Muted);
        return ((pct > 0 ? "↑ " : "↓ ") + Math.Abs(pct).ToString("0", Inv) + " %", pct > 0 ? Tones.Warn : Tones.Ok);
    }

    public static EnergyView Build(EnergyData d, DateTimeOffset now)
    {
        string? cur = d.Currency;
        bool hasCost = d.Price is not null;
        var today = d.Period("today");
        var yesterday = d.Period("yesterday");
        var month = d.Period("month");
        var lastMonth = d.Period("last_month");
        var year = d.Period("year");
        var lastYear = d.Period("last_year");
        var f = d.Forecast;
        var local = now.ToLocalTime();

        // the four tiles at the top: today, this month, where the month is heading, the price now
        var dT = Delta(today.Kwh, f.ADayKwh * Math.Max(0.02, (local.TimeOfDay.TotalHours) / 24.0));
        var dM = Delta(f.MonthKwh, lastMonth.Kwh);
        var tiles = new List<EnergyTile>
        {
            new("Today", hasCost ? Money(today.Cost, cur) : TopicFormat.Kwh(today.Kwh),
                hasCost ? TopicFormat.Kwh(today.Kwh) + " so far" : "so far", Tones.Accent, dT.Text.Length > 0 ? dT.Text + " vs. a usual day" : "", dT.Tone),
            new("This month", hasCost ? Money(month.Cost, cur) : TopicFormat.Kwh(month.Kwh),
                (hasCost ? TopicFormat.Kwh(month.Kwh) + " · " : "") + "day " + Math.Ceiling(Math.Max(1, f.DaysIn)).ToString("0", Inv) + " of " + f.DaysTotal.ToString(Inv),
                Tones.Info),
            new("Month's end", hasCost ? Money(f.MonthCost, cur) : TopicFormat.Kwh(f.MonthKwh),
                (hasCost ? "≈ " + TopicFormat.Kwh(f.MonthKwh) : "at this pace") + (d.Standing is > 0 && hasCost ? " · with the standing charge" : ""),
                Tones.Warn, dM.Text.Length > 0 ? dM.Text + " vs. last month" : "", dM.Tone),
            d.Spot is { Now: { } sp } s
                ? new EnergyTile("Price now", Price(sp, s.Unit), s.Until is { } u && u > now ? "spot · until " + u.ToLocalTime().ToString("HH:mm", Inv) : "spot price",
                    s.Avg is { } av ? (sp <= av * 0.85 ? Tones.Ok : sp >= av * 1.15 ? Tones.Crit : Tones.Warn) : Tones.Info,
                    s.Avg is { } av2 ? (sp < av2 ? "below" : "above") + " today's average " + av2.ToString("0.00", Inv) : "", s.Avg is { } av3 && sp < av3 ? Tones.Ok : Tones.Warn)
                : new EnergyTile("Your price", d.Price is { } pr ? pr.ToString("0.00", Inv) + (cur is null ? "" : " " + cur) + "/kWh" : "not set",
                    d.Standing is > 0 ? "+ " + Money(d.Standing, cur) + " a month standing" : hasCost ? "flat price" : "set it in ZIGMon's Settings",
                    hasCost ? Tones.Info : Tones.Muted),
        };

        // the window's header numbers, as every topic window has them
        var stats = new List<TopicStat>
        {
            new("Now", TopicFormat.Watts(d.PowerW), Tones.Accent, "drawn this moment"),
            new("Yesterday", hasCost ? Money(yesterday.Cost, cur) : TopicFormat.Kwh(yesterday.Kwh), Tones.Info, TopicFormat.Kwh(yesterday.Kwh)),
            new("Last month", hasCost ? Money(lastMonth.Cost, cur) : TopicFormat.Kwh(lastMonth.Kwh), Tones.Info, TopicFormat.Kwh(lastMonth.Kwh)),
            new("This year", hasCost ? Money(year.Cost, cur) : TopicFormat.Kwh(year.Kwh), Tones.Info,
                TopicFormat.Kwh(year.Kwh) + (lastYear.Kwh > 0 ? " · last year " + TopicFormat.Kwh(lastYear.Kwh) : "")),
        };

        // what uses it
        double most = Math.Max(0.001, d.Devices.Count == 0 ? 0 : d.Devices.Max(x => x.MonthKwh));
        var rows = d.Devices.Select(x => new EnergyDeviceRow(x.Name,
                string.Join(" · ", new[] { x.Room, x.Kind == "light" ? "light" : "socket" }.Where(s => !string.IsNullOrEmpty(s))),
                x.Kind, TopicFormat.Kwh(x.MonthKwh), hasCost ? Money(x.MonthCost, cur) : "",
                x.Share.ToString(x.Share < 10 ? "0.0" : "0", Inv) + " %", Math.Clamp(x.MonthKwh / most, 0, 1),
                "today " + TopicFormat.Kwh(x.TodayKwh), x.W is { } w && w > 0.5 ? TopicFormat.Watts(w) : x.On ? "on" : "off", x.On,
                x.Share >= 40 ? Tones.Warn : x.Kind == "light" ? Tones.Info : Tones.Accent))
            .ToList();
        string more = d.DevicesTotal > d.Devices.Count ? "and " + (d.DevicesTotal - d.Devices.Count).ToString(Inv) + " more" : "";

        // thirty days, twelve months, a typical day
        var days = d.Days.ToList();
        var daysKwh = days.Select((x, i) => new EnergyBar(x.Kwh, DayLabel(x.At, i, days.Count),
            x.At.ToLocalTime().ToString("ddd d MMM", Inv) + "\n" + TopicFormat.Kwh(x.Kwh) + (x.Cost is { } c ? " · " + Money(c, cur) : ""),
            i == days.Count - 1)).ToList();
        var daysCost = days.Select((x, i) => new EnergyBar(x.Cost ?? 0, DayLabel(x.At, i, days.Count),
            x.At.ToLocalTime().ToString("ddd d MMM", Inv) + "\n" + Money(x.Cost, cur) + " · " + TopicFormat.Kwh(x.Kwh), i == days.Count - 1)).ToList();
        var full = days.Take(Math.Max(0, days.Count - 1)).Where(x => x.Kwh > 0).ToList();
        string daysAvg = full.Count == 0 ? "" : "a day on average " + TopicFormat.Kwh(full.Average(x => x.Kwh))
            + (hasCost && full.All(x => x.Cost is not null) ? " · " + Money(full.Average(x => x.Cost!.Value), cur) : "");
        var months = d.Months.Select((x, i) => new EnergyBar(hasCost ? x.Cost ?? 0 : x.Kwh, x.At.ToLocalTime().ToString("MMM", Inv),
            x.At.ToLocalTime().ToString("MMMM yyyy", Inv) + "\n" + TopicFormat.Kwh(x.Kwh) + (x.Cost is { } c ? " · " + Money(c, cur) : "")
            + (i == d.Months.Count - 1 ? "\nso far" : ""), i == d.Months.Count - 1)).ToList();
        var fullMonths = d.Months.Take(Math.Max(0, d.Months.Count - 1)).Where(x => x.Kwh > 0).ToList();
        string monthsAvg = fullMonths.Count == 0 ? "" : "a month on average " + TopicFormat.Kwh(fullMonths.Average(x => x.Kwh))
            + (hasCost && fullMonths.All(x => x.Cost is not null) ? " · " + Money(fullMonths.Average(x => x.Cost!.Value), cur) : "");
        var typical = d.Typical.Select((w, h) => new EnergyBar(w ?? 0, h % 3 == 0 ? h.ToString("00", Inv) : "",
            h.ToString("00", Inv) + ":00–" + ((h + 1) % 24).ToString("00", Inv) + ":00\n" + (w is { } x ? TopicFormat.Watts(x) + " on average"
            + (d.Price is { } p ? " · " + Money(x / 1000.0 * p, cur) + " an hour" : "") : "no figures"), h == local.Hour)).ToList();
        int peakH = d.Typical.Count == 24 && d.Typical.Any(x => x is not null)
            ? Enumerable.Range(0, 24).OrderByDescending(h => d.Typical[h] ?? -1).First() : -1;
        string peak = peakH < 0 ? "" : "most between " + peakH.ToString("00", Inv) + ":00 and " + ((peakH + 1) % 24).ToString("00", Inv) + ":00";

        // where it is heading
        double dayFrac = Math.Clamp(local.TimeOfDay.TotalHours / 24.0, 0, 1);
        double yearFrac = Math.Clamp((local.DayOfYear - 1 + dayFrac) / (DateTime.IsLeapYear(local.Year) ? 366.0 : 365.0), 0, 1);
        var heading = new List<EnergyHeading>
        {
            new("Today, by midnight", hasCost ? Money(f.TodayCost, cur) : TopicFormat.Kwh(f.TodayKwh),
                (hasCost ? "≈ " + TopicFormat.Kwh(f.TodayKwh) + " · " : "") + TopicFormat.Kwh(today.Kwh) + " so far", dayFrac, Tones.Accent),
            new("This month, by its end", hasCost ? Money(f.MonthCost, cur) : TopicFormat.Kwh(f.MonthKwh),
                (hasCost ? "≈ " + TopicFormat.Kwh(f.MonthKwh) + " · " : "") + "last month " + (hasCost ? Money(lastMonth.Cost, cur) : TopicFormat.Kwh(lastMonth.Kwh)),
                f.DaysTotal > 0 ? Math.Clamp(f.DaysIn / f.DaysTotal, 0, 1) : 0, Tones.Info),
            new("This year, by its end", hasCost ? Money(f.YearCost, cur) : TopicFormat.Kwh(f.YearKwh),
                (hasCost ? "≈ " + TopicFormat.Kwh(f.YearKwh) + " · " : "") + (lastYear.Kwh > 0 ? "last year " + (hasCost ? Money(lastYear.Cost, cur) : TopicFormat.Kwh(lastYear.Kwh)) : "the first year counted"),
                yearFrac, Tones.Warn),
        };
        string note = f.ADayKwh > 0 ? "From the last seven days (" + TopicFormat.Kwh(f.ADayKwh) + " a day) and this month's pace." : "Once a few days are counted.";

        // the spot prices
        string spotNow = "", spotRange = "", priceNote;
        var cheapest = new List<EnergyWindowLine>();
        if (d.Spot is { } sp2)
        {
            spotNow = sp2.Now is { } n ? Price(n, sp2.Unit) : "—";
            spotRange = sp2.Low is { } lo && sp2.High is { } hi
                ? "today " + lo.ToString("0.00", Inv) + " – " + hi.ToString("0.00", Inv) + (sp2.Avg is { } a ? " · average " + a.ToString("0.00", Inv) : "")
                : "";
            foreach (var c in sp2.Cheapest.OrderBy(x => x.Hours))
            {
                var s0 = c.Start.ToLocalTime();
                string when = (s0.Date == local.Date ? "today " : s0.Date == local.Date.AddDays(1) ? "tomorrow " : s0.ToString("ddd ", Inv))
                    + s0.ToString("HH:mm", Inv) + "–" + c.End.ToLocalTime().ToString("HH:mm", Inv);
                string saving = sp2.Now is { } nn && nn > c.Price && nn > 0 ? (100 * (nn - c.Price) / nn).ToString("0", Inv) + " % less than now" : "";
                cheapest.Add(new EnergyWindowLine(c.Hours == 1 ? "1 hour" : c.Hours.ToString(Inv) + " hours", when, Price(c.Price, sp2.Unit), saving));
            }
            priceNote = "Spot prices from ZIGMon (the day-ahead market, with your fees). The costs here are at your price "
                + (d.Price is { } pp ? pp.ToString("0.00", Inv) + (cur is null ? "" : " " + cur) + "/kWh" : "(not set)") + ".";
        }
        else
        {
            priceNote = hasCost
                ? "Costs at your price " + d.Price!.Value.ToString("0.00", Inv) + (cur is null ? "" : " " + cur) + "/kWh"
                  + (d.Standing is > 0 ? " and " + Money(d.Standing, cur) + " a month standing charge" : "") + ". Spot prices show here once they are on in ZIGMon."
                : "No price is set in ZIGMon - the kilowatt-hours are real, the money shows once a price is set (Settings → Energy).";
        }

        string summary = d.Devices.Count == 0 ? "No metered socket or light yet"
            : (hasCost ? Money(today.Cost, cur) + " today · " : TopicFormat.Kwh(today.Kwh) + " today · ")
              + (hasCost ? "≈ " + Money(f.MonthCost, cur) + " this month" : "≈ " + TopicFormat.Kwh(f.MonthKwh) + " this month");
        return new EnergyView(stats, summary, tiles, rows, more, daysKwh, daysCost, months, typical, daysAvg, monthsAvg, peak,
            heading, note, hasCost, d.Spot is not null, spotNow, spotRange, cheapest, priceNote);
    }

    private static string DayLabel(DateTimeOffset at, int i, int n)
    {
        if (i == n - 1) return "today";
        var l = at.ToLocalTime();
        return (n - 1 - i) % 7 == 0 ? l.ToString("d.M.", Inv) : "";
    }
}
