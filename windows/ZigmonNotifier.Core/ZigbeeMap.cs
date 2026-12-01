using System;
using System.Collections.Generic;
using System.Linq;

namespace ZigmonNotifier.Core;

/// <summary>(1.6.0) A device on the Zigbee map, with where it is drawn (map units: 1 at zoom 1 is one pixel).</summary>
public sealed record MapNode(string Id, string Name, string? Room, string Role, bool Online, int? Lqi, int? Battery,
    DateTimeOffset? LastSeen, string Level, bool Placeholder)
{
    public double X { get; set; }
    public double Y { get; set; }
    /// <summary>Where it was put by hand (kept in settings.json) rather than by the layout.</summary>
    public bool Pinned { get; set; }
}

/// <summary>(1.6.0) A device's link to the one it talks through: the link's quality, a router's best neighbour dashed.</summary>
public sealed record MapLink(string From, string To, int? Lqi, bool Neighbour);

/// <summary>(1.6.0) Where a device was put on the map by hand.</summary>
public sealed class MapPlace
{
    public double X { get; set; }
    public double Y { get; set; }
}

/// <summary>(1.6.0) The map's own settings: where each device was put (by its opaque id), and the last view.</summary>
public sealed class ZigbeeMapSettings
{
    public const int MostPlaces = 2000;
    public const double Far = 100_000;
    public Dictionary<string, MapPlace> Places { get; set; } = new(StringComparer.Ordinal);
    public double Zoom { get; set; } = 1;
    public double CenterX { get; set; }
    public double CenterY { get; set; }
    /// <summary>Whether the last view was set by hand (else the map fits itself to the window when it opens).</summary>
    public bool ViewSet { get; set; }

    public static ZigbeeMapSettings Sanitize(ZigbeeMapSettings? m)
    {
        var o = new ZigbeeMapSettings();
        if (m is null) return o;
        foreach (var (id, p) in m.Places ?? new())
        {
            if (o.Places.Count >= MostPlaces) break;
            if (p is null || !ZigbeeMapModel.IsNodeId(id) || !Ok(p.X) || !Ok(p.Y)) continue;
            o.Places[id] = new MapPlace { X = Math.Round(p.X, 1), Y = Math.Round(p.Y, 1) };
        }
        o.Zoom = double.IsFinite(m.Zoom) ? Math.Clamp(m.Zoom, ZigbeeMapModel.MinZoom, ZigbeeMapModel.MaxZoom) : 1;
        o.CenterX = Ok(m.CenterX) ? m.CenterX : 0;
        o.CenterY = Ok(m.CenterY) ? m.CenterY : 0;
        o.ViewSet = m.ViewSet;
        return o;
    }

    private static bool Ok(double v) => double.IsFinite(v) && Math.Abs(v) < Far;

    /// <summary>(1.6.1) A device put somewhere by hand, kept by its opaque id (clamped to the map, rounded); false when
    /// the id is not one, the place is not a number, or the map already keeps as many places as it may.</summary>
    public bool Keep(string id, double x, double y)
    {
        if (!ZigbeeMapModel.IsNodeId(id) || !double.IsFinite(x) || !double.IsFinite(y)) return false;
        if (!Places.ContainsKey(id) && Places.Count >= MostPlaces) return false;
        Places[id] = new MapPlace { X = Math.Round(Math.Clamp(x, -Far + 1, Far - 1), 1), Y = Math.Round(Math.Clamp(y, -Far + 1, Far - 1), 1) };
        return true;
    }
}

/// <summary>
/// (1.6.0) The Zigbee network as a map: the coordinator in the middle, the routers round it, each end device round
/// the one it talks through. Laid out the same way every time (no randomness), then what was put by hand where it
/// was put - and a device that came since goes beside its parent, wherever that one was moved.
/// </summary>
public static class ZigbeeMapModel
{
    public const double MinZoom = 0.15, MaxZoom = 4;
    public const string CoordinatorId = "coordinator";
    const double RouterRing = 330, CoordChildRing = 170, ChildRing = 130, ChildStep = 34, LooseGap = 90;

    /// <summary>An id the map keeps a place by: ZIGMon's opaque one ("z" + 12 hex), the coordinator's, or (an older
    /// ZIGMon) "n:" and a name.</summary>
    public static bool IsNodeId(string? id) =>
        id is not null && (id == CoordinatorId
            || id.Length == 13 && id[0] == 'z' && id[1..].All(c => c is >= '0' and <= '9' or >= 'a' and <= 'f')
            || id.Length is > 2 and <= 82 && id.StartsWith("n:", StringComparison.Ordinal) && !id.Any(char.IsControl));

