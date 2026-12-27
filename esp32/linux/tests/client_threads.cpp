// (Pi, 1.15.0) WiFiClient's state map used from many threads at once (esp32/linux/src/client.cpp): no crash, no leak
#include <Arduino.h>
#include <WiFiClient.h>
#include <WiFiClientSecure.h>
#include <atomic>
#include <cstdio>
#include <thread>
#include <vector>
#include <cstdlib>
#include "linux_platform.h"
// the platform calls arduino.cpp needs, not used here
uint64_t gwLinuxMemAvailable() { return 0; }
const char* gwLinuxKernel() { return "test"; }
void gwLinuxMac(uint8_t mac[6]) { for (int i = 0; i < 6; i++) mac[i] = (uint8_t)i; }
void gwLinuxRestart() { std::abort(); }
int main() {
  std::atomic<long> made{0};
  std::vector<std::thread> th;
  for (int t = 0; t < 8; t++)
    th.emplace_back([&made] {
      for (int i = 0; i < 20000; i++) {
        WiFiClient c;
        c.setTimeout(1000);
        WiFiClientSecure s;
        s.setInsecure();
        made += 2;
      }
    });
  for (auto& x : th) x.join();
  printf("clients made: %ld\n", made.load());
  return made.load() == 8L * 20000 * 2 ? 0 : 1;
}
