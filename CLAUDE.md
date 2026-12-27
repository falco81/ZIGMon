# ZIGMon – notes for Claude

## Search and filter inputs
Every list search/filter, in the ZIGMon web UI (web/index.php) and on the ESP gateway's pages
(esp32/ZigmonGateway/web/app.js), uses the one shared query-search component, always with the
same look and behaviour: the × and the filter icon in the field, Ctrl+Space or the icon opens the
suggester (the fields of the list with examples, then the values present with their counts), and
the same syntax (space = AND, OR / |, parentheses, -term / NOT, field:a,b, *, "quotes"). Never
build a per-page variant. Navigators such as "Find anything" are not list filters.

## Disk writer
The Raspberry Pi SD card writer (the desktop app, windows/) may only ever write a microSD card in a USB card reader,
never one of the PC's own disks. Every guard must pass, checked again in the elevated helper itself (never trusting
the window's choice), before any raw open for writing or restoring: (1) the card is inserted after the dialog opens and
only a disk that newly appeared during it can be chosen; (2) IOCTL_STORAGE_QUERY_PROPERTY says BusTypeUsb, BusTypeSd or
BusTypeMmc with RemovableMedia true (SATA, NVMe, SCSI, SAS, RAID, virtual, file-backed, Spaces, iSCSI refused);
(3) 1-512 GB; (4) not disk 0, no Windows/boot/system/recovery/EFI/pagefile/hibernation or BitLocker volume, not
dynamic or Storage Spaces, every volume lockable and dismountable; (5) the same disk number, serial/instance path and
size right before writing as when chosen, else abort; (6) model, size and "USB card reader" shown, and the size or the
word ERASE typed. USB sticks and external drives are out of scope. The write path is reachable only through the guard
function, and dry-run tests with fake disk descriptors cover every refusal.