    /// <summary>The nodes and links of the network; a parent ZIGMon names but did not list (the coordinator, as a rule)
    /// is drawn as one.</summary>
    public static (List<MapNode> Nodes, List<MapLink> Links) Build(ZigbeeData d)
    {
        var nodes = new List<MapNode>();
        var byId = new Dictionary<string, MapNode>(StringComparer.Ordinal);
        string? coordId = null;
        foreach (var x in d.Devices)
        {
            string id = x.Id ?? "n:" + x.Name;
            if (x.Role == "coordinator") { coordId ??= id; }
            if (byId.ContainsKey(id)) continue;
            var n = new MapNode(id, x.Name, x.Room, x.Role, x.Online, x.Lqi, x.Battery, x.LastSeen, x.Level, false);
            byId[id] = n;
            nodes.Add(n);
        }
        var links = new List<MapLink>();
        foreach (var x in d.Devices)
        {
            string id = x.Id ?? "n:" + x.Name;
            string? to = x.ParentId;
            if (to is null && x.Id is null && x.Parent is { } pn)
                to = d.Devices.FirstOrDefault(y => y.Name == pn) is { } py ? py.Id ?? "n:" + py.Name
                    : pn.Equals("coordinator", StringComparison.OrdinalIgnoreCase) ? CoordinatorId : null;
            if (to is null || to == id) continue;
            if (!byId.ContainsKey(to))
            {
                bool coord = x.ParentRole == "coordinator" || to == CoordinatorId;
                if (coord && coordId is not null) to = coordId;
                else
                {
                    var ph = new MapNode(to, coord ? "Coordinator" : x.Parent ?? "Device", null, coord ? "coordinator" : x.ParentRole ?? "router",
                        true, null, null, null, "ok", true);
                    byId[to] = ph;
                    nodes.Add(ph);
                    if (coord) coordId = to;
                }
            }
            if (links.Any(l => l.From == id)) continue;
            links.Add(new MapLink(id, to, x.LinkLqi ?? x.Lqi, x.Link == "neighbour"));
        }
        return (nodes, links);
    }

