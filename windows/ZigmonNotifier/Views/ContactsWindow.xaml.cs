using System;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Media;
using System.Windows.Threading;
using ZigmonNotifier.Core;

namespace ZigmonNotifier.Views;

/// <summary>One contact as a card or a row (plain values, made again on every refresh).</summary>
public sealed class ContactRow
{
    public Contact Contact { get; init; } = new("", "", Array.Empty<ContactNumber>(), "", "", false);
    public string Name => Contact.Name;
    public string Initials { get; init; } = "";
    public Brush Accent { get; init; } = Brushes.Gray;
    public Brush AccentSoft { get; init; } = Brushes.Transparent;
    public Brush AccentEdge { get; init; } = Brushes.Transparent;
    public string FirstNumber { get; init; } = "";
    public string FirstLabel { get; init; } = "";
    public Visibility LabelVisibility => FirstLabel.Length > 0 ? Visibility.Visible : Visibility.Collapsed;
    public string More { get; init; } = "";
    public Visibility MoreVisibility => More.Length > 0 ? Visibility.Visible : Visibility.Collapsed;
    public string Group => Contact.Group;
    public Brush GroupAccent { get; init; } = Brushes.Gray;
    public Brush GroupSoft { get; init; } = Brushes.Transparent;
    public Brush GroupEdge { get; init; } = Brushes.Transparent;
    public Visibility GroupVisibility => Contact.Group.Length > 0 ? Visibility.Visible : Visibility.Collapsed;
    public string NoteLine { get; init; } = "";
    public Visibility FavouriteVisibility => Contact.Favourite ? Visibility.Visible : Visibility.Collapsed;
    public string Letter { get; init; } = "";
    public Visibility LetterVisibility { get; init; } = Visibility.Collapsed;
    public string Tip { get; init; } = "";
}

/// <summary>One row of the import's preview.</summary>
public sealed class PlanRowView
{
    public string Badge { get; init; } = "";
    public Brush BadgeBrush { get; init; } = Brushes.Gray;
    public Brush BadgeSoft { get; init; } = Brushes.Transparent;
    public Brush BadgeEdge { get; init; } = Brushes.Transparent;
    public string Name { get; init; } = "";
    public string Initials { get; init; } = "";
    public Brush Accent { get; init; } = Brushes.Gray;
    public Brush AccentSoft { get; init; } = Brushes.Transparent;
    public string Numbers { get; init; } = "";
    public string Group { get; init; } = "";
    public string Why { get; init; } = "";
    public Visibility WhyVisibility => Why.Length > 0 ? Visibility.Visible : Visibility.Collapsed;
}

/// <summary>
/// (1.4.2) Contacts: ZIGMon's address book - searched (accents ignored, a number by its digits), filtered
/// by favourites and groups, as cards or a list. With "Contacts: edit" allowed in ZIGMon: the editor at
/// the side, delete, import (a .vcf or .csv file picked or dropped, previewed by ZIGMon before anything
/// changes, merge or replace) and export. Without it, read-only, saying what to switch on.
/// Never logs a name or a number.
/// </summary>
public partial class ContactsWindow : Window
{
    private readonly AppController _app;
    private readonly DispatcherTimer _toastTimer;
    private readonly DispatcherTimer _again;
    private string _filter = ContactFilter.All;
    private string _query = "";
    private bool _listMode;

    // the editor
    private Contact? _editing;          // the contact as it was opened (null: a new one)
    private ContactDraft? _draft;
    private bool _dirty;
    private bool _filling;
    private bool _busy;
    private readonly List<(TextBox Label, TextBox Number, Button Remove)> _rows = new();
    private TextBox? _labelBox;

    // an import being previewed
    private sealed class ImportJob
    {
        public string FileName = "";
        public long Size;
        public string Format = ContactImport.Vcf;
        public string Text = "";
        public string Mode = ContactImport.Merge;
        public ContactImportResult? Result;
    }
    private ImportJob? _import;

    internal ContactsWindow(AppController app)
    {
        InitializeComponent();
        Ui.ApplyIcon(this);
        _app = app;
        WindowPlacer.Attach(this, WindowPlacement.Contacts, app); // where it was, on which monitor
        SourceInitialized += (_, _) => Native.DarkTitleBar(this);
        _app.SmsChanged += Rebuild;
        _app.StatusChanged += ApplyPermissions;
        _toastTimer = new DispatcherTimer(DispatcherPriority.Background, Dispatcher) { Interval = TimeSpan.FromSeconds(7) };
        _toastTimer.Tick += (_, _) => { _toastTimer.Stop(); UpdateFooter(); };
        // live: read again now and then while it is open, and whenever it comes to the front after a while
        _again = new DispatcherTimer(DispatcherPriority.Background, Dispatcher) { Interval = TimeSpan.FromMinutes(2) };
        _again.Tick += (_, _) => { if (IsVisible) _ = _app.RefreshContactsAsync(); };
        _again.Start();
        Activated += (_, _) =>
        {
            if (_app.ContactsReadAt is not { } at || DateTimeOffset.UtcNow - at > TimeSpan.FromSeconds(20)) _ = _app.RefreshContactsAsync();
        };
        Closed += (_, _) =>
        {
            _app.SmsChanged -= Rebuild;
            _app.StatusChanged -= ApplyPermissions;
            _toastTimer.Stop();
            _again.Stop();
        };
        Closing += OnClosing;
        PreviewKeyDown += OnWindowKey;
        // a file dragged in: the Preview events, so a text box under the pointer does not take it first
        PreviewDragEnter += OnDragOver;
        PreviewDragOver += OnDragOver;
        PreviewDragLeave += (_, e) =>
        {
            // leaving one child for another is no leaving: only past the window's edge
            var at = e.GetPosition(this);
            if (at.X <= 0 || at.Y <= 0 || at.X >= ActualWidth || at.Y >= ActualHeight) DropZone.Visibility = Visibility.Collapsed;
        };
        PreviewDrop += OnDrop;
        List.ContextMenu = Menus.New();
        _listMode = _app.Settings.ContactsView == "list";
        ViewCards.IsChecked = !_listMode;
        ViewList.IsChecked = _listMode;
        ApplyView();
        ApplyPermissions();
    }

    private SmsPermissions Sms => _app.Sms;
    private ContactBook Book => _app.Contacts;
    private bool Connected => _app.Status.State == ConnectionState.Connected;
    /// <summary>ZIGMon lets this key change the contacts (hello.sms.contacts_edit).</summary>
    private bool CanEdit => Sms.ContactsEdit;
    private string? EditLocked => Sms.ContactsLockedReason(edit: true);

    // ---- what may be done ----------------------------------------------------------------

    private void ApplyPermissions()
    {
        string? see = Sms.ContactsLockedReason(edit: false);
        string? edit = EditLocked;
        ReadOnlyBar.Visibility = edit is not null ? Visibility.Visible : Visibility.Collapsed;
        ReadOnlyText.Text = see ?? edit ?? "";
        foreach (var b in new FrameworkElement[] { NewButton, ImportButton, ExportButton })
        {
            b.Opacity = CanEdit ? 1 : 0.45;
            if (!CanEdit) b.ToolTip = edit;
        }
        NewButton.ToolTip = CanEdit ? "A new contact (Ctrl+N)" : edit;
        ImportButton.ToolTip = CanEdit ? "Bring contacts in from a .vcf or .csv file (phone, Google, Outlook, iCloud) - or drop the file here" : edit;
        ExportButton.ToolTip = CanEdit ? "Save every contact to a file: vCard (phones, Outlook, iCloud) or CSV (Google)" : edit;
        if (Editor.Visibility == Visibility.Visible) ApplyEditorMode();
        Rebuild();
    }

    // ---- the list ------------------------------------------------------------------------

