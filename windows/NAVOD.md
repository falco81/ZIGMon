# ZIGMon Notifier – návod

Malá aplikace pro Windows 10/11. Sedí vedle hodin na hlavním panelu, hlídá
čidla ZIGMonu, která si vyberete, a když se některé spustí (pohyb, otevřené
dveře, voda, kouř, plyn, CO, sabotáž, vibrace, stisk tlačítka – nebo
**podmínka**, kterou správce v ZIGMonu nastavil na libovolném zařízení, třeba
„teplota ≥ 25 °C“ nebo „hlavice přepnuta na eco“), ukáže vpravo dole na
zvoleném monitoru nad vším ostatním upozornění se zvoleným zvukem.

Od verze 1.4.0 (se ZIGMonem 5.59.4) umí i **SMS**: příchozí SMS ukáže
v okénku s tlačítkem Odpovědět, v okně **Messages** jsou konverzace a nové SMS
se píší kontaktům uloženým v ZIGMonu, a klávesa na **Stream Decku** umí ukázat
poslední SMS nebo otevřít novou zprávu. Viz „SMS a Stream Deck“ níže.

Od verze 1.4.2 (se ZIGMonem 5.60) má okno **Contacts** (kontakty): procházení
kontaktů ze ZIGMonu, a když to správce povolí, i jejich přidávání, úpravy,
mazání, import a export – stejně jako na stránce ZIGMonu. Viz „Kontakty“ níže.
A každé okno si pamatuje svou velikost, polohu, zda bylo maximalizované a na
kterém monitoru (viz „Okna si pamatují, kde byla“).

Od verze 1.4.3 je okno **Settings** jedním místem pro všechna nastavení a určuje
i to, co udělá klik, dvojklik nebo prostřední tlačítko na ikoně (viz „Nastavení“
níže). Od verze 1.4.4 se nic nenastavuje na dvou místech: nabídka u ikony má jen
rychlé akce a stav a okno Alert settings se stalo oddílem **Alerts** v okně
Settings (viz „Kde je které nastavení“).

## Instalace

1. **Stáhněte aplikaci ze svého ZIGMonu:** Settings → Messages → Desktop app →
   **Download ZIGMon Notifier** (vedle tlačítka je i otisk SHA-256 souboru).
   Uložte `ZigmonNotifier.exe` do složky, kam smíte zapisovat, třeba
   `%LOCALAPPDATA%\Programs\ZIGMon Notifier\` (kvůli aktualizacím ne do
   Program Files).
2. Aplikace potřebuje **.NET 10 Desktop Runtime** od Microsoftu (zdarma, jednou
   na počítač). Když chybí, Windows to při prvním spuštění řekne a nabídne
   stažení; ručně: https://dotnet.microsoft.com/download/dotnet/10.0 →
   „.NET Desktop Runtime 10“ pro Windows x64.
3. Spusťte `ZigmonNotifier.exe`. Je to jeden soubor, nic se neinstaluje a
   nepotřebuje práva správce.
4. Windows může poprvé varovat před nepodepsaným programem: „Další informace“ →
   „Přesto spustit“.

## Aktualizace

Nové verze přicházejí s aktualizacemi ZIGMonu a aplikace si je **sama stáhne ze
serveru, ke kterému je připojená** (po připojení a pak každých 6 hodin). Každou
aktualizaci nejdřív ověří: manifest musí být podepsaný **klíčem vydání ZIGMonu**
(Ed25519, klíč je zabudovaný v aplikaci) a stažený soubor musí mít přesně
podepsanou velikost a SHA-256. Nikdy nepřejde na starší verzi. Starý soubor
přejmenuje na `ZigmonNotifier.exe.old`, nový spustí a starý smaže; když se
cokoli nepovede, vrátí starou verzi zpět.

V okně Settings → **Start and updates** je **Update automatically** (zapnuto;
vypnuté = nová verze se jen ukáže a nainstaluje se kliknutím), **Check now**,
verze a řádek se stavem („Up to date“, „Updating to 1.3.0…“, „Update failed: …“).
Když nová verze čeká (automatické aktualizace vypnuté) nebo se právě instaluje,
nabídka u ikony ji ukáže jako jeden zvýrazněný řádek nahoře – „Update to 1.x.y
ready – Install“. Jinak (od 1.4.5, jako před 1.4.4) má nabídka u ikony řádek
**Check for updates** nad Settings… a vpravo u něj, jak dopadla poslední
kontrola; se zapnutými automatickými aktualizacemi se nalezená verze rovnou
nainstaluje. Od 1.4.6 zůstane nabídka po kliknutí otevřená jako před 1.4.4:
ikona řádku se během dotazu točí, pak ukáže výsledek barevnou tečkou (zelená
aktuální, červená chyba) a slovy pod řádkem.

## Nastavení

1. V ZIGMonu správce vytvoří klíč: **Settings → Messages → Desktop app**
   (pojmenujte ho třeba „Kancelář“, případně vyberte čidla). Klíč `zmn_…` se
   ukáže **jen jednou** – zkopírujte ho.
2. Při prvním spuštění se otevře okno **Connection** (později: pravé tlačítko na
   ikoně → Connection…). Zadejte adresu dashboardu (`https://…`), vložte klíč a
   klikněte **Test connection**. Zelená karta ukáže dům, verzi a jméno klíče.
   Pak **Save and connect**.