    /// <summary>Puts every node: the layout, then the places kept by hand (<paramref name="places"/>).</summary>
    public static void Layout(List<MapNode> nodes, List<MapLink> links, IReadOnlyDictionary<string, MapPlace>? places)
    {
        var parentOf = links.GroupBy(l => l.From).ToDictionary(g => g.Key, g => g.First().To, StringComparer.Ordinal);
        var kids = new Dictionary<string, List<MapNode>>(StringComparer.Ordinal);
        var byId = nodes.ToDictionary(n => n.Id, StringComparer.Ordinal);
        foreach (var n in nodes)
            if (parentOf.TryGetValue(n.Id, out var p) && byId.ContainsKey(p))
                (kids.TryGetValue(p, out var l) ? l : kids[p] = new List<MapNode>()).Add(n);
        foreach (var l in kids.Values) l.Sort(Order);

        var coords = nodes.Where(n => n.Role == "coordinator").OrderBy(n => n.Id, StringComparer.Ordinal).ToList();
        var placed = new HashSet<string>(StringComparer.Ordinal);
        // the coordinator(s) in the middle
        for (int i = 0; i < coords.Count; i++) Put(coords[i], i * 160.0 - (coords.Count - 1) * 80.0, 0, placed);

        // the routers that hang off a coordinator (directly or as neighbours), on a ring round it; their own end devices
        // fan out away from the middle
        var ring = new List<MapNode>();
        foreach (var c in coords)
            foreach (var k in kids.GetValueOrDefault(c.Id) ?? new())
                if (k.Role == "router") ring.Add(k);
        // routers reached through another router: after it on the ring
        var more = new Queue<MapNode>(ring);
        while (more.Count > 0)
        {
            var r = more.Dequeue();
            foreach (var k in kids.GetValueOrDefault(r.Id) ?? new())
                if (k.Role == "router" && !ring.Contains(k)) { ring.Insert(ring.IndexOf(r) + 1, k); more.Enqueue(k); }
        }
        double ringR = Math.Max(RouterRing, ring.Count * 70 / (2 * Math.PI));
        for (int i = 0; i < ring.Count; i++)
        {
            double a = -Math.PI / 2 + 2 * Math.PI * i / Math.Max(1, ring.Count);
            Put(ring[i], ringR * Math.Cos(a), ringR * Math.Sin(a), placed);
        }
        // a coordinator's own end devices: a ring between it and the routers, in the gaps
        foreach (var c in coords)
        {
            var ends = (kids.GetValueOrDefault(c.Id) ?? new()).Where(k => !placed.Contains(k.Id)).ToList();
            Fan(ends, c.X, c.Y, 0, 2 * Math.PI, CoordChildRing, placed, ring.Count > 0 ? Math.PI / Math.Max(1, ring.Count) : 0);
        }
        // each router's end devices: an arc facing outwards
        foreach (var r in ring)
        {
            var ends = (kids.GetValueOrDefault(r.Id) ?? new()).Where(k => !placed.Contains(k.Id)).ToList();
            if (ends.Count == 0) continue;
            double out0 = Math.Atan2(r.Y, r.X);
            double spread = Math.Min(2 * Math.PI, Math.Max(Math.PI * 0.55, ends.Count * 0.34));
            Fan(ends, r.X, r.Y, out0 - spread / 2, spread, ChildRing, placed, 0);
        }
        // anything still not placed: under a placed parent if it has one, else in rows below the network
        var rest = nodes.Where(n => !placed.Contains(n.Id)).OrderBy(n => n, Comparer<MapNode>.Create(Order)).ToList();
        double bottom = nodes.Where(n => placed.Contains(n.Id)).Select(n => n.Y).DefaultIfEmpty(0).Max() + 220;
        int col = 0, row = 0, perRow = Math.Max(4, (int)Math.Ceiling(Math.Sqrt(rest.Count) * 1.6));
        foreach (var n in rest)
        {
            if (parentOf.TryGetValue(n.Id, out var p) && byId.TryGetValue(p, out var pn) && placed.Contains(p))
            {
                int k = kids[p].IndexOf(n);
                Put(n, pn.X + 60 + 40 * (k % 4), pn.Y + 70 + 40 * (k / 4), placed);
                continue;
            }
            Put(n, (col - (perRow - 1) / 2.0) * LooseGap * 1.6, bottom + row * LooseGap, placed);
            if (++col >= perRow) { col = 0; row++; }
        }

        // the places kept by hand; a node without one follows its parent's move
        if (places is null || places.Count == 0) return;
        var shift = new Dictionary<string, (double X, double Y)>(StringComparer.Ordinal);
        foreach (var n in nodes)
            if (places.TryGetValue(n.Id, out var pl)) shift[n.Id] = (pl.X - n.X, pl.Y - n.Y);
        foreach (var n in nodes)
        {
            if (places.TryGetValue(n.Id, out var pl)) { n.X = pl.X; n.Y = pl.Y; n.Pinned = true; continue; }
            // its nearest ancestor that was moved: it moves with it
            string? at = n.Id;
            for (int guard = 0; guard < 16 && at is not null && parentOf.TryGetValue(at, out var up); guard++)
            {
                if (shift.TryGetValue(up, out var s)) { n.X += s.X; n.Y += s.Y; break; }
                at = up;
            }
        }
    }

    /// <summary>(1.6.1) The devices that go along when <paramref name="moving"/> are dragged: the ones below them that were
    /// not put anywhere by hand - the same ones <see cref="Layout"/> moves with their moved parent, so nothing jumps
    /// when they are dropped. A device put by hand stops the way down (it stays, and so do the ones below it).</summary>
    public static List<MapNode> Followers(IReadOnlyCollection<MapNode> moving, IReadOnlyList<MapNode> nodes, IReadOnlyList<MapLink> links)
    {
        var going = moving.Select(n => n.Id).ToHashSet(StringComparer.Ordinal);
        var kids = new Dictionary<string, List<string>>(StringComparer.Ordinal);
        foreach (var g in links.GroupBy(l => l.From))
        {
            var to = g.First().To;
            (kids.TryGetValue(to, out var l) ? l : kids[to] = new List<string>()).Add(g.Key);
        }
        var byId = new Dictionary<string, MapNode>(StringComparer.Ordinal);
        foreach (var n in nodes) byId.TryAdd(n.Id, n);
        var found = new List<MapNode>();
        var seen = new HashSet<string>(going, StringComparer.Ordinal);
        var todo = new Stack<string>(going);
        while (todo.Count > 0)
            foreach (var k in kids.GetValueOrDefault(todo.Pop()) ?? new())
            {
                if (!seen.Add(k) || !byId.TryGetValue(k, out var kn) || kn.Pinned) continue;
                found.Add(kn);
                todo.Push(k);
            }
        return found;
    }