    private void Rebuild()
    {
        var book = Book;
        int n = book.Contacts.Count;
        string house = string.IsNullOrEmpty(_app.Settings.House) ? "ZIGMon's address book" : "ZIGMon's address book · " + _app.Settings.House;
        HouseText.Text = house + (n > 0 ? " · " + n + (n == 1 ? " contact" : " contacts") : "");
        BuildChips(book);
        RebuildList();
        RefreshEditorFromBook();
        UpdateFooter();
    }

    private void BuildChips(ContactBook book)
    {
        _filter = ContactFilters.Valid(book, _filter);
        Chips.Children.Clear();
        if (book.Contacts.Count == 0) return;
        foreach (var f in ContactFilters.Chips(book))
        {
            var content = new StackPanel { Orientation = Orientation.Horizontal };
            if (f.Key == ContactFilter.Favourites)
                content.Children.Add(new TextBlock { Text = "\uE735", FontFamily = (FontFamily)FindResource("IconFont"), FontSize = 11,
                    Foreground = Ui.Brush(Palette.Warn), VerticalAlignment = VerticalAlignment.Center, Margin = new Thickness(0, 0, 6, 0) });
            else if (f.IsGroup)
                content.Children.Add(new System.Windows.Shapes.Ellipse { Width = 7, Height = 7, Fill = Ui.Brush(Avatars.Accent("group:" + f.Title.ToLowerInvariant())),
                    VerticalAlignment = VerticalAlignment.Center, Margin = new Thickness(0, 0, 7, 0) });
            content.Children.Add(new TextBlock { Text = f.Title, VerticalAlignment = VerticalAlignment.Center });
            content.Children.Add(new Border
            {
                CornerRadius = new CornerRadius(8), Padding = new Thickness(6, 0, 6, 1), Margin = new Thickness(7, 0, 0, 0),
                Background = Ui.Brush(Palette.Line), VerticalAlignment = VerticalAlignment.Center,
                Child = new TextBlock { Text = f.Count.ToString(CultureInfo.CurrentCulture), FontSize = 11, Foreground = Ui.Brush(Palette.TextDim) },
            });
            var chip = new RadioButton
            {
                Style = (Style)FindResource("Choice"), GroupName = "ContactFilter", Content = content, IsChecked = f.Key == _filter,
                ToolTip = f.Key == ContactFilter.All ? "Everybody in the book" : f.Key == ContactFilter.Favourites ? "The favourites" : "The group " + f.Title,
            };
            string key = f.Key;
            chip.Click += (_, _) => { _filter = key; RebuildList(); };
            Chips.Children.Add(chip);
        }
    }

    private void RebuildList()
    {
        var book = Book;
        var shown = ContactFilters.Apply(book, _filter, _query);
        string? keep = (List.SelectedItem as ContactRow)?.Contact.Id ?? _editing?.Id;
        var rows = new List<ContactRow>(shown.Count);
        string? letter = null;
        bool letters = _listMode && shown.Count >= 12;
        foreach (var c in shown)
        {
            string l = ContactSearch.Letter(c.Name);
            bool first = letters && l != letter;
            letter = l;
            rows.Add(Row(c, l, first));
        }
        List.ItemsSource = rows;
        List.SelectedItem = keep is null ? null : rows.FirstOrDefault(r => r.Contact.Id == keep);

        bool none = rows.Count == 0;
        Empty.Visibility = none ? Visibility.Visible : Visibility.Collapsed;
        EmptyActions.Visibility = Visibility.Collapsed;
        if (!none) return;
        if (Sms.ContactsLockedReason(edit: false) is { } why)
        {
            EmptyGlyph.Text = "\uE72E";
            EmptyTitle.Text = "The contacts are not shared with this computer";
            EmptyBody.Text = why;
        }
        else if (book.Contacts.Count == 0)
        {
            EmptyGlyph.Text = "\uE716";
            EmptyTitle.Text = _app.ContactsProblem is null ? "No contacts yet" : "The contacts could not be read";
            EmptyBody.Text = _app.ContactsProblem ?? (CanEdit
                ? "Add the people you write to, or bring them in from a phone, Google or Outlook: a .vcf or .csv file - drop it here."
                : "ZIGMon's address book is empty. An administrator adds contacts in ZIGMon (SMS → Contacts).");
            EmptyActions.Visibility = CanEdit && _app.ContactsProblem is null ? Visibility.Visible : Visibility.Collapsed;
        }
        else
        {
            EmptyGlyph.Text = "\uE721";
            EmptyTitle.Text = "Nobody matches";
            EmptyBody.Text = _query.Length > 0
                ? "Nothing in the names, the numbers, the groups or the notes has “" + SafeText.Clean(_query, 40) + "” in it."
                : "Nobody in this group.";
        }
    }

    private static ContactRow Row(Contact c, string letter, bool firstOfLetter)
    {
        string accent = Avatars.Accent(c.Name.ToLowerInvariant());
        string groupAccent = Avatars.Accent("group:" + c.Group.ToLowerInvariant());
        var first = c.Numbers.Count > 0 ? c.Numbers[0] : null;
        string note = c.Note.Split('\n')[0];
        return new ContactRow
        {
            Contact = c,
            Initials = Avatars.Initials(c.Name) is { Length: > 0 } i ? i : "?",
            Accent = Ui.Brush(accent),
            AccentSoft = Ui.Brush(accent, 0x26),
            AccentEdge = Ui.Brush(accent, 0x59),
            FirstNumber = ContactNumbers.Pretty(first?.Number),
            FirstLabel = first?.Label ?? "",
            More = c.Numbers.Count > 1 ? "+" + (c.Numbers.Count - 1) + " more" : "",
            GroupAccent = Ui.Brush(groupAccent),
            GroupSoft = Ui.Brush(groupAccent, 0x1F),
            GroupEdge = Ui.Brush(groupAccent, 0x4D),
            NoteLine = note,
            Letter = letter,
            LetterVisibility = firstOfLetter ? Visibility.Visible : Visibility.Collapsed,
            Tip = string.Join("\n", c.Numbers.Select(n => ContactNumbers.Pretty(n.Number) + (n.Label.Length > 0 ? "  (" + n.Label + ")" : "")))
                  + (c.Note.Length > 0 ? "\n" + c.Note : ""),
        };
    }

    private void UpdateFooter()
    {
        if (_toastTimer.IsEnabled) return;
        if (_app.ContactsProblem is { } p)
        {
            FootDot.Fill = Ui.Brush(Palette.Crit);
            Footer.Text = p;
            return;
        }
        FootDot.Fill = Connected ? Ui.Brush(Palette.Ok) : Ui.Brush(Palette.TextDim);
        int all = Book.Contacts.Count, shown = (List.ItemsSource as IList<ContactRow>)?.Count ?? 0;
        string when = _app.ContactsReadAt is { } at ? " · read " + at.ToLocalTime().ToString("t", CultureInfo.CurrentCulture) : "";
        Footer.Text = !Connected ? _app.ShortStatus
            : (shown == all ? all + (all == 1 ? " contact" : " contacts") : shown + " of " + all + " contacts")
              + when + (CanEdit ? "" : " · read-only");
    }

    /// <summary>A word in the footer for a few seconds: what was done, or why not.</summary>
    private void Toast(string text, bool ok)
    {
        FootDot.Fill = Ui.Brush(ok ? Palette.Ok : Palette.Crit);
        Footer.Text = text;
        _toastTimer.Stop();
        _toastTimer.Start();
    }

    private void OnSearch(object sender, TextChangedEventArgs e)
    {
        _query = SafeText.Clean(SearchBox.Text, 60);
        RebuildList();
        UpdateFooter();
    }

