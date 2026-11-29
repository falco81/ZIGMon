// stub: Arduino core 3.x Ethernet (libraries/Ethernet/src/ETH.h, NetworkInterface.h), the W5500 over
// SPI: the calls the firmware uses, with the real signatures (core 3.3).
#pragma once
#include "Arduino.h"
#include "sdkconfig.h"
typedef enum { SPI1_HOST = 0, SPI2_HOST = 1, SPI3_HOST = 2, SPI_HOST_MAX } spi_host_device_t;
typedef enum { ETH_PHY_W5500 = 0, ETH_PHY_MAX } eth_phy_type_t;
#define ETH_PHY_SPI_FREQ_MHZ 20
class NetworkInterface {
 public:
  bool config(IPAddress local_ip = (uint32_t)0x00000000, IPAddress gateway = (uint32_t)0x00000000,
              IPAddress subnet = (uint32_t)0x00000000, IPAddress dns1 = (uint32_t)0x00000000,
              IPAddress dns2 = (uint32_t)0x00000000, IPAddress dns3 = (uint32_t)0x00000000);
  bool dnsIP(uint8_t dns_no, IPAddress ip);
  const char* getHostname() const;
  bool setHostname(const char* hostname) const;
  bool started() const;
  bool connected() const;
  bool hasIP() const;
  bool linkUp() const;
  bool setDefault();
  bool isDefault() const;
  String macAddress() const;
  IPAddress localIP() const;
  IPAddress subnetMask() const;
  IPAddress gatewayIP() const;
  IPAddress dnsIP(uint8_t dns_no = 0) const;
};
class ETHClass : public NetworkInterface {
 public:
  bool begin(eth_phy_type_t type, int32_t phy_addr, int cs, int irq, int rst, spi_host_device_t spi_host, int sck = -1,
             int miso = -1, int mosi = -1, uint8_t spi_freq_mhz = ETH_PHY_SPI_FREQ_MHZ);
  void end();
  bool fullDuplex() const;
  uint16_t linkSpeed() const;
};
extern ETHClass ETH;
