# ZIGMon ESP32 Gateway – návod

ESP32 ve vaší Wi-Fi, které se spáruje se ZIGMonem; ZIGMon zjistí, co umí, a ovládá to.
Funkce jsou **moduly**; první je **Yeelock** – otevírá zámky šuplíků a skříněk Xiaomi Yeelock
přes Bluetooth LE, více zámků na jedno ESP. Druhý je **Status LED**: RGB LED na desce – ve
výchozím stavu zhasnutá, volitelně stavová signalizace nebo barva ze ZIGMonu, a **Identify** pro
nalezení desky (kap. 8a). Firmware 1.0.2: síť, čas a testy sítě (kap. 8b). Firmware **1.0.3**:
aktualizace po síti ze ZIGMonu nebo z webu s automatickým návratem a veškerá nastavení ze ZIGMonu
(kap. 8c). Firmware **1.1.0**: každý modul jde zapnout a vypnout, a čtyři nové moduly, všechny
vypnuté, dokud je nezapnete: **BLE senzory** (teploměry a senzory květin čtené pasivně) a **BLE
přítomnost** (kdo je doma podle štítků a iBeaconů, kap. 8d); **infračervené ovládání**
(klimatizace jako termostat, naučená tlačítka ovladačů) a **433 MHz** (dálkově ovládané zásuvky,
zvonky, PIR a dveřní čidla; CC1101 nebo obyčejná OOK dvojice, kap. 8e). Zámky Yeelock reagují
mnohem rychleji (kap. 11). **Profily desek:** stejný firmware i pro SMLIGHT **SLZB-06Mg26U** – na
Ethernetu (W5500, PoE), jeho rádio Zigbee držené v resetu (kap. 16). Firmware **1.2.0**: **dálkové ovladače světel** - lampy s ovladačem 2,4 GHz,
naklonované (původní ovladač funguje dál a aktualizuje stav) nebo spárované s vlastním ID brány;
BLE lampy jen s ESP32, Mi-Light a jiné ovladače 2,4 GHz s nRF24L01+ (kap. 8f). Firmware **1.3.0** přináší i GPIO (relé, kontakty,
tlačítka, stmívač, analogový vstup, impulzy měřičů), I2C senzory, teploměry 1-Wire a místní pravidla, vše vypnuté,
dokud je nezapnete (kap. 8h); až pět sítí Wi-Fi, úplná záloha a obnova nastavení, týdenní restart, hlídání spojení
a nouzový režim (kap. 8i).

- **Bezpečně:** jen HTTPS s certifikátem, který si ESP vyrobí samo (ZIGMon si ověří a zapamatuje
  jeho otisk); každý požadavek ZIGMonu i každá odpověď jsou podepsané (HMAC-SHA256, bez
  možnosti přehrání); webové rozhraní chrání heslo (PBKDF2), relace, CSRF a blokování po
  chybných pokusech.
- **Modulárně, s autodetekcí:** ZIGMon se brány zeptá, co má, a zobrazí to – nový modul
  nevyžaduje změnu v ZIGMonu.
- **Vše na desce:** webové rozhraní pro mobil i počítač, sériová konzole (CLI), nastavení ve
  flash paměti (NVS).

Protokol: [`PROTOCOL.md`](PROTOCOL.md). Anglicky: [`README.md`](README.md).

> Protokol Yeelocku je neoficiální (reverse engineering komunity, viz poděkování na konci).
> Než se na bránu spolehnete, vyzkoušejte zámky – a mějte náhradní klíč.

## 1. Hardware

| | |
|---|---|
| **Hlavní cíl** | deska **ESP32-S3-N16R8**: 16 MB flash, 8 MB PSRAM (octal), BLE 5 |
| Funguje i | klasické ESP32 s PSRAM (WROVER), ESP32-C3 (cokoli s BLE a aspoň 4 MB flash), sestavené ze zdrojů |
| Napájení | USB 5 V trvale; umístění do ~5–10 m od zámků |

ESP32-S3 i C3 mají **jen BLE 5 (žádný klasický Bluetooth)** – bráně to stačí, Yeelock je BLE
zařízení a NimBLE je čistě BLE. PSRAM firmware využije pro velké buffery (historie událostí a
logu, JSON); bez PSRAM použije vnitřní RAM.

## 2. Arduino IDE: deska a knihovny

1. Arduino IDE 2.x: *Soubor > Předvolby > Další URL správce desek*:
   `https://espressif.github.io/arduino-esp32/package_esp32_index.json`
2. *Nástroje > Deska > Správce desek*: nainstalujte **esp32 by Espressif Systems** verze **3.x**
   (3.0.0 nebo novější). Jádro 2.x podporované není. Vydávaný firmware se sestavuje s **3.3.13**
   (kap. 14a).
3. *Nástroje > Spravovat knihovny*, přesně tyto:

   | Název ve Správci knihoven | Verze | Proč |
   |---|---|---|
   | **NimBLE-Arduino** od h2zero | **2.x** (aktuální) nebo **1.4.x** | BLE. Funguje s oběma – rozdílná volání řeší `core_nimble.h`. |
   | **ArduinoJson** od Benoit Blanchon | **7.4.2** (jakákoli 7.x) | JSON s limity a filtry |
   | **IRremoteESP8266** od David Conran, Sebastien Warin, Mark Szabo, Ken Shirriff | **2.9.0** (ne 2.8.6, **viz poznámka**) | (1.1.0) modul `ir`: IRsend, IRrecv, IRac |
   | **rc-switch** od sui77 | **2.6.4** | (1.1.0) modul `rf433`: pevné kódy 433 MHz |
   | **SmartRC-CC1101-Driver-Lib** od LSatan | **2.5.7** (jakákoli 2.5.x) | (1.1.0) CC1101 pro modul `rf433` |
   | **RF24** od TMRh20 | **1.4.11** (jakákoli 1.4.x) | (1.2.0) nRF24L01+ pro modul `lightremote` (volitelný: `GW_WITH_RF24 0` přeloží bez něj; BLE lampy nepotřebují nic) |

   **IRremoteESP8266 a jádro 3.x.** Knihovna ESP32-S3 podporuje (IRsend generuje nosnou
   programově, IRrecv používá přerušení GPIO a hardwarový časovač). **Verze 2.8.6 se s jádrem 3.x
   nepřeloží** (ověřeno s 3.3.13: *Ověřit* skončí v `IRrecv.cpp` na `timerAlarmEnable`,
   `timerBegin`, `timerAlarmWrite`, `timerAttachInterrupt` – jádro 3 změnilo API časovačů).
   **Verze 2.9.0** se přeloží a s ní se sestavuje vydávaný firmware: ve Správci knihoven ji vyberte
   v seznamu verzí (nebo novější). Na verzi nic jiného nezávisí.
   **Velikost:** IRac přidá všechny protokoly klimatizací (asi 300–400 KB). Na S3 s 6MB oddílem
   aplikace je místa dost; na klasickém ESP32 nebo C3 s 1,9MB oddíly se nemusí vejít – nastavte
   `GW_WITH_IR 0` v `gw_config.h` (modul `ir` pak je v seznamu, ale zapnout nejde), nebo omezte
   protokoly knihovny (`_IR_ENABLE_DEFAULT_` v `IRremoteESP8266.h`). Obdobně `GW_WITH_RF433 0`
   přeloží firmware bez rc-switch a knihovny CC1101.

   Ostatní je součástí jádra (WiFi, Preferences, ESPmDNS, mbedTLS, esp_https_server,
   esp_http_client, balík kořenových certifikátů).
4. Menu *Nástroje* pro **ESP32-S3-N16R8**:

   | Položka | Hodnota |
   |---|---|
   | Board | **ESP32S3 Dev Module** |
   | Flash Size | **16MB (128Mb)** |
   | PSRAM | **OPI PSRAM** |
   | Partition Scheme | **Custom**: použije partitions.csv projektu (2 × 6 MB pro aplikaci); IDE pak povolí libovolnou velikost až do velikosti flash (naše sestavení drží obrazy ≤ 6 MB, velikost oddílu). Výchozí 4MB schéma s 1,2 MB hlásí „Sketch too big“ |
   | USB CDC On Boot | **Enabled** pro konzoli na nativním USB, **Disabled** pro konzoli na UART portu (viz níže) |
   | Upload Speed | **921600** |
   | CPU Frequency | 240 MHz |

   **Tabulka oddílů je vlastní `partitions.csv` projektu** (v `esp32/ZigmonGateway/` vedle `.ino`;
   zdrojový balík pro Arduino IDE ho má také). Jádro Arduino 3.x dává `partitions.csv` ze složky
   projektu přednost před menu *Partition Scheme*, takže každé nahrání přes USB zapíše tuto
   tabulku: NVS a otadata tam, kde byly vždy, `app0`/`app1` po 6 MB, oddíl FAT (firmware ho
   nepoužívá) a coredump. Vydávané obrazy mají nejvýš 6 MB (velikost oddílu); můžou mít přes
   3 MB, takže bránu se starým rozložením 2 × 3 MB je potřeba jednou přes USB převést na toto
   (kap. 8c).

   Jiné desky: klasické ESP32 = „ESP32 Dev Module“, ESP32-C3 = „ESP32C3 Dev Module“. **Nejdřív
   smažte `partitions.csv` ze složky projektu**: je pro 16MB flash a jádro by ho zapsalo bez
   ohledu na menu. Pak Partition
   Scheme **„Minimal SPIFFS (1.9MB APP with OTA)“** (dva aplikační oddíly: funguje aktualizace
   po síti, kap. 8c) – firmware má 1,6–1,9 MB, víc než výchozí 1,2 MB. „Huge APP (3MB No OTA)“
   se vejde také, ale pak se brána sama aktualizovat nemůže. **Zvolené schéma už neměňte:**
   aktualizace po síti ho nikdy nezmění.

**Dva USB porty na desce S3.** Většina desek N16R8 má dva konektory USB-C:

- **„USB“** – nativní USB čipu S3 (GPIO 19/20). Konzole se tu objeví jen s *USB CDC On Boot:
  Enabled*. Nahrávat jde i sem (když to nejde: podržte BOOT, stiskněte RESET, pusťte BOOT,
  nahrajte znovu).
- **„COM“ / „UART“** – převodník USB-sériová linka na UART0. Konzole je tu s *USB CDC On Boot:
  Disabled*. Nejjednodušší volba: nahrávání i konzole na jednom portu, bez tlačítka BOOT.

Zvolte jeden port a podle něj nastavte *USB CDC On Boot*; při špatném nastavení deska běží, ale
sériový monitor mlčí.

## 3. Nahrání

1. Otevřete `esp32/ZigmonGateway/ZigmonGateway.ino` (ostatní `.h`/`.cpp` se otevřou jako záložky;
   složka `web/` obsahuje zdroje webového rozhraní, už zabalené ve `web_assets.h`).
2. Nastavte desku podle tabulky, port a **Nahrát**.
3. *Nástroje > Sériový monitor*, **115200** baudů, konec řádku **„Nový řádek“** (nebo „NL i CR“).
   Při prvním startu si brána vyrobí klíč a certifikát (pár sekund) a ukáže výzvu `zgw>`.

## 4. Wi-Fi přes sériovou konzoli

```
zgw> wifi scan
zgw> wifi set "Moje Wi-Fi" mojeheslo
zgw> status
```

Název sítě s mezerami dejte do uvozovek. Heslo se při psaní zobrazuje jako `*` a nikdy se
nevypisuje. `status` ukáže IP adresu a jméno `zigmon-gw-xxxxxx.local`. Pevná adresa:
`wifi static 192.168.1.50 255.255.255.0 192.168.1.1 [dns]`; zpět na DHCP: `wifi dhcp`. DNS, NTP,
časové pásmo a další: kap. 8b.

## 5. Heslo správce

Dokud není nastavené heslo, webové rozhraní nic nedovolí. Buď v konzoli:

```
zgw> password
New admin password: ************
Repeat it: ************
```

nebo na úvodní stránce webu, která je otevřená jen **10 minut po startu** (nebo po příkazu
`webinit`). 8–64 znaků; uloží se jen jako PBKDF2-HMAC-SHA256 (10 000 kol, náhodná sůl).

## 6. Webové rozhraní

1. Otevřete `https://zigmon-gw-xxxxxx.local/` (nebo `https://<IP>/`); `http://` přesměruje.
2. Prohlížeč upozorní na nedůvěryhodný certifikát – brána si ho vyrobila sama. Než ho přijmete,
   **porovnejte otisk**: příkaz `fingerprint` v konzoli a otisk SHA-256 v detailu certifikátu v
   prohlížeči (klik na varování / zámek > certifikát). Shodují-li se, přijměte.
3. Přihlaste se. Po 5 chybných heslech je přihlášení zablokované 60 s, pak dvojnásobně až na hodinu.
4. (1.15.5, ZIGMon 5.94.0) Ze ZIGMonu heslo nepotřebujete: tlačítko **Web page** u spárované brány (dlaždice i její
   detail, jen pro správce) otevře tuto stránku rovnou přihlášenou – jednorázovým přihlášením platným 30 s. Když
   adresu brány zadáte sami, heslo se chce dál (PROTOCOL.md, oddíl 27).

Stránky: **Přehled** (Wi-Fi, čas, ZIGMon, moduly, poslední akce), **Wi-Fi** (hledání sítí),
**Network** (adresa, DNS, hostname, rádio, čas, testy sítě: kap. 8b), **ZIGMon** (párování,
otisk, zrušení), stránka každého **modulu** a **Systém** (paměť, jména, heslo, log, restart,
tovární nastavení). (1.1.1) Karta **Storage** na stránce Systém ukáže flash (velikost, režim,
rychlost), mapu oddílů a tabulku oddílů (název, typ/podtyp, offset, velikost), u každého slotu
aplikace, který běží a kam půjde další aktualizace, verzi a velikost obrazu proti velikosti slotu
a stav (platný / na zkoušku / neplatný), obsazené položky NVS z celkového počtu a počet jmenných
prostorů a velikost datového oddílu (oddíl FAT je „not used“: firmware žádný souborový systém
nepřipojuje). ZIGMon dostane totéž v `GET /zigmon/v1/firmware` (PROTOCOL.md 10.5). Rozložení využije i široký monitor (až 1400 px, na střed) a na telefonu je
v jednom sloupci. Na stránce modulu má každá entita ovládání podle svého typu: volbu pro
`select`, jezdec pro `number`, přepínač pro `switch`.

## 7. Přidání zámků

Každý zámek potřebuje **sériové číslo** (S/N – na štítku a v BLE jménu `EL_<SN>`) a svůj
**`ble_sign_key`** – tajný klíč, který aplikace Yeelock dostane z cloudu Yeelocku, když zámek
přidáte do účtu. Kdo zná klíč a je v dosahu BLE, zámek otevře – zacházejte s ním jako s
fyzickým klíčem. Na stránce **Yeelock** nabízí *Přidat zámek* čtyři cesty:

- **Účet – import z mého účtu Yeelock.** Zadejte předvolbu země (např. `420`, bez `+`), telefonní
  číslo (bez předvolby) a heslo k Yeelocku. Brána se **jednou, přímo z ESP** přihlásí na
  `api.yeeloc.com` přes ověřené HTTPS (balík certifikátů jádra, žádná nezabezpečená varianta),
  ukáže vaše zámky s „v dosahu“ / „mimo dosah“ a uloží jen ty, které zaškrtnete. Heslo a
  přístupový token jsou jen v RAM po dobu dvou požadavků a pak se smažou; stažené klíče se z RAM
  smažou nejpozději po 10 minutách. Max. 5 pokusů za 10 minut. V konzoli:
  `yeelock fetch 420 123456789` (heslo se zeptá bez zobrazení), pak `yeelock import <SN>... | all`.
- **Hledat:** BLE sken ukáže zámky `EL_*` v okolí se sílou signálu, označí už přidané a ty,
  které jsou ve vašem účtu. Vyberte zámek, doplní se S/N, klíč vložte.
- **Ručně:** jméno, S/N a klíč v hexu (8–32 bajtů; mezery nebo `:` nevadí). V konzoli:
  `yeelock add "Šuplík" <SN> <klíč>`.
- **Soubor s klíči** (*Key file*, Yeelock 1.2.0): `zigmon-yeelock-keys.json`, který na počítači vytvoří
  `python tools/yeelock_key_dump.py` (zeptá se na předvolbu, telefon a heslo, přihlásí se na `api.yeeloc.com`
  stejně jako import brány a zapíše jméno, S/N a klíč každého zámku; co potřebuje, si sám doinstaluje). Záložka je
  stejná jako u zámků Tuya: soubor přetáhněte na plochu, klikněte na ni, nebo text vložte. Stránka ho přečte v
  prohlížeči a bráně pošle jen jméno, S/N a klíč. Záznam, který není zámek (špatné S/N či klíč), soubor odmítne a
  řekne který. Už přidaný zámek není zaškrtnutý (zaškrtnutím se mu klíč nahradí). Soubor obsahuje klíče – po
  přidání zámků ho smažte.