3. Pravé tlačítko → **Watched sensors…** (nebo dvojklik na ikonu): zapněte
   čidla, která mají upozorňovat. „Also when it clears“ upozorní i na návrat do
   klidu (dveře zavřeny, sucho, bez pohybu) nebo na to, že podmínka už neplatí.
   Každé sledované čidlo může mít **vlastní zvuk** (rozbalovací seznam pod ním,
   vedle tlačítko pro přehrání); „Default sound“ = zvuk ze Settings → Alerts.

   **(1.5.0) Options** pod každým sledovaným čidlem rozbalí vše, co může mít
   vlastní; vše začíná na „Default“ (= Settings → Alerts): **Card** (vypnuto:
   žádné okénko, jen zvuk, jednou), **Sound** (výchozí, **No sound**, vestavěný,
   vlastní .wav), **It plays** (jednou … do zavření), **Volume** (5–100 %),
   **The card closes** (po 10 s … nebo zůstane), **Keyboard focus**, **It clears**
   (nic / okénko se zvukem / okénko bez zvuku) a **Only on these days and hours**
   (dny, od–do v čase tohoto počítače, i přes půlnoc; mimo ně nic, nebo okénko
   bez zvuku). **Try it** ukáže zkušební okénko přesně podle nastavení, **Back to
   the defaults** vše vrátí; modrá tečka u Options značí čidlo s vlastním
   nastavením. Řádek pod čidlem říká, co jeho upozornění teď udělá.

   **(1.6.0) Windows ›** v nabídce v liště otevře vedle nabídky panel se všemi
   okny aplikace; **Zigbee map** kreslí síť (kolečkem zoom, tažením posun mapy,
   tažením zařízení ho přesunete – pamatuje si to i po zavření; Put back vrátí
   rozložení) a **Gateways** ukáže stav každé ESP32 brány. Otevřou je i klávesy
   Stream Decku: Gateway health svoje okno, Zigbee network seznam nebo mapu.

   **(1.10.0) Smoke detectors** (ZIGMon 5.79): všechny hlásiče kouře, plynu
   a CO, nejdřív ten v poplachu, pak offline – stav (Clear, SMOKE, GAS,
   CARBON MONOXIDE, Self-test, Offline), místnost, co hlídá, baterie a kdy se
   naposledy otestoval (po měsíci oranžově); vedle poplachy od startu ZIGMonu.
   Při poplachu se samo zeptá znovu. Otevře ho i klávesa Smoke detectors.

   **(1.10.1) Bluetooth sniffers** (ZIGMon 5.87): v záložce ZIGMon alerts nová
   skupina druhů upozornění z Bluetooth snifferů bran – cizí tracker poblíž,
   zahlcení vyskakovacími okny pro párování, zařízení s jménem vašeho zařízení
   a ostatní; každý druh s vlastním vypínačem a zvukem, ve výchozím stavu
   vypnuté jako ostatní druhy. Okno Security ukáže u výstrahy „Bluetooth sniffer“.

   **(1.13.1)** (ZIGMon 5.93.3): Flash an ESP i okno SD karty umí vzít image **přímo z GitHubu** bez ZIGMonu (pro ESP podepsaný seznam firmwarů, pro Raspberry Pi image z GitHub Release, oboje ověřené SHA-256); tmavé záhlaví u všech oken.
   **(1.13.2)** (ZIGMon 5.93.5): okno SD karty vidí kartu ve čtečce (dřív hlásilo „no card“, i když karta byla vložená): velikost karty se čte způsobem, který nepotřebuje práva správce.
   **(1.13.3)**: název Wi‑Fi sítě jde vždy napsat, i na PC bez Wi‑Fi karty (dřív seznam nebral klávesy); každé nové heslo se zadává **dvakrát** (Wi‑Fi a admin heslo u SD karty i u ESP), s kontrolou shody a tlačítkem Další / Apply odemčeným až ve chvíli, kdy se obě shodují.
   **(1.14.0)** (ZIGMon 5.94.0): **Raspberry Pi Pico 2 W** v okně Flash an ESP: nahrání souboru UF2 na disk RP2350 (deska se drží tlačítkem BOOTSEL), zapisuje se jen na disk, jehož INFO_UF2.TXT jmenuje RP2350 a který obsahuje jen soubory zavaděče, kontrolováno znovu těsně před zápisem; pak nastavení přes USB stejně jako u ESP.
   **(1.13.0) Flash an ESP / Set up over USB** (ZIGMon 5.93.2): nahrání firmwaru do ESP a jeho nastavení přes USB přímo z aplikace, se stejnými volbami jako webový flasher (záloha, podepsaný firmware ZIGMonu, SLZB-OS, vlastní image, update do druhého slotu, Wi-Fi ze skenu ESP, jméno, hostname, spárování). Každá z těchto funkcí i zápis SD karty pro Raspberry Pi potřebuje svůj přepínač u klíče (řádek Devices v Settings → Desktop app), ve výchozím stavu vypnutý. V nabídce u ikony jsou všechny tři (SD karta pro Raspberry Pi, Flash an ESP, Set up over USB) v rozbalovacím panelu **Devices**, stejně jako Windows. Okno SD karty je průvodce (Image → Karta → První start → Zápis); seznam karet se sám mění, když čtečku nebo kartu zasuneš či vytáhneš; karta vložená už před otevřením okna je zašedlá - vyndej ji a zasuň znovu. Seznam sériových portů v okně ESP se také mění sám.
   **(1.12.1)** Zápis a záloha SD karty: pomocník drží během práce otevřené všechny složky, kam zapisuje, a odmítne odkazy a reparse body; záloha nejdřív ověří cílové místo, starší soubor odsune stranou a vrátí ho, když nový nevznikne, a dialog začíná v tvých Dokumentech. Poznává i značkové čtečky karet (Transcend RDF, SanDisk SDDR / MobileMate / ImageMate, Kingston FCR / MobileLite).
   **(1.12.0) Raspberry Pi SD card** (ZIGMon 5.93): v nabídce nový řádek, který zapíše obraz brány pro Raspberry Pi Zero 2 W na microSD kartu ve čtečce USB (nebo kartu zazálohuje do souboru) a rovnou na ni uloží nastavení `zigmon-gw.txt`. Nabídne jen kartu vloženou až při otevřeném okně a nikdy disk počítače; zápis potvrdíš napsáním velikosti nebo ERASE.
   **(1.11.0) Audio** (ZIGMon 5.90): v nabídce v oznamovací oblasti nový řádek
   Audio – siréna na všech výstupech, zastavení zvuku, přehrání zvuku z knihovny
   ZIGMonu a Listen live (živý poslech brány, třeba mikrofonu nebo zvuku z TV).
   Každá z těch tří možností je ve výchozím stavu vypnutá; povolí je správce
   v ZIGMonu (Settings → Messages → Desktop app).

   Záložka **ZIGMon alerts** totéž pro trvalá upozornění ZIGMonu podle druhu:
   zlé dvojče Wi-Fi, útoky na vaši Wi-Fi (deautentizace), rušení Wi-Fi, záplavy
   a ostatní Wi-Fi, kritické zprávy vašich pravidel, ostatní bezpečnostní
   upozornění. Každý druh lze na tomto počítači vypnout (bez okénka i zvuku –
   v okně Alerts zůstane) nebo mu dát vlastní okénko, zvuk, hlasitost a časy.
   Klíč tato upozornění dostává, když mu správce v ZIGMonu povolí přehled
   v liště. Pozastavení upozornění a hlavní vypínač zvuku (Settings → Alerts)
   mají vždy přednost.
4. **Podmínky** (ZIGMon 5.58 a novější) se zakládají v ZIGMonu u klíče:
   Settings → Messages → Desktop app → klíč → **Conditions** → Add condition
   (libovolné zařízení a atribut; > ≥ < ≤ = ≠, mezi, mimo, obsahuje, zapnuto/
   vypnuto, změna; s hysterezí). V aplikaci se pak objeví mezi čidly s ikonou
   budíku, podmínkou slovy a aktuální hodnotou – stačí je zapnout.

## Nastavení (od verze 1.4.3; od 1.4.4 jediné místo)

Pravé tlačítko → **Settings…** otevře jedno místo pro všechna nastavení
aplikace. Vše se ukládá hned. Seznam vlevo přejde na každý oddíl (Tray icon,
Alerts s pododdíly Sound / Pop-up window / SMS pop-ups, Start and updates,
Connection, Windows) a při posouvání stránky označuje ten, který je právě
nahoře. Okno si pamatuje velikost a místo jako ostatní okna.

### Kde je které nastavení (od 1.4.4)