    private void OnSearchKey(object sender, KeyEventArgs e)
    {
        if (e.Key == Key.Down && List.Items.Count > 0)
        {
            List.SelectedIndex = 0;
            FocusSelected();
            e.Handled = true;
        }
        else if (e.Key == Key.Enter && List.Items.Count > 0)
        {
            List.SelectedIndex = 0;
            if (List.SelectedItem is ContactRow r) OpenEditor(r.Contact);
            e.Handled = true;
        }
        else if (e.Key == Key.Escape && SearchBox.Text.Length > 0)
        {
            SearchBox.Text = "";
            e.Handled = true;
        }
    }

    private void FocusSelected()
    {
        List.UpdateLayout();
        if (List.SelectedItem is { } sel)
        {
            List.ScrollIntoView(sel);
            (List.ItemContainerGenerator.ContainerFromItem(sel) as ListBoxItem)?.Focus();
        }
    }

    private void OnView(object sender, RoutedEventArgs e)
    {
        bool list = ViewList.IsChecked == true;
        if (list == _listMode) return;
        _listMode = list;
        _app.Settings.ContactsView = list ? "list" : "cards";
        _app.Save();
        ApplyView();
        RebuildList();
    }

    private void ApplyView()
    {
        List.ItemTemplate = (DataTemplate)FindResource(_listMode ? "RowTemplate" : "CardTemplate");
        List.ItemContainerStyle = (Style)FindResource(_listMode ? "RowItem" : "CardItem");
        List.ItemsPanel = (ItemsPanelTemplate)FindResource(_listMode ? "RowsPanel" : "CardsPanel");
        ScrollViewer.SetCanContentScroll(List, _listMode); // the list virtualises; the cards wrap
        VirtualizingPanel.SetIsVirtualizing(List, _listMode);
    }

    private async void OnRefresh(object sender, RoutedEventArgs e)
    {
        RefreshButton.IsEnabled = false;
        try
        {
            _app.LookAtPermissions(TimeSpan.Zero);
            await _app.RefreshContactsAsync();
        }
        finally
        {
            RefreshButton.IsEnabled = true;
        }
    }

    private void OnListDouble(object sender, MouseButtonEventArgs e)
    {
        if (e.OriginalSource is DependencyObject d && ItemsControl.ContainerFromElement(List, d) is ListBoxItem { DataContext: ContactRow r })
            OpenEditor(r.Contact);
    }

    private void OnListKey(object sender, KeyEventArgs e)
    {
        if (Keyboard.Modifiers != ModifierKeys.None || List.SelectedItem is not ContactRow r) return;
        if (e.Key == Key.Enter)
        {
            OpenEditor(r.Contact);
            e.Handled = true;
        }
        else if (e.Key == Key.Delete)
        {
            Delete(r.Contact);
            e.Handled = true;
        }
    }

    private void OnWindowKey(object sender, KeyEventArgs e)
    {
        bool ctrl = (Keyboard.Modifiers & ModifierKeys.Control) != 0;
        if (ImportLayer.Visibility == Visibility.Visible)
        {
            // the preview is a dialog of its own: Esc leaves it, nothing behind it is reached
            if (e.Key == Key.Escape) { CloseImport(); e.Handled = true; }
            return;
        }
        if (ctrl && e.Key == Key.F)
        {
            SearchBox.Focus();
            SearchBox.SelectAll();
            e.Handled = true;
        }
        else if (ctrl && e.Key == Key.N)
        {
            New();
            e.Handled = true;
        }
        else if (e.Key == Key.F5)
        {
            OnRefresh(sender, e);
            e.Handled = true;
        }
        else if (e.Key == Key.Escape && LabelSuggest.IsOpen)
        {
            LabelSuggest.IsOpen = false;
            e.Handled = true;
        }
        else if (e.Key == Key.Escape && Editor.Visibility == Visibility.Visible)
        {
            CloseEditor();
            e.Handled = true;
        }
    }

    // ---- right-click menus, in the app's dark style ---------------------------------------

    private static string Plain(string s) => s.Replace("_", "__");

    private static string Short(string s, int max) => s.Length <= max ? s : s[..(max - 1)].TrimEnd() + "…";

    private void OnListRightDown(object sender, MouseButtonEventArgs e)
    {
        // a right-click selects the card it is on (the menu is about that one)
        if (e.OriginalSource is DependencyObject d && ItemsControl.ContainerFromElement(List, d) is ListBoxItem item)
            item.IsSelected = true;
    }

    private void OnListMenu(object sender, ContextMenuEventArgs e)
    {
        ListBoxItem? item = null;
        bool keyboard = e.CursorLeft < 0 && e.CursorTop < 0;
        if (!keyboard && e.OriginalSource is DependencyObject d) item = ItemsControl.ContainerFromElement(List, d) as ListBoxItem;
        else if (keyboard && List.SelectedItem is { } sel) item = List.ItemContainerGenerator.ContainerFromItem(sel) as ListBoxItem;
        var menu = item?.DataContext is ContactRow r ? ContactMenu(r.Contact) : ListMenu();
        Menus.Open(menu, (UIElement?)item ?? List, e);
    }

    private ContextMenu ContactMenu(Contact c)
    {
        var menu = Menus.New();
        menu.Items.Add(Menus.Item("_Write SMS", "\uE8BD", () => WriteTo(c), enabled: Sms.CanSend));
        menu.Items.Add(Menus.Item(CanEdit ? "_Edit" : "_Details", CanEdit ? "\uE70F" : "\uE946", () => OpenEditor(c), gesture: "Enter"));
        menu.Items.Add(Menus.Line());
        foreach (var n in c.Numbers)
        {
            string words = c.Numbers.Count == 1 ? "Copy _number" : "Copy " + Plain(ContactNumbers.Pretty(n.Number)) + (n.Label.Length > 0 ? " (" + Plain(Short(n.Label, 20)) + ")" : "");
            string number = n.Number;
            menu.Items.Add(Menus.Item(words, "\uE8C8", () => { if (Ui.CopyText(number)) Toast("Number copied.", true); }));
        }
        menu.Items.Add(Menus.Item("Copy n_ame", "\uE8C8", () => { if (Ui.CopyText(c.Name)) Toast("Name copied.", true); }));
        if (CanEdit)
        {
            menu.Items.Add(Menus.Line());
            menu.Items.Add(Menus.Toggle("_Favourite", c.Favourite, () => SetFavourite(c, !c.Favourite)));
            menu.Items.Add(Menus.Item("_Delete…", "\uE74D", () => Delete(c), gesture: "Del", danger: true));
        }
        return menu;
    }

    /// <summary>The menu of the list's empty part.</summary>
    private ContextMenu ListMenu()
    {
        var menu = Menus.New();
        if (CanEdit)
        {
            menu.Items.Add(Menus.Item("_New contact", "\uE710", New, gesture: "Ctrl+N"));
            menu.Items.Add(Menus.Item("_Import a file…", "\uE8B5", PickImport));
            menu.Items.Add(Menus.Item("Export as _vCard…", "\uEDE1", () => Export(ContactImport.Vcf)));
            menu.Items.Add(Menus.Item("Export as _CSV…", "\uEDE1", () => Export(ContactImport.Csv)));
            menu.Items.Add(Menus.Line());
        }
        menu.Items.Add(Menus.Toggle("Show as c_ards", !_listMode, () => { ViewCards.IsChecked = true; OnView(this, new RoutedEventArgs()); }));
        menu.Items.Add(Menus.Toggle("Show as a _list", _listMode, () => { ViewList.IsChecked = true; OnView(this, new RoutedEventArgs()); }));
        menu.Items.Add(Menus.Line());
        menu.Items.Add(Menus.Item("Read _again from ZIGMon", "\uE72C", () => OnRefresh(this, new RoutedEventArgs()), gesture: "F5"));
        return menu;
    }

