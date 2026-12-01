using System;
using System.Collections.Generic;
using System.Linq;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Threading;
using ZigmonNotifier.Core;

namespace ZigmonNotifier.Views;

/// <summary>
/// (1.6.0) The Zigbee map in a topic window: the network as ZIGMon's Zigbee answer says it, laid out by
/// <see cref="ZigbeeMapModel"/>, the devices moved by hand where they were put (settings.json "zigbeeMap"), the view
/// kept too. A move is saved when the device is dropped; the view a moment after the zoom or the move stops.
/// </summary>
public partial class TopicWindow
{
    private bool _mapFitted;
    private ZigbeeData? _mapData;
    private List<MapLink> _mapLinks = new();
    private DispatcherTimer? _mapViewSave;

    private void SetUpMap()
    {
        _mapViewSave = new DispatcherTimer(DispatcherPriority.Background, Dispatcher) { Interval = TimeSpan.FromMilliseconds(1200) };
        _mapViewSave.Tick += (_, _) =>
        {
            _mapViewSave.Stop();
            _app.SaveMapView(MapCanvas.Zoom, MapCanvas.CenterX, MapCanvas.CenterY);
        };
        MapCanvas.NodesMoved += moved => _app.SaveMapPlaces(moved);
        MapCanvas.ViewChanged += (_, _, _) => { _mapViewSave.Stop(); _mapViewSave.Start(); };
        MapCanvas.Picked += ShowPicked;
        MapCanvas.SelectionChanged += n =>
        {
            MapSelText.Text = n == 1 ? "1 device picked" : n + " devices picked";
            MapSelBadge.Visibility = n > 0 ? Visibility.Visible : Visibility.Collapsed;
        };
        // the last view, or (none yet) the whole network once it is there
        var m = _app.Settings.ZigbeeMap;
        if (m.ViewSet) { MapCanvas.SetView(m.Zoom, m.CenterX, m.CenterY); _mapFitted = true; }
        MapCanvas.SizeChanged += (_, _) => { if (!_mapFitted && MapCanvas.Nodes.Count > 0) { MapCanvas.FitAll(now: true); _mapFitted = true; } };
        Closed += (_, _) =>
        {
            // a view still waiting to be kept is kept now
            if (_mapViewSave.IsEnabled) { _mapViewSave.Stop(); _app.SaveMapView(MapCanvas.Zoom, MapCanvas.CenterX, MapCanvas.CenterY); }
        };
    }

    private void DrawMap(ZigbeeData d)
    {
        _mapData = d;
        var (nodes, links) = ZigbeeMapModel.Build(d);
        _mapLinks = links;
        ZigbeeMapModel.Layout(nodes, links, _app.Settings.ZigbeeMap.Places);
        MapCanvas.SetData(nodes, links);
        if (!_mapFitted && MapCanvas.ActualWidth > 0 && nodes.Count > 0)
        {
            MapCanvas.FitAll(now: true);
            _mapFitted = true;
        }
        if (MapCanvas.PickedNode is { } p) ShowPicked(p);
    }

    private void ShowPicked(MapNode? n)
    {
        if (n is null)
        {
            MapInfo.Visibility = Visibility.Collapsed;
            return;
        }
        var now = DateTimeOffset.UtcNow;
        MapInfoName.Text = n.Name;
        string role = n.Role switch { "coordinator" => "Coordinator", "router" => "Router", _ => "End device" };
        MapInfoSub.Text = string.Join(" · ", new[] { n.Room ?? "", role, n.Online ? "online" : "offline" }.Where(x => x.Length > 0));
        var facts = new List<string>();
        var link = _mapLinks.FirstOrDefault(l => l.From == n.Id);
        if (link is not null && MapCanvas.Nodes.FirstOrDefault(x => x.Id == link.To) is { } via)
            facts.Add((link.Neighbour ? "Best neighbour: " : "Talks through: ") + via.Name + (link.Lqi is { } q ? " · link " + q : ""));
        if (n.Lqi is { } lqi) facts.Add("Link quality " + lqi + " of 255");
        int kids = _mapLinks.Count(l => l.To == n.Id);
        if (kids > 0) facts.Add(kids + (kids == 1 ? " device talks through it" : " devices talk through it"));
        if (n.Battery is { } b) facts.Add("Battery " + b + " %");
        if (n.LastSeen is { } s) facts.Add("Last heard " + TimeText.Ago(s, now));
        if (n.Pinned) facts.Add("Moved by hand - kept here");
        if (n.Placeholder) facts.Add("Not listed by ZIGMon itself - drawn because devices talk through it");
        MapInfoFacts.Text = string.Join("\n", facts);
        MapInfo.Visibility = Visibility.Visible;
    }

    private bool MapKeys(Key k)
    {
        if (k == Key.A && Keyboard.Modifiers == ModifierKeys.Control) { MapCanvas.SelectAll(); return true; }
        switch (k)
        {
            case Key.Escape: return MapCanvas.ClearSelection();
            case Key.OemPlus or Key.Add: MapCanvas.ZoomBy(1.3); return true;
            case Key.OemMinus or Key.Subtract: MapCanvas.ZoomBy(1 / 1.3); return true;
            case Key.D0 or Key.NumPad0: MapCanvas.FitAll(); return true;
            default: return false;
        }
    }

    private void OnMapLetGo(object sender, RoutedEventArgs e) => MapCanvas.ClearSelection();

    private void OnMapZoomIn(object sender, RoutedEventArgs e) => MapCanvas.ZoomBy(1.3);
    private void OnMapZoomOut(object sender, RoutedEventArgs e) => MapCanvas.ZoomBy(1 / 1.3);
    private void OnMapFit(object sender, RoutedEventArgs e) => MapCanvas.FitAll();

    private void OnMapReset(object sender, RoutedEventArgs e)
    {
        if (_app.Settings.ZigbeeMap.Places.Count > 0
            && MessageBox.Show(this, "Put every device back where the map lays it out? What you moved is forgotten.", "Zigbee map",
                MessageBoxButton.OKCancel, MessageBoxImage.Question) != MessageBoxResult.OK) return;
        _app.ResetMapPlaces();
        if (_mapData is not null) DrawMap(_mapData);
        MapCanvas.FitAll();
    }

    private void OnMapFind(object sender, TextChangedEventArgs e) => MapCanvas.Find = MapFind.Text;

    /// <summary>Enter: the first device whose name or room holds the words, in the middle and picked.</summary>
    private void OnMapFindKey(object sender, KeyEventArgs e)
    {
        if (e.Key != Key.Enter) return;
        string q = MapFind.Text.Trim();
        if (q.Length == 0) return;
        var hit = MapCanvas.Nodes.FirstOrDefault(n => n.Name.StartsWith(q, StringComparison.CurrentCultureIgnoreCase))
            ?? MapCanvas.Nodes.FirstOrDefault(n => n.Name.Contains(q, StringComparison.CurrentCultureIgnoreCase)
                || (n.Room?.Contains(q, StringComparison.CurrentCultureIgnoreCase) ?? false));
        if (hit is not null) MapCanvas.Show(hit);
        e.Handled = true;
    }
}