| Nastavení | Do 1.4.3 | Od 1.4.4 |
| --- | --- | --- |
| Kliky na ikonu | Settings | Settings → Tray icon |
| Zvuk zapnout/vypnout | nabídka, Settings, Alert settings | Settings → Alerts → Sound |
| Výchozí zvuk, vlastní .wav, jak dlouho, hlasitost | Alert settings | Settings → Alerts → Sound |
| Vytáhnout dopředu a převzít klávesnici | nabídka, Settings, Alert settings | Settings → Alerts → Pop-up window |
| Samo se zavře po, Zobrazovat na | Alert settings | Settings → Alerts → Pop-up window |
| Okénka s SMS, zvuk SMS, klávesy Stream Decku | Alert settings | Settings → Alerts → SMS pop-ups |
| Pozastavit upozornění (15 min, 1 h, do odvolání) / Resume | nabídka, Settings | nabídka (rychlá akce); Settings jen během pozastavení ukáže „Alerts paused until 14:30 – Resume“ |
| Spouštět s Windows | nabídka, Settings | Settings → Start and updates |
| Automatické aktualizace, Check now, verze | nabídka, Settings | Settings → Start and updates (nabídka ukáže jen verzi připravenou k instalaci) |
| Adresa a klíč | okno Connection (z nabídky, ze Settings) | okno Connection ze Settings → Connection; v nabídce je Connection… jen do nastavení a připojení |
| Reset window positions | Settings | Settings → Windows |
| U čidla: sledovat, vlastní zvuk, i při uklidnění | Watched sensors | Watched sensors (u jednotlivých čidel, ne celkové nastavení); od 1.5.0 i okénko, délka, hlasitost, zavírání, klávesnice, časy – a totéž pro druhy upozornění ZIGMonu (záložka ZIGMon alerts) |
| Kontakty jako karty nebo seznam | Contacts | Contacts (zobrazení toho okna) |

**Nabídka u ikony** (pravé tlačítko) má jen rychlé akce a stav: záhlaví (dům,
připojení), verzi připravenou k instalaci, Watched sensors…, Connection… (jen
před nastavením nebo bez připojení), Write an SMS…, Messages… a Contacts…
(ztlumené s důvodem, když je ZIGMon nepovoluje), **Pause alerts** (15 min / 1 h /
do odvolání, Resume), Test alert, Open ZIGMon, **Settings…** a Exit s číslem
verze. `settings.json` se nezměnil: soubor z 1.4.3 se načte, jak byl, a klik
nastavený na `alertSettings` otevře Settings v oddílu Alerts.

* **Tray icon (ikona u hodin)** – co udělá které tlačítko myši na ikoně:
  **Click** (klik), **Double-click** (dvojklik), **Middle click** (prostřední
  tlačítko), **Ctrl + click** a **Shift + click**. Každé může: ukázat nabídku,
  otevřít Messages, napsat SMS, Contacts, Watched sensors, otevřít ZIGMon
  v prohlížeči, Settings: Alerts, pozastavit / obnovit upozornění (do odvolání;
  malá karta řekne, co se stalo), ukázat zkušební upozornění, otevřít Connection –
  nebo nic. **Pravé tlačítko vždy otevře nabídku**, takže nabídka (a Settings)
  se nikdy neztratí.
  * Výchozí nastavení je přesně to, co dělala verze 1.4.2: **dvojklik otevře
    Watched sensors** (dokud aplikace není nastavená, Connection), ostatní kliky
    nedělají nic. **Restore defaults** je vrátí.
  * **Klik a dvojklik.** Když má dvojklik nastavenou akci, klik počká dobu
    dvojkliku z Windows (Nastavení → Bluetooth a zařízení → Myš; obvykle 500 ms),
    než něco udělá – dvojklik tak udělá jen akci dvojkliku, nikdy navíc i akci
    kliku. Bez akce dvojkliku klik reaguje hned. Ctrl/Shift + klik čekají stejně,
    prostřední tlačítko nečeká nikdy.
  * **Zamčené akce.** Messages, Write an SMS a Contacts jde vybrat, i když je
    ZIGMon tomuto počítači nepovoluje; u řádku pak stojí „Locked now“ a klik
    ukáže stejnou kartu jako zamčené řádky v nabídce – co zapnout v ZIGMonu
    (Settings → Messages → Desktop app → klíč tohoto počítače). Dokud aplikace
    není nastavená, otevřou (stejně jako Watched sensors a Open ZIGMon) okno
    Connection.
* **Alerts (upozornění)** – **Sound**, **Pop-up window** a **SMS pop-ups** (viz
  níže), tlačítko **Test alert** a – jen když jsou upozornění pozastavená – řádek
  „Alerts paused until 14:30“ s **Resume**. Samotné pozastavení je v nabídce.
* **Start and updates** – spouštění s Windows, automatické aktualizace, verze
  a **Check now** (nebo **Install x.y.z**, když nová verze čeká), se stavem.
* **Connection** – dům a stav připojení a tlačítko **Connection…**, které otevře
  okno Connection (průvodce nastavením: adresa, klíč, test, certifikát, odebrání).
* **Windows (okna)** – kolik oken si pamatuje své místo, a **Reset window
  positions**: všechna okna zapomenou velikost a polohu a příště se otevřou zase
  uprostřed (okno, které je právě otevřené, si místo znovu uloží, až ho posunete
  nebo změníte jeho velikost).

Nastavení jazyka ani formátu času aplikace nemá: mluví anglicky a časy se řídí
místním formátem Windows.

Ukládá se do `settings.json` (oddíl `trayClicks`: `click`, `doubleClick`,
`middleClick`, `ctrlClick`, `shiftClick`, každé jedno z `menu`, `messages`,
`compose`, `contacts`, `sensors`, `open`, `alertSettings`, `pause`, `test`,
`connection`, `nothing`; `alertSettings` otevře Settings v oddílu Alerts);
neznámá hodnota se čte jako výchozí. Okno Settings si pamatuje své místo jako
ostatní okna (`windows.settings`).

### Settings → Alerts (nastavení upozornění)

Do verze 1.4.3 samostatné okno Alert settings; vše se ukládá hned a aplikace si to pamatuje:

* **Zvuk** – zapnout/vypnout; výchozí zvuk: Chime, Doorbell, Bell, Beeps, Pulse,
  Alarm, Siren, Klaxon nebo **vlastní soubor .wav** (nekomprimovaný, do 20 MB;
  když ho nejde přečíst, zahraje výchozí zvonek).
* **Jak dlouho hraje** – jednou, 5 s, 15 s, 30 s, 1 min, 5 min, nebo dokud
  upozornění nezavřete (nejdéle 30 minut). Dismiss, Mute, Open ZIGMon i Esc
  zvuk hned zastaví, stejně jako zavření posledního upozornění.
* **Hlasitost** – 0–100 % hlasitosti Windows, tlačítko Test.
* **Samo se zavře po** – nikdy, 10 s, 30 s, 1 min, 5 min, 15 min (čas běží
  znovu, když se čidlo spustí znovu, když do karty s SMS přibude další SMS, nebo
  když je nad kartou myš – po odjetí myši má karta zase celý čas).