    private void WriteTo(Contact c)
    {
        if (Sms.LockedReason(send: true) is { } why)
        {
            NoticeWindow.ShowSmsLocked("Write an SMS", why);
            return;
        }
        _app.ShowCompose(new[] { Recipient.ForContact(c) });
    }

    /// <summary>Says why it can't be done here (the read-only bar, and the footer), and returns false.</summary>
    private bool MayEdit()
    {
        if (CanEdit && Connected) return true;
        Toast(!Connected ? "Not connected to ZIGMon just now." : EditLocked ?? "Read-only.", false);
        return false;
    }

    // ---- the editor -----------------------------------------------------------------------

    private void OnNew(object sender, RoutedEventArgs e) => New();

    private void New()
    {
        if (!MayEdit()) return;
        if (!LeaveEditor()) return;
        OpenEditor(null);
    }

    /// <summary>(1.4.2) Opens a contact by its id: from the Messages window.</summary>
    internal void Open(string contactId)
    {
        var c = Book.Find(contactId);
        if (c is null) return;
        _filter = ContactFilter.All;
        SearchBox.Text = "";
        BuildChips(Book);
        RebuildList();
        Select(contactId);
        OpenEditor(c);
    }

    /// <summary>Selects a contact in the list, when the chip and the search show it, and scrolls to it.</summary>
    private void Select(string contactId)
    {
        List.SelectedItem = (List.ItemsSource as IEnumerable<ContactRow>)?.FirstOrDefault(r => r.Contact.Id == contactId);
        if (List.SelectedItem is not null) List.ScrollIntoView(List.SelectedItem);
    }

    private static bool SameContact(Contact a, Contact b) =>
        a.Id == b.Id && a.Name == b.Name && a.Group == b.Group && a.Note == b.Note && a.Favourite == b.Favourite
        && a.Numbers.SequenceEqual(b.Numbers);

    private void OpenEditor(Contact? c)
    {
        if (c is not null && _editing?.Id == c.Id && Editor.Visibility == Visibility.Visible)
        {
            Dispatcher.BeginInvoke(DispatcherPriority.Input, new Action(() => EdName.Focus()));
            return;
        }
        if (!LeaveEditor()) return;
        if (c is null && !CanEdit) return;
        _editing = c;
        _draft = c is null ? ContactDraft.New() : ContactDraft.From(c);
        ShowEdFeedback(null, false);
        FillEditor();                                     // says "read-only" in the feedback when it is
        Editor.Visibility = Visibility.Visible;
        Dispatcher.BeginInvoke(DispatcherPriority.Input, new Action(() =>
        {
            if (CanEdit) { EdName.Focus(); EdName.CaretIndex = EdName.Text.Length; }
            else EdScroll.Focus();
        }));
    }

    private void FillEditor()
    {
        if (_draft is null) return;
        _filling = true;
        EdName.Text = _draft.Name;
        EdGroup.Text = _draft.Group;
        EdNote.Text = _draft.Note;
        EdFavourite.IsChecked = _draft.Favourite;
        BuildNumberRows();
        BuildGroupChips();
        _filling = false;
        _dirty = false;
        ClearProblems();
        ApplyEditorMode();
        PaintHead();
    }

    /// <summary>Editable with "Contacts: edit"; else the same fields, read-only, and no Save or Delete.</summary>
    private void ApplyEditorMode()
    {
        bool edit = CanEdit;
        EdName.IsReadOnly = EdGroup.IsReadOnly = EdNote.IsReadOnly = !edit;
        foreach (var (label, number, remove) in _rows)
        {
            label.IsReadOnly = number.IsReadOnly = !edit;
            remove.Visibility = edit && _rows.Count > 1 ? Visibility.Visible : Visibility.Hidden;
        }
        EdFavourite.IsEnabled = edit;
        EdAddNumber.Visibility = edit ? Visibility.Visible : Visibility.Collapsed;
        EdAddNumber.IsEnabled = _rows.Count < ContactLimits.Numbers;
        EdGroupChips.Visibility = edit ? Visibility.Visible : Visibility.Collapsed;
        EdSave.Visibility = edit ? Visibility.Visible : Visibility.Collapsed;
        EdDelete.Visibility = edit && _editing is not null ? Visibility.Visible : Visibility.Collapsed;
        EdCancel.Content = edit ? "Cancel" : "Close";
        EdWrite.Visibility = _editing is not null ? Visibility.Visible : Visibility.Collapsed;
        EdWrite.IsEnabled = Sms.CanSend;
        EdWrite.ToolTip = Sms.LockedReason(send: true) ?? "A new SMS to this contact";
        EdSaveText.Text = _editing is null ? "Add the contact" : "Save";
        if (!edit && EditLocked is { } why) ShowEdFeedback(why, false, dim: true);
    }

    private void BuildNumberRows()
    {
        EdNumbers.Children.Clear();
        _rows.Clear();
        if (_draft is null) return;
        if (_draft.Numbers.Count == 0) _draft.AddNumber();
        for (int i = 0; i < _draft.Numbers.Count; i++) AddNumberRow(_draft.Numbers[i]);
        PaintNumberCount();
    }