Ruční cesta se nespojuje s žádným cloudem. Kdo chce klíč získat na PC, může použít nástroj, ze
kterého firmware čerpá znalost protokolu: [aso824/yeehack](https://github.com/aso824/yeehack) –
`python3 yeehack.py fetch`; klíč z PC i ověří (`yeehack.py do unlock <SN> <klíč>`).

**Každý nový zámek (i nový klíč) se hned ověří:** brána se připojí, přečte baterii a pošle jen
synchronizaci času. Nikdy kvůli testu neodemyká. Špatný klíč se ukáže jako červený pruh
*„Wrong sign key“* na kartě zámku (zámek odpověděl `TX_SIGN_INVALID`); „reachable, key OK“
znamená, že je vše v pořádku. Tlačítko *Check* ověření zopakuje.

Karta zámku ukazuje stav (podle hlášení zámku `UNLOCK_CMP` / `LOCK_CMP`), baterii, signál,
poslední akci a výsledek a tlačítka **Open** (odemkne a zámek se sám znovu zamkne), **Unlock**,
**Lock** a **Refresh** (baterie). Open a Unlock chtějí potvrzení. Nastavení: doba skenu,
časový limit spojení, interval kontroly baterie.

Pro příkazy Yeelocku musí brána znát čas: nastaví ho NTP (s internetem), jinak ZIGMon prvním
podepsaným požadavkem, nebo tlačítko *Use this browser's time* na Přehledu.

**Vypínač zámku** (Yeelock 1.2.0, Tuya 1.3.0): každá karta zámku má vypínač (a *Edit* pole *On*). Vypnutý zámek
brána nechá být – žádný příkaz, kontrola, čtení baterie ani hledání – a ZIGMon ho nevidí (není popsán, nemá stav,
příkaz na něj dostane 404). Karta zůstane šedá s *Off*, *Edit* a *Delete*; nastavení a klíče zůstanou uložené i
přes restart. ZIGMon zařízení ponechá jako vypnuté – bez upozornění, v Detect pod „No longer on“ – a po zapnutí je
to totéž zařízení s historií, klávesami decku, pravidly a scénami. V konzoli: `yeelock item <id> on|off`,
`tuyalock item <id> on|off`.

### Zámky Tuya (`tuyalock`, firmware 1.4.0, importy 1.4.1)

Samostatný modul vedle Yeelocku, **vypnutý, dokud ho nezapnete** (Moduly). Ovládá bluetoothové zámky nábytku a
skříněk prodávané pro aplikaci **Smart Life / Tuya Smart**, až 10 na jedno ESP, **místně**: bez cloudu Tuya
a bez brány Tuya. Pro ZIGMon i Stream Deck je každý z nich zámek jako Yeelock (`tuyalock.<id>`, typ `lock`):
stejná karta zámku, stejná klávesa **Control**, stejné potvrzení u Otevřít a Odemknout.

Každý zámek potřebuje tři údaje:

- **uuid** – *Scan* na stránce Tuya locks ho přečte z reklamy zámku (zámek nejdřív probuďte dotykem) a vyplní;
- **local_key** a **device id** – drží je cloud Tuya. *Add lock* nabízí čtyři cesty (firmware 1.4.1):
  - **Tuya cloud** – import jako u Yeelocku. Jednou na [iot.tuya.com](https://iot.tuya.com): *Cloud →
    Development → Create Cloud Project* (datové centrum podle účtu Smart Life, např. Central Europe; služby API
    *IoT Core* a *Authorization*), pak *Devices → Link App Account → Add App Account* a jeho **QR kód** naskenujte
    skenerem v aplikaci Smart Life. **Access ID** a **Access Secret** projektu (*Overview*) zadejte
    v záložce *Tuya cloud*: brána se zeptá zdokumentovaného OpenAPI Tuya (ověřené HTTPS) na zařízení propojeného
    účtu, zámky ukáže nahoře a vy zaškrtnete, které přidat. Secret se použije jen na tyto dotazy a nikde se
    neukládá; stažené klíče zůstanou v paměti nejvýš 10 minut, uloží se jen ty přidané. Nejvýš 5 stažení za
    10 minut.
  - **Key file** – soubor vytvořený na počítači: `devices.json` z `python -m tinytuya wizard`, JSON z API
    Exploreru (*Device Management → Query device details*), nebo výpis z cloudu ze sady pro zámky Tuya. Stránka
    ho přečte v prohlížeči a bráně pošle jen jméno, id, local_key, uuid a kategorii každého zařízení. Soubor
    přetáhněte na plochu v záložce, klikněte na ni a vyberte ho, nebo vložte jeho text (firmware 1.4.2).
  - **Scan** vyplní uuid, **By hand** zbytek.
  - Cesta to není: odposlech zámku přes Bluetooth. local_key vzduchem nikdy neletí – aplikace a zámek posílají
    jen to, co se jím zašifruje – takže ho záznam nedá. (Nástroje sady pro zámky Tuya záznam dešifrují, když
    klíč už máte: pro diagnostiku, ne k jeho získání.)

  Zámek zůstává spárovaný ve Smart Life a funguje z aplikace i z brány. Bluetooth zvládne jedno spojení
  najednou: když brána se zámkem mluví (pár sekund), telefon počká, a naopak. Když zámek ze Smart Life smažete
  a přidáte znovu, dostane nový local_key: kontrola pak ukáže *Wrong key* – naimportujte ho znovu. Brána zámek
  nikdy neodpáruje, neresetuje ani neaktualizuje – tyto příkazy ve firmwaru vůbec nejsou.

Kdo má local_key a je v dosahu Bluetooth, zámek otevře: zacházejte s ním jako s fyzickým klíčem. Je uložený
v NVS brány, ukazují se z něj nejvýš poslední dva znaky, nikdy se nezapisuje do logu a do zálohy jde jen
v zapečetěné části.

**Otevírá se (Opens with).** Který datapoint zámek otevírá, záleží na výrobku:

- **Auto** (výchozí): první kontrola přečte, co zámek hlásí, a vybere jednu z následujících dvou;
- **ble_unlock_check** (DP 71 = true): zámky nábytku, které se samy zase zamknou – *Otevřít* a *Odemknout*
  dělají totéž, *Zamknout* není;
- **automatic_lock** (DP 33, stav v DP 47 `lock_motor_state`): zámky zamykané i odemykané příkazem;
  *Otevřít* odemkne, počká 5 s a zase zamkne;
- **Custom**: datapointy pro odemčení a zamčení, jejich typ a hodnoty a datapoint stavu, ručně.

**Každý nový zámek (nebo nový klíč) se hned zkontroluje:** brána se připojí, přihlásí se klíči, zeptá se na stav
a vypíše datapointy, které zámek nahlásil (`8=95 47=1 ...`) – na zkoušku nikdy neodemyká. Špatný local_key
se ukáže jako *Wrong key*; zpráva kontroly také říká, co vybralo Auto. Baterie je z DP 8
(`residual_electricity`; jde nastavit jiný).

> Protokol Tuya BLE není jako takový zveřejněný: modul vychází z
> [PlusPlus-ua/ha_tuya_ble](https://github.com/PlusPlus-ua/ha_tuya_ble) a jeho forků (MIT). Je ověřený proti
> bajtovým vektorům té implementace, ne proti zámku každého výrobku: když zámek příkaz odmítne, *Check* ukáže,
> jaké datapointy má, a **Custom** nastaví ten správný.

## 8. Spárování se ZIGMonem

1. Web > **ZIGMon** > **Pair with ZIGMon** (nebo v konzoli `pair`): **6místný kód**, platí
   10 minut, jen jednou.
2. V ZIGMonu: **Nastavení > Zařízení > ESP32 brány > Přidat** – adresa brány a kód.
3. ZIGMon ukáže otisk certifikátu – ověřte, že je stejný jako na stránce ZIGMon brány (nebo
   `fingerprint` v konzoli), a potvrďte.
4. ZIGMon najde moduly a jejich entity (zámky) a ovládá je. Open a Unlock jsou citlivé akce –
   ZIGMon se zeptá na potvrzení (na Stream Decku podržením).

Chybný kód se tím spotřebuje; po pěti chybných kódech je párování zablokované 15 minut.
**Unpair** (nebo `unpair`) klíč ZIGMonu zapomene.

### Když se změní adresa brány (PROTOCOL.md, oddíl 15)

ZIGMon bránu pozná podle certifikátu (připnutého při párování), jejího ID a párovacího klíče – nikdy jen podle adresy.
Když brána dostane jinou adresu (nový pronájem z DHCP, Ethernet místo Wi-Fi), ZIGMon ji ukáže jako Offline („nothing
listens…“, „No route to host“) s nápovědou na její kartě. Cesty zpátky jsou tři – bez nového párování:

- **Change address…** na kartě brány v ZIGMonu (Nastavení → Zařízení → ESP32 brány): nová IP nebo jméno
  (`zigmon-gw-xxxxxx.local`, pokud stroj se ZIGMonem umí mDNS jména) a port. ZIGMon se tam připojí a adresu přijme jen
  tehdy, když tam odpoví stejný certifikát a podepsaný hello se vrátí podepsaný klíčem a se stejným ID brány; jinak
  řekne proč („a different device answers there“, nebo „brána si vyrobila nový certifikát – spárujte ji znovu“). Tohle
  funguje vždycky.
- **ZIGMon ji najde sám** (výchozí zapnuto, přepínač je ve stejném dialogu): po 2 minutách offline se zeptá na
  `<hostname>.local` a projde mDNS službu `_zigmon-gw._tcp` s ID brány, nejvýš jednou za 5 minut, a adresu přijme až po
  stejné kontrole. mDNS dosáhne jen do jednoho segmentu sítě: mezi VLANami potřebuje mDNS reflektor (Avahi
  `enable-reflector`, „mDNS repeater“ routeru).
- **„Tell ZIGMon when my address changes“** na stránce ZIGMon brány (výchozí vypnuto): s vyplněnou adresou ZIGMonu
  (nabídne tu, odkud se ZIGMon naposledy ptal) pošle brána ZIGMonu při startu a při každé změně adresy oznámení
  podepsané párovacím klíčem; ZIGMon novou adresu stejně ověří, než ji přijme. **Brána se k ZIGMonu musí dostat**
  (HTTPS, 443, pokud adresa ZIGMonu neříká jinak) – v oddělené VLAN je to pravidlo firewallu navíc. Bez toho brána
  nikdy sama spojení k ZIGMonu neotvírá.

Když se změní adresa ZIGMonu, pro bránu se nic nemění (ptá se vždy ZIGMon); novou adresu ZIGMonu na stránce ZIGMon
brány nastavte jen tehdy, když máte oznámení zapnutá.

### Jak spolu mluví: všechna spojení

| Odkud → kam | Port | Kdy |
|---|---|---|
| ZIGMon → brána | TCP 443 | vždy (nutné): každý dotaz i long poll; spojení vždy začíná ZIGMon |
| prohlížeč → brána | TCP 443, 80 | webové rozhraní (80 jen přesměruje na 443; dá se vypnout) |
| brána → DNS | UDP/TCP 53 | jména |
| brána → NTP | UDP 123 | volitelné: bez NTP nastaví hodiny podepsaný čas od ZIGMonu |
| brána → raw.githubusercontent.com | TCP 443 | jen se zapnutými *Updates from GitHub* |
| brána → ZIGMon | TCP 443 (nebo port z adresy ZIGMonu) | jen se zapnutým *Tell ZIGMon when my address changes* |
| mDNS | UDP 5353 multicast | místní segment: `<hostname>.local`, `_zigmon-gw._tcp`; ZIGMon bránu hledá |

Brána ve vlastní VLAN tedy potřebuje jediné pravidlo: ZIGMon → brána TCP 443 (a prohlížeč pro webové rozhraní).

## 8a. Stavová LED a Identifikace

Většina desek ESP32-S3-N16R8 (ESP32-S3-DevKitC-1 a jejich klony) má adresovatelnou RGB LED
(WS2812). Ovládá ji modul **Status LED**. **Ve výchozím stavu nesvítí:** firmware ji úplně
prvním krokem po startu zhasne (některé desky ji po zapnutí rozsvítí) a zhasnutá zůstane, dokud
nezvolíte jinak.

| Režim | LED |
|---|---|
| `off` (výchozí) | nesvítí, jen při Identifikaci blikne |
| `status` | nenápadně ukazuje stav brány (legenda níže) |
| `manual` | jedna barva, nastavená ze ZIGMonu, webu nebo konzole |

**Jas** 1–255 (výchozí 32) ztlumí všechny barvy i signály. Režim, jas a barva se ukládají do
flash (NVS, jmenný prostor `m_led`) – ať je nastavíte z konzole, z webu (*Modules > Status LED*)
nebo ze ZIGMonu; změny ze ZIGMonu se zapisují nejvýš jednou za 2 s a vždy po té poslední, takže
posouvání jezdce jasu flash neopotřebuje.

Legenda režimu `status` (podle priority; vše ztlumené jasem):

| Signál | Význam |
|---|---|
| červená, trvale | chybí certifikát nebo neběží HTTPS server |
| bílé pulzování | je otevřený kód pro párování |
| oranžové blikání (4 s) | úloha selhala, např. zámek odmítl podpisový klíč |
| modré blikání | připojování k Wi-Fi |
| krátký fialový záblesk | běží úloha BLE (otevírá se zámek) |
| pomalé azurové „dýchání“ | Wi-Fi je, se ZIGMonem nespárováno |
| tlumená zelená, pomalé dýchání | spárováno, ale ZIGMon se 2 minuty neozval |
| tlumená zelená, trvale | spárováno, ZIGMon s bránou mluví |

**Který GPIO.** Datový pin LED je na ESP32-S3-DevKitC-1 a většině desek N16R8 **GPIO 48**, na
některých revizích a klonech **GPIO 38**. Výchozí je `RGB_BUILTIN` desky, pokud ho definice
desky uvádí, jinak 48. **Když LED nereaguje** (`led test` nic neukáže), nastavte druhý pin:

```
zgw> led pin 38
zgw> led test
```

nebo na webu na stránce *Status LED*: v kartě Status LED zadejte *GPIO* a dejte *Save pin*
(LED se na 3 s rozsvítí bíle); *Test (3 s)* ukáže znovu aktuální barvu. `-1` znamená bez LED. Piny, které deska potřebuje na něco jiného, brána odmítne:
strapping piny, piny flash a PSRAM (na N16R8 patří GPIO 35–37 oktální PSRAM) a piny USB/sériové
konzole.

**Na stránce Status LED webového rozhraní** má RGB LED jednu kartu: režim (Off / Status /
Manual), barvy jako kolečka (volba barvy přepne na Manual), jezdec jasu, její GPIO, *Identify*
a *Test*. Změny platí hned.

**V ZIGMonu** má karta brány (Přehled i *Nastavení > Zařízení > ESP32 brány*) blok **Status
LED**: režim (Off / Status / Manual), jezdec jasu, barvy v ručním režimu a **Identify**. Entity
modulu se navíc ukážou jako každé jiné zařízení: `led.status` (vypínač), `led.mode` a
`led.color` (výběr), `led.brightness` (číslo).

**Identifikace (Identify)** rozbliká LED jasně bíle/azurově na 10 sekund (lze 1–120), pak LED
ukazuje zase to, co předtím – abyste poznali, která deska je která. Ze ZIGMonu (tlačítko
Identify nebo `Hala.identify(10)` ve skriptu; ZIGMon to zapíše do událostí), z webu (*System >
Identify*, nebo *Identify* na stránce Status LED) nebo z konzole (`identify [s]`). Funguje
v každém režimu, i v `off`.

### Druhá LED (obyčejná LED na GPIO, 1.0.2)

Mnoho desek má ještě druhou, jednobarevnou LED, většinou červenou. **Nejčastěji ji ovládat
nejde:** na ESP32-S3-DevKitC-1 a většině klonů N16R8 je červená LED **kontrolka napájení**,
zapojená přímo na 3V3 a svítí vždy, když má deska napájení; žádný GPIO na ni nevede, takže ji
žádný firmware nezhasne. Červená LED, která bliká při přenosu dat po sériové lince, je kontrolka
UART TX/RX – ani ta se ovládat nedá. Některé klony ale mají uživatelskou LED na GPIO (často
**GPIO 2**, někdy 21).

Modul Status LED umí takovou LED řídit jako druhý výstup. **Ve výchozím stavu je vypnutá a bez
pinu.** Zda ji vaše deska má, zjistí **hledání pinu**:

```
zgw> led red find
Blinking 24 GPIOs one by one, 2 s each (about 48 s); watch the LED. `led red find` again stops.
Skipped: strapping, flash/PSRAM, USB and console pins, and the RGB LED's pin.
GPIO  1  (1 of 24) blinking...
GPIO  2  (2 of 24) blinking...
...
done. If one blinked, set it: led red pin <gpio> (add `low` if it lit when LOW).
If none lit it, the red LED is the power LED and cannot be switched.
```

nebo na webu tlačítko *Find the pin* v kartě *Second LED (GPIO)*, které průběžně ukazuje, který
GPIO se právě zkouší. Každý povolený GPIO bliká 2 s (střídavě HIGH a LOW, takže blikne při
jakémkoli zapojení) a pak se uvolní. Přeskočí piny, které deska potřebuje (strapping, flash/PSRAM,
USB a konzole), i pin RGB LED. Když červená LED blikla, poznamenejte si GPIO, který byl v tu
chvíli vidět, a nastavte ho:

```
zgw> led red pin 2          (přidejte `low`, když je LED zapojená z 3V3 na pin: svítí při LOW)
zgw> led red test           (3 s blikání)
zgw> led red status
```

Režimy: `off` (nesvítí nikdy), `on`, `status` (pomalé blikání: připojování k Wi-Fi; krátký
záblesk: úloha BLE; rychlé blikání: chyba, např. selhaná úloha nebo nefunkční HTTPS; mrknutí
každé 3 s: nespárováno; trvale: spárováno a ZIGMon s bránou mluví) a `identify` (nesvítí, bliká
jen při Identifikaci). Identifikace ji rozbliká v každém režimu kromě `off`. Webová karta umí
totéž: přepínač zapnuto/vypnuto, režim, GPIO s *Active low*, *Test (3 s)* a *Find the pin*.
ZIGMon ji vidí jako `led.red` (vypínač) a `led.red_mode` (výběr). Pin se ukládá do NVS
s ostatním nastavením LED.

## 8b. Síť, čas a testy sítě (1.0.2)

Vše je na stránce **Network** webového rozhraní a v konzoli (`net`); ukládá se do NVS.

**Adresa a DNS.** DHCP nebo pevná adresa (IP, maska, router). DNS *automaticky* (co přidělí DHCP;
u pevné adresy router) nebo *ručně* DNS 1 a volitelně DNS 2; ruční DNS funguje i s DHCP a
nahradí servery z DHCP. Kontroly (souvislá maska /8–/30, router ve stejné podsíti, ne adresa
sítě ani broadcast, unicast DNS) jsou stejné na webu i v konzoli.

**Bezpečné použití (safe apply).** Změna Wi-Fi sítě, adresy, DNS nebo vysílacího výkonu se
*zkusí*: brána se s ní znovu připojí a uloží ji, až když je opět připojená. Když se do
**60 sekund** nepřipojí, vrátí se sama k předchozímu nastavení (v NVS nebylo přepsáno, takže ho
vrátí i restart). Web ukazuje „Reverting in N s unless the gateway is reachable“ a u nové pevné
adresy i odkaz na ni. Během zkoušky čekají ostatní změny sítě. Když brána před změnou připojená
nebyla (první nastavení), změna se rovnou uloží.

**Jméno a rádio.** Hostname (`<jméno>.local`), vysílací výkon Wi-Fi (automaticky = maximum, nebo
19,5 až 2 dBm), úsporný režim Wi-Fi a přesměrování HTTP na portu 80 (vypnuto = na :80 neběží nic,
což uvolní i jeho paměť). Úsporný režim **vypnutý** platí jen do první úlohy BLE: Wi-Fi a BLE na
jednom rádiu potřebují modem sleep, takže ho brána se startem NimBLE zapne (do restartu).

**Čas.** Až tři NTP servery (jména nebo IPv4 adresy; výchozí `pool.ntp.org`,
`time.cloudflare.com`, `time.google.com`), interval synchronizace (5–1440 minut, výchozí 60) a
**Sync now**. Časové pásmo je řetězec POSIX TZ ze seznamu běžných pásem nebo vlastní
(Europe/Prague, výchozí, je `CET-1CEST,M3.5.0,M10.5.0/3`: posun se píše *západně* od UTC, pak
pravidla letního času). Formát data (DMY `28.11.2026`, MDY `11/28/2026`, YMD `2026-11-28`) a
12/24hodinový čas platí pro web, konzoli i řádky logu (ty po nastavení hodin ukazují místní čas,
předtím dobu od startu). Uvnitř zůstávají všechny časy v UTC (Unix sekundy): podpisy, Yeelock
ani ZIGMon pásmo neovlivní.

**Testy sítě.** Běží na bráně, po jednom, každý s časovým limitem, a ukážou výsledek:

| Test | Konzole | Ukáže |
|---|---|---|
| DNS | `net test dns <host>` | adresy, použité DNS servery, čas (8 s) |
| TCP | `net test tcp <host> <port>` | spojeno / odmítnuto / bez odpovědi (5 s) |
| HTTPS | `net test https <url>` | ověřený GET (balík certifikátů ESP-IDF): stav HTTP, nebo název chyby esp_tls, kód mbedTLS a příznaky ověření certifikátu slovy a volnou RAM (12 s) |
| NTP | `net test ntp` (= `net ntp sync`) | synchronizováno nebo ne, korekce (10 s) |
| Ping | `net ping [ip]` | ICMP echo 4× na router (nebo adresu): odpovědi, min/prům/max |

Samotné `net` ukáže, co brána právě má (IP, maska, router, DNS, RSSI, kanál, BSSID), a všechna
nastavení. Výchozí testovaný host: `api.yeeloc.com`, cloud Yeelock.

**Paměť.** Největší spotřebou paměti jsou relace TLS (~40 KB každá). S PSRAM (N16R8 má 8 MB;
Arduino IDE: *PSRAM: OPI PSRAM*) firmware při startu přesune alokace mbedTLS do PSRAM; web je
jediný soubor, takže prohlížeči stačí jedna relace TLS; import z cloudu a testy běží na pracovní
úloze se zásobníkem v PSRAM, kde to jádro dovolí. Blok *Memory* na stránce **System** a příkaz
`mem` ukážou volnou interní RAM / největší blok / minimum od startu, volnou PSRAM, kam alokuje
mbedTLS a kolik zásobníku jednotlivých úloh zůstalo nevyužito. Log má řádek `mem ...` u každého
kroku startu, kolem startu NimBLE a před každým odchozím TLS spojením, a varování při nedostatku
interní RAM.

## 8c. Aktualizace firmwaru a vzdálené nastavení (1.0.3)

Od verze 1.0.3 se brána aktualizuje po síti: ze ZIGMonu (jeho úložiště firmwarů, více bran
najednou, i návrat na starší verzi) nebo ze svého webového rozhraní (*Firmware*). **Firmware
1.0.2 a starší tohle neumí:** 1.0.3 je potřeba jednou nahrát kabelem (USB, v Arduino IDE
*Nahrát*), každou další verzi už lze poslat po síti.

**Příprava souboru s aktualizací.** V Arduino IDE se stejným nastavením desky jako při nahrávání
(kap. 2) zvolte *Projekt › Exportovat kompilovaný binární soubor* (*Sketch › Export Compiled
Binary*). IDE uloží soubory do `esp32/ZigmonGateway/build/<deska>/`; pro S3 je to
`build/esp32.esp32.esp32s3/ZigmonGateway.ino.bin`. **Použijte jen tento soubor.** Ve stejné
složce jsou i `ZigmonGateway.ino.merged.bin`, `.bootloader.bin` a `.partitions.bin` – ty jsou
pro nahrání kabelem a brána je odmítne. Každý firmware nese značku
(`ZGWFW1|<verze>|<čip>|<protokol>|<čas sestavení>|`), takže brána i ZIGMon znají jeho verzi a čip
dřív, než ho nainstalují; firmware pro jiný čip nebo bez značky se odmítne.

**Tabulka oddílů zůstává.** Aktualizace mění jen aplikaci, tabulka oddílů zůstává taková, jaká
byla nahrána přes USB. Musí mít dva aplikační oddíly (OTA). Na ESP32-S3 je má `partitions.csv`
projektu (`app0`/`app1`, každý 6 MB); brána nahraná dřív, než ho projekt měl, má staré
**16M Flash (3MB APP/9.9MB FATFS)** (každý 3 MB). **Obrazy teď můžou mít přes 3 MB**
(`tools/build-firmware.sh` je drží do 6 MB a nad 3 MB varuje) a taková brána obraz větší, než je
její volný oddíl, odmítne sama dřív, než cokoli zapíše (*Firmware* řekne, že se obraz do oddílu
aplikace nevejde): **jednou ji přes USB převeďte na rozložení 2 × 6 MB** (níže), než na ni
nainstalujete vydání nad 3 MB. Pro klasické ESP32 a C3 (bez `partitions.csv`,
kap. 2) zvolte **Minimal SPIFFS (1.9MB APP with OTA)**; „Huge APP (3MB No OTA)“ má jen jeden
oddíl, takže se brána sama aktualizovat nemůže (stránka *Firmware* to řekne) – jednou nahrajte
kabelem se schématem s OTA a pak už ho neměňte.

**Přechod brány na rozložení 2 × 6 MB** (jednou, přes USB; nutný pro každý obraz nad 3 MB –
staré rozložení dál běží s tím, co má, ale takové obrazy nevezme). Nahrání z Arduino IDE přes USB zapíše novou tabulku samo (s *Erase All Flash Before Sketch
Upload* **Disabled**, což je výchozí: nastavení zůstane). Bez IDE, přes esptool (v4.8 nebo
novější):

1. Počkejte, až je běžící firmware potvrzený (*Firmware* neukazuje žádnou aktualizaci na zkoušku).
2. Nejdřív zálohujte celou flash:
   `esptool.py --chip esp32s3 --port /dev/ttyUSB0 read_flash 0 0x1000000 zaloha-brany.bin`
   (vrácení všeho: `write_flash 0 zaloha-brany.bin`).
3. *Projekt › Exportovat kompilovaný binární soubor* s nastavením desky z kap. 2; ve složce
   `build/esp32.esp32.esp32s3/` pak jsou `ZigmonGateway.ino.partitions.bin`, `boot_app0.bin`
   a `ZigmonGateway.ino.bin`.
4. Zapište tabulku, boot_app0 (nasměruje start na `app0`) a aplikaci – nic jiného:

```
esptool.py --chip esp32s3 --port /dev/ttyUSB0 --baud 921600 write_flash 0x8000 ZigmonGateway.ino.partitions.bin 0xe000 boot_app0.bin 0x10000 ZigmonGateway.ino.bin
```

NVS (0x9000: Wi-Fi, heslo, spárování, nastavení modulů) se nemění, brána tedy naběhne tak, jak
byla. **Nikdy kvůli tomu nedělejte `erase_flash`**: smazalo by nastavení i spárování. Potom karta
*Storage* na stránce Systém ukáže `app0`/`app1` po 6 MB; druhý oddíl je až do příští aktualizace
prázdný (do té doby není kam se vrátit). U SLZB-06Mg26U je port `/dev/ttyACM0` a soubory jsou ze
sestavení pro ni (kap. 16).

**Instalace:**
- **Ze ZIGMonu:** přidejte `.bin` do úložiště firmwarů v ZIGMonu a nainstalujte ho na jednu
  nebo více bran (ZIGMon nabízí i návrat na starší verzi). ZIGMon bráně posílá seznam verzí,
  které má; stránka *Firmware* na bráně je ukáže a tlačítko *Install* tam požádá ZIGMon, aby
  verzi poslal (pokud ZIGMon žádosti od bran povoluje). U starší verze se stránka nejdřív zeptá
  (downgrade) a toto potvrzení pak platí i pro ZIGMon.
- **Přímo na bráně:** *Firmware › Install from a file*: přetáhněte `.bin` (nebo klikněte a
  vyberte ho). Stránka ukáže verzi, čip, čas sestavení a SHA-256 a soubor zkontroluje dřív, než
  se cokoli pošle; starší verze chce potvrzení (downgrade). Pak se pošle po 16 KB s ukazatelem
  průběhu, brána se restartuje do nového firmwaru a stránka se sama načte znovu (přihlaste se
  znovu).
- Brána zapisuje do druhého aplikačního oddílu, ověří SHA-256 proti ohlášenému, hlavičku,
  značku a vlastní kontrolu obrazu ESP-IDF. Teprve pak přepne oddíl a restartuje se. Když
  kterákoli kontrola selže, nezmění se nic. Během úlohy BLE aktualizace nezačne; ZIGMon posílá
  nejvýš 1 MB za minutu.

**Aktualizace přímo z GitHubu (1.1.0, ve výchozím stavu vypnuté).** Každé vydání ZIGMonu nese
přeložený firmware (`esp32/dist/`, kap. 14a) a brána si ho odtud umí vzít sama: *Firmware >
Updates from GitHub* (nebo `fw github on` v konzoli, nebo sekce *Updates* v dialogu *Configure*
v ZIGMonu). *Check GitHub* stáhne `firmware.json` a jeho podpis, ověří podpis **vydávacím klíčem
ZIGMonu zabudovaným ve firmwaru** (Ed25519) a ukáže nejnovější verzi a zda je novější než
běžící. *Install* udělá totéž znovu, pak stáhne obraz pro svůj čip rovnou do druhého
aplikačního oddílu a během stahování kontroluje velikost a SHA-256 uvedené v podepsaném
`firmware.json`, pak hlavičku a značku jako u každé aktualizace; starší verze chce potvrzení
(downgrade). Pak následuje obvyklý zkušební běh a návrat. Při jakékoli chybě se rozpracovaný
obraz zahodí a běžící firmware zůstane nedotčený. Zdroj je ve výchozím stavu repozitář ZIGMonu
(`https://raw.githubusercontent.com/falco81/ZIGMon/main/esp32/dist/`); jiná složka `https://` se
stejnými soubory jde nastavit (*Source* na stránce, `fw github url <...>`), ale i tak musí nést
podpis vydávacím klíčem. Brána potřebuje nastavené hodiny (NTP), aby ověřila certifikát GitHubu,
nesleduje přesměrování a otevírá jen jedno TLS spojení naráz. Sama od sebe se nedívá: jen když
stisknete *Check GitHub* nebo *Install*.

**Když stažení z GitHubu selže** (1.3.0): každé stažení (`firmware.json`, `firmware.json.sig`, obraz) má vlastního
klienta, který se uklidí dřív, než se otevře další; spojení, které se přeruší, vyprší nebo se zavře bez odpovědi, se po
1,5 s zkusí ještě jednou. Chyba místo „HTTP -1“ řekne příčinu – např. `no answer from raw.githubusercontent.com: it closed
the connection`, `: nothing within 20 s`, `: TLS read failed (mbedTLS -0x0050: connection reset; errno 104)` – a kolik bylo
v tu chvíli volné vnitřní RAM. Týká se to *Check GitHub* na stránce Firmware i na stránce EFR32 radio.

**Vestavěný firmware v ZIGMonu (5.60).** V ZIGMonu v *Nastavení > Zařízení > Firmware* je
**Get latest from GitHub**: ZIGMon stáhne totéž podepsané `firmware.json` z repozitáře, odkud
bere své vlastní aktualizace, ověří podpis svými vydávacími klíči, stáhne každý obraz a uloží ho
do repozitáře firmwaru jako *vestavěnou* položku (štítek *from GitHub, signed*). Další stažení ji
nahradí; ručně nahrané soubory se nikdy nemění. Pak na ni funguje obvyklé *Update...*,
automatické aktualizace i žádosti o instalaci z brány. *Look on GitHub every day* (ve výchozím
stavu vypnuté) stahuje jednou denně samo. **Download source for Arduino IDE** dá soubor
`ZigmonGateway.zip` – složku `ZigmonGateway/` přesně s těmito zdrojáky, ověřenou proti
podepsanému `firmware.json` – k otevření v Arduino IDE (deska a knihovny: kap. 2).

**Zkušební běh a návrat.** Nový firmware startuje *na zkoušku* (On trial). Potvrdí se sám, když
Wi-Fi a HTTPS server běží 10 s, hned když se ozve ZIGMon, nebo tlačítkem *Keep this version*
(v konzoli `fw mark-valid`). Když se nic z toho nestane do **120 s**, nebo se před tím
restartuje (pád), brána se sama vrátí k předchozímu firmwaru. Umí-li to bootloader (app rollback
ESP-IDF), udělá to on; jinak totéž zajistí příznak v NVS (stránka *Firmware* ukáže, co platí).
Předchozí firmware zůstává ve druhém oddílu: *Roll back to x.y.z* (nebo `fw rollback`) ho kdykoli
spustí znovu – i on projde zkušebním během. Nastavení zůstávají při aktualizaci, návratu i
downgradu (starší firmware nastavení, které nezná, ignoruje).

**Vzdálené nastavení ze ZIGMonu** (`PROTOCOL.md` 10.3): ZIGMon přečte všechna nastavení, která
má webové rozhraní – Wi-Fi, síť, čas, systém (jméno, hostname, úroveň logu) a nastavení každého
modulu – a nastaví je přes stejné kontroly jako web a konzole. Změny sítě a Wi-Fi jdou přes
bezpečné použití (po 60 s zpět, pokud se brána znovu nepřipojí). Tajné údaje (heslo Wi-Fi, heslo
správce) jdou jen zapsat: ZIGMon vidí jen „nastaveno“ a poslední dva znaky. ZIGMon také umí
bránu restartovat, synchronizovat čas, vrátit do továrního nastavení (musí uvést ID brány),
nastavit nové heslo správce nebo nechat vygenerovat (všechny relace webu se odhlásí), číst log a
spustit test sítě.

## 8d. Zapnutí a vypnutí modulů; BLE senzory a BLE přítomnost (1.1.0)

**Každý modul má vypínač** (*Module on*): na stránce modulu, na kartách modulů v Přehledu, ze
ZIGMonu (první pole sekce modulu v dialogu *Konfigurace*) a v konzoli (`<modul> on|off`; u LED,
kde `led off` znamená režim, `led enable|disable`). Vypnutý modul vůbec neběží – žádná úloha,
žádný čas rádia, žádná paměť kromě nastavení – a ZIGMon nevidí žádné jeho entity; nastavení a
seznam (senzory, štítky, zámky) zůstávají a jdou upravovat. Nové moduly jsou **vypnuté**, dokud
je nezapnete; Yeelock a Status LED zůstávají zapnuté jako dřív. Většina vypínačů platí hned;
vypnutí Yeelocku bránu restartuje (může zrovna pracovat se zámkem) – stránka to řekne a sama se
vrátí.

### BLE senzory (`blesense`)

Teploměry a senzory květin se čtou **pasivně** z toho, co samy vysílají: brána se k nim nepřipojuje
ani nepáruje, jejich baterie to nepozná. Jedno BLE skenování krmí tento modul i BLE přítomnost;
příkaz pro zámek má vždy přednost (skenování se kvůli němu okamžitě zastaví).

| Senzor | Funguje | Poznámka |
|---|---|---|
| Xiaomi LYWSD03MMC s firmwarem **ATC1441** nebo **PVVX** | ano | nejlepší volba: levný, vysílá zhruba každých 10 s; teplota, vlhkost, baterie, napětí |
| Xiaomi LYWSD03MMC s původním firmwarem | ne | vysílá šifrovaně (MiBeacon v5); *Find sensors* ho ukáže jako „encrypted“ |
| Xiaomi MiJia LYWSDCGQ (kulatý, AAA), CGG1 a další s nešifrovaným MiBeaconem | ano | teplota, vlhkost, baterie (každá v jiném paketu) |
| Xiaomi Mi Flora (HHCCJCY01) | ano, z vysílání | teplota, vlhkost půdy, hnojivost (vodivost), světlo; baterii ne (ta vyžaduje připojení) |
| SwitchBot Meter, Meter Plus, Outdoor Meter | ano | teplota, vlhkost, baterie |
| Govee H5072, H5074, H5075, H5101, H5102, H5174, H5177, H5179 | ano | teplota, vlhkost, baterie; u H5101/H5102/H5177, který nevysílá své jméno, zvolte formát *Govee* ručně |
| Cokoli s **BTHome v2** bez šifrování (Shelly BLU, BTHome z PVVX, ESPHome) | ano | co hlásí z teploty, vlhkosti, baterie, napětí, vlhkosti půdy, vodivosti, světla |

**Přidání senzorů:** zapněte modul a dejte *Find sensors*: 30 s poslouchá a vypíše každé
zařízení, které umí přečíst, se signálem a hodnotami; *Add* ho přidá (přejmenovat jde později),
nebo *Add by hand* s MAC adresou. Každý senzor je entita `blesense.<id>` (typ `sensor`): hodnota je
teplota, atributy to, co hlásí, plus `rssi`; po 15 minutách bez paketu je nedostupný. *Scan for* /
*Scan every* určují, jak velkou část času rádio poslouchá (výchozí 30 s každých 60 s; dvakrát
stejné číslo = pořád).

**Firmware ATC / PVVX na LYWSD03MMC.** Původní firmware vysílání šifruje; komunitní firmwary od
atc1441 a pvvx vysílají čitelně (a na baterii často vydrží déle). Nahrání je **vaše volba a vaše
odpovědnost**: nahradí firmware Xiaomi (původní jde nahrát zpět, ale spárování s aplikací Mi Home
se ztratí). Dělá se bezdrátově z prohlížeče s Bluetooth (Chrome nebo Edge na počítači či
Androidu): otevřete webovou stránku **Telink Flasher** od pvvx (`TelinkMiFlasher.html` v projektu
pvvx/ATC_MiThermometer na GitHubu), *Connect* k teploměru, *Do Activation*, pak nahrajte nabízený
firmware PVVX (nebo ATC). Zvolte formát vysílání „custom“, „ATC1441“ nebo BTHome – brána čte všechny
tři. Nic z toho brána nedělá sama.

**Umístění.** BLE dosáhne uvnitř asi 10 m, méně přes zdi, kov a vodu (lednice, akvárium, člověk).
Senzory mějte do jedné dvou místností od brány, ne v plechových krabicích; senzor se signálem -90
dBm a slabším pakety ztrácí. Bránu dejte výš, volně, ne za televizi nebo router. Signál každého
senzoru je na jeho kartě (a v `blesense list`).

### BLE přítomnost (`blepresence`)

Kdo je doma – podle věcí, které vysílají přes BLE. Každý **štítek** je entita `blepresence.<id>`
(typ `binary_sensor`, true = je tady) s atributy `rssi` (vyhlazené) a `last_seen`.

- **Štítky, majáky, náramky:** cokoli s **pevnou** adresou – hledač klíčů, fitness náramek,
  iBeacon. *Find nearby* vypíše, co je okolo, nejsilnější první; podržte štítek u brány, ať
  poznáte, který to je, a dejte *Add*. (1.1.1) Po dobu svých 20 s skenuje aktivně (každé zařízení
  požádá o scan response, kde bývá většina jmen; samotné sledování přítomnosti zůstává pasivní)
  a u každého zařízení řekne, co je zač: jméno, výrobce (podle ID firmy od Bluetooth SIG nebo UUID
  služby), co poznalo (iBeacon, Eddystone, AirPods / Beats, AirTag / Find My, zařízení Apple podle
  nearby info nebo Handoff, počítač s Windows nebo příslušenství Swift Pair, Google Fast Pair,
  Samsung SmartTag, Tile, Chipolo, telefon s aplikací Exposure Notification a každý formát
  senzorů, který čte *Find sensors*, i s hodnotami), Appearance a služby, vysílací výkon a typ
  adresy, s ikonou podle druhu. Zařízení s **rotující** (resolvable private) adresou – telefony,
  hodinky, sluchátka – jsou ztlumená: jako štítek by za 15 minut zmizelo, proto *Add* nejdřív
  varuje; *Hide unnamed and rotating* je skryje. *Add* předvyplní zobrazené jméno. Totéž ukazuje
  i *Find sensors* u senzorů, které čte.
- **Už v ZIGMonu** (PROTOCOL.md 11.11): ZIGMon gateway řekne, co už má jinou cestou, a *Find sensors* /
  *Find nearby* (i karty senzorů a štítků) to napíšou: senzor nebo tlačítko Shelly BLU ZB, které ZIGMon
  má jako **Zigbee** zařízení (jeho Zigbee adresa je Bluetooth MAC s FF:FE uprostřed) – „Already in
  ZIGMon as Teplota-Obývák (Zigbee) – its Bluetooth is still on“: Bluetooth vypněte v zařízení
  (aplikace Shelly / nastavení zařízení), ušetří to baterii; **Shelly na Wi-Fi** (Bluetooth má Wi-Fi
  MAC + 2; + 1 / + 3 je jen „probably“); senzor nebo štítek přidaný na **jiné gateway**; samotná
  **gateway** ZIGMonu (bez Add). Z *Add* je *Add anyway* a nejdřív se zeptá. V ZIGMonu je v Nastavení →
  Zařízení → ESP32 gateways → *Heard over Bluetooth* seznam takových zařízení, na záložce Zařízení „also
  heard over Bluetooth by …“ a volitelné upozornění (výchozí vypnuté) na Zigbee zařízení se zapnutým
  Bluetooth.
- **Telefony** (PROTOCOL.md 11.13): vlastní Bluetooth adresa telefonu je náhodná a mění se každých pár
  minut, proto se telefon pozná podle svého **identifikačního klíče** (IRK), který předá jednou, při
  spárování. *Add a phone* (vedle *Find nearby*) provede třemi kroky:
  1. zapněte modul **Bluetooth remote** (kap. 19) – telefon se s bránou páruje přes něj;
  2. *Open pairing (2 min)*, pak v telefonu **Nastavení → Bluetooth**, klepněte na **ZIGMon Remote** a
     potvrďte (telefon ho může ukázat jako klávesnici);
  3. telefon se v průvodci objeví: *Use for presence* z něj udělá štítek (tady / pryč, práh a *Away after*
     jako u každého štítku). Nechte zapnuté *Then forget it as a remote*: brána párování zapomene, takže se
     telefon nikdy nepřipojí jako klávesnice; štítek si klíč nechá. V telefonu pak můžete „ZIGMon Remote“
     také odebrat. Bluetooth remote můžete zase vypnout, pokud ho jinak nepoužíváte.
  Klíč už máte (Private BLE Device v Home Assistantu, ESPresense, export z klíčenky iPhonu)? *Enter a key
  by hand*: 32 hex číslic, nebo base64 z klíčenky. Klíč je jen pro zápis (ukáže se ••xx, nikdy se neloguje).
  Platí, dokud telefon neresetuje Bluetooth (tovární nastavení; některé Androidy při „Obnovit nastavení
  sítě“) – pak spárujte znovu. Aplikace iBeacon v telefonu funguje dál jako dřív. Cena: každá nová adresa
  se jednou porovná s klíči telefonů (jeden blok AES na telefon) a výsledek se pamatuje; další pakety
  telefonu stojí jen vyhledání v tabulce.
- **Soukromí:** sleduje a ukládá se jen to, co jste přidali. Co *Find nearby* / *Find sensors* zaslechne,
  drží brána v paměti pro dialog a 10 minut po skenu zapomene; nikdy se neloguje ani neposílá ZIGMonu.
- **Here from** (výchozí -85 dBm): vyhlazený signál, od kterého štítek platí jako přítomný; pak
  platí až o 4 dB slabší (na hraně neposkakuje). -70 dBm je zhruba stejná místnost, -85 jedna dvě
  místnosti. **Away after** (výchozí 120 s): tak dlouho nic v dosahu = pryč; štítky, které vysílají
  zřídka, potřebují víc.
- Skenování ve výchozím stavu poslouchá pořád (příchod se ukáže během sekund); *Scan for* / *Scan
  every* jako u senzorů.

Konzole: `blesense list|learn|found|add <MAC> <jméno>|del <id>|scan <okno> <perioda>` a
`blepresence list|learn|found|add <jméno> ibeacon <UUID> [major] [minor]|add <jméno> mac <MAC>|set <id> <práh> <pryč>|del <id>`;
telefony: `blepresence phones|phone <host> [jméno]|addphone <jméno> <IRK>`.
Senzory i štítky upravuje jako seznamy i dialog *Konfigurace* ve ZIGMonu (PROTOCOL.md 11.5).

## 8e. Infračervené ovládání a 433 MHz (1.1.0)

Dva moduly, **oba ve výchozím stavu vypnuté**: vypnutý modul nesahá na žádný pin, neběží mu
žádná úloha ani rádio, nezabírá paměť a nemá entity (ZIGMon ho v `describe` vidí jako
`"enabled": false`). Zapnete ho přepínačem na jeho stránce, v konzoli `ir on` / `rf433 on`, nebo
ze ZIGMonu (vzdálené nastavení, pole `enabled`). Vše níže jde nastavit těmito třemi cestami;
vzdálené nastavení ZIGMonu navíc nese klimatizace (přidat, upravit, odebrat) a naučená tlačítka
a kódy 433 MHz (přejmenovat, přeskupit, odebrat) jako seznamy objektů (PROTOCOL.md 11.5/11.6).

**Piny.** Brána vede registr pinů (PROTOCOL.md 11.4): každý modul si zapíše GPIO, které používá,
a modul odmítne pin, který drží jiný („GPIO 4 is used by ir (IR send)“) – navíc k obvyklým
pravidlům (na S3 ne flash/PSRAM 26–37, ne USB 19/20, ne konzoli 43/44, ne strapping piny 0/3/45/46).
Hledání pinu u Status LED přeskakuje obsazené piny. Volné piny S3: 1, 2, 4–18, 21, 38–42, 47.

### Infračervené ovládání (`ir`)

Zapojení (webová stránka ho kreslí také):

```
Vysílání: IR LED (940 nm) přes NPN tranzistor (2N2222, BC337, S8050)
  5V ─[47 Ω]─ LED+ ▷| LED- ──── kolektor
  GPIO 4 ─[1 kΩ]─┬───────────── báze
                 └─[10 kΩ]─ GND
  GND ─────────────────────────── emitor

Příjem: TSOP38238 / VS1838B (38 kHz)
  OUT ── GPIO 5
  GND ── GND
  VS  ── 3V3   (pořadí vývodů se liší podle typu: ověřte u svého)
```

Samotný GPIO dá IR LED asi 10 mA a dosah kolem metru; s tranzistorem dostane LED pulzy kolem
70 mA (střída je malá) a dosah několik metrů. Odpor 10 kΩ drží LED zhasnutou, dokud je GPIO při
startu „ve vzduchu“. Více LED do série (z 5 V, s menším odporem) pokryje místnost. Přijímač musí
jet na 3,3 V (jeho výstup jde přímo na GPIO).

**Nastavení:** zapnuto, GPIO vysílání, GPIO příjmu, nosná (kHz, pro naučené „raw“ kódy – přijímač
ji změřit neumí; 38 pro většinu ovladačů, 36 pro RC5/RC6, 40 pro Sony), hlásit přijaté kódy.

**Klimatizace** (*Add AC unit*): název, **značka/protokol** (seznam je přímo z nainstalované
knihovny IRremoteESP8266, třída `IRac`; při psaní se filtruje), model (`-1` = výchozí pro protokol;
některé protokoly – Panasonic, Fujitsu, Gree, LG, Whirlpool, Mitsubishi Heavy… – mají varianty
modelů číslované podle výčtů modelů v knihovně) a rozsah teplot. Značky, které knihovna (2.8.x)
umí: Airton, Airwell, Amcor, Argo, Bosch, Carrier, Coolix (mnoho jednotek vyráběných Mideou: Beko,
Toshiba, Kaisai…), Corona, Daikin (všechny varianty), Delonghi, Ecoclim, Electra (AUX), Fujitsu,
Goodweather, Gree, Haier, Hitachi, Kelon, Kelvinator, LG, Midea, Mirage, Mitsubishi (AC, 112, 136,
Heavy 88/152), Neoclima, Panasonic, Rhoss, Samsung, Sanyo, Sharp, TCL, Technibel, Teco, Teknopoint,
Toshiba, Transcold, Trotec, Truma, Vestel, Voltas, Whirlpool, York. Nevíte který? Naučte se jedno
tlačítko jejího ovladače (níže) – zachycený kód protokol pojmenuje.

Každá jednotka je **entita `climate`** (PROTOCOL.md 11.2): režim (off, cool, heat, dry, fan,
auto), cílová teplota °C, ventilátor (auto, low, medium, high), swing (off, on), zapnout/vypnout.
IR je jednosměrné, takže brána si pamatuje, co naposledy poslala, jako stav jednotky, uložený v
NVS (restart ho zachová). Změny při vypnuté jednotce si brána uloží a pošle s dalším „zapnout“.
Pokud někdo použil originální ovladač, **Send again** (`resend`) pošle celý stav znovu a srovná ho.
Stránka má pro každou jednotku ovládací kartu: napájení, režim, teplota −/+, ventilátor, swing.

**Učení** (*Start learning*, 5 minut; nebo `ir learn` v konzoli): namiřte ovladač na přijímač a
stiskněte tlačítko. U každého zachyceného kódu se ukáže protokol a počet bitů s hodnotou (NEC,
SONY, SAMSUNG, RC5…), celý stav ovladače klimatizace (GREE, DAIKIN…), nebo – u protokolu, který
knihovna nezná – surové časy pulzů a mezer. *Test* ho pošle zpět, *Save as button* ho uloží jako
**entitu `button`** (`press`) s názvem a **ovladačem** (skupinou, ve které se zobrazí, např.
„Televize obývák“). Surové kódy se ukládají zhuštěně (kód televize zabere ~60 bajtů) a s limitem
(400 pulzů a mezer, 256 bajtů); naučené kódy smí v NVS zabrat celkem 6 KB (nejvýše 40 tlačítek).

**Přijaté kódy:** se zapnutým *Report received codes* je každý přijatý kód událostí
`ir_received` pro pravidla ZIGMonu, s názvem naučeného tlačítka, pokud se shoduje (PROTOCOL.md 11.5).

### 433 MHz (`rf433`)

Dva druhy rádia:

```
CC1101 (jen 3,3 V)     ESP32-S3          Obyčejná OOK dvojice
  VCC ──────────────── 3V3                 FS1000A DATA ── GPIO 6, VCC 5V, GND
  GND ──────────────── GND                 RXB6 DATA ─[10 kΩ]─┬─ GPIO 7
  SCK ──────────────── GPIO 12                                └[20 kΩ]─ GND
  MISO (SO) ────────── GPIO 13             RXB6 VCC 5V, GND
  MOSI (SI) ────────── GPIO 11
  CSN ──────────────── GPIO 10             Antény: drát 17,3 cm
  GDO0 ─────────────── GPIO 6  data
  GDO2 ─────────────── GPIO 7  volitelně
```

- **CC1101** na SPI: vysílá i přijímá na libovolné frekvenci, kterou naladí (300–348, 387–464,
  779–928 MHz; výchozí 433,92, 868,30 funguje pro 868MHz zařízení s těmito jednoduchými kódy).
  Výchozí piny FSPI na S3 (10–13) jsou bezpečné. GDO0 nese data oběma směry, GDO2 (volitelně)
  je samostatná linka příjmu. **Jeho vývody nesnesou 5 V.**
- **Obyčejná OOK dvojice**: vysílač typu FS1000A a superheterodynní přijímač (RXB6, SRX882;
  levné superregenerační slyší málo). DATA 5V přijímače veďte přes dělič. Kterýkoli z nich lze
  vynechat (jen vysílání, jen příjem).

**Nastavení:** zapnuto, typ rádia, jeho piny, frekvence (kHz), počet opakování při vysílání
(většina zásuvek chce 5–10), hlásit přijaté kódy (výchozí zapnuto).

**Učení** (5 minut, nebo `rf433 learn`): mačkejte tlačítka ovladače, zazvoňte, projděte kolem
PIR čidla. U každého kódu se ukáže protokol, počet bitů, hodnota a délka pulzu (protokoly 1–12
knihovny rc-switch: PT2262, EV1527, HT6P20B apod.; plovoucí kódy – klíčky aut, většina ovladačů
vrat – zopakovat nejdou a nedekódují se). Kód uložíte jako:

- **tlačítko** (`press` ho vyšle): zvonek, brána s pevným kódem;
- **spínač** (dálkově ovládaná zásuvka): zvolíte kód ZAP a kód VYP (stránka nabídne dva kódy,
  které vypadají jako pár). Stav je **předpokládaný**: poslední vyslaný kód, nebo zaslechnutý z
  originálního ovladače zásuvky;
- **čidlo** – `binary_sensor`: **true po N sekund** od přijetí kódu (výchozí 5 s; PIR, dveřní
  kontakt, tlačítko zvonku).

Každý nový přijatý kód je zároveň událost `rf_received` (PROTOCOL.md 11.5). Kódy lze i zapsat
v konzoli: `rf433 add lamp | Lampa | switch | 1:24:5393:350 | 1:24:5396:350`.

## 8f. Dálkové ovladače světel (1.2.0)

Modul **`lightremote`** („Light remotes“) ovládá lampy, které mají malý bezdrátový ovladač 2,4 GHz -
běžná čínská stropní světla, žárovky a pásky Mi-Light / MiBoxer, lampy aplikací „LampSmart Pro“,
„FanLamp Pro“ a „ZhiJia“ - tak, aby **původní ovladač dál fungoval**:

- **Klonování** ovladače: brána použije ID ovladače, lampa poslechne oba a každé tlačítko původního
  ovladače, které brána zaslechne, **aktualizuje stav** v ZIGMonu (a je i událostí `lr_received`).
- Nebo **spárování vlastního ID**: brána se stane dalším ovladačem lampy (lampu vypněte a zapněte
  a do 3 s stiskněte *Spárovat*).
- Nebo u ovladače neznámého protokolu **naučení tlačítek** a jejich přehrání.

Modul je **ve výchozím stavu vypnutý**. Každá zóna ovladače je v ZIGMonu entita `light`:
zapnutí/vypnutí, jas, teplota barvy, barva, noční/bílé světlo - podle toho, co rodina ovladače umí.

### Co která lampa potřebuje

| Lampy | Potřebuje | Jak |
|---|---|---|
| lampy typu LampSmart Pro / FanLamp Pro / ZhiJia a jejich ovladače (BLE reklamy) | **jen ESP32** (vlastní BLE rádio) | *Přidat světlo → BLE lampa*, spárovat přímo; nebo Detekovat a naklonovat BLE ovladač |
| ovladače Mi-Light / MiBoxer (FUT092, FUT096, FUT089, FUT091, FUT007, RGBW, RGB) | **nRF24L01+** | Detekovat a naklonovat podle protokolu, nebo vlastní ID |
| jiné proprietární ovladače 2,4 GHz (čipy typu PL1167, XN297, nRF24 / Enhanced ShockBurst) | **nRF24L01+** | Odposlech, pak naučit a přehrávat tlačítka |
| (1.3.0) IKK / EYLM **SN-RF002** „2.4G Smart Light Remote“ | **nRF24L01+** | **Jen příjem**: najít, přidat, pojmenovat tlačítka - jeho stisky ovládají ZIGMon, stav lampy se sleduje. Vysílat ho nelze (níže) |

Nevíte, který máte? Zapněte BLE (a nRF24, máte-li ho), na stránce modulu stiskněte **Detect**
a mačkejte tlačítka ovladače: co brána zaslechne, to prozradí.

nRF24L01+ je **volitelný**: bez něj se modul zapne a funguje jen s BLE a detekce toto rádio
přeskočí. `GW_WITH_RF24 0` (gw_config.h) přeloží firmware bez podpory nRF24; `GW_WITH_LIGHTREMOTE 0`
modul vynechá. (1.3.0) nRF24 obsluhuje vlastní ovladač modulu (`lr_nrf24.h`) podle minimálního ovladače
ověřeného na stejné desce a zapojení, už ne knihovna RF24 (viz *nRF24 nic neslyšel* níže).

### Zapojení nRF24L01+ k ESP32-S3-DevKitC-1

Běžný malý černý modul (anténa na desce, konektor 2×4, krystal 16 MHz; často klon jako Si24R1 -
brána je přijme a hlásí „nRF24L01+ (or compatible)“). Konektor shora, anténou nahoru:

```
         anténa
   ┌───────────────┐
   │  1 GND  2 VCC │
   │  3 CE   4 CSN │
   │  5 SCK  6 MOSI│
   │  7 MISO 8 IRQ │
   └───────────────┘
```

| Pin modulu | ESP32-S3 | Poznámka |
|---|---|---|
| 1 GND | GND | |
| 2 VCC | **3V3** (nikdy 5 V) | kondenzátor **10 µF** (10-47 µF) mezi VCC a GND **přímo u modulu** |
| 3 CE | **GPIO 16** | vlastní |
| 4 CSN | **GPIO 17** | vlastní (ne GPIO 10: to je CSN modulu CC1101) |
| 5 SCK | **GPIO 12** | může být sdílený s CC1101 (433 MHz) |
| 6 MOSI | **GPIO 11** | také sdílený |
| 7 MISO | **GPIO 13** | také sdílený |
| 8 IRQ | nezapojeno | volitelné |

To jsou výchozí piny modulu. Linky SPI (12/13/11) mohou být tytéž dráty jako u CC1101 modulu
`rf433`: každé rádio má vlastní CSN a registr pinů sdílené linky přijme (jiné obsazení odmítne).

**Test radio** na kartě nastavení prověří modul od začátku do konce, krok po kroku (asi 2 s; je i
v *Download diagnostics* jako `radio_test`):

1. **SPI** - registr zapsaný a přečtený zpět a varianta čipu: „nRF24L01+ (or compatible) found on
   SCK12/MISO13/MOSI11 CE16 CSN17“, nebo co zkontrolovat, když nic neodpovídá. Tím se ověří CSN,
   SCK, MOSI a MISO - **nikdy CE**.
2. **CE a vysílač** - jeden testovací paket: režim TX (bez auto-ack, bez opakování, kanál 100), data
   do TX FIFO při CE dole, pak puls CE 15 µs a čekání na TX_DS ve STATUS. TX_DS dokazuje CE, PLL i
   vysílač. Paket, který zůstal v TX FIFO, znamená **CE (pin 3 modulu) nedosahuje k čipu**; paket
   odeslaný ještě před pulsem znamená, že CE je nahoře samo (pin 3 na 3,3 V).
3. **Přijímač** - asi 1 s na kanálech nRF24 vlastní Wi-Fi brány (její kanál ±10 MHz; brána mezitím
   pošle pár paketů routeru) a počítá zásahy RPD, pak asi 1 s promiskuitního triku a počítá
   jakékoli zachycení (i šum: funkční přijímač občas dekóduje šum jako „paket“). Zásahy RPD: slyší.
   Žádný zásah RPD, ale zachycený šum: klon bez funkčního detektoru výkonu - **Channel activity** pak
   místo RPD počítá zachycený šum na kanál (*Auto*; ručně *RPD* / *Noise*). Ani jedno: přijímač
   neslyší nic, ani vlastní Wi-Fi brány pár cm od sebe. Na Ethernetu bez Wi-Fi se část s vlastní
   Wi-Fi vynechá (a test to řekne); poslouchá se pak na všech kanálech.
4. **Napájení** - nic se neměří, jen nápověda: vysílá, ale nepřijímá, obvykle znamená zarušené nebo
   slabé 3,3 V.

Channel activity to řekne i z druhé strany: když je po základu všech 126 kanálů na nule, včetně
kanálů vlastní Wi-Fi, ukáže místo prázdného grafu červené **„The receiver hears nothing at all -
run Test radio“**.

| Příznak (Test radio / Channel activity) | Příčina | Oprava |
|---|---|---|
| SPI: nic neodpovídá | prohozené CSN a CE, prohozené MISO/MOSI, chybí 3,3 V, uvolněný drát | tabulka zapojení výše; 3V3 a GND u modulu |
| SPI najde čip, **CE: paket zůstal v TX FIFO** (žádné TX_DS); přijímač neslyší nic; aktivita samé nuly | CE (pin 3 modulu) nedosahuje k čipu: uvolněný Dupont drát, jiný GPIO, zaměněný pin 3 a 4 | drát z pinu 3 na nastavený GPIO CE (16); prozvonit; pole CE nastavit tam, kam drát opravdu vede |
| CE: odesláno **před pulsem** | CE na 3,3 V nebo zkrat na VCC | CE na jeho GPIO; jinak modul neumí z RX do pohotovosti |
| CE funguje, **přijímač neslyší nic** (ani vlastní Wi-Fi) | zarušené nebo slabé 3,3 V: PLL / LNA selhávají, SPI přitom funguje | kondenzátor 10 µF (až 47 µF) mezi VCC a GND **přímo u modulu**; krátké napájecí dráty; jiný pin 3V3 |
| Totéž s modulem **PA+LNA** (externí anténa) | odebírá víc, než 3,3 V desky DevKit dá | vlastní stabilizátor 3,3 V (AMS1117-3.3 z 5 V, 10 µF na obou stranách), *Transmit power* High, ne Max |
| Žádný zásah RPD, ale zachycený šum | klon (Si24R1 a jiné) bez funkčního detektoru výkonu | nic: Channel activity počítá zachycený šum (*Auto*) |
| SETUP_AW po nastavení čte 01 | klon bez 2bajtové adresy promiskuitního triku | varianty XN297 a Mi-Light fungují dál |
| CE nebo přijímač nefunguje ani po všech opravách | vadný nebo padělaný modul | jiný modul (klon od jiného výrobce) |

- **Jen 3,3 V**: piny nesnesou 5 V.
- **Kondenzátor** je důležitý: rádio odebírá krátké špičky, které stabilizátor desky nestíhá; bez
  něj modul odpovídá na SPI, ale ztrácí pakety. Klony ho potřebují ještě víc.
- **Vysílací výkon**: výchozí *High*, ne *Max* - obyčejný modul na slabých 3,3 V při Max padá.
  Modul **PA+LNA** (s externí anténou) dosáhne mnohem dál, ale chce vlastní stabilizátor 3,3 V
  (AMS1117-3.3 z 5 V s 10 µF na obou stranách) a kondenzátor.
- **Dosah**: modul s anténou na desce pokryje pokoj či dva, PA+LNA celý byt.

### Detekce, klonování, párování

Na stránce modulu:

1. **Detect** (3 minuty): mačkejte tlačítka ovladače, každé několikrát. Každý zaslechnutý ovladač
   je řádek: protokol, ID, slyšená tlačítka a zóny. **Clone this remote** z něj udělá ovladač brány
   s tím ID: jeho zóny jsou světla, původní ovladač funguje dál a to, co vysílá, je aktualizuje.
2. **Add a light** (vlastní ID): zvolte protokol (BLE lampa stačí s ESP32); brána vytvoří ID a ukáže
   párování: lampu vypněte vypínačem, počkejte 5 s, zapněte ji a do 3 s stiskněte **Pair now**.
   Lampa zabliká, když ID přijme. Rodina BLE lampy není vždy známá: **Try the next variant** pošle
   párování další varianty (brána zná šest: LampSmart Pro v1/v3, FanLamp Pro v2/v3, ZhiJia v1/v2).
   **Unpair** stejně.
3. **Sniff unknown** (nRF24): nRF24 poslouchá na všech kanálech při 1, 2 a 250 kb/s; co slyší, je
   seskupeno podle kanálu, rychlosti a adresy, rozpoznáno, kde to jde (synchronizační slovo PL1167,
   preambule XN297, platné CRC Enhanced ShockBurst), s posledními daty (změněné bajty tučně).
   **Listen here** naladí jednu z nich; zachycená tlačítka lze **uložit jako tlačítka**: jméno,
   ovladač, zóna a co dělají (zapnout, vypnout, jasněji, tmavěji, tepleji, chladněji, noc, plno,
   polovina...). Tlačítka zapnout/vypnout vytvoří světlo, ostatní jsou tlačítka. Bajt, který se
   s každým stiskem zvyšuje, se najde sám (stiskněte totéž tlačítko třikrát) a při přehrání se posune.

### Diagnostika rádia: když není nic slyšet

Pro ovladač, ze kterého Detect ani Sniff nic neukážou, má stránka modulu kartu **Radio diagnostics**
(jen s nRF24).
Rozliší „nic nevysílá“ od „vysílá, ale nedá se dekódovat“:

1. **Channel activity** opakovaně projíždí kanály 0-125 detektorem výkonu nRF24 (RPD: víc než
   -64 dBm na kanálu; 1 ms na kanál jako příjmové úseky po 170 µs, každý ukončený CE dole a RPD
   přečteným tak, jak ho čip v tu chvíli zachytí) - nebo, u klonu bez funkčního RPD (řekne to Test radio),
   zachyceným šumem promiskuitního triku na kanál (*Channel activity measures*: Auto, RPD, Noise).
   Samé nuly po základu znamenají hluchý přijímač (červený pruh): spusťte **Test radio**. Prvních 6 s je **základ** - na ovladač nesahejte -, pak
   **stiskněte a držte tlačítko**, ovladač 10-50 cm od antény modulu. Kanály, které se rozsvítí jen
   při stisku (oranžově), jsou ovladače; Wi-Fi 1/6/11 (kanály nRF24 12/37/62 ±11, vaše Wi-Fi
   označená) a reklamní kanály BLE (2, 26, 80) jsou zakreslené, aby se s ním nepletly. Nic se při tom
   nemusí dekódovat: ukáže kanály jakéhokoli ovladače 2,4 GHz.
2. Vyberte až čtyři takové kanály a **Sniff**: každá rychlost (1M, 2M, 250k) a každý způsob
   poslechu má 150 ms - promiskuitní 00 AA / 00 55, preambule XN297 71 0F 55 jako adresa (data jsou
   pak ukázaná i descramblovaná) a synchronizační slova Mi-Light. Tabulka ukazuje, kolik zachycení
   za sekundu bylo před stiskem a při něm (víc při stisku = ovladač, i když se nic nedekóduje);
   pakety, které se při stisku **opakují**, jsou v seznamu se zvýrazněnými bajty, jimiž se tlačítka
   liší. **Save as key** je naučí.
3. **Download diagnostics** uloží soubor JSON se vším (registry nRF24 přečtené zpět, aktivita
   kanálů, surová zachycení, počítadla, zařízení BLE) - bez hesel, klíčů a jmen Wi-Fi. Ten pošlete.

Když RPD ukazuje aktivitu, ale **žádný paket se neopakuje**, čip ovladače nejspíš není s nRF24
kompatibilní (jiná modulace, delší preambule či synchronizační slovo - Telink, Panchip, některé
LT8910 / BK). Pošlete diagnostický soubor.

Detect teď píše, na čem a s jakým nastavením poslouchá, a počítá, co které rádio slyšelo (i
nerozpoznané); vypíše i **každé zařízení BLE, které při stisku vysílá častěji** (nebo se objeví),
s **Save as key (raw BLE)**.

**Nové ID z naučeného ovladače** (ovladač naučených tlačítek → *Layout / new ID*): ze dvou a více
tlačítek modul najde bajty stejné ve všech (navržené **ID**), bajty **příkazu**, **čítač** a
**kontrolní součet**, pokud sedí některý běžný. *Make a new remote from this layout* zkopíruje
tlačítka s náhodným ID a přepočteným součtem. Spárujte ho jako další ovladač: lampu vypněte a zapněte
vypínačem a do 5 s stiskněte na novém ovladači On (nebo tlačítko zóny). Na skutečné lampě zatím neověřeno.

### IKK / EYLM SN-RF002: jen příjem (1.3.0)

Ovladač **IKK / EYLM SN-RF002 „2.4G Smart Light Remote“** (bílý oválný ovladač stropních světel CCT:
zap, vyp, plný, půl, slunce, noc, jas +/-, teplejší/studenější, skupiny A-D zap/vyp) rozluštil uživatel
s nRF24L01+ přímo na hardwaru brány:

- GFSK **1 Mbps**, běžná preambule, 4bajtové synchronizační slovo **`41 44 29 54`** (ve vzduchu první
  bajt první; pro celou řadu nejspíš stejné - je to nastavení, *SN-RF002 sync word*, kdyby se vaše
  lišilo), skáče po kanálech nRF24 **12, 28, 44, 60, 76, 92, 108, 124** (2412-2524 MHz).
- Za ním 18 bajtů: **ID** ovladače (10 bajtů, stálé), **tlačítko** (2 bajty), **40bitový plovoucí kód**
  (rolling code; nový při každém stisku, v opakováních jednoho stisku ~9 ms po sobě stejný) a `0x40`.

**Proč jen příjem.** Lampa kód ověřuje a **odmítne každý, který už jednou viděla**: zachycený rámec
poslaný zpět během milisekund - stejný kód, správný kanál, správné časování - lampa ignoruje (ověřeno
okamžitým echem: jeden stisk „jas +“ posunul jas jen o jeden stupeň, ne o dva). Nové kódy by vyžadovaly
neznámý algoritmus a klíč ovladače. Brána tedy ovladač **sleduje** - kdo co zmáčkl a v jakém stavu lampa
nejspíš je - ale **nikdy za něj nevysílá**: klonování, vlastní ID, *Layout / new ID* i přehrávání
tlačítek jsou pro tuto řadu vypnuté a UI řekne proč. Chcete-li lampu ovládat ze ZIGMonu, dejte před její
zdroj chytré relé (Shelly, Zigbee); ovladač funguje dál vedle něj.

**Jak.** *Radio diagnostics* netřeba: na stránce modulu karta **IKK / EYLM SN-RF002 remotes** →
**Find the remote** a zmáčkněte libovolné tlačítko: ovladač se objeví se svým ID → **Add** (název,
1-4 lampy pro skupiny A-D). Pak **Name the keys**: brána se ptá na jednotlivá tlačítka (on, off, full,
half, sun, night, up, down, left, right, a_on … d_off) a vy každé jednou stisknete; která váš ovladač
nemá, přeskočte (*Skip*). Tlačítko ještě nepojmenované se hlásí jako `key_<kód>`.

**Ve ZIGMonu** je ovladač **tlačítko mačkané jinde** (vstupní tlačítko jako tlačítko desky): jeho stisky
jsou názvy tlačítek - nabídne je editor tlačítek (vazby), stisky vidí pravidla i historie akcí, Stream
Deck ukáže poslední. Všechna opakování jednoho stisku jsou **jeden** stisk (stejný plovoucí kód do
150 ms). Jeho lampa (jedna na skupinu) je **světlo bez akcí**, jehož stav se **odhaduje** ze stisků:
zap/vyp, jas po 10 %, teplejší/studenější, noc, plný, půl, slunce (bílá). Příkaz na ni brána odmítne
slovy „receive only“.

Přijímač stojí na jednom kanálu ze sady (stisk je slyšet na kterémkoli), když nic nepřijde, posune se
po 1,5 s dál, a kde ovladač slyší, tam zůstane (kanál pod rušnou Wi-Fi zase opustí). Plovoucí kód se
**nikde neukládá, neloguje ani nehlásí**: z rámce zůstane ID, tlačítko a 32bitový otisk, který jen
v paměti seskupí opakování jednoho stisku.

### nRF24 nic neslyšel (opraveno v 1.3.0)

Firmware 1.2.0 a první sestavení 1.3.0 nechaly nRF24L01+ hluchý, ačkoli minimální firmware na **stejné
desce a zapojení** s ním pracoval bez potíží (spektrum, odposlech, vysílání): RPD 0 na všech kanálech,
žádný paket. Chyba byla v příjmové cestě modulu:

- **RPD se četlo, dokud bylo CE ještě nahoře**, jednou na konci 1 ms. Čip RPD **zachytí na konci
  příjmového úseku** (CE dolů, nebo paket); čteno během úseku vracel čip uživatele 0 - každý kanál
  tichý, i vlastní Wi-Fi, a krok přijímače v Test radio „hluchý“. 1.3.0 každý úsek (≥ 170 µs) ukončí
  CE dole a teprve pak RPD čte, několikrát za prodlevu (stačí jeden zásah).
- Knihovna RF24 řídila čip podle stavu, který si **pamatovala** (svou kopii CONFIG: čip, který se po
  poklesu napájení resetoval, zapnula bez 1,5-5 ms náběhu), roura 1 vedle roury 0, SPI 10/4 MHz. 1.3.0 má
  vlastní ovladač (`lr_nrf24.h`) podle ověřeného: SPI režim 0 na 8 MHz, každý registr zapsaný s **CE
  dole** a nic zapamatované, čekání na PWR_UP (Tpd2stby), FIFO vyprázdněné a STATUS smazaný, než CE
  jde nahoru, jen roura 0, po startu jednou počkat na power-on reset čipu.
- Sběrnice SPI se **při každém startu znovu spustí na pinech modulu** (sběrnice spuštěná dřív někým
  jiným nebo na výchozích pinech jádra by je nechala nepřipojené) a CE/CSN se znovu nastaví jako výstupy.

`esp32/tests/test_lightremote.cpp` pouští ovladač bajt po bajtu proti modelu čipu (CE jako vlastní
drát, zachycení RPD, náběh, FIFO, pakety ve vzduchu): staré pořadí čte na nosné 0, nové ji najde.
Když Test radio s 1.3.0 pořád hlásí „hluchý“, je to hardware: tabulka výše.

### Co čekat

- **Stav je předpokládaný.** Tyto lampy nehlásí, co dělají: stav je to, co brána poslala, a co
  zaslechla od původního ovladače. Tlačítka jasněji/tmavěji posouvají předpokládanou hodnotu po
  krocích. Lampa vypnutá vypínačem nebo tlačítko mimo dosah brány vidět není.
- Světlo ovladače CCT nemá jas „na hodnotu“: hodnota se převede na kroky od té předpokládané.
- **Co je ověřeno**: formáty Mi-Light, PL1167, BLE lamp a odposlechu jsou implementované podle
  veřejných popisů komunity a ověřené jednotkovými testy (`esp32/tests/test_lightremote.cpp`), ne na
  skutečných lampách. Naklonovaný ovladač Mi-Light si drží poslední zaslechnutý paket jako vzor, takže
  bajt, který popis neodhadne správně, přijde ze skutečného ovladače. Když lampa neodpovídá, naučte
  tlačítka přímo: to nepotřebuje znalost formátu.
- Ovladače s plovoucím kódem chráněným kontrolním součtem či šifrou přehrát nelze.

**Nastavení** (i v ZIGMonu v Konfiguraci a v CLI): zapnuto, nRF24, BLE, piny, vysílací výkon,
opakování, hlášení tlačítek, ovladače (`objects`: jméno, protokol, ID ovladače - po naklonování
jen pro čtení -, varianta BLE, zóny a jejich jména, světlo „všechny zóny“, opakování) a naučená
tlačítka (`objects`: jméno, ovladač, zóna, co dělá, bajt čítače). CLI: `lightremote info|on|off`,
`lightremote detect|sniff [stop]`, `lightremote pair <entita> [unpair]`, `lightremote do <entita> <akce> [atribut hodnota]`.

## 8g. Firmware 1.3.0: tlačítko desky, stav brány, datový oddíl, stahování, výpis pádu, BLE celé

Všechno nové je **ve výchozím stavu vypnuté**; dokud to nezapnete, nic se nemění. ZIGMon 5.62 zná všechno
(`PROTOCOL.md` 5.2, 10.6 a 11.10); starší ZIGMon ukáže nové entity tak, jak jsou.

### Tlačítko desky (`button`)

Tlačítko na desce (GPIO 0: na SLZB-06Mg26U jeho tlačítko, na DevKitC tlačítko **BOOT** - při zapínání desky ho
nedržte, jinak se spustí režim stahování ROM). Po zapnutí (stránka *Board button*):

- **Entita pro ZIGMon**: `button.boot`, tlačítko mačkané na bráně (`"input": true`). Jeho stisky - **stisk**,
  **dvojitý**, **trojitý**, **dlouhý** (0,8 s) - jsou události; ZIGMon 5.62 bere každý jako akci zařízení
  tlačítka: vazba v editoru Tlačítek („dvojitý stisk tlačítka brány rozsvítí chodbu“), pravidlo, historie.
- **Na samotné bráně** pro každý druh stisku: *Nic*, *Identifikace (bliknutí)* nebo *Přepnout stavovou LED*
  (výchozí: dlouhý stisk identifikuje).
- **Držet 10 s a pustit: restart** (zapnuto, jakmile je modul zapnutý). **Držet 20 s a pustit: tovární
  nastavení** (vypnuto: zapněte *Factory reset on a 20 s hold*). Od 10 s LED odpočítávají (bliknutí za sekundu),
  po 20 s rychle blikají; akce proběhne až po puštění, takže při držení do 20 s se brána nejdřív nerestartuje.
- Stisky jsou i **místní události** brány (`core_localevents.h`): kód na bráně (její vlastní pravidla) na ně může
  reagovat bez ZIGMonu.

### Stav brány (`health`)

`health.temperature`: vlastní teplota čipu (ESP32-S3, ESP32-C3; klasické ESP32 čidlo nemá) jako senzor, který
ZIGMon zaznamenává a kreslí do grafu - teplota křemíku, v zavřené krabičce o 10-20 °C nad vzduchem; událost při
změně o 0,5 °C. *Diagnostics* přidá `health.diag`: dobu běhu, volnou vnitřní RAM (i její minimum), volnou PSRAM,
signál Wi-Fi nebo rychlost linky Ethernetu, každých 5 minut.

### BLE: celý BTHome, šifrované senzory, tlačítka a pohyb jako entity

- **BTHome v2 celý**: každý objekt formátu - teplota, vlhkost, tlak, osvětlení, CO₂, TVOC, PM2.5/PM10, výkon,
  energie, napětí, proud, vzdálenost, otočení, hmotnost, rosný bod, počty, objem, plyn, voda, UV index, ... - jsou
  atributy senzoru; jeho **binární senzory** (pohyb, okno, dveře, otevření, kouř, vlhko, obsazenost, přítomnost,
  vibrace, sabotáž, slabá baterie, ...) jsou samostatné entity (`blesense.<id>_motion`); jeho **tlačítka a
  stmívač** (Shelly BLU Button, Wall Switch 4 - čtyři tlačítka -, RC Button 4) jsou tlačítka mačkaná na bráně
  (`blesense.<id>_button`, `_button1`..`_button4`, `_dimmer`): stisk, dvojitý, trojitý, dlouhý, dlouhý dvojitý,
  držení, otočení vlevo/vpravo. Objeví se, jakmile je zařízení poprvé pošle. Opakovaný rámec (stejné packet id) se
  počítá jednou.
- **Šifrovaný BTHome a Xiaomi MiBeacon v4/v5** (novější originální firmware LYWSD03MMC, dveřní čidla, ...):
  zadejte senzoru jeho **klíč** (32 hex číslic; BTHome: aplikace Shelly ho ukazuje v nastavení zabezpečení
  zařízení; Xiaomi: *bindkey* z cloudu Mi Home). Klíč jde jen zapsat: ukáže se jen jako nastavený (••a8), už nikdy
  celý, nikdy v logu; `-` ho smaže. Špatný klíč se ukáže na kartě senzoru („the key does not fit“).
- **Find sensors** poslouchá svých 30 s **aktivně**: zařízení posílají jméno ve scan response, takže Shelly BLU je
  v seznamu jako *Shelly BLU H&T* (`SBHT-003C`), *Door/Window*, *Motion*, *Button1*, *Wall Switch 4*,
  *RC Button 4*, *TRV* místo „BTHome v2“; šifrované má tlačítko *Add with key*.
- **Čas rádia**: ESP32 má jedno rádio pro Wi-Fi i BLE, proto skenování poslouchá 40 ms ze 100. Když bránu nese
  **Ethernet** a Wi-Fi nic nedělá (*Ethernet only*, nebo *Ethernet first* se zapojeným kabelem), smí poslouchat
  pořád: zapněte *Full radio time on Ethernet* (BLE senzory nebo BLE přítomnost; sdílené). Řádek skenování na obou
  stránkách ukazuje aktuální podíl (*radio 100 % (Ethernet)*).
- **Štítek, který vidí víc bran** (BLE přítomnost): jeho entita nese identitu štítku; ZIGMon 5.62 ho umí sledovat
  z místnosti do místnosti (Nastavení > Zařízení > ESP32 brány: každé bráně dejte místnost v Přejmenovat, pak
  štítek zapněte v *BLE tags: which room*): má ho brána, která ho slyší nejlépe, dokud jiná není o 6 dB silnější.
  Štítek dostane vlastní zařízení s `room` (historie, pravidla: `{Janův telefon.room} is Kuchyň`).
  (telefony) Osoba v ZIGMonu (Nastavení → People → *BLE tag / phone*) je doma, dokud štítek nebo telefon vidí
  **kterákoli** brána, která ho má – na jejím seznamu stačí jedna položka – a pryč, až ho nevidí žádná a uplyne její
  *Gone after*; s Wi-Fi přítomností z UniFi je doma, když to říká jedno nebo druhé. Přítomnost osoby je podmínka
  pravidel („jen když je Jan doma“) a spouští presence triggery (přijde, odejde, první doma, poslední odešel).

### Datový oddíl: log, který přežije restart, události schované pro ZIGMon, místo pro kódy

16MB flash má datový oddíl, který tento firmware nepoužíval: 9,9 MB `ffat` u našich sestavení, 3,4 MB `spiffs`
SLZB OS u SLZB-06Mg26U nahraného přes webovou stránku SMLIGHT. **System > Storage > Data partition > Use the
data partition**, pak napište **erase** (CLI: `datafs on erase`): **jeho dosavadní obsah se smaže** (na SLZB:
nastavení SLZB OS - kdybyste se k SLZB OS někdy vrátili, začne nanovo). Oddíl se naformátuje (LittleFS, u oddílu
FAT systém FAT) a drží:

- **log** - každý řádek s datem, i přes restarty (dva soubory po 256 KB): *Log* ho stáhne;
- **store-and-forward**: když se ZIGMon 90 s neozve (jeho server neběží, síť je přerušená), brána si v pořadí
  schovává každou změnu stavu, stisk a přijatý kód (až 512 KB). Jakmile je ZIGMon zpět, vezme si je nejdřív a vloží
  je do historie **v čase, kdy se staly** - bez spuštění pravidel, vazeb nebo upozornění (je to historie, ne
  novinka) -, a teprve pak přečte aktuální stav;
- **naučené IR kódy** nad 6 KB, které má NVS (až 64 KB: dlouhé raw kódy celých ovladačů); kódy, které se vejdou do
  NVS, zůstávají i tam.

*Stop using it* oddíl odpojí (obsah zůstane, dokud se znovu nezapne - to ho smaže).

### Stahování: firmware, oddíly, celá flash

- **Stránka Firmware**: *Download* na kartě Running (`ZigmonGateway-<ver>-<deska>-app0.bin`, přesně obraz: jeho
  délka z hlaviček, včetně SHA-256) a na kartě druhého slotu (`other-firmware-app1.bin` u cizího firmwaru - SLZB OS).
- **System > Storage**: ikona stažení u každého oddílu a **Download full flash backup (16 MB)**, s NVS nebo **bez
  NVS** (místo nastavení nuly). Celá flash, NVS a výpis pádu obsahují tajemství brány (heslo Wi-Fi, klíč ZIGMonu,
  klíče zámků a senzorů - a možná nastavení cizího firmwaru): chtějí znovu heslo správce. Stahuje se jedno po druhém;
  16 MB po síti trvá minutu či dvě (webové rozhraní mezitím čeká). Jméno souboru:
  `<hostname>-flash-<rrrrmmdd>[-nonvs].bin`. **Obnova** přes USB-C pomocí esptool:

  ```
  esptool.py --chip esp32s3 --port /dev/ttyACM0 --baud 921600 write_flash 0 zigmon-gw-d4e5f6-flash-20261129.bin
  ```

  (esptool v5: `esptool --chip esp32s3 -p /dev/ttyACM0 -b 921600 write-flash 0 <soubor>`). Záloha bez NVS se vrátí
  jako brána bez nastavení (jako po továrním nastavení), firmware a datový oddíl jako byly.
- **ZIGMon** (Nastavení > Zařízení > ESP32 brány > Firmware): stažení každé verze z repozitáře
  (`ZigmonGateway-<ver>-<čip>[-<deska>].bin`), jen pro správce.

### Výpis pádu (core dump)

Když brána spadla, ESP-IDF uloží výpis do oddílu `coredump`. Stránka System pak ukáže **Last crash**: úlohu,
výjimku a její příčinu (`LoadProhibited`, ...), čítač instrukcí, adresy backtrace (dekódujte je ELF souborem
stejného sestavení: `xtensa-esp32s3-elf-addr2line -pfiaC -e ZigmonGateway.ino.elf <adresy>`), *Download* (surový
výpis pro `esp-coredump info_corefile`) a *Clear*. Výpis po cizím firmwaru (SLZB OS před naším) to řekne.

### Druhý slot a SLZB OS

Při nahrání přes webovou stránku SLZB OS (*Flash the custom firmware*) jde náš obraz do jednoho slotu aplikace a
**SLZB OS zůstane ve druhém**. Stránka Firmware to řekne - *The other slot holds another firmware (4.2 MB). The next
update overwrites it.* - a nabídne *Download* (uschovat kopii) a **Boot the other firmware** (spouštěcí oddíl se
přepne na něj, restart): cesta zpět k SLZB OS bez USB, dokud tam ještě je. První aktualizace ze ZIGMonu ho přepíše.
## 8h. GPIO, I2C senzory, 1-Wire a místní pravidla (1.3.0)

Čtyři moduly pro věci zapojené přímo do desky. **Všechny čtyři jsou ve výchozím stavu vypnuté**; každý má svůj
vypínač (stránka modulu ve webovém rozhraní, `<modul> on|off` v konzoli, první pole jeho sekce v *Configure*
ZIGMonu) a jeho seznamy jsou pole typu `objects`, takže je ZIGMon upravuje stejně jako stránka brány. Každý pin
prochází registrem pinů (oddíl 8e): strapping piny, piny flash, PSRAM, USB a konzole jsou odmítnuty, stejně jako
pin, který drží jiný modul. Na desce bez volné lišty GPIO (SLZB-06Mg26U) jde modul zapnout až po nastavení pinů
(plošek, ke kterým jste připájeli dráty).

**Doporučené volné piny ESP32-S3-DevKitC-1 (N16R8):**

| Použití | GPIO |
|---|---|
| I2C SDA / SCL (výchozí) | **8 / 9** |
| 1-Wire DQ (výchozí) | **14** |
| relé, vstupy, tlačítka, PWM, čítače | 15, 16, 17, 18, 21, 38, 39, 40, 41, 42, 47 |
| analogové vstupy (jen ADC1; ADC2 nejde používat při Wi-Fi) | 1, 2, 4, 5, 6, 7, 8, 9, 10 |
| nikdy | 0, 3, 45, 46 (strapping), 19, 20 (USB), 26-37 (flash, oktální PSRAM), 43, 44 (UART), 48 (RGB LED) |

Modul IR navrhuje 4 a 5, CC1101 pro 433 MHz 10-13 a 6/7, nRF24L01+ 11-13, 16, 17: vybírejte kolem toho, co už
používáte.

### GPIO (`gpio`)

Každý pin je jedna položka (nejvýše 16; 12 na SLZB-06Mg26U) jednoho druhu:

| Druh | Entita | Nastavení | Zapojení |
|---|---|---|---|
| `output` | `switch` (zapnout, vypnout, přepnout) | aktivní v nule, po zapnutí napájení (vypnuto / zapnuto / jak bylo), puls (zapnout na N ms, pak vypnout: brána, zvonek) | vstup IN desky relé; 5 V a GND z desky |
| `input` | `binary_sensor` | pull-up / pull-down / žádný, debounce, invertovat, zobrazit jako (dveře, okno, pohyb, únik vody, kouř) | kontakt mezi GPIO a GND (pull-up, invertovat) |
| `button` | `binary_sensor` (stisknuto) + stisky | jako vstup, navíc doby dlouhého a dvojitého stisku | tlačítko mezi GPIO a GND |
| `pwm` | `light` (stmívač, jas %) nebo `number` (úroveň ventilátoru %) | frekvence (1 kHz LED, 25 kHz 4pinový ventilátor), nejnižší úroveň při zapnutí, aktivní v nule | gate MOSFETu, PWM vodič ventilátoru |
| `adc` | `sensor` | měřítko a posun (hodnota = mV × měřítko + posun), jednotka, desetinná místa, každých N s | nejvýše 3,1 V na pinu; pro víc dělič |
| `counter` | `sensor` (celkem; atributy rate, pulses) | impulzů na jednotku, jednotka a měřítko průtoku, nejkratší mezera, hrana; stav měřiče | výstup S0 (S0+ na GPIO, S0- na GND) nebo jazýčkový kontakt, pull-up |

**Stisky tlačítka** rozlišuje brána sama: jednoduchý, dvojitý (druhý stisk do doby dvojitého stisku) a dlouhý
(držení déle než doba dlouhého stisku). Každý stisk je událost `gpio_received` - ZIGMon z ní udělá stisk
přijímače brány *GPIO buttons* („Doorbell double") pro svůj editor tlačítek - a místní událost pro pravidla brány.
**Čítač** počítá v přerušení (nejkratší mezera je jeho debounce), celkový stav drží v NVS (nejvýše každých
10 minut nebo 500 pulzů a při zastavení) a průtok měří od pulzu k pulzu (přesně, jakkoli je pomalý; po ustání
pulzů klesá). *Reading* na jeho kartě nastaví celkový stav podle toho, co ukazuje měřič.

Konzole: `gpio info`, `gpio on|off`, `gpio set <id> on|off|toggle|<0-100>`.

### I2C senzory (`i2c`)

Jedna sběrnice, SDA a SCL jako nastavení (100 nebo 400 kHz), na ní několik zařízení (nejvýše 12; 8 na
SLZB-06Mg26U), každé `sensor`, jehož hodnota je jeho hlavní veličina a atributy vše, co měří. **Prohledání
sběrnice** (stránka nebo `i2c scan`) zkusí každou adresu 0x08-0x77 a navrhne, co odpovídá: registry s ID čipu
rozliší BME280 od BMP280 či BME680, INA226 od INA219, SHT4x od SHT3x.

| Senzor | Adresa | Měří |
|---|---|---|
| BME280 / BMP280 | 0x76, 0x77 | teplotu, vlhkost (BME280), tlak |
| BME680 (základní) | 0x76, 0x77 | teplotu, vlhkost, tlak, odpor plynu (jeden krok topení, 320 °C) |
| SHT3x / SHT4x | 0x44, 0x45 (0x46) | teplotu, vlhkost |
| AHT20 | 0x38 | teplotu, vlhkost |
| BH1750 | 0x23, 0x5C | osvětlení |
| VEML7700 | 0x10 | osvětlení (zisk 1/8, 100 ms: až ~120 klx) |
| SCD40 / SCD41 | 0x62 | CO2, teplotu, vlhkost (hodnota každých 5 s) |
| SGP40 | 0x59 | VOC - surový signál (SRAW), kompenzovaný vlhkostí a teplotou jiného senzoru na sběrnici; ne VOC index Sensirionu |
| INA219 / INA226 | 0x40-0x4F | napětí sběrnice, proud, výkon (bočník v mΩ a největší očekávaný proud jako nastavení) |

Každé zařízení má svůj interval, posun teploty / vlhkosti / tlaku a kalibrační koeficient hlavní hodnoty.
Ovladače jsou vlastní (`drv_*.cpp`), napsané podle katalogových listů výrobců: žádnou knihovnu není třeba
instalovat. Zapojení: SDA na SDA, SCL na SCL, 3V3 a GND; většina modulů má pull-upy na sobě.

Konzole: `i2c info`, `i2c on|off`, `i2c pins <sda> <scl>`, `i2c scan`, `i2c add <druh> <0xadresa> <název>`.

### 1-Wire (`onewire`)

Teploměry DS18B20 (i DS1822, DS1825), několik na jednom GPIO: DQ na GPIO s **odporem 4,7 kΩ na 3,3 V**, VDD na
3,3 V, GND na GND (parazitní napájení není podporováno). **Prohledání** vypíše ROM id na vodiči
(„28-0000a1b2c3d4"); každý senzor se přidá podle ROM id s názvem, rozlišením (9-12 bitů: 0,5 až 0,0625 °C,
94 až 750 ms) a posunem. Každý interval jde všem jeden Convert T a pak se každý čte podle ROM id; hodnota po
zapnutí (85 °C) a chybějící senzor se nikdy neberou jako měření.

Konzole: `onewire info`, `onewire on|off`, `onewire pin <gpio>`, `onewire scan`, `onewire add <rom> <název>`.

### Místní pravidla (`localrules`)

Pravidla „když → pak", která běží **přímo na bráně**, takže tlačítko přepne své relé, i když ZIGMon nebo síť
nejsou dostupné. Nejvýše 24 (16 na SLZB-06Mg26U).

| Když | Pak |
|---|---|
| se stiskne tlačítko (jednou, dvakrát, dlouze, jakkoli): GPIO tlačítko, BLE tlačítko | zapnout / vypnout / přepnout: výstup GPIO, lampu *Light remotes*, zásuvku 433 MHz |
| binární senzor nebo spínač přejde do zapnuto / vypnuto | stisknout: naučený kód IR nebo 433 MHz |
| hodnota stoupne nad / klesne pod práh, s hysterezí | noční světlo / plný jas: lampa |
| v čase dne (místní, NTP) ve vybrané dny | stavová LED: identifikace, barva, vypnout, stav |
| ZIGMon je nedostupný N minut | zamknout / odemknout / otevřít Yeelock - **jen se zapnutým *Allow locks*** (výchozí vypnuto) |

Každé pravidlo běží *vždy* nebo *jen když je ZIGMon offline* (žádný podepsaný požadavek po dobu *ZIGMon offline
after*, výchozí 3 minuty) a má prodlevu (cooldown). Pravidlo s prahem se spustí jednou při překročení a znovu až
poté, co se hodnota vrátí o hysterezi (hodnota za prahem už při startu není překročení). Stránka ukazuje pravidla s
vypínači, kolikrát a kdy se které spustilo; editor vybírá entity brány (a tlačítko jeho stisknutím). ZIGMon vidí
každé pravidlo jako spínač (zapnuto = povoleno; atributy `count`, `fired_at`), upravuje je v *Configure* a každé
spuštění (`localrule_fired`) zapíše do událostí.

> **Allow locks** dovolí pravidlu otevřít zámek, aniž se kdo ptal. Nechte vypnuté, pokud to opravdu nechcete;
> pravidla, která by hýbala zámkem, při vypnutém nic nedělají.

Konzole: `localrules info`, `localrules on|off`, `localrules run <id>`, `localrules enable|disable <id>`.

### Záložní pravidla ze ZIGMonu (PROTOCOL.md, oddíl 20)

Totéž bez nastavování na bráně: v ZIGMonu otevřete bránu (Nastavení → Zařízení → Brány ESP32 → brána → **Fallback**) a
zapněte **Fallback rules from ZIGMon** (výchozí stav vypnuto). ZIGMon pak vybere ta svá pravidla a vazby tlačítek, která
brána zvládne sama - *její* tlačítko nebo senzor spíná *její* výstup či lampu, nebo zásuvku Shelly v síti (přes její
místní HTTP API, Gen1 i Gen2+) - a pošle je podepsané. Po každé změně je pošle znovu. Stránka v ZIGMonu ukazuje, co běží
na bráně a co přeložit nešlo a proč (zařízení Zigbee, na které dosáhne jen koordinátor ZIGMonu, zásuvka s heslem - heslo
brána nikdy nedostane -, časové okno, druhá podmínka, scéna...). Nic se neaproximuje: pravidlo si buď ponechá význam
(zapnout / vypnout / přepnout, „pak počkej“ - zrušené, když důvod pomine -, prodleva), nebo zůstane ZIGMonu.

Běží **jen když je ZIGMon offline** - 60 s od něj nepřišel žádný podepsaný požadavek - a zastaví se v okamžiku, kdy se
ZIGMon vrátí; ten si pak přečte, co udělala, zapíše to do událostí a znovu načte stav zásuvek, které přepnula. Dokud je
ZIGMon online, stojí jen kontrolu jednoho čítače dvakrát za sekundu. Nejvýš 32; uložená v NVS (nikdy v záloze),
zapomenutá při zrušení spárování. Stránka Místní pravidla je ukazuje jen pro čtení pod vašimi vlastními pravidly, na
která nesahají.

### Co z toho potřebuje skutečný hardware

Ověřeno nativně (esp32/tests/test_generic.cpp): výpočty ovladačů proti vzorovým příkladům katalogových listů
(kompenzace BMP280, CRC Sensirionu 0xBEEF → 0x92 a výchozí slova SGP40, příklad BH1750, tabulka teplot DS18B20 a
příklad CRC od Maximu, kalibrace INA219 podle Adafruitu), identifikace při prohledání proti simulovaným čipům,
hledání ROM na simulované sběrnici se čtyřmi DS18B20, debounce, druhy stisků, čítač pulzů, jádro pravidel.
Neověřeno na skutečných čipech: časování I2C jednotlivých senzorů, plyn a rozložení kalibrace BME680, VEML7700 nad
1000 lx, časování bitů 1-Wire na dlouhých kabelech, kalibrace ADC, PWM na skutečném ventilátoru.

## 8i. Víc sítí Wi-Fi, záloha a obnova, restarty a obnova po pádu (1.3.0)

### Víc sítí Wi-Fi

Síť ze stránky *Wi-Fi* je síť 1; pod ní lze nastavit **až čtyři další** (*Fallback networks*), každou s
prioritou (1 = nejpreferovanější). Když se brána do sítě nepřipojí do 20 s (nebo vypadne a do 20 s se nevrátí),
zkusí další podle priority; neúspěšná síť čeká 30 s, s každým dalším neúspěchem dvakrát déle až do 10 minut, a
síť viděná při posledním skenu má přednost. Na záložní síti se každých 5 minut (*Switch back*) podívá po
preferovanější síti v dosahu (RSSI -75 dBm nebo lepší) a vrátí se na ni. Záložní síť vždy používá DHCP (síť 1 si
nechává svou statickou adresu a DNS). Hesla jdou jen zapsat: zobrazí se jako „set ••xy", nikdy v logu, nikdy v
záloze bez hesla zálohy. ZIGMon: sekce `wifinets` v *Configure*.

### Záloha a obnova

*System → Backup and restore* stáhne **veškeré nastavení brány a jejích modulů**: síť, sítě Wi-Fi, čas, LED,
nastavení desky, zdraví a každý modul s jeho zařízeními - zámky, BLE senzory a štítky, naučené kódy IR a 433 MHz,
ID dálkových ovladačů světel a surové klávesy, místní pravidla, GPIO, I2C a 1-Wire - jako verzovaný JSON.
**Include the secrets** (hesla Wi-Fi, hash hesla správce, spárování se ZIGMonem, podepisovací klíče Yeelocků) je
zapečetí v souboru šifrou AES-256-GCM pod klíčem z PBKDF2-HMAC-SHA256 (100 000 kol) z hesla zálohy. Soukromý
klíč TLS v záloze nikdy není: nový hardware si udělá vlastní certifikát.

*Restore from a file…* soubor nahraje a ukáže po sekcích, co se změní, kolik tajemství přináší (po otevření heslem),
které piny tato deska nemá (záloha jiného profilu desky: takové moduly zůstanou vypnuté a řeknou proč, dokud se
piny nezmění) a spárování se ZIGMonem jako samostatnou volbu. Vyberte vše nebo část, napište `restore` a brána se
restartuje s nimi.

**ZIGMon** drží zálohy bran v *Settings → Devices → Device backups* vedle záloh krabiček Shelly: *Back up*,
*Restore…*, stažení, *Back up all that differ*, plánovač, ponechat nejnovějších N a u každé brány *Restore by
itself when it comes back empty* (výchozí vypnuto). Jejich tajemství jsou zapečetěna klíčem instalace ZIGMonu (v
jeho databázi: nese ho i úplná záloha ZIGMonu); zálohovat, obnovit nebo stáhnout smí jen správce. **Replace
gateway** (tlačítko ⇄ u zálohy): spárujte novou desku, zvolte „obnovit tuto zálohu na ni" a nová brána převezme
místo staré - její zařízení si ponechají ID, historii, pravidla, scény a klávesy Stream Decku; stará položka se
vyřadí.

### Restarty a obnova po pádu

*System → Restarts and recovery* (to není modul *Gateway health* z kap. 8g):

- **Týdenní restart** (výchozí vypnuto): ve vybrané dny v daný čas (místní, potřebuje hodiny), nikdy do hodiny
  od startu.
- **Hlídání spojení** (výchozí vypnuto): restartuje bránu, když síť (žádná adresa na Wi-Fi ani Ethernetu) nebo
  ZIGMon (spárováno, žádný podepsaný požadavek) chybí N minut; po každém restartu, který nepomohl, se čekání
  zdvojnásobí až na den, takže ZIGMon nedostupný celé dny nenutí bránu restartovat se pořád dokola.
- **Nouzový režim (safe mode)**: když poslední tři starty skončily pádem (panic, watchdog, brown-out) do minuty,
  brána nastartuje jen se sítí a webovým rozhraním - žádný modul neběží - a každá stránka řekne proč. Podívejte se
  do logu, vypněte nebo obnovte, co pád způsobilo, a pak *Restart normally*. Start, který vydrží minutu, počítadlo
  vynuluje; vyžádaný restart také.

ZIGMon: sekce `recovery` v *Configure*; hello hlásí `safe_mode`.

### Paměť

Vše výše si bere tabulky z PSRAM až po zapnutí (bigAlloc) a nic, když je vypnuté: GPIO ~4 KB, I2C ~3 KB, 1-Wire
~1,5 KB (vnitřní RAM), místní pravidla ~8 KB, stav víc sítí Wi-Fi ~0,5 KB, nahrávaná záloha až 96 KB (64 KB na
SLZB-06Mg26U) jen během obnovy a její JSON dvakrát tolik během čtení. Tabulky SLZB-06Mg26U jsou zmenšené
(`board::scaled`). Tyto moduly a funkce přidávají do obrazu asi 220 KB (1.3.0 se vším: 2,70 MB z 6 MB oddílu aplikace; SLZB-06Mg26U 2,87 MB i s firmwarem EFR32) a ~1 KB
vnitřní RAM (schránka místních událostí pro místní pravidla).

## 9. Sériová konzole (CLI)

115200 baudů, jeden příkaz na řádek; funguje Backspace, uvozovky `"..."` / `'...'` a `\`,
šipky se ignorují, Ctrl-C zahodí řádek. `help` vypíše vše.

| Příkaz | Co dělá |
|---|---|
| `help [příkaz]` | všechny příkazy |
| `status` | firmware, doba běhu, Wi-Fi, čas, párování, moduly |
| `wifi scan` / `wifi set <ssid> [heslo]` / `wifi forget` | Wi-Fi |
| `wifi static <ip> <maska> <brána> [dns]` / `wifi dhcp` | adresa |
| `wifi mode [off\|client\|sniffer]` | (1.3.0) režim Wi-Fi (oddíl 18); `wifi mode client` Wi-Fi vždy zase zapne |
| `wifisniff` / `wifisniff aps\|stations\|channels\|alerts` / `wifisniff on\|off` | (1.3.0) Wi-Fi sniffer |
| `hostname <jméno>` | mDNS `<jméno>.local` |
| `net` | co brána právě má a všechna nastavení sítě a času (kap. 8b) |
| `net dns auto` / `net dns <dns1> [dns2]` | DNS z DHCP / ručně (i s DHCP) |
| `net ntp <s1> [s2] [s3]` / `net ntp interval <min>` / `net ntp sync` | NTP servery, interval, synchronizovat hned |
| `net tz <POSIX>\|<Oblast/Město>\|list` | časové pásmo, např. `net tz Europe/Prague` |
| `net fmt 24h\|12h [dmy\|mdy\|ymd]` | formát času a data |
| `net txpower auto\|<dBm>` / `net powersave on\|off` / `net redirect on\|off` | rádio, úsporný režim, přesměrování :80 |
| `net test dns <host>` / `net test tcp <host> <port>` / `net test https <url>` / `net test ntp` / `net ping [ip]` | testy sítě (`net test last` zopakuje výsledek) |
| `mem` | interní RAM a PSRAM, alokátor mbedTLS, zásobníky úloh |
| `password` | heslo správce (dvakrát, zobrazuje `*`) |
| `webinit` | znovu otevře úvodní stránku hesla na 10 minut |
| `fingerprint` | otisk certifikátu SHA-256 |
| `pair` / `unpair` | kód pro párování / zapomenout ZIGMon |
| `time [unix]` | ukáže čas (UTC a místní) nebo ho nastaví (Unix sekundy) |
| `modules` | moduly (zapnuté i vypnuté), verze, entity |
| `<modul> on\|off` (`led enable\|disable`) | zapne nebo vypne modul (1.1.0) |
| `blesense list\|learn\|found\|add\|del\|scan` | BLE senzory (kap. 8d) |
| `blepresence list\|learn\|found\|add\|set\|del` | BLE přítomnost (kap. 8d) |
| `yeelock list` | zámky s baterií a posledním výsledkem |
| `yeelock add <jméno> <SN> <klíč>` / `yeelock key <id> <klíč>` / `yeelock del <id>` | správa zámků |
| `yeelock scan` | zámky `EL_*` v okolí (výsledek v logu) |
| `yeelock check <id>` | test dosahu a klíče (nikdy neodemkne) |
| `yeelock do <id> open\|unlock\|lock\|battery` | provést akci |
| `yeelock fetch <předvolba> <telefon>` / `yeelock import <SN>...\|all` | import z účtu Yeelock |
| `led info` | pin, režim, jas a barva LED |
| `led off\|status\|manual` | režim LED (výchozí `off`) |
| `led pin <gpio>` | datový pin LED: na desce S3 48 nebo 38, `-1` = bez LED |
| `led bright <1-255>` / `led color <barva>` | jas / ruční barva (a režim `manual`) |
| `led test [barva]` | 3 s červená, zelená, modrá, bílá (nebo jedna barva): je pin správně? |
| `led red info\|on\|off\|status\|identify` | druhá LED (obyčejná, na GPIO): nastavení, režim |
| `led red pin <gpio> [low]` | její GPIO (`-1` = žádná); `low` = svítí, když je pin LOW |
| `led red test` / `led red find` | 3 s blikání / rozbliká postupně každý povolený GPIO na 2 s, aby se LED našla (kap. 8a) |
| `identify [s]` | rozbliká LED bíle/azurově na s sekund (1–120, výchozí 10) |
| `ir info` / `ir on\|off` / `ir pins <vysílání> <příjem>` | (1.1.0) infračervený modul: stav, zapnutí/vypnutí, GPIO |
| `ir learn [stop]` / `ir send <tlačítko>` / `ir ac <jednotka> on\|off\|resend\|<režim>\|<°C>` | učení kódů (vypisuje sem), vyslání tlačítka, ovládání klimatizace |
| `rf433 info` / `rf433 on\|off` / `rf433 learn [stop]` | (1.1.0) modul 433 MHz |
| `rf433 send <p:bity:hodnota[:µs]>` / `rf433 add <id \| název \| druh \| kód...>` | jednou vyslat kód; ručně přidat kód |
| `eth` / `eth priority eth_first\|eth_only\|wifi` / `eth dhcp` / `eth static <ip> <maska> <brána> [dns1] [dns2]` / `eth dns auto\|<dns1> [dns2]` | Ethernet (W5500): stav, priorita sítě, adresa a DNS (kap. 16) |
| `board` / `board radio reset\|run` / `board rj45 on\|off` / `board link <gpio\|-1>` / `board eth <sck> <miso> <mosi> <cs> [int] [rst]` | profil desky, rádio, LED RJ45 a linky, piny W5500 (od příštího startu) |
| `log [error\|warn\|info\|debug]` | úroveň logu, poslední řádky |
| `fw` | firmware: běžící a druhý oddíl (verze, sestavení, platnost), probíhající aktualizace, zkušební běh, poslední výsledek, co nabízí ZIGMon |
| `fw rollback` | spustit firmware z druhého oddílu (na zkoušku, jako aktualizace) |
| `fw mark-valid` | potvrdit firmware na zkoušku hned |
| `fw github` | (1.1.0) aktualizace z GitHubu: zapnuto/vypnuto, zdroj, nejnovější viděná verze, poslední chyba |
| `fw github on` / `off` | zapnout/vypnout aktualizace z GitHubu (výchozí: vypnuto) |
| `fw github url <https://.../>` / `default` | složka s `firmware.json` (výchozí: repozitář ZIGMonu) |
| `fw github check` | podívat se na GitHub hned (výsledek ukáže `fw github`) |
| `fw github install [downgrade]` | nainstalovat nejnovější verzi z GitHubu (`downgrade` přijme i starší) |
| `reboot` | restart |
| `factory-reset` | smazat vše (ptá se dvakrát) |

### Konzole ve webovém rozhraní (1.3.2)

Brána bez USB kabelu po ruce (SLZB-06Mg26U na Ethernetu)? **Console** ve webovém rozhraní (v menu pod System) spouští tytéž
příkazy: napište řádek a stiskněte Enter, nebo klepněte na rychlý příkaz (`help`, `status`, `efr32radio status`,
`mem`). Šipky nahoru/dolů procházejí historii (drží se po dobu relace prohlížeče), Tab doplní název příkazu, Ctrl+L
smaže výstup, Copy ho zkopíruje. Jeden řádek po druhém; příkaz odpoví do 10 s (delší ukáže, co zatím vypsal), nejvýš
32 KB.

- `webinit` a `password` zůstávají na sériové konzoli (heslo se mění v System > Admin password); `yeelock fetch` je
  import z cloudu na stránce Yeelock. Klíče se ani tady nikdy neukážou celé (stejně jako ve zbytku webového rozhraní).
- `reboot`, `factory-reset` (i s heslem správce), `fw rollback`, `fw boot-other`, `fw github install`, `datafs on`,
  `wifi forget` a `unpair` chtějí nejdřív napsat potvrzovací slovo; odpověď přijde dřív, než se brána restartuje.
- Příkazy ani jejich výstup se nelogují (jen „console: a command ran (by admin)“) a řádek s heslem (`wifi set ...`)
  se zamaskuje a do historie se neuloží.
- Když příkaz neproběhne, odpověď řekne proč: nedostatek paměti (kolik bajtů chybělo), nebo že hlavní smyčka brány
  příkaz do 10 s nepřevzala (a čím byla zaneprázdněná, např. `busy: efr32radio`). Rozepsaný vstup na sériové konzoli
  (`password`) webový příkaz už nezdrží. Stav konzole a poslední chyba jsou na stránce System (karta Gateway).
- Když se nepoužívá, nestojí bránu nic: žádné dotazování, žádná úloha na pozadí; paměť příkazu se uvolní hned po
  odpovědi. API popisuje PROTOCOL.md, oddíl 11.12.

## 10. Tovární nastavení

```
zgw> factory-reset
zgw> factory-reset YES        (do 30 s)
```

nebo *Systém > Factory reset* na webu (napsat `FACTORY RESET` a heslo). Smaže celé NVS: Wi-Fi,
heslo, párování se ZIGMonem, nastavení všech modulů (všechny zámky a klíče) i certifikát a
restartuje se jako nová. V ZIGMonu bránu odeberte a spárujte znovu.

## 11. Řešení problémů

| Příznak | Příčina / řešení |
|---|---|
| Sériový monitor mlčí | Jiný USB port, než odpovídá *USB CDC On Boot* (kap. 2); rychlost 115200. |
| „Sketch too big“ | *Partition Scheme* **Custom** (kap. 2): použije partitions.csv projektu (2 × 6 MB pro aplikaci) a IDE pak povolí libovolnou velikost. Nad 6 MB se firmware do oddílu aplikace nevejde; obraz nad 3 MB po síti nevezme brána, která má ještě staré rozložení 3 MB – nejdřív ji převeďte (kap. 8c). |
| Chyby kompilace NimBLE (`getServices`, `getDevice`…) | Starý firmware 1.0.0 s NimBLE-Arduino 2.x – použijte tento firmware, umí 1.4.x i 2.x. |
| `httpd_req_async_handler_begin` neznámé | Velmi staré jádro: na začátek `gw_config.h` `#define GW_HTTPD_ASYNC 0`. |
| `esp_crt_bundle.h` chybí | Jádro bez balíku certifikátů: `#define GW_YEELOCK_CLOUD 0` v `yeelock_cloud.h` (ruční cesta zůstane). |
| Log: `mbedtls_ssl_setup returned -0x7F00`, `ESP_ERR_MBEDTLS_SSL_SETUP_FAILED`, `httpd_accept_conn: session creation failed`, nebo import z cloudu „ran out of memory for the TLS session“ | Došla interní RAM (-0x7F00 = `MBEDTLS_ERR_SSL_ALLOC_FAILED`). Zkontrolujte zapnutou PSRAM (*Tools > PSRAM: OPI PSRAM* u N16R8; řádek po startu říká „PSRAM found“), pak `mem`: „mbedTLS PSRAM first“ znamená, že TLS používá PSRAM. Zavřete další záložky s bránou, vypněte přesměrování :80 (`net redirect off`). Import z cloudu to po zavření webových relací jednou zkusí znovu. |
| Prohlížeč hlásí 431 | Moc cookies pro adresu brány: otevřete ji přes IP nebo v anonymním okně. |
| Web chce nejdřív heslo | 10 minut uplynulo: `password` nebo `webinit` v konzoli. |
| Zámek „not found“ | Mimo dosah nebo špatné S/N; probuďte zámek dotykem a dejte *Hledat*. |
| „could not connect“ | K zámku je připojený telefon s aplikací Yeelock – zavřete ji. |
| „Wrong sign key“ | Klíč nepatří k zámku (nebo byl zámek znovu přidán do účtu a klíč se změnil): naimportujte ho znovu. |
| „clock is not set“ | Bez NTP: spárujte ZIGMon (nastaví čas) nebo *Use this browser's time*. *Network > Network tests > NTP* (`net test ntp`) ukáže, zda projde UDP 123; zkuste jiný NTP server. |
| Import z cloudu: „does not resolve“ / „no connection“ / „certificate“ | *Network > Network tests*: DNS, TCP 443, pak HTTPS pro `api.yeeloc.com`. Selže DNS: nastavte ruční DNS (např. 1.1.1.1). Příznaky certifikátu „not yet valid / expired“: hodiny (test NTP). |
| Nastavení sítě se po minutě vrátilo | Safe apply: brána se s novým nastavením do 60 s nepřipojila (špatný router, maska, DNS?); vrátilo se předchozí. |
| ZIGMon hlásí změněný certifikát | Brána prošla továrním nastavením: spárujte znovu a porovnejte nový otisk. |
| RGB LED nesvítí | To je výchozí stav (režim `off`). Když nic neukáže ani `led test`, je LED na druhém pinu: `led pin 38` (nebo `48`) a znovu `led test` (kap. 8a). |
| Červená LED svítí pořád a nic ji nezhasne | Je to kontrolka napájení desky, zapojená na 3V3: žádný GPIO ji neovládá. `led red find` (nebo *Find the pin*) rozbliká každý povolený GPIO; když žádný z nich červenou LED nerozbliká, máte odpověď (kap. 8a). |
| Druhá LED svítí, když nemá, a naopak | Je zapojená obráceně (active-low): `led red pin <gpio> low`, nebo zaškrtněte *Active low* a uložte. |
| RGB LED po zapnutí svítí | Jen první okamžik – firmware ji hned zhasne. Když svítí dál, `led pin` ukazuje jiný pin než LED: nastavte správný. |
| Zámek chvíli trvá, než zareaguje | Viz *Proč zámek chvíli trvá* níže; *Last command* na kartě zámku ukáže, kam čas šel. |
| BLE senzor je „Waiting“ nebo „Unavailable“ | Zatím (nebo 15 min) neslyšen: je v dosahu (signál na kartě; -90 dBm a slabší ztrácí pakety)? LYWSD03MMC potřebuje firmware ATC/PVVX (kap. 8d); původní ukáže *Find sensors* jako „encrypted“. Modul musí být zapnutý. |
| Štítek skáče mezi „tady“ a „pryč“ | Zvyšte *Away after* nebo snižte *Here from* o 5 dB; štítky, které vysílají jen v pohybu, potřebují minuty. |
| Telefon nikdy není „tady“ | Jeho vlastní adresa se mění: přidejte ho přes *Add a phone* (BLE přítomnost, kap. 8d) – po jednom spárování se pozná podle klíče. Po továrním resetu telefonu spárujte znovu. |

**Proč zámek chvíli trvá.** Příkaz je BLE spojení, paket s časem, paket s příkazem a odpověď
zámku: obvykle 1–2 s, z toho nejvíc připojení. Od 1.1.0 si brána pamatuje adresu každého zámku
(po restartu nehledá), najde jeho charakteristiky přímo, pošle oba pakety hned za sebou, baterii
čte až po odpovědi (a nejvýš jednou za hodinu), během práce ukazuje „Connecting… / Sending… /
Waiting…“ a spojení drží *Stay connected* sekund (výchozí 20), takže druhý příkaz je ještě
rychlejší – stojí to zámek trochu baterie a aplikace Yeelock se mezitím nepřipojí; 0 = odpojit
hned. Karta zámku ukazuje, kam čas posledního příkazu šel (*Last command*: „connect 1240 ms,
send 35 ms, UNLOCK_CMP after 610 ms, total 1.9 s“), stejně tak log. První příkaz po přestěhování
zámku nebo se slabým signálem (-85 dBm a hůř) trvá déle: znovu hledá (až *Scan time*) a připojuje
se.

## 12. Bezpečnost

- Žádné tajemství se nikde nevypisuje celé – nanejvýš „set (..xy)“.
- NVS není ve výchozím stavu šifrované: kdo má desku v ruce, může klíče z flash přečíst. Bránu
  umístěte mimo dosah cizích, případně zapněte šifrování flash a NVS (ESP-IDF).
- Bránu nevystavujte do internetu (žádné přesměrování portů).

## 13. Jak napsat nový modul

Modul je jedna třída implementující `gw::Module` (`core_module.h`) v jednom novém souboru
`mod_<id>.cpp` a jeden řádek registrace v `ZigmonGateway.ino` (`registerModules()`). Popisuje
entity (`describe`), jejich stav (`stateOf`), přijímá příkazy (`command` – pomalou práci předá
jobu a odpoví 202), popisuje nastavení schématem (`settingsSchema` – web z něj sám vykreslí
formuláře, karty položek, sken, kontrolu i import) a může mít vlastní příkazy v konzoli.
Úplný příklad (relé na GPIO) a pravidla jsou v [`README.md`, kapitola 13](README.md#13-writing-a-new-module).
Od 1.1.0 dává jádro každému modulu vypínač: `begin()` jen načte nastavení, `start()` / `stop()`
modul spustí a zastaví (false = jen restartem), `enabledByDefault()` je false.

**Piny na ESP32-S3-N16R8:** **nepoužívejte GPIO 35, 36, 37** (obsazuje je octal PSRAM), ani
26–32 (flash), 19/20 (nativní USB), 43/44 (UART0 – konzole na portu COM); 0, 3, 45, 46 jsou
strapping piny. Volné: 1, 2, 4–18, 21, 38–42, 47, 48 (48 je na mnoha deskách RGB LED).

## 14. Vývoj a testy

```
esp32/tests/run.sh                 # stačí g++ (a python3, node pro kontrolu webu)
python3 tools/esp32-embed-web.py   # po úpravě web/: přegeneruje web_assets.h
python3 esp32/tests/webmock.py 8099   # web s falešnými daty na http://127.0.0.1:8099/
python3 esp32/tests/webmock.py 8099 fw-pending   # stránka Firmware: fw-receiving, fw-pending, fw-request, fw-none, fw-nota
python3 test/mockesp.py --image 1.0.4 /tmp/fw.bin  # falešný obraz firmwaru (hlavička, značka) na zkoušku nahrání
python3 esp32/tests/webmock.py 8099 ble   # (1.1.0) BLE senzory a přítomnost zapnuté („ble-empty“: zapnuté, prázdné)
python3 test/mockesp.py 20361 --fw110     # (1.1.0) falešná brána pro ZIGMon s vypínači modulů a BLE moduly
python3 esp32/tests/webmock.py 8099 fw-github   # (1.1.0) sekce Updates from GitHub („fw-github-error“: odmítnutý podpis)
```

`tests/test_ghupdate.cpp` (1.1.0) ověřuje Ed25519 proti podpisům z OpenSSL a vektoru z RFC 8032
(i pozměněné zprávy a podpisy), SHA-512, čtení `firmware.json`, adresu zdroje, verze a čip;
`run.sh` navíc kontroluje, že klíč zabudovaný v `core_ghlogic.cpp` je
`deploy/release-keys/zigmon-release-1.pub`.

## 14a. Vydávaný firmware (`esp32/dist/`)

`tools/build-firmware.sh` přeloží firmware tak, jak ho nese každé vydání, bez instalace čehokoli
do systému: připnutou verzi `arduino-cli` a vše potřebné uloží do cache mimo repozitář
(`$XDG_CACHE_HOME/zigmon-fw`, jinak `~/.cache/zigmon-fw`; jinam `ZIGMON_FW_CACHE`), přeloží
a zapíše `esp32/dist/` (jen poslední sestavení):

| Soubor | Co |
|---|---|
| `ZigmonGateway-<verze>-esp32s3.bin` | obraz aplikace pro OTA (co dá *Exportovat zkompilovaný binární soubor*), se značkou `ZGWFW1` |
| `ZigmonGateway-<verze>-esp32s3-slzb-06mg26u.bin` | totéž pro SLZB-06Mg26U; jeho značka končí `\|slzb-06mg26u\|` |
| `ZigmonGateway-<verze>-esp32s3-slzb-06mg26u-factory.bin` | jeho první nahrání přes USB-C od adresy 0x0: zavaděč, tabulka oddílů, boot_app0, aplikace (kap. 16) |
| `ZigmonGateway-<verze>.zip` | zdrojáky pro Arduino IDE: jedna složka `ZigmonGateway/` přesně se soubory `esp32/ZigmonGateway/`, nic navíc (ZIGMon ho prohlížeči dá jako `ZigmonGateway.zip`) |
| `firmware.json` | verze, protokol, každé sestavení (čip, soubor, velikost, SHA-256, čas, FQBN, nastavení desky), zdrojový balík, čím bylo sestaveno, `sources_sha256` (otisk zdrojáků) |
| `firmware.json.sig` | jeho podpis Ed25519 vydávacím klíčem, dělá ho `tools/make-release.sh` |

Připnuto: **arduino-cli 1.6.0**, **jádro esp32 3.3.13**, NimBLE-Arduino **2.6.0**, ArduinoJson
**7.4.3**, IRremoteESP8266 **2.9.0**, rc-switch **2.6.4**, SmartRC-CC1101-Driver-Lib **2.5.7**, RF24 **1.4.11**.
Deska: ESP32S3 Dev Module, QIO 80 MHz, 16 MB, *Custom* (`PartitionScheme=custom`), OPI PSRAM,
**USB CDC On Boot: Disabled** (po aktualizaci tímto obrazem je konzole na UART portu),
ostatní výchozí. Tabulka oddílů je `partitions.csv` projektu (2 × 6 MB pro aplikaci; sestavení
ověří, že ji vzalo); `PartitionScheme=custom` ji vezme a vlastní limit velikosti nemá (16 MB),
takže `tools/build-firmware.sh` sám odmítne obraz nad 6 MB, velikost oddílu, a nad 3 MB varuje (bez
chyby): brány se starým rozložením 2 × 3 MB ho po síti nevezmou a je potřeba je nejdřív převést (kap. 8c). SLZB-06Mg26U: totéž s *DIO 80MHz*, *QSPI PSRAM*, **USB CDC On Boot: Enabled**
(jediný port je USB-C) a `-DGW_BOARD=GW_BOARD_SLZB06MG26U`. V `firmware.json` má každé sestavení
`board` (`"generic"` nebo id profilu); `builds` drží obecná sestavení, jedno na čip (jak je čte
ZIGMon 5.60 a firmware 1.1.0), `board_builds` sestavení ostatních desek (ty starší čtenáři přeskočí).
`tools/build-firmware.sh --check` (a `tools/make-release.sh`, který jinak vydání
odmítne) ověří, že `esp32/dist/` je sestavení současných zdrojáků.

## 15. Poděkování

Znalost protokolu Yeelock (pakety, kódy notifikací, GATT charakteristiky, cloudové endpointy)
pochází z **[aso824/yeehack](https://github.com/aso824/yeehack)** (Apache-2.0) a z původního
reverse engineeringu **[cnrd/yeelock](https://github.com/cnrd/yeelock)**. Firmware je nezávislá
implementace v C++; viz [`NOTICE`](NOTICE).

## 16. SMLIGHT SLZB-06Mg26U (Ethernet, PoE)

SLZB-06Mg26U je koordinátor Zigbee: **ESP32-S3R2** (2 MB PSRAM quad, 16 MB flash), ethernetový čip
**WIZnet W5500** (napájení **PoE 802.3af** nebo **USB-C**) a rádio Zigbee **EFR32MG26**. S tímto
firmwarem je z něj brána ZIGMonu **na Ethernetu**: bez Zigbee (vaše Zigbee běží jinde); EFR32 je
držen v resetu – nebo ho modul EFR32 rádio zapojí jako druhé rádio (oddíl 17).

**Co funguje:** Ethernet (DHCP nebo pevná adresa, DNS, „nejdřív Ethernet“ s Wi-Fi jako zálohou,
nebo „jen Ethernet“ s vypnutým rádiem Wi-Fi), Wi-Fi, webové rozhraní, párování a podepsané API
ZIGMonu, aktualizace (ze ZIGMonu, z webu i z GitHubu – vždy jen obraz pro tuto desku), mDNS, všechny
BLE moduly (Yeelock, BLE senzory, BLE přítomnost), stavová LED (LED1) a LED linky (LED2), sériová
konzole na USB-C. **Co ne:** Zigbee (EFR32 se nepoužívá); **infračervené ovládání a 433 MHz** (i nRF24
modulu dálkových ovladačů světel) potřebují GPIO a deska **nemá volnou lištu GPIO** – tyto moduly jdou
zapnout, až když jim nastavíte piny, tj. na plošky, ke kterým jste připájeli dráty.

### Mapa pinů a odkud je

Shodují se na všech pinech: vlastní definice desky od SMLIGHT pro ESPHome, řada 06xU
([smlight-tech/slzb-esphome](https://github.com/smlight-tech/slzb-esphome), `hw_defs/06xu/r1_73.yaml`,
revize 1.73), a nezávislý firmware pro SLZB-06MU
([ostaninkf/slzb-06mu-bridge](https://github.com/ostaninkf/slzb-06mu-bridge), `main/board.h`, piny
přečtené z běžící desky přes JTAG a porovnané se souborem SMLIGHT). SLZB-06Mg26U patří do této řady
(stejná deska, jiný EFR32); přímo na tomto kusu ověřeno není, proto je **každý pin nastavení** (Systém >
Deska, příkaz `board`, sekce `board` ve ZIGMonu) – chybný pin opravíte bez nového překladu.

| GPIO | Co | Jistota |
|---|---|---|
| 42 / 41 / 39 | W5500 SCK / MISO / MOSI (SPI3, 20 MHz) | vysoká: oba zdroje |
| 2 / 38 / 40 | W5500 CS / INT / RST | vysoká |
| 46 | LED1, **svítí při LOW** (stav) | vysoká |
| 45 | LED2, **svítí při LOW** (zde: svítí, když má Ethernet linku) | vysoká |
| 1 | LED konektoru RJ45, zapnuté při LOW | vysoká |
| 0 | tlačítko = BOOT pin ESP32-S3 (režim stahování) | vysoká |
| 21 | RESET EFR32, aktivní v LOW (LOW = v resetu) | vysoká |
| 16 | BOOT EFR32, aktivní v LOW: necháno jako vstup | vysoká |
| 17 / 18 / 14 / 15 | UART EFR32: TX ESP / RX ESP / RTS / CTS | vysoká |
| 43 / 44 | I2C SCL / SDA (UART0 není vyveden) | střední: jen SMLIGHT |
| 4 / 5 | snímání CC1 / CC2 konektoru USB-C | střední: jen SMLIGHT |
| 47 | přepínač USB host/zařízení: nechán být | střední: jen SMLIGHT |
| 48 | průchod napájení PoE do USB: nechán být (proto zde žádná WS2812 na 48) | střední: jen SMLIGHT |

**UART EFR32 na této desce** (firmware 1.3.2): RX ESP32 (GPIO 18) <- **PA06**, TX ESP32 (GPIO 17) -> **PA05**,
CTS ESP32 (GPIO 15) <- **PB00**, RTS ESP32 (GPIO 14) -> **PB01** – USART0 EFR32 je zde TX PA06, RX PA05, CTS PB01, RTS PB00
(používají je vlastní obrazy SMLIGHT i Gecko bootloader; ZIGMon rádio je najde samo). Komunitní obrazy režimů rádia
(koordinátor Zigbee, router – i jeho varianta pro 64 dětí –, Thread RCP) jsou postavené z manifestů pro starší
**SLZB-06Mg26** s **TX PA05, RX PA06**: pro tuto desku prohozené. Brána pro ně otevře svůj UART obráceně – RX na GPIO 17,
TX na GPIO 18, RTS/CTS neřízené (router a RCP řízení toku nepoužívají, koordinátor softwarové) – a přepíná to jen
ve chvíli, kdy je EFR32 držen v resetu; bootloader (každá instalace) a ZIGMon rádio zůstávají na GPIO 17 TX / 18 RX.
Karta režimu rádia na stránce EFR32 to uvádí (*UART: image TX PA05 -> ESP GPIO 17 (swapped for this board)*),
GET /radio-mode jako `"uart"`.

### 1. Nejdřív zálohujte původní firmware SMLIGHT

Celou 16MB flash přes USB-C nástrojem [esptool](https://docs.espressif.com/projects/esptool/)
(`pip install esptool`, verze 4.8 nebo novější; verze 5 bere i `read-flash`). ESP32-S3 má vestavěný
USB-Serial/JTAG: port je `/dev/ttyACM0` (Linux), `/dev/cu.usbmodem*` (macOS), `COMx` (Windows).
esptool si desku do režimu stahování přepne sám; když se nepřipojí, viz krok 2.

```
esptool.py --chip esp32s3 --port /dev/ttyACM0 --baud 921600 flash_id
esptool.py --chip esp32s3 --port /dev/ttyACM0 --baud 921600 read_flash 0 0x1000000 slzb-06mg26u-original.bin
```

`flash_id` musí ukázat 16 MB. Soubor má přesně 16 777 216 bajtů; uschovejte ho (i kopii). Je v něm
firmware SMLIGHT, jeho nastavení i klíče sítě Zigbee z posledního použití EFR32.

**Obnovení** (deska jako z výroby):

```
esptool.py --chip esp32s3 --port /dev/ttyACM0 --baud 921600 write_flash 0 slzb-06mg26u-original.bin
```

Nebo webový flasher SMLIGHT (smlight.tech, *Flasher*: nahraje jejich aktuální firmware přes USB-C
v prohlížeči Chromium), pak aktualizace v jejich webovém rozhraní.

### 2. Režim stahování

Obvykle netřeba: esptool ESP32-S3 do ROM zavaděče přepne přes USB-C sám. Když se nepřipojí:
**odpojte** USB-C i síťový (PoE) kabel, **držte tlačítko** (GPIO 0 = BOOT), připojte **USB-C** a po
vteřině tlačítko pusťte. ROM zavaděč pak zůstane na USB až do dalšího resetu. Na tlačítko dosáhnete
otvorem v krabičce špendlíkem nebo kancelářskou sponkou.

### 3. Nahrání tohoto firmwaru

**Přes esptool** (bez Arduino IDE): v `esp32/dist/` je obraz pro první nahrání
`ZigmonGateway-<verze>-esp32s3-slzb-06mg26u-factory.bin` (zavaděč, tabulka oddílů, boot_app0
a aplikace, od adresy 0x0). Flash se nejdřív smaže: tabulka oddílů a nastavení SMLIGHT zmizí (máte je
v záloze).

```
esptool.py --chip esp32s3 --port /dev/ttyACM0 --baud 921600 erase_flash
esptool.py --chip esp32s3 --port /dev/ttyACM0 --baud 921600 write_flash --flash_mode dio --flash_size 16MB \
    0x0 ZigmonGateway-1.1.0-esp32s3-slzb-06mg26u-factory.bin
```

Další aktualizace už bez kabelu: ZIGMon, stránka Firmware nebo GitHub nahrají
`ZigmonGateway-<verze>-esp32s3-slzb-06mg26u.bin` (obraz pro OTA) – nikdy obecný, a obecná brána tento
nikdy nevezme (obě kontrolují značku obrazu, `...|slzb-06mg26u|`).

**Přes Arduino IDE:** v `gw_config.h` odkomentujte `#define GW_BOARD GW_BOARD_SLZB06MG26U`, pak
*Nástroje*: **ESP32S3 Dev Module**, *Flash Mode* **DIO 80MHz**, *Flash Size* **16MB (128Mb)**,
*Partition Scheme* **Custom** (použije partitions.csv projektu, 2 × 6 MB pro aplikaci), *PSRAM* **QSPI PSRAM**, *USB Mode*
**Hardware CDC and JTAG**, *USB CDC On Boot* **Enabled** (jediný sériový port je USB-C), napoprvé
*Erase All Flash Before Sketch Upload* **Enabled**, ostatní výchozí. Nahrát.

### 4. První start: Ethernet

Zapojte síťový kabel (switch nebo injektor PoE 802.3af desku napájí; bez PoE ji napájí USB-C). Bez
nastavené Wi-Fi platí výchozí priorita desky **nejdřív Ethernet**: adresu dostane z DHCP a je hned
dostupná – `https://zigmon-gw-xxxxxx.local/` nebo adresa, kterou ukáže router (LED2 svítí s linkou).
Stránka pro první heslo je otevřená 10 minut po startu (nebo heslo nastavte příkazem `password`
v sériovém monitoru na USB-C, 115200 Bd; `webinit` stránku otevře znovu). Přístupový bod (captive
portal) tento firmware nemá: bez kabelu vede cesta přes sériovou konzoli na USB-C (`eth`,
`wifi set ...`), stejně jako u každé desky.

- **Stránka Síť:** *Priorita sítě*: **nejdřív Ethernet** (Wi-Fi se připojí, jen když Ethernet nemá
  adresu 12 s, a odpojí se 10 s poté, co ji zase má), **jen Ethernet** (rádio Wi-Fi vypnuté: BLE má
  celý vzduch pro sebe), **jen Wi-Fi**. Vlastní adresa Ethernetu (DHCP nebo pevná) a DNS. Změna se
  nejdřív vyzkouší a zůstane, jen když má brána do 60 s zase adresu (na kterékoli síti).
- **Konzole:** `eth` (stav), `eth priority eth_first|eth_only|wifi`, `eth dhcp`,
  `eth static <ip> <maska> <brána> [dns1] [dns2]`, `eth dns auto|<dns1> [dns2]`; `board` (profil,
  rádio, piny), `board radio reset|run`, `board rj45 on|off`, `board link <gpio|-1>`,
  `board eth <sck> <miso> <mosi> <cs> [int] [rst]` (od příštího startu).
- **PoE:** 802.3af (třída 0–3, nejvýš asi 13 W; deska bere 1–2 W). USB-C i PoE mohou být zapojené
  současně: deska si napájení vybere sama (GPIO 48, který firmware nechává být). Na první nahrání
  stačí samotné USB-C.
- **Stavová LED** je LED1 (druhá LED modulu led, režim *status*: svítí, když je vše v pořádku, bliká
  bez sítě nebo při párování); LED2 ukazuje linku Ethernetu; LED konektoru RJ45 svítí (Systém > Deska
  je vypne).

### Plné využití hardwaru (1.3.0)

Ověřeno na skutečné SLZB-06Mg26U s 1.2.0 (nahráno přes webovou stránku SLZB OS, tedy s tabulkou oddílů SMLIGHT:
app0 a app1 po 6,3 MB, `spiffs` 3,4 MB, `coredump` 64 KB, `nvs` 20 KB): W5500 na pinech profilu (100 Mbit plný
duplex, DHCP), NTP, mDNS, HTTPS, 2 MB quad PSRAM (1,95 MB volných po startu), 154 KB volné vnitřní RAM, EFR32
držený v resetu na GPIO 21, skenování BLE (rozpoznané BTHome senzory Shelly, AirTagy, AirPods). 1.3.0 pak:

- **LED podle jmen**: stránka Status LED ukazuje **LED1 (status)** (GPIO 46, aktivní v nule: off / on / status /
  identify; výchozí status) a **LED2 (link)** (GPIO 45: *link* - svítí při linkce kabelu -, off, on, status,
  identify), a žádné nastavení WS2812 (deska ho nemá).
- **Tlačítko** (GPIO 0) jako vstup: oddíl 8g.
- **Datový oddíl**: `spiffs` SLZB OS (3,4 MB) se po zapnutí stane logem, schránkou událostí pro ZIGMon a místem
  pro kódy (oddíl 8g).
- **Skenování BLE dostane rádio** na Ethernetu (*Full radio time on Ethernet*) a stránka Síť navrhne **Ethernet
  only**, jakmile kabel hodinu vydrží bez výpadku (jen tip, nic se nemění samo): Wi-Fi je pak vypnuté.
- **Hlavička flash**: karta Storage ukazuje režim a takt flash tak, jak je nastavil zavaděč SMLIGHT (jeho vlastní
  hlavička obrazu): na této desce **DIO 80 MHz**, ne to, pro co je sestaven náš obraz.
- **Light remotes** mají ve výchozím stavu zapnutý BLE (nRF24 potřebuje piny, které deska nemá) a nezaberou žádný pin.
- **Záloha po síti**: celá flash jako soubor (oddíl 8g), když esptool přes USB-C vázne (USB-Serial/JTAG ESP32-S3 na
  některých počítačích s Windows, esptool issue 936).
- **SLZB OS ve druhém slotu**: stránka Firmware ho ukáže, dá stáhnout i spustit (oddíl 8g).

**EFR32MG26** zde zůstává v resetu; jeho použití jako druhého rádia je samostatná práce.

### Paměť (2 MB PSRAM)

(1.3.0) Sestavení: **asi 92 KB statické vnitřní RAM** (94 116 bajtů z 320 KB), obraz 2,39 MB. Naměřeno na desce s 1.2.0:
po startu 154 KB volné vnitřní RAM a 1,95 MB volné PSRAM. Nové tabulky 1.3.0 (větší tabulky BLE senzorů ~15 KB, datový
oddíl ~10 KB, stahování 4 KB) vezmou z PSRAM asi 30 KB; volných zůstává ~1,45 MB.

Sestavení: **asi 82 KB statické vnitřní RAM** (z 320 KB), obraz ~2,0 MB (z 6MB oddílu). Do PSRAM jde,
co je velké a málo používané; nejhorší případ (vše zapnuto): mbedTLS (tři relace HTTPS a jedna
odchozí) ~170 KB, buffery Wi-Fi a lwIP ~100 KB (s „jen Ethernet“ žádné), dokumenty JSON jednoho
požadavku ~40 KB, tělo požadavku (16KB kus OTA) a 4KB kus stahování z GitHubu ~20 KB, historie
událostí (zde 64 místo 128) a log ~60 KB, zásobníky úloh v PSRAM ~12 KB, tabulky zapnutých modulů
(seznamy učení BLE zde 16 / 24 místo 24 / 32) ~60 KB. Celkem asi **0,5 MB ze 2 MB**. Karta Paměť
na stránce Systém ukazuje skutečná čísla a varuje, když má sestavení méně PSRAM než deska (špatně
zvolené *Nástroje > PSRAM*).

### Co je potřeba ověřit na skutečné desce

Mapa pinů je z uvedených zdrojů; logika je otestovaná nativně a proti simulacím a oba obrazy jsou
přeložené. Na zařízení je třeba ověřit: start W5500 na těchto pinech, polaritu LED1 a LED linky,
klidný EFR32 v resetu, napájení PoE/USB-C s GPIO 47/48 ponechanými být, konzoli na USB-C a 2 MB PSRAM
QSPI. Příkazy `board` a `mem` v konzoli a stránka Systém ukážou, co firmware našel.

## 17. EFR32 jako druhé rádio (SLZB-06Mg26U, modul `efr32radio`)

> **Aktualizace firmwaru rádia (1.3.0):** viz oddíl 17.1 na konci této kapitoly.

**EFR32MG26** v SLZB-06Mg26U je výborné rádio 2,4 GHz (+20 dBm, citlivější přijímač než rádio ESP32).
Pokud stick nepoužíváte pro Zigbee, modul **EFR32 rádio** ho zapojí do práce s naším vlastním
firmwarem **ZIGMon radio** (`efr32/`, sestavený ze Simplicity SDK od Silicon Labs; žádné Zigbee, žádný
BLE stack, jen rádio):

- **Druhý přijímač BLE.** Každé reklamní vysílání BLE, které zachytí, jde tam, kam i to z ESP32: BLE
  senzory, BLE přítomnost, Najít v okolí, BLE u dálkových ovladačů světel. S vypnutou volbou *Ponechat
  vlastní BLE skenování ESP32* (výchozí) zůstane rádio ESP32 pro Wi-Fi a zámky Yeelock. Filtry (nejslabší
  RSSI, začátky adres, opakování) běží přímo na EFR32.
- **Vysílač BLE.** Příkazy pro BLE lampy jdou ven přes EFR32; volitelně maják (iBeacon, nebo BTHome
  s teplotou EFR32).
- **Ovladače Mi-Light a XN297 bez nRF24L01+.** Jeho surové rádio GFSK (250 kb/s, 1 a 2 Mb/s) je
  2,4GHz rádiem modulu dálkových ovladačů světel (*2,4GHz rádio: EFR32*, na této desce výchozí):
  klonování, párování, sniffer, naučené klávesy – stejně jako s nRF24.
- **Stránka spektra 2,4 GHz.** Prochází 2400–2483 MHz po 1 nebo 2 MHz: živý sloupcový graf s drženou
  špičkou, vyznačené kanály Wi-Fi 1/6/11 a kanály Zigbee, vodopád, nejtišší kanál Zigbee a nejtišší
  z Wi-Fi 1/6/11 – pro volbu kanálu vaší Wi-Fi a sítě Zigbee. ZIGMon dostane šum každého kanálu
  Zigbee jako senzor (`efr32radio.noise_11` .. `noise_26`), stav a teplotu EFR32.

Vypnutý modul (výchozí) nechává EFR32 **držený v resetu** jako dosud.

**Instalace ZIGMon radio** (jednou): stránka *EFR32 rádio* → zapnout. Najde firmware Zigbee od SMLIGHT
(„Jiný firmware“) a čip opět drží v resetu. V kartě *Firmware* napište **REPLACE** a stiskněte
**Install ZIGMon radio** (obraz ~80 KB je součástí firmwaru brány). Jde přes vlastní Gecko bootloader
EFR32 (XMODEM, ~10 s), EFR32 se restartuje a stránka ukáže *ZIGMon radio* s verzí, teplotou a nalezenými
piny UART. Konzole: `efr32radio on`, `efr32radio install zigmon REPLACE`, `efr32radio` (stav).

**Zpět na Zigbee:** stáhněte od SMLIGHT firmware koordinátoru Zigbee pro SLZB-06Mg26 (soubor `.gbl`,
EFR32MG26; smlight.tech – webový flasher / seznam firmwarů) a na stránce *EFR32 rádio* stiskněte
**Restore Zigbee firmware**, vyberte soubor a napište REPLACE. Pak modul vypněte (čip je v resetu; pro
Zigbee nastavte Systém → Deska → rádio *run*, nebo nahrajte zpět firmware ESP32 od SMLIGHT). ZIGMon ten
soubor stáhnout neumí: nenašli jsme stálou veřejnou adresu, kterou by firmware mohl ověřit.

**Rizika: nízká.** Zapisuje se jen oblast aplikace ve flash EFR32, **nikdy jeho bootloader** (`.gbl`
s aktualizací bootloaderu či Secure Engine, nebo zapisující pod 0x08006000, se odmítne). Bootloader
nastartuje vždy, když brána drží při resetu BOOT v nule, ať je aplikace jakákoli – `.gbl` jde tedy vždy
nahrát znovu, i nástroji SMLIGHT. ESP32 nikdy nebudí linku, kterou může budit EFR32 (hledání pinů budí
linky TX a RTS EFR32 jen tehdy, když jsou volné).

**Co není ověřeno na skutečné desce** (kód je testován nativně a proti simulátorům, podrobnosti
v `efr32/README.md`): piny UART na straně EFR32 (hledají se za běhu, PROTOCOL.md 14.2), zda bootloader
SMLIGHT přijme nepodepsaný `.gbl` (komunitní buildy jsou nepodepsané a na sticky SMLIGHT se instalují;
bootloader vyžadující podpis ho odmítne a nic se nezapíše), krystal 39 MHz, PHY GFSK se skutečnými
ovladači Mi-Light/XN297, kalibrace RSSI spektra.

**Postup na skutečné desce, od nejbezpečnějšího:**
1. Zálohujte ESP32 (oddíl 16, krok 1). Zapněte modul: stránka má ukázat *Jiný firmware: Zigbee NCP
   (EmberZNet, EZSP/ASH)* – jen čtení, nic se nezapisuje.
2. *Bootloader version*: má ukázat `Gecko bootloader 2.x`. Pokud ne, skončete a pošlete log.
3. Nainstalujte ZIGMon radio. Do ~15 s se má objevit *ZIGMon radio* a piny UART. Když ho bootloader
   odmítne, ohlásí chybu a firmware Zigbee zůstane.
4. Zapněte BLE senzory / přítomnost: jejich vysílání teď chodí (*BLE: N adverts to the scanner*).
5. Zapněte *Spectrum*: kanály Wi-Fi vašich přístupových bodů mají vystoupit.
6. Dálkové ovladače světel, *2,4GHz rádio: EFR32*: Detect s vaším ovladačem Mi-Light.
7. Obnovte Zigbee (výše) a ověřte, že cesta zpět funguje.

### 17.1 Aktualizace firmwaru rádia (1.3.0)

Stránka *EFR32 rádio* má kartu **Radio firmware** – dvojče stránky Firmware brány:

- **Co běží** (ZIGMon radio a jeho verze, nebo *Zigbee NCP* / *unknown*) a **verze obsažená ve firmwaru brány**
  (je vždy po ruce): *Install* / *Install again* / *Downgrade to …* (starší verze jen po potvrzení).
- **Aktualizace ze ZIGMonu:** obrazy rádia z úložiště firmwaru v ZIGMonu, nabídnuté této bráně; *Install* požádá
  ZIGMon, který ji nainstaluje, pokud povoluje žádosti o instalaci od bran (stejně jako u firmwaru brány).
- **Z GitHubu:** *Check GitHub* / *Install* – stejný přepínač jako u firmwaru brány (*Firmware → Updates from
  GitHub*, ve výchozím stavu vypnuto), stejný podepsaný `firmware.json` (jeho `radio_builds`), vše ověřeno dřív,
  než se cokoli odešle do EFR32.
- **Nahrát .gbl** (jako dosud): ZIGMon radio, nebo Zigbee od SMLIGHT pro návrat (s napsaným REPLACE).

**Pojistka.** EFR32 má jen jedno místo pro aplikaci. Brána si proto drží obraz, který běžel předtím (poslední
ZIGMon radio, které nainstalovala – v paměti a se zapnutým datovým oddílem i přes restart; jinak ten vestavěný).
Po instalaci ZIGMon radio restartuje EFR32 a do 6 s čeká odpověď s novou verzí; když nepřijde, zapíše zpět ten
předchozí a řekne to (*Not installed, the one before is back*).

**Ze ZIGMonu** (Nastavení → Zařízení → ESP32 brány → Firmware): úložiště má tabulku **Radio firmware**. *Get
latest from GitHub* přinese obraz rádia spolu s firmwarem brány (vestavěná položka, příště nahrazena novější;
ručně nahraný obraz se nikdy nemění), soubor `.gbl` ZIGMon radio lze přetáhnout do úložiště, *Update radios…*
pošle obraz jedné, několika nebo všem branám SLZB-06Mg26U (jen jim; jejich modul EFR32 rádio musí být zapnutý),
s průběhem, zrušením a potvrzením downgradu, a *Automatic radio firmware updates* v okně automatických
aktualizací (vlastní přepínač, ve výchozím stavu vypnuto).

**Diagnostika** (karta *Diagnostics*): *Link test* (50 pingů přes UART a jejich doby odezvy) a *Radio self-test*
(1 s příjmu na 2440 MHz – platné vzorky RSSI, minimum a maximum – a pak jedno reklamní vysílání a jeho TX done).
Stavová karta ukazuje nastavení rádia (*RAIL up*, RF cestu, stav, krok, který selhal, a poslední chybu RAIL – jménem:
volání RAIL a jeho stav rozepsaný, např. *RAIL_StartRx invalid parameter (0x21)*),
*Received* (pakety, chyby CRC, odfiltrované, opakování, předané dál, události rádia) a čítače spojení, kde jsou
dotazy během startu EFR32 počítány zvlášť. Nastavení *RF path* volí druhý 2,4GHz port EFR32.

### 17.2 Režimy rádia: koordinátor Zigbee, router Zigbee, Thread RCP

Na stránce *EFR32 radio* je karta **Radio mode** (režim rádia). Kromě ZIGMon radio může EFR32 běžet jako:

- **Koordinátor Zigbee (EmberZNet NCP)** pro Zigbee2MQTT nebo ZHA. Brána přemostí UART koordinátoru (115200 Bd,
  softwarové řízení toku) na **TCP port 6638**, stejně jako SLZB OS. V Zigbee2MQTT:

  ```yaml
  serial:
    port: tcp://<adresa brány>:6638
    adapter: ember
  ```
  (ZHA: rádio „EZSP“, cesta `socket://<adresa>:6638`.)
- **Router Zigbee (EmberZNet)**: stick se sám připojí do vaší sítě Zigbee a rozšíří ji; nic se nepřemosťuje. Brána
  mluví s konzolí routeru (115200, bez echa): po startu se zeptá `version` a karta **Zigbee router** ukazuje, co router
  řekne – připojen/nepřipojen, Node ID, EUI64, PAN ID, rozšířené PAN ID, kanál, vysílací výkon, rodiče, **děti** (EUI64,
  Node ID, typ; N z velikosti tabulky) a **sousedy** s LQI, čítače a co sám vypsal. Čte se každých 45 s, dokud je stránka
  otevřená, a po každé akci. Tlačítka: **Join a network** (připojení do sítě; nejdřív povolte připojování v Zigbee2MQTT /
  ZHA – bez sítě to router zkouší i sám každých 15 s), **Identify** (LED 10 s bliká), **Restart router** (pulz na RESET,
  brána běží dál), **Leave network…** (napište LEAVE) a pole **konzole** (jeden řádek do CLI routeru; odpověď jen na
  stránce, nikdy do logu). Router, jehož konzole neodpoví, se ukáže jako *assumed* (předpokládá se, že běží). (Do opravy
  v 1.3.0 posílala brána prázdný řádek, na který CLI bez echa neodpoví vůbec nic – proto byl každý router jen „assumed“.)
- **Thread RCP (OpenThread)** pro border router OpenThread na jiném počítači, přemostěný na **TCP 6639** (460800 Bd). Na
  počítači: `socat -d pty,raw,echo=0,link=/tmp/ttyEFR32 tcp:<brána>:6639` a pak `otbr-agent -I wpan0 -B eth0
  'spinel+hdlc+uart:///tmp/ttyEFR32?uart-baudrate=460800'` (karta ukáže tyto řádky se správnou adresou).

V těchto režimech jsou BLE příjem a vysílání EFR32, 2,4GHz ovladače i spektrum **vypnuté** (patří ZIGMon radio); BLE
senzory a přítomnost převezme vlastní BLE sken ESP32.

**Stránka se řídí režimem.** Hlavička (*Radio mode*) ukazuje režim, jeho stav (běží / předpokládá se / neodpovídá), co
běží, obraz (např. *EmberZNet router 8.0.3.0* – z připíchnutí nebo z názvu nahraného souboru), čip a bootloader, a je v ní
přepínač. Pod ní jen to, co k režimu patří: ZIGMon radio – stav, test linky a autotest rádia, spektrum; router – karty
výše; koordinátor / RCP – karta **mostu** (adresa s kopírováním, klient s portem a od kdy, poslední provoz oběma směry,
bajty, zahozené, znovupřipojení, odmítnutí, řízení toku, co NCP / RCP odpověděl, řádky pro Zigbee2MQTT a cesta pro ZHA,
nebo řádky socat / otbr-agent a tip pro doplněk OTBR v HA, **Restart radio**; prázdný seznam povolených klientů je vidět
červeně). Dokud je k mostu připojen klient, brána s rádiem nemluví. Karta *Radio firmware* ukazuje obraz režimu, jeho
připíchnutí v podepsaném vydání (u routeru i druhé sestavení zvlášť), *Install again…* a *Check pinned images*; ZIGMon radio je o jedno *Switch…* dál (žádné
varování „není ZIGMon radio“ v režimu, který jste si vybrali). **Nastavení** jsou seskupená a ukazují se jen pro daný
režim (ZIGMon radio: BLE příjem, vysílání a ovladače, spektrum, rádio, beacon; koordinátor: most s portem 6638; RCP: most
s portem 6639; router: nic – kanál, síť i výkon si určuje sám); nastavení ostatních režimů zůstávají uložená, schovaná pod
*Settings of other modes*.

**Dvě sestavení routeru.** Vydání připíchne (podepsaný `firmware.json`, `radio_third_party`) standardní router
EmberZNet 8.0.3.0 (6 koncových zařízení jako dětí) i ZIGMon sestavení `slzb06Mg26_zigbee_router_64children_8.0.3.0_115200.gbl`
s **64 dětmi** (`"variant":"64children"`). *Switch…* / *Install again…* u Zigbee routeru pak nabídne **Standard (6
end-device children)** nebo **64 children (ZIGMon build)** (nainstalované označené); obraz se stáhne z GitHubu, ověří se
podpis, velikost i SHA-256. Stránka ukáže, které běží (*EmberZNet router 8.0.3.0 (64 children)*), a aktualizaci nabídne
jen v rámci stejného sestavení – 64 dětí nikdy nevymění za standard. ZIGMon totéž: *Get latest from GitHub* stáhne obě,
dialog přepnutí má volbu *Build* (bráně, jejíž hello říká `radio_mode_variants`).

**Most je ve výchozím stavu zavřený.** Nikdo se nepřipojí, dokud do nastavení *Bridge: allowed clients* (nastavení modulu
nebo Konfigurace v ZIGMonu) nezadáte adresu klienta (adresy nebo sítě: `192.168.1.20, 10.0.0.0/24`). *Bridge: only over
Ethernet* odmítne spojení přicházející přes Wi-Fi. Vždy jen jeden klient: znovu připojený Zigbee2MQTT hned převezme své
staré spojení. Karta ukazuje klienta, přenesené bajty oběma směry, zahozené bajty, odmítnutí a XON/XOFF; **Reset radio**
krátce stáhne linku RESET EFR32 (GPIO 21), klient zůstane připojený.

**Přepnutí** (*Switch…* u režimu, napište REPLACE) nahraje obraz režimu přes bootloader Gecko. Koordinátor pak musí do 6 s
odpovědět jako NCP (ASH), RCP jako RCP (Spinel), jinak se vrátí ZIGMon radio. Přepnutí z koordinátoru **zastaví vaši síť
Zigbee** (její klíče jsou ve flash NCP: nejdřív zálohujte koordinátor v Zigbee2MQTT a při návratu použijte obraz stejné
řady). Obrazy:

- **ZIGMon radio**: je vestavěný.
- **EmberZNet NCP / router, OpenThread RCP**: stacky Silicon Labs, které **ZIGMon nesestavuje**. Vydání s sebou nese
  komunitní buildy darkxst/silabs-firmware-builder (větev SiSDK, Simplicity SDK 2024.6.3) pro SLZB-06Mg26 v `esp32/dist/`,
  beze změny, s velikostí a SHA-256 v podepsaném `firmware.json` (efr32/README.md, „Radio modes“; licence v
  `esp32/dist/efr32-third-party-NOTICE.txt`):

  | Režim | Obraz | UART |
  |---|---|---|
  | Koordinátor Zigbee | `slzb06Mg26_zigbee_ncp_8.0.3.0_sw_flow_115200.gbl` (EmberZNet 8.0.3 NCP) | 115200, XON/XOFF |
  | Router Zigbee | `slzb06Mg26_zigbee_router_8.0.3.0_115200.gbl` (EmberZNet 8.0.3) | 115200 |
  | Thread RCP | `slzb06Mg26_openthread_rcp_2.5.3.0_GitHub-1fceb225b_gsdk_2024.6.3_460800.gbl` (OpenThread 2.5.3.0) | 460800, bez řízení toku |

  Odkud ho přepnutí vezme: **Pinned in the signed release** – se zapnutými *Updates from GitHub* si ho brána stáhne ze
  svého zdroje na GitHubu (vedle `firmware.json`) a nainstaluje jen tehdy, je-li to přesně ten soubor a druh obrazu sedí na
  režim; nebo ze ZIGMonu **From ZIGMon's repository** – *Get latest from GitHub* na kartě Firmware v ZIGMonu je stáhne
  také (jako rádiové obrazy jen pro SLZB-06Mg26U) a ZIGMon pošle obraz daného režimu bráně (ta pak internet nepotřebuje).
  Jiný `.gbl` (firmware koordinátoru od SMLIGHT pro SLZB-06Mg26 ze smlight.tech, jiný build) se **nahraje** na stránce;
  i u něj se kontroluje druh (aplikace Zigbee pro režimy Zigbee, Thread pro RCP).
- *Already installed* bráně jen řekne režim (nic se nezapisuje), např. po nahrání nástroji SMLIGHT.

**Krok za krokem: SLZB jako koordinátor pro Zigbee2MQTT.** (1) Má-li Zigbee2MQTT síť na jiném adaptéru, zazálohujte ho;
(2) na kartě brány v ZIGMonu (nebo na stránce EFR32 radio) *Switch mode…* → *Zigbee coordinator*, obraz *From ZIGMon's
repository* (nebo *Pinned in the signed release*), napište REPLACE; (3) počkejte na *runs* – NCP odpověděl ASH na 115200
se softwarovým řízením toku; když do 6 s neodpoví, vrátí se ZIGMon radio a *Last switch* to řekne; (4) zadejte počítač se
Zigbee2MQTT do *Bridge: allowed clients* (nebo *Allow ZIGMon's host*, běží-li vedle ZIGMonu); (5) v `configuration.yaml`
Zigbee2MQTT: `serial: {port: tcp://<brána>:6638, adapter: ember}` (karta ukáže řádky se správnou adresou a tlačítkem pro
kopírování). **Thread RCP** stejně (*Thread RCP*, pak dva řádky pro border router z karty; RCP musí odpovědět Spinel na
460800). **Router**: *Zigbee router*, pak ve své síti Zigbee povolte připojení (nebo *Join a network* na kartě routeru);
karta ukáže síť, děti a sousedy, jakmile odpoví jeho konzole, jinak *assumed*.

**Poznámky.** Tyto komunitní buildy **ZIGMon na této desce netestoval** (nastavení pro desku pocházejí z manifestů
builderu pro SLZB-06Mg26: USART0 na PA05/PA06, krystal 39 MHz). Přepnutí nikdy nepřepisuje **bootloader Gecko** v EFR32,
takže se vždy můžete vrátit: *Switch mode…* → *ZIGMon radio* (vestavěný), nebo k firmwaru od SMLIGHT (nahraný, nebo
flasherem SMLIGHT).

CLI: `efr32radio mode`, `efr32radio mode zigmon REPLACE`, `efr32radio mode zigbee_ncp REPLACE` (připíchnutý obraz),
`efr32radio reset`. Podrobnosti a API pro ZIGMon jsou v PROTOCOL.md 14.8.

V ZIGMonu (Nastavení → Zařízení → Brány ESP32) karta brány ukazuje režim rádia, u koordinátoru a RCP adresu mostu
s tlačítkem pro kopírování, nastavení pro Zigbee2MQTT, klienta a čítače; režim přepne správce z karty nebo z Konfigurace
(EFR32 radio) po napsání REPLACE. *Allow ZIGMon's host* přidá do povolených klientů adresu, ze které ZIGMon bránu vidí.
Obrazy režimů z repozitáře ZIGMonu (karta Firmware → *Radio mode images*) se nabízejí jen bránám SLZB-06Mg26U s firmwarem,
který je od ZIGMonu přijme; jsou i v plné záloze (`esp_firmware`).

**Co je potřeba ověřit na desce:** obrazy NCP/RCP/routeru na tomto sticku, Zigbee2MQTT přes most pod zátěží (nativní testy
protlačí pumpou 300 KB se zasekávajícím se klientem bez ztráty; skutečný UART a lwIP se tu netestují) a výzvu konzole routeru.

### 17.3 Submoduly rádia ZIGMon (firmware 1.5.0, ZIGMon radio 1.1.0, ZIGMon 5.76)

Pod **EFR32 rádiem** je šest submodulů. V menu jsou odsazené pod ním a na jeho stránce mají vlastní karty.
Zapínají se stejně jako ostatní moduly, ale **jen když je EFR32 rádio zapnuté**. Všechny jsou ve výchozím
stavu vypnuté. Potřebují ZIGMon radio **1.1.0**; se starším firmwarem rádia stránka řekne, co chybí, a nabídne
aktualizaci.

- **Zigbee monitor** (`zbmon`) – pasivně poslouchá kanál vaší sítě Zigbee. Čte jen hlavičky rámců, nikdy obsah
  ani klíče. Ukazuje zařízení, která slyší (naučená, pojmenovaná, neznámá), provoz za minutu, obsazenost vzduchu,
  otevřenou síť pro párování, konflikt PAN ID a „bouři“ (zařízení se pořád připojuje znovu). Kanál sítě umí
  najít sám. Záznam se dá stáhnout pro Wireshark (PCAP).
- **Hlídač rušení** (`rfguard`) – měří hluk a obsazenost kanálů proti naučenému normálu. Hlásí rušení na kanálu
  Zigbee, rušičku přes celé pásmo a navrhne tišší kanál.
- **Green Power** (`gpower`) – bezbateriové vypínače Zigbee Green Power (Philips Hue Tap, Friends of Hue).
  Párování stiskem, klíč zařízení (AES-CCM*); tlačítka jsou události pro pravidla, aplikaci a Stream Deck.
  Klíč je tajný: v záloze zapečetěný, zobrazí se jen jeho poslední 2 znaky a po odeslání se ze stránky smaže.
- **BLE s dlouhým dosahem** (`blelr`) – rozšířené reklamy BLE 5 a vysílání v režimu coded PHY (long range),
  které ESP32 neslyší. Jdou do stejného BLE skenování jako ostatní.
- **Historie rádia** (`radiohist`) – hluk, obsazenost a provoz každého kanálu za 24 h a 7 dní jako teplotní
  mapa; export do CSV.
- **Test dosahu** (`rangetest`) – dvě brány si posílají testovací rámce (vlastní PAN 0x5A47, ne do sítě Zigbee).
  Ukáže ztráty, RSSI a LQI oběma směry. Na druhé bráně zvolte *Odpovídat*.

ZIGMon z nich dělá **upozornění**: rušička, rušení, nové zařízení Zigbee, otevřená síť, konflikt PAN ID, bouře
(Nastavení → Upozornění, „radio alerts“, ve výchozím stavu zapnuto). Desktopová aplikace má v přehledu skupinu
**Zigbee & radio** a okno bran kartu rádia; Stream Deck má klávesu **Zigbee & radio**.

**ZIGMon radio 1.1.1** (firmware brány 1.5.1) si pamatuje, proč skončil jeho předchozí běh: pád (adresa, registry chyby) nebo
hlídací časovač (watchdog), který po 0,75 s zapíše, kde se rádio zaseklo a co právě dělalo. Brána to zapíše do logu („ZIGMon
radio 1.1.1 restarted after …“) a stránka EFR32 radio to ukáže jako *Last crash*. Log na stránce System si prohlížeč drží
déle (až 3000 řádků, jen v prohlížeči; *Save log* ho uloží do souboru) a řádky se už nezkracují na 120 znaků (s PSRAM až 224).

**Firmware brány 1.7.0** (ZIGMon 5.80.0): **podpora ESP32-C5 a desky Waveshare ESP32-C5-WIFI6-KIT (N16R8).** Brána běží i na ESP32-C5 (Wi-Fi 6 na 2,4 i 5 GHz, BLE 5) a umí na něm všechno jako na S3: moduly, BLE, Wi-Fi sniffer, Ethernet přes W5500, aktualizace přes ZIGMon i z GitHubu (podepsané, kontroluje se čip i deska), zálohy, konfiguraci z ZIGMonu, události. Vycházejí dvě sestavení: obecné `esp32c5` a `esp32c5-ws-c5-wifi6-kit` pro desku Waveshare, které podle schématu desky zná její **RGB LED na GPIO27** (stavová LED, tichý režim ji zhasne), **tlačítko BOOT na GPIO28** (tlačítko brány) a **napětí baterie na GPIO6** (nový senzor *Gateway battery* v modulu Health: napětí a nabití v %). Dvě červené LED na desce (napájení a nabíjení) jsou zapojené napevno na napájení a nabíječku, žádný pin na ně nedosáhne - stránka LEDs to u tichého režimu napíše. Piny, které deska používá (6, 11-14) a které čip nedovolí (strapping 2, 3, 25-28, flash a PSRAM 15-22), brána žádnému modulu nedá. **Zdroj pro Arduino IDE** (*Download source for Arduino IDE*) má teď složku pro každý hardware - `ESP32-S3-N16R8`, `SMLIGHT-SLZB-06Mg26U`, `Waveshare-ESP32-C5-WIFI6-KIT`, `ESP32-C5-N16R8` - v každé projekt `ZigmonGateway` s už nastavenou deskou a soubor `ARDUINO-IDE.txt` s nastavením menu Tools. **Zařízení cizích sítí:** síť, jejíž zařízení vysílají ze své dlouhé (IEEE) adresy - hlavně **Thread** (Matter: Apple TV / HomePod, Google Nest, IKEA Dirigera) - se ukazovala s 0 zařízeními. Teď jsou její zařízení vidět (pod IEEE adresou) a *Networks around* u sítě napíše, jestli je to **Thread** nebo **Zigbee**. Thread je šifrovaný a není to Zigbee, takže z něj je vidět jen zařízení, jejich signál a provoz. Dlaždice *Devices* počítá dál jen tvoje zařízení a připíše, kolik je slyšet zařízení cizích sítí (proto u filtru *All* bylo o jedno víc). Po *Survey now* se rádio nejdřív vrátí na tvůj kanál a až po celém kroku jde automatický průzkum na další kanál (dřív pokračoval hned a tvou síť tak déle neslyšel). **Průzkum sítí v Zigbee monitoru** zapíše do logu brány za každý kanál řádek (`survey: channel 20: 412 frames heard (3 bad FCS, 0 beacons), PAN 0x1a2b`): kolik rámců rádio na kanálu vůbec slyšelo a jaké sítě. Když jsou okolní sítě tiché, zapni *Ask on each channel*: brána na každém kanálu jednou pošle standardní žádost o beacon a odpoví routery všech sítí v dosahu. První nahrání do desky Waveshare: soubor `...-esp32c5-ws-c5-wifi6-kit-factory.bin` na adresu 0x0 přes USB-C označené UART (podrobně esp32/README.md, kapitola 20). **Tichý režim na SLZB-06Mg26U:** LED1 a LED2 na boku (GPIO46 a GPIO45) svítily i v tichém režimu, když byl modul LED vypnutý nebo link LED nastavená na žádnou. Brána tehdy pin pustila jako vstup. Na SLZB jsou to ale strapping piny s pull-downem a LED svítí při nízké úrovni, takže uvolněný pin LED rozsvítil naplno. Teď brána tyto piny drží jako výstup ve zhasnuté úrovni. Krátce při startu a restartu brány se LED ještě rozsvítí, to firmware neovlivní. Náš firmware rádia EFR32 žádnou LED neovládá.

**Firmware brány 1.7.3** (ZIGMon 5.82.0): **nastavení přes USB a identifikace jako přepínač.**
- **Po nahrání firmwaru** průvodce najde konzoli brány i tehdy, když se port po restartu chvíli nedá otevřít (převodník CH343 na desce Waveshare). Pak v jednom formuláři nastavíte jméno v ZIGMonu, hostname, Wi-Fi ze skenu nebo skrytou síť zadanou ručně, adresu přes DHCP nebo statickou (adresa, maska, router, DNS), heslo správce a jestli ji rovnou přidat do ZIGMonu. *Apply* provede jen to, co se změnilo, krok po kroku; když některý krok selže, předchozí zůstanou a formulář se vrátí s vyplněnými hodnotami.
- **Set up over USB** (vedle *Flash a new ESP*): pro ESP, na kterém už brána běží. Port se otevře bez restartu a průvodce ukáže, co brána hlásí a co je potřeba: chybí heslo, síť, párování se ZIGMonem nebo je venku novější firmware. **Update over USB** zapíše nový firmware a ponechá všechna nastavení. *Ask it* vypíše stav, síť, moduly, paměť, log, poslední pád nebo cokoli dalšího napíšete.
- **Identify** brána rozbliká naplno (RGB LED na S3 a C5, boční LED na SLZB, i v tichém režimu a i s vypnutým modulem LED), dokud ho znovu nevypnete, nejdéle 4 minuty. Tlačítko je na dlaždicích bran vedle *Web page*, nahoře v detailu brány a nahoře na přehledu webu brány.
- **Aktualizace přes síť** při přerušeném spojení (např. když je otevřený web brány) kus firmwaru pošle znovu, místo aby skončila chybou.

**Firmware brány 1.7.2** (ZIGMon 5.81.0): **nové ESP se nahraje přímo ze ZIGMonu přes USB.** V ZIGMonu *Nastavení → Devices → Flash a new ESP* (vedle *Add gateway* a na kartě Firmware). Stačí ESP připojit kabelem k počítači a ZIGMon do něj z Chrome nebo Edge (Web Serial; Firefox, Safari a telefony to neumí) nahraje firmware brány. Průvodce má šest kroků:
- **Připojení:** prohlížeč nabídne port, ESP odpoví ze svého zavaděče. Když neodpovídá, podržte BOOT, stiskněte RESET a pusťte BOOT.
- **Deska:** průvodce přečte čip, revizi, MAC, velikost flash a USB převodník. Nabídne desky pro daný čip a pravděpodobnou označí. ESP32-C3 nebo flash menší než 16 MB odmítne a řekne proč.
- **Záloha:** zeptá se. U nového ESP není co zálohovat. Jinak přečte celou flash do souboru v počítači (u SLZB s původním SLZB-OS je záloha předvybraná). Vrátit jde přes esptool `write_flash 0x0 soubor`.
- **Nahrání:** factory obraz z GitHubu, ověřený podpisem a SHA-256 v ZIGMonu i v prohlížeči. Zapíše se na 0x0, flash se předtím celá smaže. Zápis ověří MD5 a ESP se restartuje.
- **Nastavení:** přes stejný kabel na konzoli brány. Wi-Fi vyberete ze seznamu nalezených sítí, heslo správce zadáte dvakrát. Obojí jde jen do ESP, nikdy do ZIGMonu, a na stránce se nezobrazí.
- **ZIGMon:** brána přes USB ukáže kód a otisk certifikátu. ZIGMon ji spáruje, jen když otisk, který vidí po síti, je stejný. Pak pokračuje Detect jako u *Add gateway*.

**Tichý režim na SLZB-06Mg26U (1.7.2):** LED1 (GPIO46) a LED2 (GPIO45) v tichém režimu dál svítily. Oficiální zdroje SMLIGHT se rozcházejí v tom, kterou úrovní se LED rozsvítí: definice pro ESPHome uvádí LOW, příklad ze skriptů SLZB-OS HIGH. Brána je pro „zhasnuto“ nastavovala na HIGH. Teď je bere jako svítící při HIGH. Na stránce LEDs je pod tichým režimem nová část **Still lit while silent?**: u každé LED desky (LED1, LED2 a napájení LED v konektoru RJ45 na GPIO1) přepínač *Lit at LOW | HIGH*. Když nějaká LED v tichém režimu svítí, přepni ji. Zhasne hned a brána si to pamatuje. Úroveň pinu se teď nastaví dřív, než se pin přepne na výstup, takže LED při startu brány neblikne.

Na deskách se dvěma USB je konzole na portu UART/COM. Firmware 1.7.2 má factory obraz pro každou desku. Balíček *Download source for Arduino IDE* má v README.txt návod, co nainstalovat: Arduino IDE 2.3+, balíček desek *esp32 by Espressif Systems* v přesné verzi (s adresou pro Boards Manager), každou knihovnu v přesné verzi a totéž pro arduino-cli.

**Firmware brány 1.6.5** (ZIGMon 5.79.1): **přepínač *In ZIGMon* u každého zařízení ze ZIGMonu.** Na stránce Zigbee monitor se přepínač ukazoval jen u zařízení, jejichž dlouhou adresu (IEEE) brána sama zachytila ve vysílání. Koncová zařízení ji posílají jen výjimečně (při připojení), takže většina tvých zařízení, která ZIGMon pozná podle krátké adresy, přepínač neměla, i když jsou tvoje. Teď ho mají všechna zařízení ze ZIGMonu: zapnutý a pevný (tvoje zůstanou tvoje, dokud jsou v ZIGMonu).

**Firmware brány 1.6.4** (ZIGMon 5.78.4): **zámky Tuya se Security V2 fungují i po restartu brány.** Brána si nepamatovala přes restart, že zámek používá přihlášení Security V2 (zjišťuje to z jeho vysílání), a zámek se známou adresou se připojí bez skenu - po restartu (třeba po aktualizaci) proto zkusila staré přihlášení, zámek ho ignoroval, spojení zavřel a všechny příkazy končily „no answer to the device info request“. Když má zámek klíč Security V2, jde teď přihlášení V2 první (pokud zámek od startu neohlásil, že V2 nemá) a staré přihlášení je až druhý pokus. **Všechny LED na jedné stránce:** stránka *Status LED* se v menu brány jmenuje **LEDs** a je na ní všechno - nahoře tichý režim a LED konektoru Ethernetu (i když je modul stavové LED vypnutý), pod nimi režim každé LED. Na stránce System ani v kartě Board už žádný přepínač LED není (Board drží jen piny). Na SLZB-06Mg26U jsou to LED1, LED2 a diody RJ45, na obyčejné desce ESP32-S3 RGB LED a druhá LED. Dále **tichý režim podle tebe**: Režim *Off* (vypnuto), *Always* (pořád) nebo *Scheduled* (každý den mezi dvěma časy, klidně přes půlnoc, třeba 22:00 → 07:00; čeká na nastavené hodiny). V části *Stays lit while silent* vybereš, co má svítit dál: stavové LED, LED linky, LED v konektoru Ethernetu (třeba nechat svítit jen LAN a zbytek zhasnout) a jestli se má ukázat identifikace a test LED. Řádek na kartě říká, co právě svítí. Stejná pole jsou i v nastavení brány v ZIGMonu (sekce System). Odpočet při dlouhém stisku tlačítka se ukáže vždy, je to varování před továrním resetem.

**Firmware brány 1.6.3** (ZIGMon 5.78.3): **tichý režim**. V Nastavení → System je přepínač *Silent mode* (výchozí stav vypnuto). Zapnutý zhasne všechny LED brány: stavovou RGB LED, druhou stavovou LED, LED linky i LED v konektoru RJ45 (na SLZB-06Mg26U tedy LED1, LED2 i diody Ethernetu), bez ohledu na jejich vlastní nastavení. Platí hned, bez restartu, a ukládá se do nastavení brány i do zálohy. Identifikace, test LED a odpočet při dlouhém stisku tlačítka se ukážou i v tichém režimu, protože je spouštíš záměrně a trvají jen pár sekund.

**Firmware brány 1.6.2** (ZIGMon 5.78.2): **zámky Tuya otvírají rychleji**. Příkaz (otevřít, odemknout, zamknout) jde do zámku hned po přihlášení, bez dotazu na stav a 1,5 s čekání na něj, jakmile brána zná datapointy zámku (kontrola a obnovení se ptají dál, stejně jako automatický zámek, který ještě není rozpoznaný). Výsledek „otevřeno“ brána hlásí hned, jak zámek příkaz potvrdí; jeho hlášení po akci (stav, baterie) poslouchá až potom ve stejném spojení a záznam zámku doplní dodatečně. Zámek, který se sám zamyká, se po otevření ukáže jako odemčený a po hlášeních zase jako zamčený. Dřív se tlačítko točilo i 8–12 s, teď zhruba 3–4 s - tolik trvá samotné spojení Bluetooth a přihlášení.

**Firmware brány 1.6.1** (ZIGMon 5.78.1): průzkum okolních sítí v **Zigbee monitoru** poslouchá na každém dalším
kanálu déle: vždy na jednom, 16 s (*Listen on each*, 2–60 s), mezi tím se vrací na tvůj kanál; celé kolo všech 15
kanálů trvá podle *A round takes*. Dál jen poslouchá. Nový **export celé konfigurace v čitelném textu**: *System →
Backup and restore → Export in plain text* (znovu heslo správce a napsat `plaintext`). Soubor obsahuje všechna hesla
a klíče nešifrovaně (Wi-Fi, párování se ZIGMonem, klíče zámků Tuya včetně `sec_key` a Yeelock) a k tomu čitelný
přehled po modulech. Obnova ho přijme jako běžnou zálohu, jen bez hesla zálohy. Soukromý klíč TLS v něm nikdy není;
každý takový export se zapíše do logu. Kdo má soubor, ovládne bránu, zámky i Wi-Fi.
Aktivní průzkum (*Ask on each channel*, ve výchozím stavu vypnutý, potřebuje **ZIGMon radio 1.1.4**): na každém
dalším kanálu rádio pošle jeden standardní dotaz beacon request a koordinátory a routery v dosahu hned odpoví
(PAN, jestli je síť otevřená). Nic jiného se neposílá ani nečte. Import klíčů Tuya teď do logu píše, jestli
u zámku přišel i Security V2 key (nikdy samotné klíče).
Zámky Tuya s protokolem 4 se teď otevřou: brána do příkazu DP 71 vkládala jeden bajt navíc a zámek ho odmítal
(dvakrát pípl). Ověřeno proti skutečnému zámku. Brána teď čte i hlášení zámku (baterie).

**Firmware brány 1.6.0** (ZIGMon 5.78.0): nový modul **Bluetooth proxy** (ve výchozím stavu vypnutý). Brána mluví
nativním API ESPHome na portu 6053 a ohlásí se jako `_esphomelib._tcp`, takže ji Home Assistant přidá jako zařízení
ESPHome (*Settings → Devices & services*, objeví se sama, nebo *Add integration → ESPHome* s adresou brány) a používá
její Bluetooth: vysílání, která brána slyší, a spojení se zařízeními (služby, čtení, zápis, notifikace). Tak se
dá třeba zámek Tuya přidat do integrace Tuya BLE, i když má Home Assistant Bluetooth daleko. Nastavení: port, počet
spojení (1–3), aktivní sken (ve výchozím stavu zapnutý: zámky Tuya s protokolem 4 posílají svou identitu jen
v odpovědi na aktivní sken) a volitelné heslo API (posílá se po síti nešifrovaně). Zámek, se kterým mluví Home
Assistant přes proxy, by brána neměla zároveň ovládat svým modulem zámků.

**Firmware brány 1.5.9** (ZIGMon 5.78.0): zámky Tuya se zapnutým **Security V2** (karta zámku to řekne). Přihlašují
se klíčem z celého local_key a **Security V2 key** zámku (`sec_key`, 16 znaků), zprávy nesou příznaky 14 a 15. Klíč
zadáš v úpravě zámku (tajný jako local_key: v záloze zapečetěný, na stránce jen jeho konec), nebo ho přinese soubor
s klíči (`sec_key` / `secKey`). Oficiální cloudové API Tuya ho nedává; má ho jen vlastní účet aplikace Smart Life.

**Firmware brány 1.5.8** (ZIGMon 5.77.4): když brána zámek Tuya nenajde, zapíše do logu (úroveň debug) všechna
Bluetooth zařízení, která sken slyšel, od nejsilnějšího: adresu, typ adresy, signál, jméno, výrobce, služby a surová
data reklamy. Když stojíš u zámku, je to zařízení nahoře; jeho adresu pak zadáš v úpravě zámku (**Bluetooth address**).
Hláška u zámku řekne i to, že brána jeho Bluetooth adresu nezná.

Zámky Tuya podle doplňku Tuya BLE pro Home Assistant (timlaing/ha_tuya_ble):
- **Protokol 4** (novější firmware TuyaOS, služba 0xFD50): brána ho pozná ve vysílání a vyčte z něj uuid, připojí se
  přes jeho charakteristiky FD50 a úvodní dotaz pošle tak, jak ho tyto zámky čekají. Když zámek neodpoví, zkusí ho ještě
  jednou tak, jak ho posílá aplikace Tuya. Zámek se zapnutým *Security V2* potřebuje klíč, který import z cloudu nedává;
  hláška to řekne.
- **DP 71 (ble_unlock_check)** je u šuplíkových zámků surová data, ne „true“, jak ho brána posílala do 1.5.7. Import
  z cloudu teď přinese i **kontrolní kód zámku** (ble_unlock_check, tajný jako local_key: v záloze zapečetěný, na stránce
  jen jeho konec). V úpravě zámku je volba **DP 71 carries**: *Auto* (s kódem časovaný příkaz, jinak prázdný),
  *Empty*, *Timed check*, *Stored check* a *Boolean true* (jako dřív). Když jedna možnost zámek neotevře, zkus další.

**Firmware brány 1.5.7** (ZIGMon 5.77.3): zámek Tuya importovaný z cloudu brána hledá i podle jeho Bluetooth
adresy. Import ji čte z cloudu Tuya (*factory-infos*). Zámek importovaný dřív ji dostane, když ho importuješ znovu.
V úpravě zámku je na ni pole **Bluetooth address**. Když brána zámek nenajde, napíše, kolik slyšela zařízení Tuya,
a log vypíše každé slyšené zařízení Tuya s adresou, uuid a signálem.

**Firmware brány 1.5.6** (ZIGMon 5.77.2): v Zigbee monitoru už pod **Not known** nejsou tvoje zařízení, která monitor
pojmenoval ze seznamu ZIGMonu podle krátké adresy – zařízení ze seznamu ZIGMonu je známé. Karta **Networks around** ukazuje
sítě Zigbee kolem tebe na všech kanálech: **Survey now** projde ostatní kanály hned (každý 2 s, asi 30 s mimo tvůj kanál),
v nastavení monitoru jde zapnout **Survey the other channels** pravidelně. Tvoje síť je označená *yours*; kliknutím na síť se
seznam zařízení omezí na její zařízení. Ukazuje se jen to, co je ve vzduchu nešifrované (adresy, rámce, signál) – hodnoty cizích
čidel jsou šifrované klíčem jejich sítě. U Wi-Fi snifferu jsou místo tří tlačítek dvě volby: **From ZIGMon (UniFi)**
(doporučeno, drží se samo aktuální) nebo **My own list**; **Refresh now** jen požádá ZIGMon o okamžité přečtení UniFi.

**Firmware brány 1.5.5** (ZIGMon 5.77.1): posluchači rádia EFR32 (Zigbee monitor, Bluetooth long range, Interference guard,
Radio history) se při čekání na rádio, na kanál Zigbee nebo na jiný submodul nehlásí jako offline – jen nemají hodnotu, takže
v ZIGMonu nevzniká problém „said it went offline“. Vypnutý submodul už do logu nepíše „waiting“. Bluetooth long range
s prázdným seznamem řekne, kolik Bluetooth reklam rádio vůbec slyší. Karta Alerts u Wi-Fi snifferu má tlačítko **Clear**
a dlaždice nahoře už nepočítají upozornění, která se smazala sama jako tvůj přístupový bod.

**Firmware brány 1.5.4** (ZIGMon 5.77): Zigbee monitor bere jména ze ZIGMonu – podle IEEE adresy, a dokud ji neslyšel,
podle krátké síťové adresy ze Zigbee2MQTT (jméno má štítek *ZIGMon*). Zařízení ze seznamu ZIGMonu je známé a nevyvolá
upozornění „nové zařízení“. Kliknutím na zařízení se otevře jeho stránka: vše, co brána sama zachytila ze vzduchu – signál,
kvalita linky, potvrzené rámce, jak často mluví, posledních 30 minut, typy rámců, zabezpečení NWK (čítač rámců, klíč), co
předává za jiné, jeho rodič a sousedé a co o sobě řeklo při připojení (router nebo koncové zařízení, síť nebo baterie,
spící). Nic se nedešifruje. **Bluetooth long range** nejde zapnout zároveň se Zigbee monitorem nebo Green Power: všechny
potřebují přijímač skoro pořád a Bluetooth long range by Zigbee kanálu nechal méně než polovinu času (stisk vypínače Green
Power by se mohl ztratit). Druhý se odmítne a jeho přepínač řekne proč; když byly zapnuté oba už dřív, Bluetooth long range
čeká. Green Power dostává dlouhé úseky příjmu Zigbee (asi 4/5 času).

**ZIGMon radio 1.1.3** (firmware brány 1.5.3) opravuje zapnutí Zigbee monitoru a testu dosahu: rádio odmítlo režim
802.15.4 (`RAIL_IEEE802154_Init failed with invalid parameter`), protože dostalo nevyplněné přechody stavů. Do té doby
hlásily položky Zigbee monitoru v ZIGMonu, že jsou offline.

**ZIGMon radio 1.1.2** (firmware brány 1.5.2) opravuje nekonečné resety rádia 1.1.0 a 1.1.1. Rádio nepadalo: odpověď na dotaz,
který zapíná příjem Zigbee (ZB_RX), měla číslo, které brána čte jako „rádio se restartovalo“. Odpověď tak nikdy nedostala
a rádio resetovala. ZB_RX i dotaz testu dosahu (RANGE) mají nová čísla. Aktualizujte bránu i rádio; při smíšených verzích
brána o příjem Zigbee ani test dosahu nežádá a rádio běží bez nich.

Nic z toho není vyzkoušené na skutečném rádiu: časování RAIL, příjem 802.15.4, coded PHY a šifrování Green Power
s opravdovými vypínači ověřují jen simulace a testy.

## 18. Režim Wi-Fi a Wi-Fi sniffer (1.3.0, modul `wifisniff`)

Když bránu nese Ethernet (SLZB-06Mg26U nebo deska s připojeným W5500), rádio Wi-Fi je volné. Stránka **Wi-Fi** má
kartu *Režim Wi-Fi* se třemi volbami (také `wifi mode ...` v sériové konzoli a sekce `wifi` v Konfiguraci ZIGMonu;
PROTOCOL.md 18):

- **Klient**: stanice jako dosud. S prioritou sítě *Nejdřív Ethernet* čeká Wi-Fi jako záloha.
- **Vypnuto**: rádio se zastaví a jeho ovladač se uvolní (paměť je volná, BLE dostane celé rádio – zapněte *Full
  radio time on Ethernet* v BLE senzorech nebo BLE přítomnosti). Je to totéž co priorita sítě *Jen Ethernet* –
  jedno nastavení, stránka Síť ukazuje totéž. **Jde zapnout jen tehdy, když má Ethernet adresu**, a nejdřív se
  zkouší: když brána do 60 s nemá adresu, Wi-Fi se vrátí. V sériové konzoli `wifi mode client` Wi-Fi vždy zapne.
- **Sniffer**: rádio poslouchá okolní Wi-Fi. Dokud síť nese Ethernet, přeskakuje kanály 2,4 GHz (v Evropě 1–13;
  všechny, seznam, nebo jeden pevný; 250 ms na kanál). Na desce **bez Ethernetu** zůstane stanice připojená a sniffer
  poslouchá jen na jejím kanálu – označeno *stejný kanál*, síť nikdy nevezme (vidí tedy provoz a útoky na vašem
  kanálu, ne ostatní kanály). S *Nejdřív Ethernet* a vytaženým kabelem se Wi-Fi připojí jako záloha a sniffer čeká.

Stránka **Wi-Fi sniffer** (vlastní modul, zapíná ho tento režim) má záložky:

- **Přístupové body**: SSID (skryté označené; jméno se doplní, jakmile ho prozradí odpověď na probe), BSSID, výrobce
  (malá tabulka běžných výrobců; lokálně spravovaná adresa = *náhodná*), kanál a šířka, 802.11n/ac/ax a počet
  proudů, signál (vyhlazený, min/max), zabezpečení (Open / WEP / WPA / WPA2 / WPA3 / WPA2+WPA3 / OWE, PMF,
  Enterprise, WPS), interval beaconů a beaconů za sekundu, země, viděné stanice (a jeho vlastní BSS Load), poprvé a
  naposledy viděn. Řádek se rozbalí; u vlastní sítě tlačítko *Důvěřovat tomuto přístupovému bodu*.
- **Klienti**: adresa stanice (náhodná, nebo výrobce), síť, se kterou mluví, signál, rámce/s, objem (jen délky
  rámců – obsah se nečte), sítě, které hledá (probe requesty; jen na této stránce).
- **Kanály**: vytížení vysílacího času na kanál (z délek rámců a jejich rychlostí), rámce/s, přístupové body,
  šumové pozadí (vysoké = rušení mimo Wi-Fi), zatížení s překryvem a nejklidnější kanál pro novou síť (1 / 6 / 11,
  kde je povolen i 13); graf ve stylu spektra EFR32.
- **Bezpečnost**: záplavy deautentizací a disasociací (z jednoho vysílače i podvržené z mnoha), záplavy beaconů,
  **zlá dvojčata** (vaše SSID – seznam v Nastavení, výchozí je vlastní Wi-Fi brány – na přístupovém bodu, kterému se
  nedůvěřuje; *slabší zabezpečení* nebo chybějící PMF tam, kde ho vaše síť vyžaduje, je kritické), nový přístupový
  bod na sledovaném kanálu, záplavy probe requestů, zachycené WPA handshaky (jen se počítají). BSSID vašich sítí
  slyšené během prvních 10 minut se považují za důvěryhodné, pokud je nevypíšete. Varování a kritická upozornění
  jdou do ZIGMonu jako bezpečnostní události (přepínač).
- **Export**: pcap pro Wireshark (radiotap): řídicí a management rámce, datové rámce oříznuté na hlavičku 802.11 –
  nikdy obsah, nikdy klíče. Kruhový buffer v PSRAM (256 KB na SLZB, 1 MB s 8 MB PSRAM, bez PSRAM žádný); znovu
  heslo správce, odkaz platí jednou.
- **Nastavení**: kanály, prahy, přepínače a **přítomnost podle Wi-Fi**: pevná zařízení (televize, tiskárna,
  konzole) podle MAC adresy jako entity přítomnosti v ZIGMonu. Moderní telefony a notebooky mění adresu pro každou
  síť, takže je takto sledovat nejde. Tlačítko **Add from heard devices** ukáže stanice, které sniffer slyšel
  (adresa, výrobce, síť, ke které je připojena, hledané sítě při zapnutém *Show probe requests*, signál, kanál,
  počet rámců, kdy naposledy), s filtrem a řazením (nejdřív stálé adresy, podle posledního slyšení, podle signálu).
  Náhodná adresa (lokálně spravovaná: druhá hexadecimální číslice je 2, 6, A nebo E) je označena *random - changes,
  can't be tracked* a přidá se až po *Add anyway*; zařízení, které už v seznamu je, je označené (nebo skryté).
  Výběr vyplní řádek (jméno podle výrobce nebo sítě, dá se změnit; 10 minut) a uloží ho *Save settings*. Seznam
  zůstává v bráně (webová relace správce) – do ZIGMonu nejde nic nového. Pojme posledních 128 stanic na
  SLZB-06Mg26U (384 s větší PSRAM, 48 bez ní): časem se nemažou, ale když je plný, uvolní místo ta slyšená nejdávněji,
  takže kde chodí hodně telefonů, může tiché zařízení vypadnout – po jeho vysílání stiskněte *Refresh*. Zařízení,
  které posílá jen datové rámce, je slyšet se zapnutým *Data frame headers*. Seznam zařízení, která ZIGMon už má
  (11.11), se porovnává jen s adresami Bluetooth, proto ho výběr nepoužívá.

ZIGMon dostane diagnostické senzory (viděné přístupové body a stanice, nejrušnější a nejklidnější kanál, vytížení
vašeho kanálu, upozornění) – **jen počty**: adresy stanic a hledané sítě jen s přepínačem *Send station MACs to
ZIGMon* (výchozí vypnuto).

**Vaše síť ze ZIGMonu (UniFi)** (firmware 1.3.2, PROTOCOL.md 18.5). V síti s více přístupovými body má každé
rádio a každé SSID vlastní BSSID, takže bezpečnostní monitor dřív označoval vaše vlastní přístupové body jako „evil
twin“. Když ZIGMon čte UniFi controller, zapněte v ZIGMonu **„Tell the gateways’ Wi-Fi sniffers my UniFi network“**
(Nastavení → Zařízení → ESP32 gateways; jen správce, výchozí vypnuto): ZIGMon pošle bráně vaše WLAN (SSID, zabezpečení,
PMF, pásma) a vaše přístupové body (jméno, MAC, BSSID jednotlivých rádií, pokud je controller uvádí). Brána je drží jen
v PSRAM (nejvýš 32 SSID, 64 přístupových bodů, 256 BSSID; restart je zapomene, dokud je ZIGMon nepošle znovu) a
přístupový bod pak považuje za **váš**, když je jeho BSSID v seznamu nebo v „rodině MAC“ některého vašeho
přístupového bodu (stejné prostřední čtyři bajty, první bajt s bitem lokální správy, spodní půlbajt posledního bajtu)
A jeho zabezpečení není slabší než u vaší WLAN. Vaše SSID na jakémkoli jiném BSSID je dál evil twin; vaše SSID se
slabším zabezpečením, než je nastavené, dál hlásí „twin with weaker security“. Při prázdném *Your networks* se
sledují SSID ze ZIGMonu spolu s vlastní Wi-Fi brány; seznam zadaný ručně má přednost. Důvěryhodné přístupové body
fungují dál. Záložka Security a Nastavení ukazují „Your network from ZIGMon (UniFi): N SSIDs, M access points,
updated …“, seznam přístupových bodů označí vaše „yours · UniFi <jméno AP>“ a dřívější upozornění evil twin na
některý z nich se s poznámkou zruší (a do ZIGMonu nejde).

**Útoky na vaši síť a možné rušení** (PROTOCOL.md 18.6; obojí výchozí vypnuto, v Nastavení modulu). *Attacks on your
network* potřebuje vaši síť ze ZIGMonu (výše): bouře deautentizací nebo disasociací proti některému z **vašich**
přístupových bodů (výchozí 10 rámců za 10 s, méně než u obecného floodu) je kritické upozornění, které říká, zda šla
všem stanicím (broadcast), nebo cíleně jedné; rámce, které se tváří, že jsou od vašeho přístupového bodu, ale jeho být
nemohou – slyšené 4 a více kanálů od místa, kde vysílá beacony, nebo s pořadovými čísly daleko od jeho vlastních – jsou
„spoofed deauthentication“. *Possible jamming on 2.4 GHz* se pro každý kanál naučí, kolik beaconů přijde za sekundu
poslechu a jaký šum rádio hlásí (na bráně s EFR32 a zapnutým spektrem i tichou hladinu pásma); když beacony zmizí nebo
šum stoupne na většině pásma po dobu 30 s (nastavitelné), vznikne kritické upozornění a po skončení (60 s klidu)
varování. Mikrovlnka (pár kanálů, v dávkách) ani restart jednoho přístupového bodu (jeho kanál) není celé pásmo a
hlášena není. Karta **Attacks and jamming** na záložce Security ukazuje oba přepínače, stav detektoru (učí se,
normální, podezřelé, rušení) a pás kanálů. Upozornění jdou do ZIGMonu jako ostatní. Do promiskuitního callbacku se nic
nepřidává; tabulky jsou o asi 2,3 KB větší.

**Právo a soukromí.** Sledujte jen svou domácnost a sítě, které sami provozujete. Sniffer nikdy nečte ani neukládá
obsah rámců: čte hlavičky a management rámce, které každý přístupový bod vysílá všem, WPA handshaky jen počítá a
neukládá, a vše zapomene při *Vymazat* nebo restartu. Probe requesty prozrazují sítě, které telefon zná: zůstávají na
stránce brány, dokud je sami nepošlete dál.

**Paměť na SLZB-06Mg26U** (2 MB PSRAM): tabulky 64 přístupových bodů × 104 B + 128 stanic × 176 B ≈ 29 KB, fronta
rámců 32 KB a pcap 256 KB, vše v PSRAM a jen když sniffer běží (po vypnutí se uvolní); interní RAM: stav kanálů a
upozornění (~6 KB) a úloha parseru s 5 KB zásobníkem. Režim *Vypnuto* vrátí interní RAM ovladače Wi-Fi (obvykle
40–60 KB).

**Co je potřeba ověřit na skutečné desce**: promiskuitní režim a přeskakování kanálů, zatímco síť nese W5500
(četnosti rámců, ztráty při zátěži, hodnoty šumu ESP32-S3), koexistence s BLE při odposlechu, kolik RAM uvolní
*Vypnuto*, odhad vytížení proti známému rušnému kanálu a upozornění proti zkušební deautentizaci z vlastního
zařízení.

## 19. Bluetooth ovladač (modul `blehid`, ZIGMon 5.63)

Brána se umí tvářit jako **Bluetooth LE klávesnice a dálkový ovladač**: televize, přehrávač nebo počítač se s ní
spáruje jako s každou Bluetooth klávesnicí a od té chvíle ZIGMon - dashboard, pravidla, scény, skripty, Stream Deck -
mačká její klávesy: šipky, OK, Zpět, Domů, Menu, hlasitost a ztlumení, přehrát / pozastavit, další / předchozí,
kanály, tlačítko napájení (pokud ho hostitel zná), číslice, a píše text do vyhledávacího pole. Ve výchozím stavu
vypnuto (PROTOCOL.md 19).

**Párování.** Zapněte modul (Moduly → *Bluetooth remote*), stiskněte **Pair a new device** (brána je 120 s viditelná
jako „ZIGMon Remote“ - jméno je nastavení) a vyberte ji na hostiteli:

- **Samsung** (Tizen): Nastavení → Připojení → Správce externích zařízení → Správce vstupních zařízení → Seznam
  zařízení Bluetooth;
- **Android TV / Google TV**: Nastavení → Dálkové ovladače a příslušenství → Spárovat;
- **Fire TV**: Nastavení → Ovladače a zařízení Bluetooth → Další zařízení Bluetooth;
- **Apple TV**: Nastavení → Ovladače a zařízení → Bluetooth (bere ji jako klávesnici: text, šipky, Menu);
- **Windows / macOS / Linux**: Bluetooth → Přidat zařízení.

Párování „Just Works“ (brána nemá displej): na bráně se nic nepotvrzuje. Spárované zůstanou až **3 hostitelé**,
**připojený je vždy jen jeden**. Spárovaný hostitel se po zapnutí připojí sám: brána pro něj vysílá (připojitelná,
ale pro nikoho nového neviditelná). **Connect** na kartě jiného hostitele přepne spojení na něj (30 s pustí jen jeho);
**Forget** smaže jeho párování (odeberte bránu i ze seznamu na hostiteli); hostitele si můžete přejmenovat.

Stránka ukazuje spojení, vysílání, požadované časování spojení a BLE skenování vedle něj, hostitele a **ovladač na
vyzkoušení** (podržené šipky, hlasitost a kanály se opakují) s polem pro text (píše se jako na americké klávesnici:
pro text nastavte na hostiteli rozložení angličtina (US)).

**V ZIGMonu** je každý hostitel zařízením a cílem `remote:<brána>:<hostitel>` v pravidlech, scénách a skriptech
(klávesy, hlasitost, kanál, tlačítko napájení, text). **Televizi** v ZIGMonu lze s hostitelem propojit (Nastavení →
Zařízení → Televize → *Bluetooth remote*): její klávesy pak jdou **přes Bluetooth brány**, nebo **po síti a Bluetooth
jako záloha** (televize v pohotovosti nebo po síti nedostupná klávesy stejně dostane), nebo po síti jako dřív.
Akce Stream Decku TV Key, TV Remote a TV Power fungují pro obojí - nový plugin není potřeba.

**Sdílení rádia.** Spojení HID je dlouhodobé, vedle úloh Yeelocku, skenování BLE senzorů a vysílání ovladačů světel.
Dokud je hostitel připojen, skenování poslouchá 30 ms ze 100 vedle Wi-Fi (předtím 40), nebo 60 ze 100 na Ethernetu
s celým rádiem (předtím 100); vysílání se během každé BLE úlohy přeruší; příkaz pro Yeelock funguje i při spojení.
**Link timing** (výchozí *Balanced* 30-50 ms, *Fast*, *Saver*) je to, oč brána hostitele žádá - rozhoduje hostitel.

**Omezení.** Jedno spojení naráz; vypnutého hostitele po Bluetooth neprobudíte (mnoho televizí v pohotovosti
neposlouchá); Power / Sleep jen tam, kde je hostitel zná; text jen tak, jak ho napíše americká klávesnice; vypnutí
modulu nepotřebuje restart (služby zůstanou zaregistrované, ale nedosažitelné, až do něj). **Paměť**: GATT server a
služby HID (několik KB interní RAM), úloha pro odesílání 3 KB, fronty (~2 KB) - jen když je zapnutý. **Flash**: GATT
server NimBLE a modul přidají do obrazu asi 140 KB (obecný 2,84 MB, SLZB-06Mg26U 3,03 MB, víc než starý 3 MB slot:
bránu s tím rozložením je potřeba nejdřív převést, kap. 8c); `GW_WITH_BLEHID 0` v `gw_config.h` (nebo `-DGW_WITH_BLEHID=0`) ho vynechá.

**Co je potřeba ověřit na skutečném hardwaru**: párování a znovupřipojení s každým hostitelem - **hlavně se
Samsungem** (který z Back / Escape, Home a Menu bere, zda tlačítko napájení nebo Sleep něco dělá, zda se po
pohotovosti připojí znovu), s Android TV, Fire TV, Apple TV, Windows a macOS; časování kláves (stisk 40 ms) a
rychlost psaní; parametry spojení, které který hostitel povolí; BLE skenování a příkaz pro Yeelock při připojeném
hostiteli; vysílání ovladače světel během inzerování.

**Firmware brány 1.10.5** (ZIGMon 5.86.0): **Router CC2652P odladěný na skutečném SLZB-06U.** Naše buildy routeru Z-Stack (50 i 64 dětí) teď vypisují čísla správně. Knihovna v obrazu uměla jen %s a %d, takže konzole vypisovala `nodeID [0x4X]` a stránka ukazovala nesmyslné „Joined“; teď si konzole čísla formátuje sama a brána odmítne číslo, které nekončí tam, kde má. Brána po resetu čeká na konzoli routeru asi 6 s. Nové příkazy konzole: `zigmon trace on|off` (každá změna tabulky dětí a sousedů jako řádek `zt`, každý zapsaný do logu brány), `zigmon dump` (celé tabulky) a `zigmon mem` (halda a zásobník). **Stránka System ukazuje druhé rádio** vedle paměti brány: čip, co na něm běží, program ve flash, RAM a zásobník - u ZIGMon radio 1.1.5 (EFR32 i CC2652P) a u našich buildů routeru; koordinátor a RCP ukážou jen čip a velikost programu. Instalace obrazu na CC2652P počítá průběh podle zapsaných bajtů (dřív se ukazatel zastavil kolem 53 % a zmizel) a pak ukazuje kontrolu a spuštění. Routery navíc hlásí každý krok připojování (`zt bdb ...`: 0 úspěch, 2 žádná síť nenalezena) a příkaz `zigmon bdb` vypíše hlášení od startu i stav připojování - je hned vidět, jestli router síť vůbec slyší. Tabulka obrazů rádia, které brána pozná, měla jen 12 míst a 13. build routeru by zapisoval za její konec; teď má 24 míst a překladač hlídá, že se vejdou. Zámek Tuya, který se zamyká sám, ukáže po Check nebo Refresh stav *locked* (dřív *unknown* až do dalšího otevření). Poslední známý stav baterie zámku Tuya se drží i po restartu brány a mění se jen novým hlášením zámku (po otevření).

**Firmware brány 1.12.0** (ZIGMon 5.90.0): **zvuk a nová deska ESP32-WROOM-32.** Nový modul `audio` (ve výchozím stavu vypnutý). Na klasickém ESP32-WROOM-32 (4 MB, bez PSRAM, nový profil `esp32-wroom32`) jde přes Bluetooth Classic: v roli *Speaker* se brána na své stránce Audio spáruje s Bluetooth reproduktorem (Scan, Pair, Forget) a ZIGMon na něj posílá zvuky, sirény a hudbu, hlasitost i tlačítky reproduktoru (AVRCP); v roli *Headphones* se k bráně jako ke sluchátkům připojí televize nebo telefon („<jméno brány> Audio“) a ZIGMon její zvuk nahrává nebo poslouchá živě. Na ESP32-S3 a ESP32-C5 jde zvuk přes I2S: zesilovač MAX98357A a mikrofon INMP441, piny v nastavení modulu (zapojení v README, oddíl 28). Priority: siréna (3) přeruší vše, zvonek (2) hudbu jen pozastaví a ta pak pokračuje, stejné priority čekají ve frontě (8). Stránka ukazuje stav, hlasitost, co hraje a co čeká, testovací pípnutí a měřič úrovně vstupu. Na WROOM-32 nejsou moduly BLE (Bluetooth LE a Bluetooth Classic nejdou současně), IR, 433 MHz, Ethernet ani datový oddíl; všechno ostatní (Wi-Fi, web, párování se ZIGMonem, aktualizace ze ZIGMonu i GitHubu, záloha, logy, CLI, LED na GPIO 1) zůstává. Dva aplikační oddíly se do 4 MB nevejdou, proto má WROOM-32 malý **updater**: při aktualizaci se brána restartuje do něj, ten obraz přijme nebo stáhne, zkontroluje (SHA-256, značka, kontrola ESP-IDF) a spustí; sám sebe nikdy nemaže, takže nepovedená aktualizace bránu nezničí – updater čeká na stránce `https://<brána>/` na nový pokus. První nahrání: ZIGMon → Settings → Devices → Flash a new ESP (obraz `…-esp32-esp32-wroom32-factory.bin`). Na skutečné desce zatím nevyzkoušeno.

**Firmware brány 1.12.1** (ZIGMon 5.90.2): **konzole ESP32-WROOM-32 po prvním nahrání.** LED DevKitu je na GPIO 1, což je zároveň TX sériové konzole. Modul LED ji při startu zhasnul dřív, než věděl, že jde o pin konzole, takže z GPIO 1 udělal obyčejný výstup a po bootloaderu už do USB nic nepřišlo: *Set up over USB* nikdy neuviděl výzvu brány. Teď se pin konzole označí před prvním zápisem (LED si GPIO 1 bere jen, když svítí) a hned po `Serial.begin()` se UART0 vrátí na své piny RX 3 / TX 1. Bez PSRAM zabere jedno TLS spojení asi 36 KB interní RAM a na druhé už místo nezbude: brána proto po odpovědi spojení zavře, když RAM dochází, a vrací nepoužitý zásobník (httpd 9 KB, loop 7 KB). ZIGMon 5.90.2 k WROOM-32 nedrží dlouhé čekání na události (ptá se každé 3 s) a volá ji po jednom, takže web brány i Detect najdou místo.

**Raspberry Pi Pico 2 W** (připravuje se, firmware brány pro RP2350): stejná brána na Pico 2 W přes jádro arduino-pico. První nahrání je UF2 - podržet BOOTSEL, zapojit, objeví se disk RP2350 a ZIGMon (Nastavení → Zařízení → Nahrát nové ESP → *Raspberry Pi Pico 2 W*) nebo desktopová aplikace na něj zapíše podepsaný UF2 (jen na disk, jehož INFO_UF2.TXT jmenuje RP2350 a na kterém nic jiného není); pak stejné nastavení Wi-Fi, jména a spárování přes USB konzoli. Aktualizace ze ZIGMonu, z GitHubu i ze souboru (gzip obraz s markerem v hlavičce), přes USB přes BOOTSEL. Funguje web, HTTPS, párování, BLE senzory, přítomnost, sniffer, zámky Yeelock a Tuya, BLE proxy, Light remotes (BLE lampy), Bluetooth dálkové ovládání (HID přes GATT na BTstacku), GPIO/I2C/1-Wire, LED na čipu Wi-Fi a zvuk do Bluetooth reproduktoru stejně jako na M5Stack Core2 (hledání s názvy, spárování, zapomenutí, připojení, hlasitost za chodu). Bez Wi-Fi snifferu (CYW43439 nemá monitor mode), IR, 433 MHz, I2S zesilovače, příjmu zvuku z TV, displeje a druhého rádia. Aktualizace se před zápisem kontroluje celá; návrat na předchozí verzi po neúspěšné aktualizaci jen přes UF2 a BOOTSEL (4 MB flash neudrží dva obrazy).

**Firmware brány 1.16.5** (ZIGMon 5.96.5): opravy z hledání chyb. Import .hex pro CC2652P s přetékající adresou už nepíše mimo paměť; opětovné zadání hesla správce (export zálohy, stahování, reset do továrního nastavení, změna hesla, SSH a root na Zeru) se počítá do blokace po chybných pokusech; změna názvu během zkoušky síťového nastavení už to zkoušené neuloží; na microSD nejde složku přesunout do sebe změnou velikosti písmen, nahrávky jdou na kartu i po smazání /rec, nestažený odkaz neblokuje další stahování; mikrofon Core2 při dlouhém běhu neztichne; pomalý swipe nespustí podržení dlaždice; Pirate Audio: krátké ťuknutí nenechá tlačítko držené; Zero: Wi-Fi s českými znaky v názvu; Pico: žádný pád při nedostatku paměti, nastavení se uloží i bez zapisovací úlohy.

**Firmware brány 1.16.4** (ZIGMon 5.96.4): Pico 2 W už při zátěži webu nezamrzá (oprava síťové vrstvy: spojení, která lwIP uvolnila, se už nepoužívají).

**Firmware brány 1.16.3** (ZIGMon 5.96.3): dlaždice decku umí dlouhý stisk (časovač ZIGMonu); hledání Bluetooth, které samo neskončí, se po 16 s ukončí; Pico 2 W: `mem` a stránka System ho už neshodí, celé řádky v PuTTY, HTTPS hlídá paměť.

**Firmware brány 1.16.2** (ZIGMon 5.96.2): vypínač u každého zámku Yeelock a Tuya; import klíčů Yeelock ze souboru (tools/yeelock_key_dump.py); Pico 2 W naběhne (větší zásobník, watchdog, záznam postupu startu, nouzový režim).

**Firmware brány 1.16.1** (ZIGMon 5.96.1): stránka brány po restartu sama naběhne (a když byla otevřená přihlášená ze ZIGMonu, přihlásí se znovu); Core2 - jas od téměř tmy do maxima, zámek PINem jde zapnout a PIN nastavit i z webu; ZIGMon už nezabírá bráně spojení (chyby „the gateway does not answer“).

**Firmware brány 1.16.0** (ZIGMon 5.96.0): **M5Stack Core2** - zámek displeje PINem, nastavení displeje jako na Pi (slidery jasu, noc, ztlumení), krátký stisk tlačítka napájení uspí / probudí displej, baterie na displeji i na webu, hodiny RTC, opravy podle dokumentace M5, microSD (zvuky, nahrávky, formátování na FAT32, mezipaměť decku a obrazovek), probuzení zvednutím, Bluetooth s využitím PSRAM (s pojistkou proti pádům), úspora energie při zhasnutém displeji, ukládání nastavení Audio.

**Firmware brány 1.15.10** (ZIGMon 5.95.4): na **M5Stack Core2** jde zase uložit nastavení Audio (chyba „i2s_bclk: this board plays and listens over Bluetooth“).

**Firmware brány 1.15.9** (ZIGMon 5.95.3): **M5Stack Core2 s Audio se už nerestartuje dokola** - Bluetooth Classic se spustí jen když ho nastavení potřebuje (zvuk do Bluetooth reproduktoru, nahrávání z Bluetooth, role sluchátek), až po síti a HTTPS a jen když na něj zbývá paměť; vestavěný reproduktor a mikrofon ho nepotřebují. V **nouzovém režimu** jde modul vypnout (zůstane vypnutý i po Restart normally). Na Raspberry Pi nouzový režim teď opravdu nastane. Na stránce **Wi-Fi** brány je karta **Bluetooth radio** s vysílacím výkonem Bluetooth (výchozí maximum +9 dBm). Tlačítka na webu brány při načítání už neposkakují.

**Karta microSD v M5Stack Core2** (Audio 1.3.0, Deck 1.4.0, Screen 1.5.0): na stránce modulu Audio je karta **microSD card** - stav karty (typ, velikost, volné místo), seznam zvuků a nahrávek se společným vyhledávacím polem, přehrání (WAV i MP3) na výstupu brány, přejmenování, stažení, smazání, nahrání souborů z prohlížeče, **Record to the card** a přepínač **ZIGMon's recordings to**: ZIGMon / microSD / obojí (WAV 16 kHz mono do /rec; živý poslech jde vždy do ZIGMonu; plná karta nahrávání na ni zastaví a řekne to). Brána čte jen **FAT32** (exFAT ne): tlačítko **Format…** kartu naformátuje na FAT32 až po napsání slova FORMAT. V záložce Audio ZIGMonu jsou soubory z karty brány jako pady a hrají se přímo z karty („sd:/sounds/…“). Karta zároveň drží rozvržení decku s obrázky dlaždic a obrazovky ze ZIGMonu: po restartu je displej ukáže hned a ZIGMon pošle jen to, co se změnilo. Bez karty vše funguje jako dřív. Nová nastavení displeje: **Pick up / shake wakes the display** (jen s IMU MPU6886/BMI270, výchozí vypnuto) a **Save power while the display is dark** (výchozí zapnuto: CPU 80 MHz místo 240 při zhasnutém displeji, Wi-Fi, HTTPS a ZIGMon dál běží). Bluetooth Classic na Core2 počítá potřebnou interní RAM podle skutečných zásobníků úloh (~47 KB místo 90 KB, zbytek jde do PSRAM) a do logu píše, kolik si vzal; když brána při jeho startu spadne, příště ho nespustí, dokud ho v nastavení znovu nevyberete.

**Displej M5Stack Core2 jako u Pi Zero** (modul Screen 1.4.0): stránka modulu Screen na webu brány má stejné karty jako Pirate Audio - jas s náhledem (V provozu, Ztlumeno, V noci; displej se mění už při tažení posuvníku, uloží se po puštění), ztlumení po čase, noc dvěma úchyty přes 24 h, vypnutí v tichém režimu, další obrazovka sama, otočení o 180° (dotyk i tlačítka pod displejem se otočí s obrazem). Krátký stisk **tlačítka napájení** displej uspí (zhasne, zámek PINem se zapne), další stisk nebo dotyk ho probudí; podržení 6 s dál vypíná. Nová stránka **Battery** na displeji i karta Battery na webu: velký ukazatel baterie, nabíjení, proud a výkon (jen AXP192 - Core2 v1.0; AXP2101 v1.1 proud neměří), USB, teplota čipu, odhad doby do nabití / do vybití a graf posledních 10 minut. „Deck pages as“ na Core2 není (deck je dotyková mřížka obrázků ze ZIGMonu). Dále podle dokumentace M5Stack: vibrace je silnější (2,5-3,3 V, nastavitelná síla, vypínač „Touch vibration“), dotyk se čte každých 25 ms, zhasnutý displej přejde i do režimu spánku, nabíjení a přítomnost baterie se čtou ze správných registrů, procenta z měřiče AXP2101 nebo z křivky Li-ion, nabíjení 4,2 V bezpečným proudem; modul I2C má na Core2 výchozí piny Port A (32/33) a piny 6-11 (flash) odmítne; hodiny RTC nastaví čas po startu bez sítě a po každé synchronizaci NTP se uloží.

**Zámek displeje M5Stack Core2 PINem** (modul Screen 1.4.0, ve výchozím stavu vypnutý): na displeji na stránce Gateway tlačítko **Screen lock** (nebo podržení hodin na stránce Home 1,5 s) otevře stránku zámku: přepínač **Lock with a PIN**, **Set a PIN** / **Change PIN**, **Remove PIN**, **Lock now**. PIN má 4-8 číslic a zadává se dvakrát na klávesnici s kulatými klávesami; vypnutí, změna i odebrání chtějí nejdřív současný PIN. Jakmile se displej ztlumí nebo zhasne, zamkne se: ukazuje jen hodiny a „Tap to unlock“, první dotyk displej jen probudí, další otevře klávesnici a nic jiného (dlaždice, widgety, X/Y, přejetí, tlačítka pod displejem) nefunguje. Po 5 špatných pokusech klávesnice čeká 30 s, s každým dalším dvakrát déle (nejvýš 10 min), i po restartu. Uloží se jen solený hash PINu, PIN se nikam neposílá. Zapomenutý PIN odebere správce na webu brány v modulu Screen (karta **Screen lock**, tlačítko Remove PIN); tam jde zámek i vypnout.

**Firmware brány 1.15.8** (ZIGMon 5.95.1): v okně **Update…** a **Update all…** je volba **Gentle start** (výchozí vypnutá, platí jen pro danou aktualizaci): nová verze při zkušebním startu nastaví Wi-Fi na 8,5 dBm a po potvrzení (nebo rollbacku) se vrátí na nastavený výkon. Pomáhá bránám se slabým napájením, které se při startu resetují a vracejí na předchozí verzi. Vysílací výkon Wi-Fi a úsporný režim jsou nově na stránce **Wi-Fi** brány (karta Radio), ze stránky Network zmizely.

**Firmware brány 1.15.7** (ZIGMon 5.95.0): obrazovky ze záložky **Display** fungují i na **M5Stack Core2** (displej 320×240): stejné widgety, vzhledy a šablony jako u Pirate Audio. Klepnutí na widget spustí jeho akci (podle oprávnění decku, u akce s podržením po 0,7 s), X/Y jsou v horní liště, obrazovky se přepínají šipkami na okrajích, přejetím prstu nebo třemi tlačítky pod displejem. Pořadí stránek Core2 (home, deck, zigmon, audio, gateway) se nastavuje v modulu Screen na webu brány.

**ZIGMon 5.94.3**: *Get latest from GitHub* ukazuje průběh v okně (každý soubor zvlášť, SD image s MB) a ZIGMon si ukládá všechny soubory releasu (i factory image, UF2 pro Pico, zdrojový zip a SLZB-OS). Přepínač *Downloads from: ZIGMon · GitHub* určuje, odkud se stahuje (výchozí ZIGMon), stejnou volbu má i flasher.

**Firmware brány 1.15.6** (ZIGMon 5.94.2): brána posílá ZIGMonu jen platné UTF-8. Dřív jeden cizí název Wi-Fi sítě zachycený snifferem (v kódování Latin-1 nebo useknutý uprostřed znaku) způsobil, že ZIGMon odmítal všechny odpovědi brány („its answer is not JSON“) a hlásil ji jako offline. ZIGMon 5.94.2 takovou odpověď přečte i od brány s 1.15.5. Celý obraz SD karty pro Raspberry Pi Zero 2 W si ZIGMon stáhne z GitHubu do svého úložiště (Get latest from GitHub nebo Fetch SD image) a tlačítko SD image ho pak stáhne ze ZIGMonu.

**ZIGMon 5.94.1**: tlačítko **Flash a new ESP / Pico** nabízí v prvním kroku dvě karty, ESP32 (přes sériový port) nebo Raspberry Pi Pico 2 W (UF2 na disk RP2350). V tabulce firmwaru má řádek Raspberry Pi Zero 2 W tlačítko **SD image** (celý obraz karty z nejnovějšího release na GitHubu, s SHA-256) a řádek Pico 2 W tlačítko **UF2** pro první nahrání.

**Firmware brány 1.15.5** (ZIGMon 5.94.0): **dlaždice decku přesně jako klávesy Stream Decku** - ZIGMon každou dlaždici vykreslí kódem pluginu pro Stream Deck (všech 60 vzhledů, barvy, velikosti textu a prvků, co klávesa ukazuje) v přesné velikosti displeje a pošle ji bráně; Core2 i Pirate Audio ji zobrazí a výběr nakreslí přes ni. ZIGMon na serveru potřebuje Node.js 18+ (instalátor ho doinstaluje); bez něj brána kreslí dlaždice sama jako dosud. Dále: tlačítko Web page v ZIGMonu otevře web brány rovnou přihlášený (jednorázový 30s token), adresa zadaná přímo dál chce heslo; po čistém flashi jsou všechny moduly vypnuté (už nastavená brána si nechá své); párovací kód je zvýrazněný a kliknutím se zkopíruje, stránka se po spárování i po restartu obnoví sama; nová deska Raspberry Pi Pico 2 W.

**Firmware brány 1.15.4** (ZIGMon 5.93.6): **dlaždice decku jako klávesy Elgato decku** - Pirate Audio i Core2 kreslí každou dlaždici v jejím vzhledu (Classic, Minimal, Solid fill, Neon, Two-tone, Glass, Bold label, Status dot, Light, High contrast) a barvě; prázdné místo v mřížce zůstane prázdné a X ani dotyk na něj nikdy nepadne. Vzhled, barvu, vlastní název a pozici (přetažením) nastavíš v ZIGMonu u brány na záložce Deck.

**Firmware brány 1.15.3** (ZIGMon 5.93.3): **zvuk ze ZIGMonu** - hlasitost zvuku je podíl z hlasitosti brány (posuvník brány i Master fungují, i během přehrávání; siréna si drží svou), celý zvuk už nehlásí „stream stalled“. **Pirate Audio**: X skáče jen po dlaždicích s akcí (podržené X zpět), Y spustí a displej řekne výsledek, dlaždice s hodnotou jsou „shows only“; stránka Deck ukazuje rozložení ze ZIGMonu; jas podle vnímání oka až do 1 %. Tečky v menu se obnovují samy, uživatelé na Pi v jednom seznamu, nová hesla se zadávají dvakrát, karty se nedotýkají.

**Firmware brány 1.15.2** (ZIGMon 5.93.2): nová stránka **Pirate Audio** (posuvníky jasu, které mění displej hned při tažení, rotace jako obrázky HATu, obrazovky jako náhledy, noc jako 24h pruh, ukládání samo; jas funguje i před restartem softwarovým PWM). **Audio na Raspberry Pi**: spárované reproduktory vždy vidět s tlačítky Connect now / Disconnect / Use / Forget, pomalý BlueZ už nevyprázdní seznam ani nezežloutne modul. Nové widgety a vzhledy pro obrazovky z ZIGMonu. **Aktualizace přes OTA na Pi teď aktualizuje i pomocníka s právy roota a systémové soubory** (ověřené podpisem release klíče); jednou ručně: `sudo curl -fsSL -o /opt/zigmon-gw/zigmon-gw-helper.py https://raw.githubusercontent.com/falco81/ZIGMon/main/esp32/linux/pi/zigmon-gw-helper.py && sudo systemctl restart zigmon-gw` (nebo `sudo ./install.sh` z nového balíčku), dál už sama.

**Firmware brány 1.15.1** (ZIGMon 5.93.1): opravy ze čtvrtého kola hledání chyb. Nastavení modulu se během jeho zapínání nebo vypínání odmítne (409) místo napůl uložené změny; na Raspberry Pi se zapamatované jméno Wi-Fi sítě zapomene při novém připojení i odpojení a nikdy se neuloží prázdné; pomocník s právy roota čte authorized_keys jen ve složce .ssh, kterou si sám otevřel.

**Firmware brány 1.15.0** (ZIGMon 5.93): **podpora Raspberry Pi Zero 2 W**. Brána běží jako služba na Raspberry Pi OS Lite 64-bit, nainstaluje se instalačním balíčkem (`sudo ./install.sh`), na kartě v `zigmon-gw.txt` stačí SSID a heslo. Stejný web, párování se ZIGMonem, aktualizace ze ZIGMonu, GitHubu i souboru (dva sloty s návratem). Bluetooth audio do reproduktoru, BLE moduly (senzory, přítomnost, sniffer, proxy), zámky Yeelock a Tuya, GPIO/I2C/1-Wire, SSH a uživatelé, reboot a vypnutí celého Pi. Modul **Pirate Audio**: zvuk do sluchátek, displej s volitelnými obrazovkami, jas, noční režim, tlačítka otáčená s obrazem. Bez Wi-Fi snifferu, IR a 433 MHz.

**Firmware brány 1.14.0** (ZIGMon 5.92): **podpora M5Stack Core2** (v1.0 i v1.1). Je to klasické ESP32 s 8 MB PSRAM a 16 MB flash, takže aktualizace ze ZIGMonu, z GitHubu i přes USB fungují stejně jako u ostatních desek. Nový modul **Screen** (na Core2 zapnutý): stránky Home (hodiny, jméno, adresa, Wi-Fi, ZIGMon, varování), Audio, Gateway a stránky decku; mezi nimi tři tlačítka pod displejem nebo přejetí prstem, podsvícení po čase ztlumí, dotyk ho probudí, v tichém režimu ho jde vypnout, Identify displej rozbliká a zavibruje. Nový modul **Deck** (vypnutý): dlaždice na displeji, které rozložíš v ZIGMonu (Settings → Devices → brána → Deck) ze stejných položek jako Stream Deck a se stejnými oprávněními; stisk spustí ZIGMon a vrátí nový stav. V modulu Audio volba **Sounds to**: vestavěný reproduktor nebo spárovaný Bluetooth reproduktor. Bez BLE modulů (Bluetooth Classic zabírá rádio), bez IR, 433 MHz a WS2812 (nevejdou se do IRAM). V modulu Audio také volba **Record from**: vestavěný mikrofon (nahrává v každé roli kromě off; vestavěný reproduktor mezitím mlčí a hraje zas po nahrávce) nebo Bluetooth (role headphones). Na stránce Audio na displeji tlačítko **Hold for the siren**: podržené 0,7 s pustí sirénu (nejvyšší povolená hlasitost), puštěním ztichne; v tichém režimu nehraje. Na skutečném Core2 zatím nevyzkoušeno.

**Firmware brány 1.13.0**: **podpora ESP32-WROOM-32 je odebrána.** Bez PSRAM zabere jedno HTTPS spojení asi 36 KB z přibližně 50 KB interní RAM, které vedle Wi-Fi zbývají: web brány i volání ZIGMonu proto stále padala a brána se restartovala. Profil `esp32-wroom32`, jeho tabulka oddílů s updaterem (jeden aplikační oddíl) a build zmizely; náhrada se připravuje. Kód Bluetooth Classic v modulu audio ve zdrojích zůstává, jen se nesestavuje (`GW_WITH_BT_CLASSIC`, žádná deska ho nezapíná) – pro klasické ESP32 s PSRAM, např. ESP32-WROVER. Na všech deskách navíc oprava pádu: vypnutý Wi-Fi sniffer při příchodu popisu tvé sítě ze ZIGMonu sahal na svou tabulku, i když se nevešla do paměti (modul `wifisniff` 1.1.2). Na deskách bez PSRAM si brána od startu drží paměť pro jedno HTTPS spojení, takže ho fragmentace RAM nezablokuje.

**Firmware brány 1.11.3** (ZIGMon 5.89.0): hledání na stránkách brány je stejné jako v ZIGMonu. Ve Wi-Fi snifferu (přístupové body, klienti, kanály), v Bluetooth snifferu, ve výběru slyšených zařízení a ve filtru značek klimatizací je v poli × a trychtýř. Trychtýř nebo Ctrl+Space ukáže sloupce s příklady, po napsání `pole:` hodnoty s počty. Mezera znamená AND, `OR` nebo `|` jedno z, závorky seskupují, `-` nebo `NOT` neguje, `pole:a,b` cokoli z nich, `*` cokoli, „uvozovky“ přesný text.

**Firmware brány 1.11.2** (ZIGMon 5.88.0): zámky Tuya a Yeelock posílají ZIGMonu svou Bluetooth adresu (Yeelock až ji brána najde), takže Bluetooth sniffer na ostatních branách je označí jako **Yours**. Senzor Shelly BLU (SBHT-203C, SBBT-102C…) se v snifferu ukazuje vždy jako „Shelly BLU“, už se nepřepíná na „BTHome sensor“. Moduly mají vlastní verze, které se zvyšují s každou změnou (vpravo nahoře na stránce modulu): Wi-Fi sniffer 1.1.0, Bluetooth sniffer 1.1.0, Yeelock 1.1.0, Tuya 1.2.0, BLE sensors 1.2.0.

**Firmware brány 1.11.1** (ZIGMon 5.87.1): Bluetooth sniffer v Settings ukazuje kartu **Your devices from ZIGMon** (co ZIGMon poslal, kdy, kolik z toho je teď slyšet, tlačítko Refresh now), v Devices jsou jména ze ZIGMonu a filtr All / Yours / Others. Tvá zařízení mají zelený štítek **Yours**, důvěryhodná fialový **Trusted**, i ve Wi-Fi snifferu. Detail zařízení dekóduje, co vysílá: hodnoty teploměrů a senzorů (ATC1441, PVVX, MiBeacon, SwitchBot, Govee, BTHome, Ruuvi, Inkbird), majáky Eddystone a iBeacon, typy zpráv Apple, signál a surová data. Šifrované BTHome a MiBeacon se dešifrují jen klíčem zadaným u téže adresy v BLE sensors; jinak se ukáže „Encrypted – no key on this gateway“. Klíče se nehádají a nikdy se nevypisují.

**Firmware brány 1.11.0** (ZIGMon 5.87.0): **Bluetooth sniffer** - nový modul `blesniff`, ve výchozím stavu vypnutý (System → Modules). Poslouchá Bluetooth reklamy přes společný příjem brány (a přes rádio EFR32, je-li). Stránka má záložky Devices (všechna slyšená zařízení: jméno, výrobce, druh, adresa a zda je náhodná, signál, reklamy za sekundu, služby; klik otevře detail s přepínačem Trusted), Trackers (AirTag, Find My, SmartTag, Tile, Chipolo a jak dlouho jsou poblíž), Activity (graf za 60 minut, druhy zařízení, vytížení skenování), Security (upozornění), Export (soubor .pcap pro Wireshark s heslem správce a CSV tabulky) a Settings. Upozornění: cizí tracker poblíž delší dobu (výchozí 20 min; AirTag odloučený od majitele se pozná), zahlcení vyskakovacími okny pro párování (útok „BLE spam“, např. z Flipperu), náhlý příval nových adres a zařízení, které používá jméno vašeho zařízení z jiné adresy. Vážná upozornění jdou do ZIGMonu jako bezpečnostní události. Adresy a jména zařízení zůstávají na bráně, pokud v nastavení nezapnete „Send addresses to ZIGMon“. Brána vidí jen to, co zařízení vysílají do okolí, nikdy obsah spojení; telefony mění adresu každých pár minut, takže jeden telefon může být v tabulce víckrát.

**Firmware brány 1.10.1** (ZIGMon 5.85.1): **Router na CC2652P má stejné karty jako router na EFR32, i když jeho konzole neodpovídá.** Dřív dostal router s mlčící konzolí vlastní kartu jen s otiskem obrazu, bez tlačítka Join, bez mapy a bez dětí a sousedů. Teď brána router ponechá jako router: stránka ukáže kartu Zigbee router, Children and neighbors a mapu „Around it“ podle mapy sítě, kterou ZIGMon čte ze Zigbee2MQTT, dál Router console s Raw UART listen a tlačítka Refresh, Identify, Restart, Join a Leave. Refresh se konzole zeptá znovu (brána sama každou minutu) a do logu se zapíše, co CC2652P místo odpovědi poslal.

**Firmware brány 1.10.0** (ZIGMon 5.85): **Stránka rádia CC2652P na SLZB-06U je teď ve všech režimech stejná jako stránka EFR32 na SLZB-06Mg26U** - stejné karty ve stejném pořadí, stejné řádky i tlačítka, liší se jen názvy čipu. ZIGMon radio je pro CC2652P zabudované přímo ve firmwaru brány (dlaždice „built in“, instalace bez stahování). Naše buildy routeru Z-Stack (50 i 64 dětí) mají konzoli, takže router na CC2652P ukazuje síť, rodiče, děti, sousedy, čítače, mapu „Around it“, konzoli a akce Refresh, Identify, Restart, Leave a Join jako router na EFR32 (Z-Stack nezná RSSI rodiče, ukazuje se jeho LQI). Přibyla sekce *Images from ZIGMon* - ZIGMon drží a posílá obrazy koordinátoru a routerů pro CC2652P; OpenThread RCP od SMLIGHT nikdy (licence nedovoluje šíření), ten si brána stahuje přímo od výrobce. V režimu koordinátoru má teď i EFR32 i CC2652P mapu „Around it“ a seznam dětí a sousedů koordinátoru - podle mapy sítě, kterou ZIGMon čte ze Zigbee2MQTT. Koenkkův původní router bez konzole dál ukazuje jen kartu s otiskem obrazu. Na skutečné desce zatím nevyzkoušeno. **Rychlejší aktualizace:** ZIGMon posílá firmware brány i obrazy rádia jedním udržovaným spojením místo nového šifrovaného spojení pro každých 16 KB a branám s firmwarem 1.1.0 a novějším rychlostí 3,5 MB za minutu místo 1 MB (jejich pojistka vždy povolovala 4 MB za minutu). Brána při aktualizaci z GitHubu zapisuje do flash po 16 KB místo 4 KB.

**Firmware brány 1.9.0** (ZIGMon 5.84): **ZIGMon radio i na SLZB-06U.** Náš vlastní firmware rádia je teď sestavený i pro CC2652P (nástroji TI v GitHub Actions) a je čtvrtým režimem rádia. **Rádio SLZB-06U má teď stejnou stránku jako SLZB-06Mg26U:** modul *CC2652P radio* s podmoduly pod ním, karta *Radio mode* se čtyřmi režimy (ZIGMon radio, koordinátor Z-Stack, router Z-Stack i se 64 dětmi, Thread RCP), *Images from GitHub*, nahrání souboru *.hex* nebo *.bin*, most pro Zigbee2MQTT (`adapter: zstack`) a nastavení; samostatná stránka *Zigbee radio (CC2652P)* zmizela a zapnutí z 1.8.0 se převezme. V režimu ZIGMon radio fungují stejné funkce jako na SLZB-06Mg26U: BLE příjem a vysílání, dálkové ovladače 2,4 GHz, spektrum a podmoduly (Zigbee monitor, Interference guard, Green Power, BLE Long Range, Radio history, Range test). Na skutečné desce zatím nevyzkoušeno; zpět na koordinátor nebo router jde vždy přepnout.

**Firmware brány 1.8.0** (ZIGMon 5.83): **podpora SMLIGHT SLZB-06U** - stejná deska jako SLZB-06Mg26U, ale s rádiem TI CC2652P. Nový modul *Zigbee radio (CC2652P)*: rádio pracuje jako koordinátor Z-Stack přes TCP 6638 (Zigbee2MQTT `adapter: zstack`) nebo jako samostatný router. K dispozici je i router se 64 dětmi (vlastní build Koenkkova routeru) a Thread RCP od SMLIGHT přes TCP 6639 pro OpenThread border router; ten si brána stáhne přímo od SMLIGHT, protože jeho licence nedovoluje ho přibalit. Brána rádio sama rozpozná (zavaděč v ROM: čip, IEEE adresa, otisk obrazu; koordinátor odpoví na `SYS_PING`) a obraz nainstaluje přes zavaděč: z podepsaného vydání na GitHubu (Koenkkův koordinátor 20250321 a router 20250403), nebo nahraný soubor `.bin` či `.hex`. Před mazáním brána obraz zkontroluje a obraz, který by vypnul zavaděč, odmítne. Zavaděč je v ROM, takže nepovedenou instalaci jde vždy zopakovat. Flasher v ZIGMonu umí na každé SLZB vrátit původní SLZB-OS od SMLIGHT.

**Firmware brány 1.7.4** (ZIGMon 5.82.1): **víc volné vnitřní RAM na ESP32-C5.** Jen na C5, na ostatních čipech se nic nemění. Zásobník čekací úlohy událostí (`gw_poll`) a úlohy Bluetooth proxy (`gw_bproxy`) jsou v PSRAM a zásobník HTTPS serveru má 8 KB místo 10 KB. Dohromady to uvolní asi 12 KB vnitřní RAM, se zapnutou proxy. Počet HTTPS spojení (3), spojení proxy i všechny funkce zůstávají stejné. Úloha proxy je nově vidět ve výpisu `mem`.