* **Zobrazovat na** – hlavní monitor, monitor s kurzorem myši, nebo konkrétní
  monitor (podle čísla displeje ve Windows; když je odpojený, použije se hlavní,
  dokud se nevrátí). „Show me“ tam ukáže zkušební upozornění.
* **Vytáhnout dopředu a převzít klávesnici** (Pop-up window).
* **SMS pop-ups** – okénko při příchozí SMS, zvuk SMS (Chime, Doorbell, Bell nebo
  Beeps) a reakce na SMS klávesy Stream Decku.

**Okénka s SMS se řídí stejnými třemi nastaveními** (od 1.4.1; v části SMS
pop-ups to stojí napsané): samy se zavřou po zvolené době – ale nikdy, dokud v nich
píšete odpověď (pole pro odpověď je otevřené a je v něm text) nebo se odpověď
odesílá, ani když je otevřená jejich nabídka pravého tlačítka – ukážou se na
zvoleném monitoru a s „Vytáhnout dopředu“ převezmou klávesnici. Ve verzi 1.4.0
čekala karta s SMS nejméně 30 s bez ohledu na nastavení, a když měla klávesnici,
nezavřela se vůbec. Samostatné „okénko s SMS se zavře po“ záměrně není: jedno
nastavení pro všechny karty je jednodušší.

## Používání

* Tečka na ikoně: **zelená** připojeno, **šedá** připojuje se, **červená**
  problém (najeďte myší pro důvod), **oranžová** upozornění pozastavena.
* Pravé tlačítko (od 1.4.4): stav, verze připravená k instalaci, výběr čidel,
  připojení (jen do nastavení a připojení), napsat SMS, Messages, Contacts,
  pozastavení (15 min / 1 h / do odvolání, Resume), zkušební upozornění, otevřít
  ZIGMon, Settings…, ukončit. Žádné přepínače: všechny jsou v okně Settings.
* Klik, dvojklik, prostřední tlačítko (od 1.4.3): podle okna Settings; výchozí
  je, že dvojklik otevře Watched sensors.
* Upozornění: **Open ZIGMon**, **Mute 1 h** (jen toto čidlo na hodinu),
  **Dismiss** (nebo Esc). Najednou nejvýš čtyři; opakované spuštění téhož čidla
  jen zvýší počítadlo (×2, ×3 …).
* **Zkušební upozornění ze ZIGMonu** (od verze 1.3.0): v ZIGMonu Settings →
  Messages → Desktop app má každý klíč tlačítko **Test alert**. Počítač s tímto
  klíčem hned ukáže upozornění „Test alert“ – i když nesleduje žádné čidlo, je
  pozastavený nebo ztlumený. Starší verze aplikace se nejdřív sama aktualizuje.
* **Okna si pamatují, kde byla** (od 1.4.2): Messages, Contacts, Settings,
  Watched sensors a Connection se otevřou znovu ve velikosti a na místě, kde jste
  je nechali, maximalizovaná, pokud byla, na stejném monitoru – i mezi monitory
  s různým zvětšením (125 %, 150 % …). Když tento monitor už připojený není, nebo
  by okno bylo z větší části mimo obrazovku, otevře se na monitoru pod myší
  (jinak na hlavním), celé uvnitř jeho pracovní plochy, a pokud se vejde, ve
  stejné velikosti; nikdy menší, než je jeho minimum. Ukládá se do
  `settings.json` (oddíl `windows`) chvíli po posunutí nebo změně velikosti a při
  zavření; minimalizované okno se jako minimalizované nikdy neuloží. Vyskakovací
  karty (upozornění, SMS) se tím neřídí – drží se monitoru zvoleného v Settings
  → Alerts – a malé otázky (Delete …?) se otevřou nad oknem, ke kterému patří.

## Přehled v nabídce ikony a bezpečnostní upozornění

Potřebuje ZIGMon 5.63 nebo novější a svolení správce pro klíč tohoto počítače:
**Overview in the tray** v ZIGMonu Settings → Messages → Desktop app (úprava
klíče, nebo přepínač **Tray** na jeho řádku). Pro každý klíč je **vypnuté**, dokud
ho správce nezapne. Bez něj v nabídce žádný takový oddíl není.

* **Nabídka ukáže dům na první pohled**, nahoře: **Power now** (kolik právě berou
  měřené zásuvky a světla, kolik jich je zapnutých, a malá křivka poslední
  hodiny), **Low batteries** (kolik baterií je na hranici varování ZIGMonu nebo
  pod ní – *Battery warning*, výchozí 30 % – a pět nejslabších), **Offline** (kolik
  zařízení ZIGMon považuje za nedostupná – hlášená offline, mlčící déle než jeho
  hranice, nebo nikdy neslyšená – a pět z nich, nejdéle pryč první) a **Alerts**
  (trvající upozornění, nejnovější první, s barvou a stářím). Skupina, kde je vše
  v pořádku, to řekne zeleně („All online“). **Každý řádek otevře okno přímo
  v aplikaci – nikdy prohlížeč:** Power now → **House power**, Low batteries →
  **Batteries**, Offline → **Offline devices**, Alerts → **Alerts** (řádek pod
  skupinou otevře okno rovnou na té baterii, zařízení nebo upozornění). Druhé
  kliknutí, když je okno vepředu, ho zavře; je-li za jinými okny nebo
  minimalizované, přenese ho dopředu – stejně jako klávesa Stream Decku. Okna
  popisuje oddíl „Okna aplikace“ níže; bez **Topic windows** pro klíč tohoto
  počítače se otevřou také a řeknou přesně, které oprávnění má správce zapnout.
* **Žádný provoz navíc, žádné čekání.** Přehled přichází s dotazem `hello`, který
  aplikace posílá tak jako tak při otevření nabídky a každé dvě minuty. Nabídka
  se otevře hned s tím, co aplikace má („Updated 2 min ago“), a překreslí se, až
  přijde čerstvá odpověď.
* **Bezpečnostní upozornění jako karty** – se stejným svolením se každé nové
  trvající upozornění ZIGMonu (**zlé dvojče** vaší Wi-Fi, které zachytí sniffer
  brány ESP32, deautentizační útok, jakékoli kritické upozornění) ukáže jako
  červená karta s tlačítkem **Show**, které otevře okno **Alerts** v aplikaci
  přesně na tomto upozornění (posunuté a zvýrazněné) – ne prohlížeč. Zlé dvojče
  je vždy kritické. Při pozastavených
  upozorněních počká na nástěnce; totéž upozornění podruhé nevyskočí.
* **Jen jména.** Žádná IP, MAC ani adresa Zigbee; odkaz Show otevře jen adresu
  nástěnky nastavenou v Connection – odkaz od serveru se vezme jen jako místo na
  ní (`#…`, `/…`), nikdy celá adresa.

## Dálkový ovladač TV (od verze 1.4.4)

Potřebuje ZIGMon 5.62 nebo novější a svolení správce pro klíč tohoto počítače:
Settings → Messages → Desktop app → klíč → **TV remote** (tlačítka, hlasitost,
kanály, zapnutí, aplikace) a zvlášť **TV remote: type text** (psaní na TV). Obojí
je na každém klíči **vypnuté**, dokud ho správce nezapne, a ZIGMon to kontroluje
při každém stisku; v dialogu klíče lze povolit jen některé TV a ovladače. Se
starším ZIGMonem řádek v menu chybí; když ho ZIGMon nepovoluje, je zašedlý
a řekne, co zapnout.