    private void AddNumberRow(NumberDraft n)
    {
        var grid = new Grid { Margin = new Thickness(0, _rows.Count == 0 ? 0 : 8, 0, 0) };
        grid.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(118) });
        grid.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        grid.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        var label = new TextBox
        {
            Style = (Style)FindResource("Field"), Text = n.Label, MaxLength = ContactLimits.Label, Tag = "label", FontSize = 13,
            Padding = new Thickness(9, 7, 9, 7), ToolTip = "What this number is: mobile, home, work…",
        };
        var number = new TextBox
        {
            Style = (Style)FindResource("Field"), Text = ContactNumbers.Pretty(n.Number), MaxLength = 32, Tag = "+420 777 000 000",
            FontSize = 13.5, Padding = new Thickness(9, 7, 9, 7), Margin = new Thickness(8, 0, 0, 0),
        };
        System.Windows.Automation.AutomationProperties.SetName(label, "Label of number " + (_rows.Count + 1));
        System.Windows.Automation.AutomationProperties.SetName(number, "Number " + (_rows.Count + 1));
        InputMethod.SetPreferredImeState(number, InputMethodState.Off);
        var remove = new Button
        {
            Style = (Style)FindResource("IconButton"), Margin = new Thickness(4, 0, 0, 0), ToolTip = "Take this number away",
            Content = new TextBlock { Text = "\uE711", FontFamily = (FontFamily)FindResource("IconFont"), FontSize = 11 },
        };
        Grid.SetColumn(number, 1);
        Grid.SetColumn(remove, 2);
        grid.Children.Add(label);
        grid.Children.Add(number);
        grid.Children.Add(remove);
        var row = (label, number, remove);
        label.TextChanged += (_, _) => { OnEdChanged(label, null!); if (label.IsKeyboardFocused) ShowLabels(label); };
        label.GotKeyboardFocus += (_, _) => { if (!label.IsReadOnly) ShowLabels(label); };
        label.LostKeyboardFocus += (_, _) => { if (ReferenceEquals(_labelBox, label)) LabelSuggest.IsOpen = false; };
        label.PreviewKeyDown += OnLabelKey;
        number.TextChanged += (_, _) => { number.ClearValue(Control.BorderBrushProperty); OnEdChanged(number, null!); };
        remove.Click += (_, _) => RemoveNumberRow(row);
        _rows.Add(row);
        EdNumbers.Children.Add(grid);
        foreach (var r in _rows) r.Remove.Visibility = CanEdit && _rows.Count > 1 ? Visibility.Visible : Visibility.Hidden;
    }

    private void RemoveNumberRow((TextBox Label, TextBox Number, Button Remove) row)
    {
        if (_rows.Count < 2) return;
        int i = _rows.IndexOf(row);
        if (i < 0) return;
        _rows.RemoveAt(i);
        EdNumbers.Children.RemoveAt(i);
        if (EdNumbers.Children.Count > 0 && EdNumbers.Children[0] is FrameworkElement first) first.Margin = new Thickness(0);
        foreach (var r in _rows) r.Remove.Visibility = CanEdit && _rows.Count > 1 ? Visibility.Visible : Visibility.Hidden;
        EdAddNumber.IsEnabled = true;
        _dirty = true;
        ReadDraft();
        PaintNumberCount();
        PaintHead();
    }

    private void OnAddNumber(object sender, RoutedEventArgs e)
    {
        if (_draft is null || _rows.Count >= ContactLimits.Numbers) return;
        ReadDraft();
        var n = _draft.AddNumber();
        AddNumberRow(n);
        EdAddNumber.IsEnabled = _rows.Count < ContactLimits.Numbers;
        PaintNumberCount();
        var box = _rows[^1].Number;
        Dispatcher.BeginInvoke(DispatcherPriority.Input, new Action(() => box.Focus()));
    }

    private void PaintNumberCount() => EdNumCount.Text = _rows.Count + " of " + ContactLimits.Numbers;

    private void BuildGroupChips()
    {
        EdGroupChips.Children.Clear();
        foreach (var g in ContactFilters.Groups(Book).Take(12))
        {
            var chip = new RadioButton
            {
                Style = (Style)FindResource("Choice"), GroupName = "EditorGroup", Content = g, FontSize = 12,
                IsChecked = ContactFilters.SameGroup(g, EdGroup.Text.Trim()), Tag = g,
            };
            chip.Click += (_, _) =>
            {
                bool off = ContactFilters.SameGroup(EdGroup.Text.Trim(), g);
                EdGroup.Text = off ? "" : g;
                if (off) chip.IsChecked = false;
            };
            EdGroupChips.Children.Add(chip);
        }
    }

    private void MarkGroupChips()
    {
        foreach (var chip in EdGroupChips.Children.OfType<RadioButton>())
            chip.IsChecked = chip.Tag is string g && ContactFilters.SameGroup(g, EdGroup.Text.Trim());
    }

    /// <summary>The fields into the draft.</summary>
    private void ReadDraft()
    {
        if (_draft is null) return;
        _draft.Name = EdName.Text;
        _draft.Group = EdGroup.Text;
        _draft.Note = EdNote.Text;
        _draft.Favourite = EdFavourite.IsChecked == true;
        _draft.Numbers = _rows.Select(r => new NumberDraft { Label = r.Label.Text, Number = r.Number.Text }).ToList();
    }

    private void OnEdChanged(object sender, TextChangedEventArgs e)
    {
        if (_filling || _draft is null) return;
        _dirty = true;
        if (ReferenceEquals(sender, EdName)) { EdName.ClearValue(Control.BorderBrushProperty); EdNameProblem.Visibility = Visibility.Collapsed; }
        if (ReferenceEquals(sender, EdGroup)) MarkGroupChips();
        ReadDraft();
        PaintHead();
    }

    private void OnFavouriteSwitch(object sender, RoutedEventArgs e)
    {
        _dirty = true;
        ReadDraft();
        PaintHead();
    }

    /// <summary>The avatar, the title and the counters, as typed.</summary>
    private void PaintHead()
    {
        if (_draft is null) return;
        string name = ContactText.Line(_draft.Name);
        string accent = name.Length > 0 ? Avatars.Accent(name.ToLowerInvariant()) : Palette.Info;
        string initials = Avatars.Initials(name);
        EdAvatar.Fill = Ui.Brush(accent, 0x26);
        EdAvatar.Stroke = Ui.Brush(accent, 0x59);
        EdInitials.Text = initials;
        EdInitials.Foreground = Ui.Brush(accent);
        EdGlyph.Foreground = Ui.Brush(accent);
        EdGlyph.Visibility = initials.Length == 0 ? Visibility.Visible : Visibility.Collapsed;
        EdTitle.Text = name.Length > 0 ? name : _editing is null ? "New contact" : "—";
        int filled = _draft.Filled.Count;
        string group = ContactText.Line(_draft.Group);
        EdSub.Text = (filled == 0 ? "No number yet" : filled + (filled == 1 ? " number" : " numbers")) + (group.Length > 0 ? " · " + group : "")
                     + (_editing is null ? "" : !CanEdit ? " · read-only" : _dirty ? " · not saved yet" : "");
        int note = EdNote.Text.Length;
        EdNoteCount.Text = note + " / " + ContactLimits.Note;
        EdNoteCount.Foreground = note >= ContactLimits.Note ? Ui.Brush(Palette.Warn) : Ui.Brush(Palette.TextMuted);
        bool fav = EdFavourite.IsChecked == true;
        EdStar.Text = fav ? "\uE735" : "\uE734";
        EdStar.Foreground = fav ? Ui.Brush(Palette.Warn) : Ui.Brush(Palette.TextMuted);
        EdFavRow.BorderBrush = fav ? Ui.Brush(Palette.Warn, 0x59) : Ui.Brush(Palette.Line);
        EdFavRow.Background = fav ? Ui.Brush(Palette.Warn, 0x14) : Ui.Brush(Palette.Panel2);
    }

    private void ClearProblems()
    {
        EdName.ClearValue(Control.BorderBrushProperty);
        foreach (var (label, number, _) in _rows)
        {
            label.ClearValue(Control.BorderBrushProperty);
            number.ClearValue(Control.BorderBrushProperty);
        }
        EdGroup.ClearValue(Control.BorderBrushProperty);
        EdNote.ClearValue(Control.BorderBrushProperty);
        foreach (var t in new[] { EdNameProblem, EdNumProblem, EdGroupProblem, EdNoteProblem }) t.Visibility = Visibility.Collapsed;
    }

    /// <summary>A problem said under its field, the field marked and given the keyboard.</summary>
    private void ShowProblem(ContactProblem p)
    {
        ClearProblems();
        var crit = Ui.Brush(Palette.Crit);
        Control? focus = null;
        TextBlock where;
        switch (p.Field)
        {
            case ContactField.Name:
                EdName.BorderBrush = crit; focus = EdName; where = EdNameProblem; break;
            case ContactField.Number:
            case ContactField.Label:
                if (p.Index >= 0 && p.Index < _rows.Count)
                {
                    focus = p.Field == ContactField.Label ? _rows[p.Index].Label : _rows[p.Index].Number;
                    focus.BorderBrush = crit;
                }
                where = EdNumProblem; break;
            case ContactField.Group:
                EdGroup.BorderBrush = crit; focus = EdGroup; where = EdGroupProblem; break;
            case ContactField.Note:
                EdNote.BorderBrush = crit; focus = EdNote; where = EdNoteProblem; break;
            default:
                ShowEdFeedback(p.Message, false, error: true);
                return;
        }
        where.Text = p.Message;
        where.Visibility = Visibility.Visible;
        focus?.Focus();
        where.BringIntoView();
    }

    private void ShowEdFeedback(string? text, bool ok, bool error = false, bool dim = false)
    {
        if (text is null)
        {
            EdFeedback.Visibility = Visibility.Collapsed;
            return;
        }
        string accent = ok ? Palette.Ok : error ? Palette.Crit : dim ? Palette.TextMuted : Palette.Info;
        EdFeedback.Background = dim ? Ui.Brush(Palette.Panel2) : Ui.Brush(accent, 0x1F);
        EdFeedback.BorderBrush = dim ? Ui.Brush(Palette.Line) : Ui.Brush(accent, 0x59);
        EdFeedback.Opacity = dim ? 0.8 : 1;
        EdFeedbackGlyph.Text = ok ? "\uE73E" : error ? "\uE783" : dim ? "\uE72E" : "\uE946";
        EdFeedbackGlyph.Foreground = Ui.Brush(accent);
        EdFeedbackText.Text = text;
        EdFeedbackText.Foreground = dim ? Ui.Brush(Palette.TextDim) : Ui.Brush(Palette.Text);
        EdFeedback.Visibility = Visibility.Visible;
    }

    private async void OnSave(object sender, RoutedEventArgs e) => await SaveAsync();

    private async System.Threading.Tasks.Task SaveAsync()
    {
        if (_busy || _draft is null || !MayEdit()) return;
        ReadDraft();
        if (_draft.Validate(Book) is { } problem)
        {
            ShowProblem(problem);
            return;
        }
        ClearProblems();
        _busy = true;
        EdSave.IsEnabled = false;
        bool isNew = _editing is null;
        ShowEdFeedback(isNew ? "Adding…" : "Saving…", false);
        ContactEditResult r;
        try
        {
            r = await _app.SaveContactAsync(_draft.ToWire());
        }
        finally
        {
            _busy = false;
            EdSave.IsEnabled = true;
        }
        if (!r.Ok)
        {
            ShowEdFeedback(r.Message, false, error: true);
            // ZIGMon's word, beside the field it is about
            if (r.Message.Contains("phone number", StringComparison.OrdinalIgnoreCase) || r.Message.Contains("number", StringComparison.OrdinalIgnoreCase))
                foreach (var (_, number, _) in _rows.Where(x => x.Number.Text.Trim().Length > 0 && r.Message.StartsWith(x.Number.Text.Trim()[..Math.Min(30, x.Number.Text.Trim().Length)], StringComparison.Ordinal)))
                    number.BorderBrush = Ui.Brush(Palette.Crit);
            if (r.Message.Contains("name", StringComparison.OrdinalIgnoreCase) || r.Message.Contains("called", StringComparison.OrdinalIgnoreCase))
                EdName.BorderBrush = Ui.Brush(Palette.Crit);
            return;
        }
        var saved = r.Contact ?? Book.Contacts.FirstOrDefault(c => ContactSearch.SameName(c.Name, _draft.Name));
        _dirty = false;
        if (saved is not null)
        {
            _editing = saved;
            _draft = ContactDraft.From(saved);
            FillEditor();
            Select(saved.Id);
        }
        ShowEdFeedback(isNew ? "Added to ZIGMon's contacts." : "Saved in ZIGMon.", true);
    }

    private void OnDelete(object sender, RoutedEventArgs e)
    {
        if (_editing is { } c) Delete(c);
    }

    private async void Delete(Contact c)
    {
        if (_busy || !MayEdit()) return;
        string who = Short(c.Name, 40);
        if (!ConfirmWindow.Ask(this, "Delete " + who + "?",
                "The contact and its " + (c.Numbers.Count == 1 ? "number go" : c.Numbers.Count + " numbers go") + " from ZIGMon, for every app and the ZIGMon page. "
                + "The messages already sent and received stay in the SMS log.",
                "_Delete contact",
                note: "This deletes it in ZIGMon itself, not only on this computer. An export first keeps a copy."))
            return;
        _busy = true;
        ContactEditResult r;
        try
        {
            r = await _app.DeleteContactAsync(c.Id);
        }
        finally
        {
            _busy = false;
        }
        if (!r.Ok)
        {
            if (_editing?.Id == c.Id) ShowEdFeedback(r.Message, false, error: true);
            Toast("Not deleted: " + r.Message, false);
            return;
        }
        if (_editing?.Id == c.Id)
        {
            _dirty = false;
            CloseEditor();
        }
        Toast("Deleted " + who + ".", true);
    }

    private async void SetFavourite(Contact c, bool on)
    {
        if (_busy || !MayEdit()) return;
        var d = ContactDraft.From(c);
        d.Favourite = on;
        _busy = true;
        ContactEditResult r;
        try
        {
            r = await _app.SaveContactAsync(d.ToWire());
        }
        finally
        {
            _busy = false;
        }
        Toast(r.Ok ? (on ? Short(c.Name, 40) + " is a favourite." : Short(c.Name, 40) + " is no longer a favourite.") : "Not changed: " + r.Message, r.Ok);
    }

    private void OnWriteSms(object sender, RoutedEventArgs e)
    {
        if (_editing is { } c) WriteTo(Book.Find(c.Id) ?? c);
    }

    private void OnEditorClose(object sender, RoutedEventArgs e) => CloseEditor();

    private void CloseEditor()
    {
        if (!LeaveEditor()) return;
        Editor.Visibility = Visibility.Collapsed;
        LabelSuggest.IsOpen = false;
        _editing = null;
        _draft = null;
        _dirty = false;
        FocusSelected();
    }

    /// <summary>Whether what is being written may be left: asked when it was changed and not saved.</summary>
    private bool LeaveEditor()
    {
        if (Editor.Visibility != Visibility.Visible || !_dirty || !CanEdit) return true;
        string who = _draft is { } d && ContactText.Line(d.Name).Length > 0 ? Short(ContactText.Line(d.Name), 40) : "the new contact";
        if (!ConfirmWindow.Ask(this, "Leave without saving?", "What you changed in " + who + " is not saved.", "_Leave without saving",
                note: "Nothing goes to ZIGMon until you save.")) return false;
        _dirty = false;
        return true;
    }

    private void OnClosing(object? sender, System.ComponentModel.CancelEventArgs e)
    {
        if (!LeaveEditor()) e.Cancel = true;
    }

    private void OnEditorKey(object sender, KeyEventArgs e)
    {
        bool ctrl = (Keyboard.Modifiers & ModifierKeys.Control) != 0;
        if (ctrl && (e.Key == Key.S || e.Key == Key.Enter))
        {
            OnSave(sender, e);
            e.Handled = true;
        }
        else if (e.Key == Key.Enter && Keyboard.FocusedElement is TextBox t && !t.AcceptsReturn && !LabelSuggest.IsOpen && CanEdit)
        {
            OnSave(sender, e);
            e.Handled = true;
        }
    }

    /// <summary>
    /// The book changed (a save here, another app, the page, a refresh): the contact being looked at
    /// follows it - unless something is being written, which is never thrown away.
    /// </summary>
    private void RefreshEditorFromBook()
    {
        if (Editor.Visibility != Visibility.Visible || _editing is null) return;
        var now = Book.Find(_editing.Id);
        if (now is null)
        {
            if (Book.Contacts.Count > 0 || _app.ContactsProblem is null)
                ShowEdFeedback("This contact is no longer in ZIGMon - it was deleted meanwhile." + (CanEdit ? " Saving adds it again." : ""), false, error: true);
            if (CanEdit) { _editing = null; ApplyEditorMode(); }
            return;
        }
        if (_dirty || SameContact(now, _editing)) return;
        _editing = now;
        _draft = ContactDraft.From(now);
        FillEditor();
    }

    // ---- label suggestions ----------------------------------------------------------------

    private void ShowLabels(TextBox box)
    {
        _labelBox = box;
        var items = ContactLabels.Suggest(box.Text, Book);
        LabelList.ItemsSource = items;
        LabelList.SelectedIndex = -1;
        LabelSuggest.PlacementTarget = box;
        LabelSuggest.IsOpen = items.Count > 0 && box.IsKeyboardFocused;
    }

    private void OnLabelKey(object sender, KeyEventArgs e)
    {
        if (!LabelSuggest.IsOpen || sender is not TextBox box) return;
        int n = LabelList.Items.Count;
        if (e.Key == Key.Down) { LabelList.SelectedIndex = Math.Min(n - 1, LabelList.SelectedIndex + 1); e.Handled = true; }
        else if (e.Key == Key.Up) { LabelList.SelectedIndex = Math.Max(-1, LabelList.SelectedIndex - 1); e.Handled = true; }
        else if ((e.Key == Key.Enter || e.Key == Key.Tab) && LabelList.SelectedItem is string pick)
        {
            box.Text = pick;
            box.CaretIndex = pick.Length;
            LabelSuggest.IsOpen = false;
            e.Handled = e.Key == Key.Enter;
        }
        else if (e.Key == Key.Escape) { LabelSuggest.IsOpen = false; e.Handled = true; }
    }

    private void OnLabelPick(object sender, MouseButtonEventArgs e)
    {
        if (_labelBox is null || e.OriginalSource is not DependencyObject d) return;
        if (ItemsControl.ContainerFromElement(LabelList, d) is ListBoxItem { DataContext: string pick })
        {
            _labelBox.Text = pick;
            _labelBox.CaretIndex = pick.Length;
            LabelSuggest.IsOpen = false;
            e.Handled = true;
        }
    }

    // ---- import: a file picked or dropped, previewed by ZIGMon, then merged or replacing --------

    private void OnImport(object sender, RoutedEventArgs e) => PickImport();

    private void PickImport()
    {
        if (!MayEdit()) return;
        var dlg = new Microsoft.Win32.OpenFileDialog
        {
            Title = "Import contacts", Filter = ContactImport.PickerFilter, CheckFileExists = true, Multiselect = false,
        };
        if (dlg.ShowDialog(this) == true) StartImport(dlg.FileName);
    }

    private static string? DroppedFile(DragEventArgs e) =>
        e.Data.GetDataPresent(DataFormats.FileDrop) && e.Data.GetData(DataFormats.FileDrop) is string[] { Length: 1 } files ? files[0] : null;

    private void OnDragOver(object sender, DragEventArgs e)
    {
        string? file = DroppedFile(e);
        if (file is null) return;                         // text dragged into a box: the box's
        bool ok = ContactImport.IsContactsFile(file) && CanEdit && ImportLayer.Visibility != Visibility.Visible;
        e.Effects = ok ? DragDropEffects.Copy : DragDropEffects.None;
        e.Handled = true;
        DropZone.Visibility = Visibility.Visible;
        DropZone.BorderBrush = ok ? Ui.Brush(Palette.Info) : Ui.Brush(Palette.TextMuted);
        DropTitle.Text = ok ? "Drop to import" : !CanEdit ? "Read-only" : "Not a contacts file";
        DropBody.Text = ok ? "A .vcf or .csv file - you see what it adds before anything changes"
            : !CanEdit ? EditLocked ?? "" : "Only .vcf (vCard) and .csv files can be imported.";
    }

    private void OnDrop(object sender, DragEventArgs e)
    {
        DropZone.Visibility = Visibility.Collapsed;
        string? file = DroppedFile(e);
        if (file is null) return;
        e.Handled = true;
        if (!ContactImport.IsContactsFile(file)) { Toast("Only .vcf (vCard) and .csv files can be imported.", false); return; }
        if (!MayEdit()) return;
        StartImport(file);
    }

    private void StartImport(string path)
    {
        byte[] bytes;
        string name = Path.GetFileName(path);
        try
        {
            var info = new FileInfo(path);
            if (info.Length > ContactLimits.ImportBytes) { Toast("That file is larger than 2 MB - export fewer contacts at a time.", false); return; }
            bytes = File.ReadAllBytes(path);
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or NotSupportedException or ArgumentException)
        {
            Toast("The file could not be read: " + ex.GetType().Name + ".", false);
            return;
        }
        var read = ContactImport.Read(name, bytes);
        if (read is null) { Toast(bytes.Length == 0 ? "The file is empty." : "That file is larger than 2 MB.", false); return; }
        _import = new ImportJob { FileName = name, Size = bytes.Length, Format = read.Value.Format, Text = read.Value.Text };
        ImpMerge.IsChecked = true;
        ImportLayer.Visibility = Visibility.Visible;
        _ = PreviewAsync();
    }

    private async System.Threading.Tasks.Task PreviewAsync()
    {
        var job = _import;
        if (job is null) return;
        ImpFile.Text = job.FileName;
        ImpFileSub.Text = (job.Format == ContactImport.Vcf ? "vCard" : "CSV") + " · " + ContactImport.Size(job.Size) + " · reading…";
        ImpGo.IsEnabled = false;
        ImpSaid.Text = "ZIGMon reads the file and says what it would do - nothing changes yet.";
        ImpSaid.Foreground = Ui.Brush(Palette.TextDim);
        ImpPlan.ItemsSource = null;
        ImpPills.Children.Clear();
        ImpWarn.Visibility = Visibility.Collapsed;
        var r = await _app.ImportContactsAsync(job.Format, job.Text, job.Mode, dry: true);
        if (!ReferenceEquals(job, _import)) return;
        if (!r.Ok || r.Import is null)
        {
            ImpSaid.Text = r.Message.Length > 0 ? r.Message : "ZIGMon could not read the file.";
            ImpSaid.Foreground = Ui.Brush(Palette.Crit);
            ImpFileSub.Text = (job.Format == ContactImport.Vcf ? "vCard" : "CSV") + " · " + ContactImport.Size(job.Size);
            return;
        }
        job.Result = r.Import;
        ShowPreview(job);
    }

    private void ShowPreview(ImportJob job)
    {
        var r = job.Result!;
        bool replace = job.Mode == ContactImport.Replace;
        ImpMerge.IsChecked = !replace;
        ImpReplace.IsChecked = replace;
        string unit = job.Format == ContactImport.Vcf ? (r.Read == 1 ? " card" : " cards") : (r.Read == 1 ? " row" : " rows");
        ImpFileSub.Text = (job.Format == ContactImport.Vcf ? "vCard" : "CSV") + " · " + r.Read + unit + " read · " + ContactImport.Size(job.Size);
        // replace, the first warning: here, in red, before anything is done
        ImpWarn.Visibility = replace ? Visibility.Visible : Visibility.Collapsed;
        ImpWarnText.Text = r.Removed > 0
            ? "Replace makes this file the whole address book: " + r.Removed + (r.Removed == 1 ? " contact that is not in it is" : " contacts that are not in it are")
              + " removed from ZIGMon, for everyone. ZIGMon keeps the book as it was as one backup."
            : "Replace makes this file the whole address book. Everybody in ZIGMon is in the file, so nobody is removed.";
        ImpPills.Children.Clear();
        Pill(r.Added, "to add", Palette.Ok);
        Pill(r.Updated, "to update", Palette.Info);
        if (r.Unchanged > 0) Pill(r.Unchanged, "already here", Palette.TextDim);
        if (r.SkippedCount > 0) Pill(r.SkippedCount, "skipped", Palette.Warn);
        if (replace && r.Removed > 0) Pill(r.Removed, "to remove", Palette.Crit);
        var rows = r.Ordered.Take(1000).Select(PlanView).ToList();
        foreach (var s in r.SkippedOutsidePlan.Take(200))
            rows.Add(new PlanRowView
            {
                Badge = "skip", BadgeBrush = Ui.Brush(Palette.Warn), BadgeSoft = Ui.Brush(Palette.Warn, 0x1F), BadgeEdge = Ui.Brush(Palette.Warn, 0x59),
                Name = "Line " + s.Line, Initials = "?", Accent = Ui.Brush(Palette.TextDim), AccentSoft = Ui.Brush(Palette.TextDim, 0x26),
                Why = "Line " + s.Line + ": " + s.Why,
            });
        if (r.Plan.Count > 1000) rows.Add(new PlanRowView { Name = "… and " + (r.Plan.Count - 1000) + " more", Badge = "", Initials = "" });
        ImpPlan.ItemsSource = rows;
        ImpNothing.Visibility = rows.Count == 0 ? Visibility.Visible : Visibility.Collapsed;
        ImpGoText.Text = r.ButtonText;
        ImpGo.IsEnabled = r.Changes > 0;
        ImpGo.Style = (Style)FindResource(replace ? "DangerButton" : "PrimaryButton");
        if (replace)
        {
            ImpGo.Background = Ui.Brush(Palette.Crit, 0x21);
            ImpGo.BorderBrush = Ui.Brush(Palette.Crit, 0x59);
        }
        else
        {
            ImpGo.ClearValue(BackgroundProperty);
            ImpGo.ClearValue(BorderBrushProperty);
        }
        ImpSaid.Text = r.Changes == 0 ? "Everybody in this file is already in ZIGMon as it is." : "Nothing changes until you import.";
        ImpSaid.Foreground = Ui.Brush(Palette.TextDim);
        Dispatcher.BeginInvoke(DispatcherPriority.Input, new Action(() => (ImpGo.IsEnabled ? ImpGo : ImpCancel).Focus()));
    }

    private void Pill(int n, string words, string accent)
    {
        var sp = new StackPanel { Orientation = Orientation.Horizontal };
        sp.Children.Add(new TextBlock { Text = n.ToString(CultureInfo.CurrentCulture), FontWeight = FontWeights.Bold, Foreground = Ui.Brush(accent) });
        sp.Children.Add(new TextBlock { Text = words, Margin = new Thickness(6, 0, 0, 0), Foreground = Ui.Brush(Palette.Text) });
        ImpPills.Children.Add(new Border
        {
            CornerRadius = new CornerRadius(12), Padding = new Thickness(11, 4, 12, 5), Margin = new Thickness(0, 0, 8, 6), BorderThickness = new Thickness(1),
            Background = Ui.Brush(accent, 0x1A), BorderBrush = Ui.Brush(accent, 0x4D), Child = sp,
        });
    }

    private static PlanRowView PlanView(ImportPlanRow p)
    {
        string badge = p.Action switch { ImportAction.Add => Palette.Ok, ImportAction.Update => Palette.Info, ImportAction.Skip => Palette.Warn, _ => Palette.TextDim };
        string name = p.Name.Length > 0 ? p.Name : "(no name) · line " + p.Line;
        string accent = Avatars.Accent(p.Name.ToLowerInvariant());
        return new PlanRowView
        {
            Badge = p.Badge, BadgeBrush = Ui.Brush(badge), BadgeSoft = Ui.Brush(badge, 0x1F), BadgeEdge = Ui.Brush(badge, 0x59),
            Name = name, Initials = Avatars.Initials(p.Name) is { Length: > 0 } i ? i : "?", Accent = Ui.Brush(accent), AccentSoft = Ui.Brush(accent, 0x26),
            Numbers = p.Numbers.Count == 0 ? "—" : string.Join(", ", p.Numbers.Select(ContactNumbers.Pretty)),
            Group = p.Group,
            Why = p.Action == ImportAction.Skip && p.Why.Length > 0 ? "Line " + p.Line + ": " + p.Why : "",
        };
    }

    private void OnImportMode(object sender, RoutedEventArgs e)
    {
        if (_import is null) return;
        string mode = ImpReplace.IsChecked == true ? ContactImport.Replace : ContactImport.Merge;
        if (mode == _import.Mode) return;
        _import.Mode = mode;
        _ = PreviewAsync();
    }

    private async void OnImportGo(object sender, RoutedEventArgs e)
    {
        var job = _import;
        if (job?.Result is not { } preview || preview.Changes == 0 || _busy || !MayEdit()) return;
        if (job.Mode == ContactImport.Replace)
        {
            // replace, the second warning: asked once more, in words, before it is done
            int keep = preview.Added + preview.Updated + preview.Unchanged;
            if (!ConfirmWindow.Ask(this, "Replace the whole address book?",
                    "ZIGMon's contacts become the " + keep + (keep == 1 ? " contact" : " contacts") + " in " + Short(job.FileName, 40) + ". "
                    + (preview.Removed > 0 ? preview.Removed + (preview.Removed == 1 ? " contact that is not in it is" : " contacts that are not in it are") + " removed, for everyone." : "Nobody is removed."),
                    "_Replace the book",
                    note: "ZIGMon keeps the book as it was as one backup; an export first keeps a copy of your own."))
                return;
        }
        _busy = true;
        ImpGo.IsEnabled = false;
        ImpSaid.Text = "Importing…";
        ContactEditResult r;
        try
        {
            r = await _app.ImportContactsAsync(job.Format, job.Text, job.Mode, dry: false);
        }
        finally
        {
            _busy = false;
        }
        if (!ReferenceEquals(job, _import)) return;
        if (!r.Ok || r.Import is not { } done)
        {
            ImpGo.IsEnabled = true;
            ImpSaid.Text = "Not imported: " + r.Message;
            ImpSaid.Foreground = Ui.Brush(Palette.Crit);
            return;
        }
        CloseImport();
        Toast("Imported: " + done.Added + " added, " + done.Updated + " updated"
              + (done.SkippedCount > 0 ? ", " + done.SkippedCount + " skipped" : "")
              + (done.Removed > 0 && done.Mode == ContactImport.Replace ? ", " + done.Removed + " removed" : "") + ".", true);
    }

    private void OnImportCancel(object sender, RoutedEventArgs e) => CloseImport();

    private void OnImportKey(object sender, KeyEventArgs e)
    {
        if (e.Key == Key.Escape)
        {
            CloseImport();
            e.Handled = true;
        }
    }

    private void CloseImport()
    {
        _import = null;
        ImportLayer.Visibility = Visibility.Collapsed;
        ImpPlan.ItemsSource = null;
        FocusSelected();
    }

    // ---- export ---------------------------------------------------------------------------

    private void OnExport(object sender, RoutedEventArgs e)
    {
        if (!MayEdit()) return;
        var menu = Menus.New();
        menu.Items.Add(Menus.Item("_vCard (.vcf) - phones, Outlook, iCloud", "\uE8B5", () => Export(ContactImport.Vcf)));
        menu.Items.Add(Menus.Item("_CSV (.csv) - Google Contacts, spreadsheets", "\uE8B5", () => Export(ContactImport.Csv)));
        menu.PlacementTarget = ExportButton;
        menu.Placement = System.Windows.Controls.Primitives.PlacementMode.Bottom;
        menu.IsOpen = true;
    }

    private async void Export(string format)
    {
        if (!MayEdit()) return;
        var dlg = new Microsoft.Win32.SaveFileDialog
        {
            Title = "Export contacts",
            FileName = ContactImport.ExportName(format, DateTimeOffset.Now),
            Filter = format == ContactImport.Csv ? "CSV (*.csv)|*.csv" : "vCard (*.vcf)|*.vcf",
            AddExtension = true, OverwritePrompt = true,
        };
        if (dlg.ShowDialog(this) != true) return;
        Toast("Exporting…", true);
        var (bytes, problem) = await _app.ExportContactsAsync(format);
        if (bytes is null)
        {
            Toast("Not exported: " + problem, false);
            return;
        }
        try
        {
            File.WriteAllBytes(dlg.FileName, bytes);
            Toast("Saved " + Book.Contacts.Count + (Book.Contacts.Count == 1 ? " contact" : " contacts") + " to " + Path.GetFileName(dlg.FileName) + ".", true);
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        {
            Toast("The file could not be written: " + ex.GetType().Name + ".", false);
        }
    }
}
