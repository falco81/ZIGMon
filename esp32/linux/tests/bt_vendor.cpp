// (Pi, 1.15.2) A Bluetooth device that gives no name is named by its maker: the company in its advert, else the maker
// of its fixed address; a changing (random) address has no maker. Made-up addresses only.
#include <cstdio>
#include <string>
std::string lbtVendorOf(const std::string& info, const char* mac, bool randomAddr);
static int bad = 0;
static void check(bool ok, const char* what, const std::string& got) {
  printf("%s %s (%s)\n", ok ? "ok  " : "FAIL", what, got.c_str());
  if (!ok) bad++;
}
int main() {
  std::string apple = "Device 4A:00:00:00:00:01 (random)\n\tManufacturerData.Key: 0x004c (76)\n\tManufacturerData.Value:\n  12 19\n";
  std::string got = lbtVendorOf(apple, "4A:00:00:00:00:01", true);
  check(got == "Apple", "an advert's company (new bluetoothctl)", got);
  std::string old = "Device 4A:00:00:00:00:02 (random)\n\tManufacturerData Key: 0x0006\n";
  got = lbtVendorOf(old, "4A:00:00:00:00:02", true);
  check(got == "Microsoft", "an advert's company (old bluetoothctl)", got);
  got = lbtVendorOf("Device 4A:00:00:00:00:03 (random)\n", "4A:00:00:00:00:03", true);
  check(got.empty(), "a changing address and no advert: no maker", got);
  got = lbtVendorOf("Device 00:00:00:00:00:00 (public)\n\tManufacturerData.Key: 0xfff0 (65520)\n", "00:00:00:00:00:00", false);
  check(true, "an unknown company id and an unknown address do not crash", got);
  printf(bad ? "bt_vendor: %d FAILED\n" : "bt_vendor: all good\n", bad);
  return bad ? 1 : 0;
}