Otevře se z menu ikony (**TV remote…**), kliknutím na ikonu nastaveným na
**TV remote** (Settings → Tray icon), v Settings → TV remote → **Open the remote**,
nebo – když ji zapnete – klávesovou zkratkou odkudkoli.

* **Která TV** – rozbalovací seznam ukazuje televize, které ZIGMon zná (Samsung,
  LG, Apple TV), a **Bluetooth ovladače** bran, které nepatří žádné TV (PC,
  přehrávač), každou s tečkou (zapnutá, standby/vypnutá, neznámo) a stavem.
  Řádek pod ním říká, jak tlačítka jdou: po síti, přes Bluetooth ovladač brány,
  nebo po síti a Bluetooth jako záloha – jak je u té TV nastaveno v ZIGMonu.
  Naposledy zvolená TV se příště zvolí znovu.
* **Ovladač** – zapnutí (pravé tlačítko: zapnout / vypnout), Source, Info, Menu;
  kulatý ovladač se šipkami kolem **OK**; Back, Home, ztlumení, Exit; hlasitost
  a kanály jako kolébky po stranách; předchozí / přehrát-pauza / stop / další.
  Tlačítko, které zvolená TV nemá, je zašedlé. **Podržená** šipka, hlasitost,
  kanál nebo Backspace se opakuje (po 0,45 s asi šestkrát za sekundu; další
  stisk se nikdy nehromadí za tím, který ještě nedošel, a podržení samo skončí
  po 20 s). OK, zapnutí a aplikace se neopakují.
* **Čísla** (zapnete přepínačem) – 1–9, 0, předchozí kanál a seznam kanálů, kde
  je TV má, a čtyři barevná tlačítka.
* **Aplikace** (TV po síti) – oblíbené aplikace TV jako tlačítka, **All apps** pro
  ostatní; kliknutí ji spustí.
* **Type on TV** (psaní na TV) – pole, **vložit ze schránky**, **Send** (nebo
  Enter), **Enter after** (po textu stiskne na TV Enter: hledání začne),
  **Send as you type** (každé písmeno odchází hned; smazané písmeno se na TV smaže,
  kde to jde – přes Bluetooth) a oko, které skryje psaný text (heslo). Samsung
  a LG po síti napíšou jakákoli písmena; přes Bluetooth ovladač jen písmena,
  číslice a interpunkci americké klávesnice (aplikace to řekne předem). Samsung
  bere celý text najednou, proto je „Send as you type“ jen pro LG a Bluetooth;
  na Apple TV se píše jen přes Bluetooth ovladač, který je s ní propojený.
* **Use this keyboard on the TV** (Ctrl + Shift + K) – dokud má ovladač fokus,
  klávesnice PC jde do TV; okraj okna se rozsvítí a pruh to řekne. Šipky a Enter
  posouvají a potvrzují; Esc a Backspace jsou Zpět (Backspace při psaní přes
  Bluetooth maže); Home / End jsou Home / Exit; Page Up / Down kanál;
  Ctrl + nahoru / dolů, + / − a klávesy hlasitosti hlasitost; mezerník a mediální
  klávesy přehrávání; klávesa menu, F1, F2 jsou Menu, Info, Guide; písmena
  a číslice se píšou na TV (nebo jsou číslice tlačítka čísel – Settings → TV
  remote); **Ctrl + V** vloží schránku jako text. **Podržením Esc** (asi
  sekundu) nebo Ctrl + Shift + K klávesnici vrátíte. Kombinace s Alt a klávesou
  Windows se nikdy neberou (Alt + Tab, Alt + F4 fungují), a když okno ztratí
  fokus, nic dalšího se neposílá. Tlačítko s otazníkem vypíše klávesy.
* **Kolečko myši** nad ovladačem: hlasitost (nebo kanál, šipky nahoru / dolů, nebo
  nic – Settings → TV remote).
* **Připínáček** drží ovladač nad ostatními okny.
* Co ZIGMon odpoví, ukáže pruh nahoře: TV ve standby, Bluetooth hostitel, který
  zrovna nedrží spojení brány, příliš mnoho stisků najednou (ZIGMon vezme od
  jednoho klíče nejvýš 12 tlačítek za sekundu a 600 za minutu, 5 textů za
  sekundu, 90 za minutu a 3000 znaků za minutu), odebrané svolení. Čtečky
  obrazovky slyší název každého tlačítka, stav a tyto zprávy.

**Settings → TV remote**: co ZIGMon tomuto počítači povoluje; **klávesová zkratka
otevře ovladač odkudkoli** (ve výchozím stavu vypnutá; Ctrl + Alt + R,
Ctrl + Shift + R, Ctrl + Alt + T nebo Ctrl + Alt + F12 – Windows RegisterHotKey,
takže aplikace vidí jen tu jednu kombinaci, nikdy jiné klávesy); kolečko myši;
zda se písmena a číslice píšou na TV. Uloženo v `settings.json` pod `remote`.
Posílání klávesnice do TV je po spuštění vždy vypnuté.

**Bezpečnost.** Aplikace zůstává klientem: neotevírá žádný port a nic
neposlouchá; každý stisk je dotaz na ZIGMon s klíčem v hlavičce, jen z domácí
sítě, a ZIGMon ho pošle do TV. Psaný text může být heslo: aplikace ho nikdy
nezapisuje do logu ani neukládá (pole se po odeslání a při zavření okna vyprázdní)
a ZIGMon si do logu zapíše jen počet znaků – nikdy text.

## Okna aplikace: House power, Batteries, Offline devices, Alerts

Vše, kam vedou řádky přehledu, je přímo v aplikaci, ve stejném tmavém vzhledu jako Messages, Contacts a ovladač TV:
záhlaví (téma, shrnutí, **Live**, obnovit a malá ikona, která tutéž stránku otevře v ZIGMonu v prohlížeči – nic
ji nepotřebuje), čtyři čísla a vlastní pohled tématu. Okno se otevře hned s tím, co ukazovalo naposledy, ptá se
ZIGMonu na pozadí jen dokud je otevřené, pamatuje si velikost a místo, v úzkém okně skládá sloupce pod sebe a ovládá
se klávesnicí (Tab mezi ovládacími prvky řádků, šipky v seznamu, Ctrl+F hledání, Esc smaže hledání a pak okno zavře,
F5 se zeptá znovu).

