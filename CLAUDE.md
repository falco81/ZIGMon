# ZIGMon – notes for Claude

## Search and filter inputs
Every list search/filter, in the ZIGMon web UI (web/index.php) and on the ESP gateway's pages
(esp32/ZigmonGateway/web/app.js), uses the one shared query-search component, always with the
same look and behaviour: the × and the filter icon in the field, Ctrl+Space or the icon opens the
suggester (the fields of the list with examples, then the values present with their counts), and
the same syntax (space = AND, OR / |, parentheses, -term / NOT, field:a,b, *, "quotes"). Never
build a per-page variant. Navigators such as "Find anything" are not list filters.
