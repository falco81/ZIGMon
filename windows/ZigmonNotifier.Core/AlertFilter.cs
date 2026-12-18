using System;

namespace ZigmonNotifier.Core;

public enum AlertDecision
{
    Alert,
    NotWatched,
    Paused,
    Muted,
    /// <summary>It went back to quiet and this sensor does not alert on that.</summary>
    ClearingNotWanted,
    /// <summary>The state is unknown (active null) for a sensor that is not a button.</summary>
    NoState,
    /// <summary>(1.5.0) A kind of ZIGMon's alerts switched off on this computer.</summary>
    SourceOff,
    /// <summary>(1.5.0) Outside the times its source alerts at (and "nothing at all" outside them).</summary>
    OutsideTimes,
}

/// <summary>Decides whether an event becomes an alert.</summary>
public static class AlertFilter
{
    /// <summary>Whether this event alerts. <paramref name="local"/>: this computer's local time now, for a source's times
    /// (1.5.0; null: <paramref name="now"/> in the local time zone).</summary>
    public static AlertDecision Decide(NotifierSettings settings, TriggerEvent e, DateTimeOffset now, DateTime? local = null)
    {
        // a test sent from the dashboard on purpose: always shown, whatever is watched, paused or muted
        if (e.Kind == SensorKinds.Test) return AlertDecision.Alert;
        DateTime at = local ?? now.ToLocalTime().DateTime;
        // (1.4.7) a standing alert of ZIGMon's: no sensor behind it to watch or mute - paused, it waits on the dashboard
        if (e.Kind == SensorKinds.Alert)
        {
            if (e.Alert is null) return AlertDecision.NotWatched;
            if (settings.IsPaused(now)) return AlertDecision.Paused;
            var src = AlertSources.Of(e.Alert.Kind, e.Alert.Mine);   // (1.5.0) its kind, as set here
            var rule = settings.FindSource(src.Id);
            if (!AlertSources.IsOn(settings, src)) return AlertDecision.SourceOff;   // (1.9.1) off unless switched on
            return Outside(rule, at) ? AlertDecision.OutsideTimes : AlertDecision.Alert;
        }
        var watched = settings.FindWatched(e.Device);
        if (watched is null) return AlertDecision.NotWatched;
        if (settings.IsPaused(now)) return AlertDecision.Paused;
        if (settings.IsMuted(e.Device, now)) return AlertDecision.Muted;
        var d = e.Kind == SensorKinds.Button ? AlertDecision.Alert // every press is a press
            : e.Active switch
            {
                true => AlertDecision.Alert,
                false => watched.AlsoWhenClears ? AlertDecision.Alert : AlertDecision.ClearingNotWanted,
                null => AlertDecision.NoState,
            };
        return d == AlertDecision.Alert && Outside(watched, at) ? AlertDecision.OutsideTimes : d;
    }

    /// <summary>Outside its times, with nothing at all wanted then.</summary>
    private static bool Outside(AlertStyle? st, DateTime local) =>
        st?.Times is { } t && t.Outside == AlertTimes.OutsideIgnore && !t.Contains(local);

    public static bool ShouldAlert(NotifierSettings settings, TriggerEvent e, DateTimeOffset now) =>
        Decide(settings, e, now) == AlertDecision.Alert;
}