* **House power** – celkový příkon, poslední hodina nebo den jako graf (najetím myši watty), dnešní kWh a jejich
  cena podle ceny za kWh v ZIGMonu, **spotová cena teď**, jsou-li spotové ceny zapnuté, a každá měřená zásuvka
  a světlo seřazené podle odběru: watty, podíl, dnešní kWh, „by hand“, když je ručně převzala ruka od pravidel –
  a **přepínač** u každé, kterou smí tento počítač spínat (**Switch from the app**). Pravým tlačítkem na řádku
  „Switch on and keep it on (rules leave it alone)“ a „Switch off and give it back to the rules“. Sepnutí proběhne
  přesně jako stisk klávesy Stream Decku: pravidla vědí, že sepnula ruka, „off“ zruší časovač, v událostech je
  jméno této aplikace. Zásuvku, kterou ZIGMon jen měří, nesepne nikdy; u té, která není v seznamu klíče, je zámek
  (bublina řekne proč).
* **Batteries** – každé zařízení s baterií, nejslabší první, v barevných pásmech, jak dlouho vydrží (trend
  ZIGMonu za 30 dní), kdy bylo naposledy slyšet, místnost a model; **All / Low** a hledání (jméno, místnost, model;
  na diakritice a velikosti písmen nezáleží).
* **Offline devices** – každé nedostupné nebo zmlklé zařízení (tatáž, která počítá nabídka), nejdéle pryč první:
  jak dlouho je pryč, kdy bylo naposledy slyšet, místnost, přes který router nebo bránu, model a ikona druhu;
  filtr podle druhu (Zigbee, Bluetooth, Gateway, Socket …) a hledání. Zařízení, které se během otevřeného okna
  vrátí, ukáže na minutu a půl zelený řádek **Back online**.
* **Alerts** – trvající upozornění (dokud je někdo neviděl) a bezpečnostní upozornění za 24 hodin (sniffery Wi-Fi
  bran: závažnost, brána, SSID a kanál zlého dvojčete – adresa přístupového bodu se nikdy neposílá – a počet
  z detekce průniků) a časová osa bezpečnostních událostí. **Acknowledge** jednoho trvajícího upozornění (**Topic
  windows: acknowledge**); **Hush…** ztiší oznámení upozornění na hodinu, čtyři hodiny nebo do 07:00 a **Hear them
  again** je zase pustí (**Hush alerts**) – pro všechny, jako ztišení ze Stream Decku.

**Oprávnění (v ZIGMonu, pro každý klíč, vše výchozí vypnuto)** – Settings → Messages → Desktop app → klíč:
**Topic windows** (samotná okna), **Topic windows: acknowledge**, **Switch from the app** (všechny zásuvky a světla,
nebo jen zaškrtnuté) a **Hush alerts**. Každé z posledních tří otevře i okna. ZIGMon je kontroluje při každém dotazu
(jinak 403); okno bez oprávnění řekne doslova, o které požádat.

## Okna ze Stream Decku: přehledy témat a vlastní ovladač televize (od verze 1.4.7)

Potřebuje ZIGMon 5.63 nebo novější a ZIGMon for Stream Deck 1.3.6 na stejném počítači. Tlačítko Stream Decku
nastavené na **Open in ZIGMon app** (v nastavení tlačítka „A press of the key“) otevře okno této aplikace;
stisknuté znovu, když je okno vpředu, ho zavře. Je-li okno otevřené, ale schované za jinými (nebo
minimalizované), stisk ho přenese dopředu. Okno zavřené vlastním křížkem se dalším stiskem otevře znovu. Dokud je
okno otevřené, má tlačítko vpravo nahoře malou modrou tečku.

* **Okna témat** - Network security (zabezpečení sítě), Windows & doors (okna a dveře), Batteries (baterie),
  Zigbee network, House power (příkon domu), Heating (topení). Tlačítka Network security, Windows & doors,
  Batteries, Zigbee network, House power a Heating everywhere otevírají své vlastní; Away / Home otevře topení;
  ZIGMon status, Room a SMS to, které je vybrané v jejich nastavení. Každé okno má nahoře čtyři údaje a pod nimi
  přehled:
  * **Network security** - trvající upozornění od nejnovějšího, u každého **Show** (to upozornění v ZIGMonu
    v prohlížeči) a **Acknowledge** (potvrzení, jen je-li povolené, viz níže); posledních 24 hodin po hodinách
    (kritická nad varováními, najetí myší ukáže počet); odkud události přišly (Suricata, Wi-Fi sniffer brány,
    ZIGMon); „evil twin“ vaší Wi-Fi, pokud ho sniffer viděl; nedávné události.
  * **Windows & doors** - všechna okna a dveře po místnostech, otevřená napřed, s tím, jak dlouho jsou otevřená
    (červeně po 30 minutách, nebo hned, když se v místnosti topí); nedávná otevření a zavření.
  * **Batteries** - všechna zařízení na baterie od nejslabší, barevně podle hranic varování a kritické úrovně
    ZIGMonu, kdy se naposledy ozvala a jak dlouho ještě vydrží (kde to hodinová data ZIGMonu ukazují).
  * **Zigbee network** - napřed zařízení offline, pak nejslabší spojení: kvalita spojení jako čárky a číslo,
    router nebo koncové zařízení, přes koho komunikuje, kdy se naposledy ozvalo.
  * **House power** - dům teď, dnešní kWh, zásuvky a světla; poslední hodina (po minutách) nebo den (po hodinách)
    v grafu s hodnotou pod myší; každá měřená zásuvka jako pruh s podílem.
  * **Heating** - karta pro každou vytápěnou místnost: teplota, cíl, režim, zda topí, otevřené okno.