    /// <summary>(1.6.1) The devices inside a rectangle of the map (corners in any order) - a box drawn with Shift.</summary>
    public static List<MapNode> Inside(IEnumerable<MapNode> nodes, double x1, double y1, double x2, double y2)
    {
        double l = Math.Min(x1, x2), r = Math.Max(x1, x2), t = Math.Min(y1, y2), b = Math.Max(y1, y2);
        return nodes.Where(n => n.X >= l && n.X <= r && n.Y >= t && n.Y <= b).ToList();
    }

    /// <summary>Devices fanned round (cx, cy) from angle <paramref name="from"/> over <paramref name="span"/>, ring after
    /// ring when there are many.</summary>
    private static void Fan(List<MapNode> list, double cx, double cy, double from, double span, double r0, HashSet<string> placed, double offset)
    {
        int i = 0, ring = 0;
        while (i < list.Count)
        {
            double r = r0 + ring * 70;
            bool full = span >= 2 * Math.PI - 1e-9;
            int fits = Math.Max(1, (int)Math.Floor(span * r / ChildStep));
            int n = Math.Min(fits, list.Count - i);
            for (int k = 0; k < n; k++, i++)
            {
                double a = full ? from + offset + 2 * Math.PI * k / n : n == 1 ? from + span / 2 : from + span * k / (n - 1);
                Put(list[i], cx + r * Math.Cos(a), cy + r * Math.Sin(a), placed);
            }
            ring++;
        }
    }

    private static void Put(MapNode n, double x, double y, HashSet<string> placed)
    {
        n.X = Math.Round(x, 1);
        n.Y = Math.Round(y, 1);
        placed.Add(n.Id);
    }

    private static int Order(MapNode a, MapNode b)
    {
        int c = string.Compare(a.Room ?? "￿", b.Room ?? "￿", StringComparison.CurrentCultureIgnoreCase);
        return c != 0 ? c : string.Compare(a.Name, b.Name, StringComparison.CurrentCultureIgnoreCase) is var d && d != 0 ? d
            : string.CompareOrdinal(a.Id, b.Id);
    }

    /// <summary>The box round every node (for "fit"): min x, min y, max x, max y; a small box round 0 for none.</summary>
    public static (double X0, double Y0, double X1, double Y1) Bounds(IEnumerable<MapNode> nodes)
    {
        double x0 = double.MaxValue, y0 = double.MaxValue, x1 = double.MinValue, y1 = double.MinValue;
        foreach (var n in nodes) { x0 = Math.Min(x0, n.X); y0 = Math.Min(y0, n.Y); x1 = Math.Max(x1, n.X); y1 = Math.Max(y1, n.Y); }
        return x0 > x1 ? (-100, -100, 100, 100) : (x0, y0, x1, y1);
    }

    /// <summary>The zoom and centre that show the whole map in a view of (w, h), with a margin.</summary>
    public static (double Zoom, double Cx, double Cy) Fit(IEnumerable<MapNode> nodes, double w, double h, double margin = 70)
    {
        var (x0, y0, x1, y1) = Bounds(nodes);
        double bw = Math.Max(1, x1 - x0), bh = Math.Max(1, y1 - y0);
        double z = Math.Min((w - 2 * margin) / bw, (h - 2 * margin) / bh);
        z = Math.Clamp(double.IsFinite(z) && z > 0 ? z : 1, MinZoom, 1.6);
        return (z, (x0 + x1) / 2, (y0 + y1) / 2);
    }

    /// <summary>The way from a device to the coordinator (its id first), for the highlight on hover.</summary>
    public static List<string> PathUp(string id, IReadOnlyList<MapLink> links)
    {
        var up = links.GroupBy(l => l.From).ToDictionary(g => g.Key, g => g.First().To, StringComparer.Ordinal);
        var path = new List<string> { id };
        string at = id;
        while (path.Count < 32 && up.TryGetValue(at, out var p) && !path.Contains(p)) { path.Add(p); at = p; }
        return path;
    }

    /// <summary>A link's colour band by its quality: ok (good), warn (fair), crit (weak), none (not known).</summary>
    public static string LinkTone(int? lqi) => lqi switch { null => "none", >= 150 => "ok", >= 80 => "warn", _ => "crit" };
}
