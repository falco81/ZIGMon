namespace ZigmonNotifier.Core;

/// <summary>Fixed facts about the app; nothing here is secret.</summary>
public static class AppInfo
{
    public const string Name = "ZIGMon Notifier";
    public const string Version = "1.10.1";
    public const string UserAgent = "ZigmonNotifier/" + Version + " (Windows)";

    /// <summary>The header that carries the notifier key - and the only place the key ever travels.</summary>
    public const string KeyHeader = "X-Zigmon-Notifier";
    /// <summary>(1.7.0) A rotation's new key, beside the key in use - only on POST rotate.</summary>
    public const string NextKeyHeader = "X-Zigmon-Notifier-Next";
    /// <summary>(1.7.0) "1": this app can change its key.</summary>
    public const string RotateHeader = "X-Zigmon-Rotate";

    /// <summary>Protocol version this build speaks (hello's "api").</summary>
    public const int ProtocolVersion = 1;
}