* **Vlastní ovladač televize** - tlačítko TV Remote nebo TV Power nastavené na „Open its remote in ZIGMon app“
  otevře [dálkový ovladač](#dálkový-ovladač-tv-od-verze-144) jen pro tu televizi: nahoře její jméno místo výběru,
  vlastní velikost a místo (jedno okno pro každou TV), jinak vše jako ovladač (klávesnice, opakování podržením,
  čísla, aplikace, vždy navrchu). Televize musí být taková, kterou ZIGMon klíči tohoto počítače sdílí (**TV
  remote**, případně seznam televizí klíče): aplikace se ZIGMonu napřed zeptá a pro jiné id nic neotevře.
* **Rychle a bez zátěže.** Zavřené okno nic nestojí. Otevře se s tím, co ukazovalo naposledy, a ZIGMonu se ptá na
  pozadí (nikdy ve vlákně okna); dokud je otevřené a neminimalizované, ptá se znovu každých 5-30 s (příkon
  nejčastěji, baterie a Zigbee nejméně) a hned, jakmile vlastní spojení aplikace zaslechne okno nebo dveře. Po
  zavření se ptát přestane. Každé okno si pamatuje velikost a místo jako ostatní. V úzkém okně se sloupce složí pod
  sebe. Esc zavírá, F5 se zeptá znovu.

**Oprávnění (v ZIGMonu, pro každý klíč, výchozí vypnuto).** Settings -> Messages -> Desktop app -> klíč ->
**Topic windows** (přehledy) a zvlášť **Topic windows: acknowledge** (tlačítko Acknowledge v okně Network
security; zapne i Topic windows). ZIGMon je kontroluje při každém dotazu. Bez nich se okno otevře a řekne, co
zapnout. Ovladač televize potřebuje **TV remote** jako dosud.

**Jak se tlačítko dostane k aplikaci - jen na tomto počítači.** Neotevírá se žádný port a nic neposlouchá na síti:

1. Dokud ZIGMon tomuto klíči povoluje okna témat nebo ovladač TV, aplikace si pro **tohoto uživatele Windows**
   zaregistruje schéma `zigmon-notifier:` (`HKCU\Software\Classes\zigmon-notifier`, příkaz
   `"<exe>" --deck "%1"`); když není povolené ani jedno, registraci zase odstraní.
2. Plugin Stream Decku (1.3.7) si ten příkaz přečte zpět (`reg query`, bez shellu) a spustí přesně ten exe
   s argumenty `--deck zigmon-notifier://toggle/<téma>` nebo `--deck zigmon-notifier://toggle/tv?id=<id TV>`
   (1.3.6 předával adresu `explorer.exe`, který vlastní schéma spolehlivě nespouštěl). Není-li nic zaregistrováno,
   klávesa řekne „App not set up“.
3. Windows spustí druhý `ZigmonNotifier.exe`. Ten adresu čte přísně - jedno ze šesti jmen témat, nebo `tv` s id
   tvaru `tv:<12 hex>` / `remote:<12 hex>:<1-8 písmen či číslic>`; cokoli jiného (jiné slovo, cesta, dotaz,
   jiné escape než `%3A`, mezery, uvozovky, víc než 120 znaků) ignoruje. Nic z adresy se nikdy nespouští ani
   neotevírá. Běžící kopii dá vědět pojmenovanou událostí této relace Windows (`Local\ZIGMonNotifier.Deck.<téma>.v1`;
   u televize zapíše id napřed do `%LOCALAPPDATA%\ZIGMon Notifier\deck-tv.txt`, které běžící kopie znovu
   zkontroluje) a skončí – pokud běžící kopie teprve startuje, zkouší to ještě několik sekund. Neběží-li aplikace
   vůbec, spustí se a udělá to, jakmile je připojená.
4. Běžící kopie okno otevře nebo zavře. Pro tečku na tlačítku zapisuje otevřená okna do
   `%LOCALAPPDATA%\ZIGMon Notifier\deck-open.json` (jen jména a id televizí), který plugin sleduje – a k tomu,
   jak dopadl poslední stisk (`"said"`: otevřeno, nebo proč ne), takže klávesa napíše „Not allowed for this TV“,
   a když do 3 s nepřijde odpověď, „App not answering“ – místo aby se nestalo nic.
5. **Settings → Windows → Stream Deck link** ukáže, zda je odkaz zaregistrovaný (a pro který exe), a poslední
   požadavek: čas, o co šlo a jak dopadl (nebo proč byl odmítnut).

## SMS a Stream Deck (od verze 1.4.0)

Potřebuje ZIGMon 5.59.4 nebo novější a svolení správce pro daný klíč:
Settings → Messages → Desktop app → klíč → **SMS** (číst, posílat, kontakty;
vše je ve výchozím stavu vypnuté). Se starším ZIGMonem se nic z toho neukáže.

* **Okénko s SMS.** Příchozí SMS se ukáže jako karta mezi upozorněními na
  zvoleném monitoru: avatar s iniciálami, jméno nebo číslo, čas a text (dlouhý
  se posouvá). **Reply** otevře přímo v kartě pole pro odpověď s počítadlem
  znaků a dílů SMS (160 / 153 znaků na díl; s diakritikou nebo emoji jde zpráva
  jako Unicode, 70 / 67 na díl – počítá se stejně jako v ZIGMonu). **Send**
  (nebo Ctrl+Enter), **Copy**, **Dismiss** (nebo Esc) a tlačítko, které otevře
  celou konverzaci. Další SMS od stejného člověka se přidají do téže karty.
  Bez oprávnění posílat tlačítko Reply chybí. Když jsou upozornění pozastavená,
  okénko nevyskočí (v Messages SMS najdete). Řídí se nastavením okna upozornění
  (viz výše). **Pravé tlačítko** (od 1.4.1): Reply, Copy text, Open in Messages,
  Dismiss.
* **Messages** (pravé tlačítko → Messages…; od 1.4.1 je v nabídce vždy – když to ZIGMon
  nedovolí, je ztlumená a po kliknutí řekne, co povolit: Settings → Messages → Desktop
  app → klíč tohoto počítače → *SMS: read* / *SMS: send*): vlevo
  konverzace podle kontaktu nebo čísla, nejnovější nahoře, nepřečtené s
  tečkou; vpravo vybraná konverzace v bublinách (vaše vpravo, neodeslaná
  červeně) a pole pro psaní s počítadlem. **New** (Ctrl+N nebo pravé tlačítko
  → Write an SMS…) píše komukoli: pole Komu se „štítky“ a našeptávačem podle
  jmen, čísel a skupin z kontaktů (kontakt s více čísly se nabídne pro každé
  číslo), oblíbení jako rychlé štítky, a jde napsat i libovolné číslo. Po
  odeslání se ukáže výsledek slovy – i hlášení ZIGMonu, např. o denním limitu.
  F5 načte seznam znovu.
* **Nabídky pravého tlačítka** (od 1.4.1), tmavé jako celá aplikace; otevře je i
  Shift+F10 nebo klávesa Menu (v seznamu konverzací, na kartě, která má
  klávesnici, v textovém poli):
  * na **konverzaci**: Open (otevřít), Write to … (napsat), Copy number
    (zkopírovat číslo), Copy name (jméno kontaktu), Mark as read (označit jako
    přečtené), **Delete conversation…** (smazat; také klávesa Delete);
  * na **zprávě**: Copy (označený text), Copy text (celý text), Reply (u
    příchozí) nebo Send again (u neodeslané – poslat znovu), Forward… (nová zpráva
    s tímto textem), Copy number, **Delete message…** (smazat zprávu);
  * v **textových polích**: Cut, Copy, Paste, Select all;
  * na prázdném místě seznamu: New message, Read again from ZIGMon, Show deleted
    conversations.
* **Mazání** (od 1.4.1) maže jen v této aplikaci: ZIGMon si svůj záznam SMS
  ponechá a vymazat ho může správce v ZIGMonu. Říká to i otázka před smazáním.
  Smazaná konverzace se na tomto počítači skryje až po svou nejnovější zprávu,
  takže se vrátí (jen s novými zprávami), až dotyčný znovu napíše nebo mu napíšete
  vy; smazaná zpráva se skryje podle svého id. **Show deleted conversations**
  (pod seznamem, když je něco smazané; také v nabídce seznamu) je ukáže znovu,
  ztlumené, a v jejich nabídce je Restore (obnovit). Co je smazané, si aplikace
  pamatuje v `settings.json`: konverzace jako otisk SHA-256 kontaktu nebo čísla
  (ne číslo samotné) s časem, zprávy podle id ze ZIGMonu – nejvýš 500 konverzací
  a 2000 zpráv, nejstarší odcházejí první. Zprávu, která se teprve odesílá, samotnou
  smazat nejde.
* **Stream Deck.** Instalace Stream Decku se v ZIGMonu propojí s jednou nebo
  více aplikacemi (Settings → Messages → Stream Deck). Klávesa **poslední SMS**
  ukáže na tomto počítači poslední příchozí SMS (i už viděnou), klávesa **napsat
  SMS** otevře novou zprávu rovnou adresovanou lidem z klávesy – kurzor je v
  textu a okno vepředu, stačí napsat text a odeslat. Druhý stisk téže klávesy okno
  zavře: u poslední SMS kartu se zprávou (rozepsanou odpověď nezavře, jen ji
  přenese dopředu), u napsat SMS okno Messages – bez odeslání.
* **Přepínače** (Settings → Alerts → SMS pop-ups, uložené v tomto počítači):
  okénka s SMS zapnout/vypnout, zvuk SMS (Chime, Doorbell, Bell nebo Beeps,
  jednou) a zda vůbec reagovat na SMS klávesy Stream Decku.
* Text SMS, čísla ani kontakty se nikam neukládají ani nelogují; aplikace je
  drží jen v paměti, dokud běží. (Co jste smazali, se pamatuje jen jako otisky
  a id zpráv, viz Mazání výše.)

## Kontakty (od verze 1.4.2)

Pravé tlačítko → **Contacts…**, v okně Messages tlačítko kontaktů (Ctrl+K), nebo
na konverzaci pravé tlačítko → Open contact. K prohlížení stačí oprávnění klíče
**Contacts** (ZIGMon 5.59.4), ke změnám je potřeba **Contacts: edit** (ZIGMon
5.60: Settings → Messages → Desktop app → klíč → *Contacts: edit*; ve výchozím
stavu vypnuté, a když ho zapnete, zapne se i *Contacts*). Bez něj je okno jen ke
čtení a nahoře ztlumeně napíše, co v ZIGMonu zapnout – stejně jako řádky SMS
v nabídce.

* **Hledání** (Ctrl+F) nedbá na diakritiku ani velikost písmen („novakova“ najde
  Nováková) a hledá ve jménech, skupinách, poznámkách a popiscích čísel; tři a
  více číslic najdou číslo, ať je napsané jakkoli (+420 777 …, 777123…). Štítky
  pod ním filtrují **Everybody** (všichni), **Favourites** (oblíbení) a každou
  **skupinu**, u každého je počet. Jména jsou seřazená česky (Č za C, Ch za H).
* **Karty nebo seznam** (dvě tlačítka nahoře; aplikace si volbu pamatuje): u
  každého kontaktu kulatý avatar s iniciálami v barvě podle jména, první číslo s
  popiskem, „+2 more“, skupina jako barevný štítek, první řádek poznámky a
  hvězdička u oblíbených. Seznam dává nad každou skupinu jmen počáteční písmeno.
* **Úpravy** se otevřou po straně (Enter, dvojklik, nebo New contact / Ctrl+N):
  jméno (nejvýš 80 znaků), až **5 čísel**, každé s popiskem – při psaní nabízí
  mobile, home, work, work mobile, main, other a popisky, které už kontakty
  používají –, **skupina** s rychlými štítky existujících skupin, **poznámka**
  s počítadlem (200) a **Favourite** (oblíbený). Aplikace zkontroluje totéž co
  ZIGMon (jméno, telefonní číslo o 6–15 číslicích, jméno, které nemá jiný
  kontakt, délky) a chybu ukáže u pole; odpověď ZIGMonu ukáže jeho slovy.
  Save (Enter, Ctrl+S), **Write SMS** (nová zpráva kontaktu v Messages),
  **Delete** (smazat – zeptá se předem: maže v ZIGMonu, pro všechny). Rozepsané
  a neuložené změny nikdy nezahodí bez zeptání.
* **Import** souboru `.vcf` nebo `.csv` (z telefonu, Googlu, Outlooku, iCloudu)
  tlačítkem Import nebo **přetažením souboru na okno**. ZIGMon soubor nejdřív jen
  přečte a nic nezmění: náhled ukáže, kolik kontaktů by přidal, aktualizoval,
  nechal beze změny a přeskočil, a tabulku všech řádků s *new / update / same /
  skip* a důvodem přeskočení. **Merge** (sloučit) přidá a aktualizuje, nikoho
  neodebere. **Replace** (nahradit) udělá ze souboru celý adresář: náhled
  červeně napíše, kolik kontaktů by se odebralo, a před provedením se aplikace
  ještě jednou zeptá (ZIGMon si původní adresář nechá jako jednu zálohu). Nejvýš
  2 MB.
* **Export** všech kontaktů do souboru: vCard (.vcf) nebo CSV (sloupce Googlu).
* **Pravé tlačítko** na kontaktu (tmavé nabídky; i Shift+F10): Write SMS, Edit,
  Copy number (každé číslo, má-li jich víc), Copy name, Favourite, Delete…; na
  prázdném místě: New contact, Import, Export, karty nebo seznam, Read again
  (F5). **Del** smaže vybraný kontakt, **Enter** ho otevře.
* **Živě**: co se tu uloží, vrátí ZIGMon i s celým adresářem, takže okno, pole
  Komu v Messages i jména u SMS se změní hned; okno adresář načte znovu i když
  přijde do popředí a každé 2 minuty. Když správce mezitím oprávnění odebere,
  další změna to řekne a okno přejde do režimu jen pro čtení.
* Jména a čísla se jen ukazují, nikdy nelogují: ZIGMon do událostí zapíše jen
  „contacts changed from the desktop app '<klíč>' (1 added)“ a aplikace loguje
  jen, že se o něco pokusila a jak to dopadlo.

## Bezpečnost

* Klíč umí **jen číst** stav vybraných čidel – nic nezmění. Správce ho může v
  ZIGMonu kdykoli zrušit.
* Klíč je uložen **šifrovaně** (Windows DPAPI, jen pro váš účet na tomto
  počítači) v `%APPDATA%\ZIGMon Notifier\settings.json`; celý už se nikde
  nezobrazí.
* Posílá se jen v hlavičce přes **HTTPS**; obyčejné http je povolené jen pro
  localhost. Přesměrování se nesledují.
* Vlastní (self-signed) certifikát aplikace sama nepřijme: ukáže jeho otisk
  SHA-256 a důvěřovat mu můžete až po porovnání s certifikátem na serveru. Pak
  platí jen ten jeden certifikát; když se změní, aplikace ho odmítne a ukáže to
  (od 1.5.0 to zkouší znovu každou minutu – certifikát VPN zmizí s VPN; po
  opravdové změně je třeba v Connection znovu potvrdit Trust this certificate).
* Od 1.5.0 se aplikace po ztrátě spojení (zapnutá a vypnutá VPN, jiná Wi-Fi,
  probuzení z uspání) připojí znovu sama: změnu sítě pozná od Windows a spojí se
  hned, bez ukončování a spouštění. Platí to i pro VPN, která odvede veškerý
  provoz do tunelu: nedostupný ZIGMon je obyčejný výpadek sítě a zkouší se znovu.
* Žádná telemetrie, žádné logy. Aktualizace jen z vašeho ZIGMonu a jen
  podepsané klíčem vydání ZIGMonu.
