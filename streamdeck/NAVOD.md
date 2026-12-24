# ZIGMon pro Stream Deck

Ovládejte dům se ZIGMonem z **Elgato Stream Deck XL** (32 tlačítek) nebo **Stream Deck +**
(8 tlačítek, 4 otočné ovladače a dotyková lišta) a vidějte jeho stav živě: zásuvky, světla
a stmívače, topení, žaluzie, scény, měření i zdraví samotného ZIGMonu. Každé tlačítko je
nakreslené v barvách ZIGMon dashboardu a překreslí se v okamžiku, kdy se v domě něco změní.

Nic nejde ovládat, dokud to ZIGMon nedovolí: ovládání ze Stream Decku se zapíná v ZIGMonu,
každý počítač se v něm páruje a schvaluje, každý Stream Deck na něm se schvaluje zvlášť
a administrátor povoluje funkce jednu po druhé.

*English: [README.md](README.md).*

## Co je potřeba

- Windows 10 nebo 11 s aplikací Stream Deck **7.1 nebo novější**.
- ZIGMon **5.59 nebo novější**, dostupný z počítače přes **https** (čisté http jen když
  ZIGMon běží na stejném počítači). Deset akcí nových ve verzi 1.3 potřebuje **ZIGMon 5.59.4**
  (ostatní fungují se starším jako dosud).
- Ostatní modely Stream Decku fungují také (jen tlačítka); plugin je navržený pro XL a +.

## 1. Stažení a instalace

1. V ZIGMonu jako administrátor: **Nastavení → Messages → Stream Deck**.
2. Zapněte **Povolit ovládání ze Stream Decku**.
3. Klikněte na **Stáhnout ZIGMon for Stream Deck 1.3.7**. Pokud chcete, porovnejte SHA-256
   zobrazený tamtéž se souborem (`Get-FileHash ZIGMon.streamDeckPlugin` v PowerShellu).
4. Stažený `.streamDeckPlugin` otevřete dvojklikem. Stream Deck se zeptá na instalaci,
   potvrďte. V seznamu akcí přibude kategorie **ZIGMon for Stream Deck**.

## 2. Spárování počítače se ZIGMonem

1. Přetáhněte libovolnou akci ZIGMonu na tlačítko (nebo na ovladač Stream Decku +)
   a kliknutím otevřete její nastavení.
2. Napište adresu dashboardu, např. `https://zigmon.example.net`, a stiskněte **Connect**.
3. Objeví se kód, např. **K7Q-4PX** - velký v nastavení **a na všech tlačítkách ZIGMonu**.
4. V ZIGMonu → **Nastavení → Messages → Stream Deck** se objeví žádost se jménem počítače, jeho Stream
   Decky (nakreslené v měřítku), adresou, odkud přišla, a stejným kódem. Ověřte, že kód
   souhlasí, vyberte, co smí tento počítač dělat, a **Schvalte** (PINem) - nebo **Zamítněte**.
5. Tlačítka do pár sekund ožijí. Nastavení teď ukazuje dům, verzi ZIGMonu, vaše Stream Decky
   (schválené nebo čekající) a souhrn toho, co je povoleno.

Kód platí 15 minut. Jedno spárování platí pro všechny Stream Decky na tomto účtu Windows;
Stream Deck připojený později ukazuje na tlačítkách **Approve deck**, dokud ho administrátor
neschválí u instalace v ZIGMonu.

### Certifikát podepsaný sám sebou

Když Windows certifikátu ZIGMonu nevěří, nastavení ukáže **Check the certificate** s otiskem
SHA-256, pro koho je a do kdy platí. Porovnejte otisk s tím, který ukazuje ZIGMon, a pak
**Trust this certificate**. Od té chvíle plugin pro tu adresu přijímá **jen tento
certifikát** - i kdyby Windows věřily jinému. Když se změní, plugin se zastaví a řekne to
(obnovený certifikát? porovnejte a důvěřujte novému; jinak může být někdo mezi vámi). Před
přijetím certifikátu se neodešle nic - ani žádost o spárování.

## 3. Akce

Všechny fungují na tlačítkách každého Stream Decku; ty s ovladačem i na ovladačích
Stream Decku +, kde kreslí vlastní rozvržení dotykové lišty. V nastavení každé z nich vyberete
položku ze seznamu s hledáním, seskupeného podle místností; položky, které ZIGMon tomuto decku
ovládat nedovolí, mají zámek, a živý náhled ukazuje, jak bude tlačítko vypadat.

| Akce | Tlačítko | Ovladač (Stream Deck +) |
|---|---|---|
| **Control** | Cokoli, co ZIGMon dovolí: zásuvka, světlo, relé, ventil, pravidlo... Ikona, jméno, místnost, Zap/Vyp se zářením v barvě položky, hodnota (např. 42 W). Stisk přepne (nebo zapne / vypne / spustí / otevře / zavře - podle volby). | Stisk = jako tlačítko, otočení = hlavní hodnota (jas, teplota, poloha), lišta: ikona, jméno, hodnota, posuvník nebo stav. |
| **Reading** | Měření velkým písmem s jednotkou, šipkou trendu, grafem posledních hodnot, oranžově/červeně mimo vámi nastavené meze. Stisk obnoví. | Lišta: hodnota nad grafem přes celou šířku. |
| **Thermostat** | Oblouk: aktuální teplota uprostřed, požadovaná na oblouku, plamen při topení, režim a předvolba. Stisk: další režim, další předvolba, boost, **ukázat podrobnosti** nebo **nastavit jeden režim** (podle volby). | Otočení = požadovaná teplota (0,1 / 0,5 / 1 ° na cvak), stisk = další režim, dotyk = boost. |
| **Light** | Žárovka svítí podle jasu, procenta a ukazatel. Stisk přepne. | Otočení = jas (1-20 % na cvak), stisk = zap/vyp, lišta: posuvník. |
| **Blinds** | Okno se žaluzií v její poloze, Otevřeno/Zavřeno/procenta, Otevírá se…/Zavírá se…. Stisk: otevřít/zavřít (podle polohy), stop, otevřít nebo zavřít. | Otočení = poloha, stisk = stop/otevřít/zavřít, dotyk = stop. |
| **Scene** | Spustí scénu, sekvenci nebo skupinu akcí. Zelená fajfka = hotovo, červený křížek = nepovedlo se. | Stisk nebo dotyk = spustit. |
| **ZIGMon status** | Zdraví ZIGMonu: otevřené výstrahy, blokované adresy, proxy, Zigbee brána, zdraví - zeleně, oranžově nebo červeně. | Lišta: totéž se stavem. |
| **House power** *(1.3)* | Příkon domu teď, dnešní kWh, graf za 1 h / 6 h / 24 h / 7 dní. | Otočení = rozsah grafu. |
| **Network security** *(1.3)* | Nevyřízené výstrahy a blokované adresy; červený štít při výstraze. Podržený stisk = potvrdit poslední. | Stisk (podržený) = potvrdit. |
| **Heating everywhere** *(1.3)* | Topí n/m místností, společný režim nebo Mixed, min–max °C. Stisk = další režim nebo jeden režim všem. | Otočení / stisk = režim. |
| **Away / Home** *(1.3)* | Pryč nebo doma, zapnutá světla, topící místnosti. Stisk = přepnout a vypnout vybrané. | Stisk = přepnout. |
| **Windows & doors** *(1.3)* | Kolik je otevřených a která; červeně, když jde teplo ven. | Lišta: počet, jména, pruh čidel. |
| **Batteries** *(1.3)* | Kolik baterií je slabých, nejslabší jménem a v %. | Lišta: totéž se stavem. |
| **Zigbee network** *(1.3)* | Online / offline, které vypadlo naposledy. | Lišta: totéž s pruhem. |
| **Timer** *(1.3)* | Vypínač zapnutý na N minut s živým odpočtem; další stisk = vypnout. | Otočení = minuty, stisk = spustit / zrušit. |
| **Room** *(1.3)* | Teplota, vlhkost, co je zapnuté, topení. | Otočení = položky místnosti, stisk = přepnout vybranou. |
| **SMS** *(1.3)* | Ukázat poslední / napsat novou v desktopové aplikaci, nebo stav SMS se ztlumením (podržení). | Stisk = totéž. |
| **Security alerts** | Otevřené bezpečnostní výstrahy (IDS na serveru vpředu, Wi-Fi a Bluetooth sniffery bran ESP32, posledních 24 h), barva podle nejzávažnější: zelená žádná, modrá nízká, oranžová střední, červená vysoká. Stisk = otevřít výstrahu v ZIGMonu; podržení 1,5 s = ztlumit upozornění na 1 h (znovu = zrušit). | Stisk = totéž, dotyk = otevřít. |
| **Power & cost** | Příkon domu teď s grafem poslední hodiny; stisk = dnešní kWh a cena, další stisk = zpět. | Stisk / dotyk = teď / dnes. |
| **Gateway health** | Zelená / oranžová / červená přes brány ESP32 a jejich rádia, **2/3** v pořádku; stisk = postupně problémové brány jménem a důvodem (~5 s). | Stisk / dotyk = která. |
| **Smoke detectors** *(1.6, ZIGMon 5.79)* | Všechny hlásiče kouře, plynu a CO: zeleně **Clear** a kolik jich je, červeně **ALARM** a který, oranžově hlásič offline; dílek za každý hlásič. Stisk se zeptá znovu, nebo otevře okno Smoke detectors v aplikaci. | Stisk / dotyk = zeptat se znovu. |
| **Computed** *(1.3)* | Hodnota spočítaná ZIGMonem přes dům - celkový příkon, svítící světla, nejchladnější místnost... - ukázaná jako Reading; vybraná skládačkou Co / Jak / Kde nebo jednou z Popular. | Lišta: jako u Reading. |

Otáčení ovladačem posune hodnotu na liště okamžitě; cvaky se sečtou a do ZIGMonu odejdou
jako jedna změna (ZIGMon ji udrží v rozsahu a kroku položky).

### Topení po místnostech (od 1.1)

Akce **Thermostat** umí i místnost z karty Topení (položka *Heating in …*), stejně jako ji
ukazuje dashboard:

- **cílová teplota** (→ 35,0 °C), **naměřená teplota** z hlavního teploměru místnosti (ten,
  který je u místnosti v ZIGMonu nastavený, např. Temp-Loznice) a **režim** slovy dashboardu:
  Comfort, Eco, Night, Max, Off, Plan, By hand - a když je teplota nastavená ručně,
  **By hand until 14:30** (do dalšího kroku plánu, nebo po dobu `manual_hold_s`);
- **stisk** může nastavit jeden konkrétní režim (Comfort, Eco, Night, Max, Off, Plan nebo
  By hand), nebo **Next mode** - dokola všemi režimy včetně Plan a By hand; od 1.3 volbou
  **Go round only these** jen vybranými (např. Comfort, Max, Off) v obvyklém pořadí - totéž
  umí Next preset i klávesa Topení všude (i její ovladač);
- **otočení ovladačem** nastaví místnost ručně přesně jako posuvník *Set … by hand* v
  dashboardu (stejnou cestou v ZIGMonu, platí i oprávnění *climate* a podržení);
- volba **Show details (3 s)**: stisk na 3 sekundy ukáže kartu s režimem, cílovou a naměřenou
  teplotou a jménem teploměru - nic se nepřepne. Totéž je trvale vidět volbami níže.
- **od 1.2** se při **Next mode** režim na tlačítku přepne hned, ale do ZIGMonu se pošle jen
  ten, na kterém se zastavíte (1,2 s po posledním stisku). Dřív se nastavil každý režim cestou,
  takže cesta na Max vedla přes Off a ventily v místnosti se zavřely. S podržením pro
  potvrzení se dál posílá každý potvrzený stisk.

### Grafy (od 1.1)

Měření (**Reading**) a topení (**Thermostat**) kreslí graf z **historie, kterou připraví
ZIGMon** - stejné, ze které kreslí karta Historie: hotovou řadu (zhuštěnou asi na 48 bodů)
za zvolené období **1 h, 6 h, 24 h nebo 7 dní**. Graf je tak vidět hned po spuštění,
plugin mezi tím jen přikresluje živé hodnoty a řadu si každých pár minut (a při změně
období) vyžádá znovu. Volitelně: **min / max** u grafu a u topení **cílová teplota
čárkovaně**. Starší ZIGMon (5.59.0) historii neposílá - pak graf roste jen z hodnot, které
plugin sám uviděl.

### Vzhled tlačítek (od 1.1)

V nastavení každé akce je oddíl **Look**:

- **60 vzhledů** se živými náhledy z aktuálního stavu položky: *Classic* (jako v 1.0 - beze
  změny pro dříve nastavená tlačítka), *Minimal* (velká ikona), *Big value* (hodnota co
  největší), *Solid fill* (celé tlačítko se rozsvítí barvou), *Neon* (zářící obrys),
  *Ring gauge* (prstenec, který se plní), *Two-tone* (barevný pruh nad tmavým),
  *Glass* (matné sklo se zářením), *Bold label* (velký nápis), *Status dot* (kontrolka a
  čisté písmo), *Light* (světlé tlačítko s tmavým písmem) a *High contrast* (černobílé,
  silné čáry). K nim deset čistých, které ukazují jen to podstatné velkým písmem a nanejvýš
  jeden malý řádek: *Huge* (hodnota přes celé tlačítko), *Pill* (stav ve velké pilulce),
  *Orb* (koule, která svítí), *Tile* (dlaždice jako ikona aplikace a jedno slovo), *Gauge*
  (silný oblouk s číslem uprostřed), *Bars* (velké číslo nad sloupci), *Wave* (tlačítko se
  plní jako vodou), *Aurora* (barevný přechod, bílé písmo), *Outline* (silný okraj, když je
  zapnuto) a *Mono* (jedna barva, obří ikona). A dvacet dalších stejně čistých, každý jiného
  tvaru: *Diagonal* (barevný roh), *Hex* (šestiúhelník), *Stripe* (boční pruh, který se plní),
  *Switch* (přepínač), *LCD* (retro displej), *Dial* (knoflík s věncem rysek), *Ticket*
  (vstupenka s barevným ústřižkem), *Bubble* (bublina), *Frame* (rohové závorky), *Shadow*
  (karta s barevným stínem), *Line* (hodnota na jedné čáře), *Tube* (trubice teploměru),
  *Stamp* (obří bledá ikona), *Pastel* (jemná barva, tmavé písmo), *Carbon* (karbon a světelný
  pruh), *Grid* (mřížka kontrolek), *Tab* (složka se jménem na oušku), *Rise* (vycházející
  slunce), *Spot* (reflektor) a *Button* (skutečné tlačítko, zamáčknuté, když je zapnuto).
  A osmnáct vzhledů, kde má přednost **jméno**: je velké a celé (radši na dva řádky a menší,
  než aby se uřízlo - podle volby délky jména) a hned u něj **stav** - Zap/Vyp, teplota
  s jednotkou, příkon ve wattech, jas, poloha, režim, odpočet nebo počet -, takže je obojí
  čitelné najednou i na malých tlačítkách XL: *Name bar* (jméno na barevném pruhu, stav pod
  ním), *Caption* (jméno uprostřed, stav v pilulce), *LED* (jméno, kontrolka a stav), *Two rows*
  (jméno a stav oddělené tenkou čarou), *Plate* (rytý štítek s okénkem stavu), *Ticker* (jméno
  nad pruhem se stavem), *Card* (jméno nad dlaždicí s ikonou a stavem), *Halves* (jméno nahoře,
  stav na barevné spodní půlce), *Stacked* (jméno, stav, malá ikona), *Corner* (velké jméno,
  stav v rohovém štítku), *Lined* (jméno podtržené barvou, když je zapnuto), *Terminal* (konzole:
  jméno a pod ním `> stav`), *Marquee* (jméno ve věnci žárovek), *Widget* (widget jako v telefonu,
  jméno dole), *Sign* (dopravní cedule se jménem), *Note* (kartička, stav zvýrazněný
  zvýrazňovačem), *Pass* (visačka na šňůrce, velké jméno) a *Glow* (jméno samo září, když je
  zapnuto).
  Nad nimi je dvojice náhledů **zapnuto / vypnuto**.
- **Barvy** ve dvou záložkách: **On colour** (barva zapnutého tlačítka; *Auto* = podle druhu
  položky) a **Off colour** (barva vypnutého; *Auto* = šedá, jak ji kreslí daný vzhled). Každá je
  jednou z 24 pojmenovaných barev (prvních deset jako v 1.1, k nim indigo, nebeská, azurová,
  mátová, limetková, zlatá, broskvová, korálová, růžová, purpurová, levandulová, hnědá, břidlicová
  a bílá) nebo vlastní: dlaždice *Custom* otevře výběr - čtverec sytosti a jasu, pruh odstínu a
  pole `#RRGGBB`, které se kontroluje už při psaní. Tlačítko, dvojice zapnuto / vypnuto i náhledy
  vzhledů se mění, jak táhnete. Vypnuté tlačítko se kreslí barvou Off všude, kde by vzhled použil
  šedou (okraj, ikona, stav, dlaždice - podle vzhledu, i v Classic a na dotykové liště). Položky
  bez zapnuto / vypnuto (měření, scéna, stav) mají barvu On jako svou a barvu Off v klidu.
  Nastavení si pamatuje jméno barvy nebo přesně `#RRGGBB`; cokoli jiného zahodí a žádná barva
  nikdy nepřichází ze ZIGMonu.
- **Popisek**: vlastní text místo jména položky (nejvýš 40 znaků) - u všech akcí.
- **Dlouhá jména**: *Shrink to fit* (zmenšit, případně na dva řádky), *Two lines* (dva řádky,
  zlom i u pomlček - „Light-Loznice-" / „Main") nebo *One line* (jeden řádek se třemi
  tečkami, jako v 1.0).
- **Co je na tlačítku vidět** - každé zvlášť: ikona, jméno, místnost, stav / hodnota, druhá
  hodnota (W, jas %, cílová teplota, pohyb žaluzie, trend), režim / předvolba, graf (historie,
  ukazatel úrovně, okno žaluzie), baterie. Tlačítka *Everything* a *Icon only* je nastaví
  najednou. Každý vzhled tyto volby respektuje; offline, zámek (nepovoleno), ruka i kroužek
  podržení zůstávají čitelné ve všech.

Na **Stream Decku +** se vzhled, barva a volby promítnou i do dotykové lišty, kam to rozvržení
dovolí: podklad lišty, barvy písma, dlaždice ikony, skryté části zůstanou prázdné.

### Ikona (1.3.5)

Vzhled a ikona jsou dvě různé volby. Pod vzhledy je **Icon** - jakou ikonou se tlačítko kreslí:
**Automatic** (výchozí; zůstává u všech tlačítek nastavených před 1.3.5) je ikona daného druhu -
u scény klapka, u světla žárovka, u zásuvky zástrčka, u zámku zámek. *Change…* otevře mřížku všech
ikon pluginu po skupinách (Lights, Power, Scenes & rooms, Security, Climate, Media, Other: žárovka,
stolní lampa, stropní světlo, LED pásek, zástrčka, prodlužovačka, scéna, dům, noc, hvězda, zámek,
dveře, garáž, žaluzie, alarm, termostat, ventilátor, televize a další) s hledáním, vyznačenou
aktuální volbou a náhledem tlačítka v jeho vzhledu (rozsvícené i zhasnuté) s ikonou, na kterou
ukážete. Zvolenou ikonu kreslí každý vzhled, Classic i dotyková lišta, u jakéhokoli druhu tlačítka -
scéna „Loznice-TV“ tak může mít televizi nebo zástrčku. Ikona, která má rozsvícenou podobu
(žárovka svítí, lampa září, okno je otevřené), ji použije, když tlačítko svítí; ostatní zůstanou
stejné a stav řeknou jen barvou. Fajfka nebo křížek hned po spuštění scény zůstávají.

### Celkový příkon scény (1.3.5)

Tlačítko **Scene** má v nastavení **Show in the middle**: *Scene name / state* (výchozí, jako
dosud) nebo *Total power of its devices* - kolik wattů dohromady berou zásuvky a světla, které
scéna spíná, velkým písmem uprostřed jako u tlačítka zásuvky („4.3 W“, „1.23 kW“), pod tím jméno
scény a v rohu její stav. Sčítá je ZIGMon (`power_w` ve stavu scény) jen přes zařízení, která tento
Stream Deck smí vidět; „—“, když žádné z nich příkon nehlásí (nebo je ZIGMon starší). Mění se se
stavem scény, bez vlastního dotazování.

### Stav scény (1.3.6)

V **The scene's state** se tlačítko Scene kreslí jedním ze tří způsobů: *Run / done* (výchozí, jako
dosud: fajfka po spuštění, křížek, když se nepovedlo, malá fajfka, když je scéna zapnutá), *On /
off, like a Control key* (svítí s plným rámečkem, dokud je scéna zapnutá - scéna, která se jen
spouští, svítí chvíli po každém spuštění - a uprostřed velké „On“ / „Off“; s *Total power* zůstanou
uprostřed watty a stav ukazuje rámeček), nebo *Hidden* (nic o stavu). Tlačítko, které mělo před
1.3.6 v *Shown on the key* vypnuté „Run / done“, je *Hidden*.

### Watty (1.3.6)

Všechna tlačítka, která ukazují watty - Control zásuvky či světla, Reading příkonu, Computed
příkonu, celkový příkon scény, House power - je říkají stejně, podle volby **Watts**: *Decimals* -
Auto (jedno desetinné místo pod 10 W, nad tím žádné: 4.2 W, 87 W, 262 W; nikdy „0.0“), None (4 W)
nebo One (4.2 W, 87.4 W); *Unit* - W menší a šedé hned za číslem (výchozí; v každém vzhledu a kdekoli
tlačítko číslo ukazuje - vedle On / Off i velké při skrytém stavu), W stejně velké, nebo skryté;
*Kilowatts* - od 1000 W (1.23 kW, 12.3 kW; výchozí) nebo vždy W (1234 W). Každá volba je „As every
key“, dokud si tlačítko nevybere vlastní; **Use for every key** udělá z volby tohoto tlačítka volbu
všech. Číslo, které se nevejde, se zmenší jako každá hodnota.

### Odpočet do vypnutí (1.3.6, ZIGMon 5.63)

Když je v ZIGMonu zapnuté **Show switch-off countdowns on keys** (Settings - Stream Deck; výchozí
vypnuto), světlo nebo zásuvka, která se sama vypne, to řekne svým tlačítkům: běžící „then wait“
pravidla senzoru (světlo zhasne 15 s po tom, co je chodba prázdná), časovač „on for N minutes“,
vlastní automatické vypnutí zásuvky. Rámeček tlačítka pak ubývá jako odpočet - zbývající část v
barvě tlačítka, mizí po směru hodin od horního středu - a malý štítek nahoře ukazuje zbývající čas
(„0:12“). Světlo, které pravidlo vypne, až senzor přestane hlásit pohyb (někdo tam ještě je), má
celý rámeček s malými přesýpacími hodinami a čekáním pravidla vedle nich. Funguje ve všech vzhledech
a na tlačítkách Control, Reading, Computed, Light a Scene (scéna: nejbližší odpočet z toho, co
zapnula); Timer má vlastní kruh. **Switch-off countdown** v nastavení tlačítka má *Countdown frame*
a *Time left*, každé zapnuté či vypnuté pro tlačítko nebo pro všechna (**Use for every key**);
velikost času je *Countdown time* ve Velikostech. Plugin odpočítává sám od času, který dal ZIGMon -
nic se neptá častěji - a překresluje tlačítko jednou za sekundu, jen dokud odpočet běží.

*(po ZIGMonu 5.63)* Odpočítává i světlo, které pravidlo pohybového čidla vypne, až čidlo samo
přestane hlásit pohyb („occupancy = 0 -> off“): ZIGMon zná dobu držení čidla - od čidla, pokud ji
hlásí (`keep_time` apod.), jinak naučenou z toho, jak se chová - a pošle, kdy by mělo čidlo po
posledním pohybu přestat hlásit, plus vlastní čekání pravidla. Rámeček ubývá stejně a čas říká, že
jde o odhad: **≈0:42**. Nový pohyb ho znovu naplní. Když se čidlo opozdí (někdo se pořád hýbe),
tlačítko se vrátí k přesýpacím hodinám. Držené světlo, jehož pravidlo nemá vlastní čekání, má jen
přesýpací hodiny (žádné „0:00“, které se nehýbe). Řádek pravidla na dashboardu říká, co je známo:
„clears after 60 s, from the sensor“ nebo „clears after ~58 s, learned“.

### Dlouhý stisk: zapnout na N minut (1.3.6, ZIGMon 5.59.4)

Tlačítko Control zásuvky nebo světla může mít **Long press: on for N minutes** (výchozí vypnuto;
5 min až 2 h, nebo libovolně 1-720): podržené ¾ s zásuvku zapne a ZIGMon ji po minutách vypne -
časovač drží ZIGMon, takže běží i když počítač spí, i přes restart ZIGMonu. Podržené znovu, dokud
běží, časovač zruší a zásuvka zůstane zapnutá. Krátký stisk dělá, co vždy (vypnutí časovač také
ukončí). Se zapnutou volbou se krátký stisk pošle při puštění tlačítka, ne při stisku; tlačítko,
které se musí potvrdit podržením, dlouhý stisk nemá.

### Velikosti (1.3)

Ve vzhledu je skupina **Sizes**: velikost každého druhu textu a každého grafického prvku zvlášť,
50-200 % po 5 %, pod dvěma nadpisy:

- **Text**: **Value** je velký stav nebo hodnota („0 W", „23.6", „On"), **Name** jméno (nebo
  popisek), **Room** místnost, **Detail** druhá hodnota (W pod světlem, cílová teplota, trend,
  „1/3 as set"), **Mode** režim nebo předvolba („Comfort", „By hand until 14:30"), **Unit**
  jednotka vedle hodnoty („°C", „%", „W") a **Badge** odznak s počtem nepřečtených.
- **Elements**: **Icon** je ikona položky i s dlaždicí, kruhem nebo prstencem pod ní, **Badges**
  odznaky vpravo nahoře (zámek, offline, slabá baterie, ruka podržení, převzato ručně, počet
  nepřečtených), **Graph** výška grafu (křivky nebo sloupců), **Gauge / ring** tloušťka prstence,
  oblouku nebo dílků číselníku (u teploměru jeho šířka, u žaluzie velikost okna) a **Level bar**
  tenké pruhy a čáry, které se plní podle úrovně. Nabídnou se jen prvky, které vzhled tlačítka
  opravdu kreslí: klasické světlo nemá graf, Ring gauge má prstenec.

Každý řádek má posuvník, − / +, procenta a *Reset*; *Reset all* vrátí všechny. Tlačítko vedle se
při tažení hned překresluje. Bez nastavení je všechno 100 % a tlačítka vypadají přesně jako dřív.
Větší text se musí vejít: kde na něj není místo, zase se zmenší nebo se zkrátí třemi tečkami.
Větší prvek si vezme místo od toho, co je vedle něj - texty u ikony se odsunou nebo zmenší,
hodnota nad vyššími sloupci se zvedne - a kde už místo není, zvětší se jen tak, aby se vešel:
nic nepřeteče z tlačítka a žádný prvek nezakryje texty, v žádném vzhledu. Na Stream Decku + se
zvětší i lišta (texty, ikona ve svém čtverci, graf, oblouk), nejvýš kolik dovolí její místo.

Tlačítko **Use for every … key** uloží všechny velikosti - textů i prvků - jako výchozí pro všechna
tlačítka téže akce (v globálním nastavení pluginu, tedy i na jiných stránkách a profilech;
velikosti textů uložené dřívějšími sestaveními 1.3 se načtou také) a *Clear the default* je zase
smaže. Vlastní velikost tlačítka má přednost; 100 % se neukládá, takže tlačítko, které velikost
nezměnilo, se řídí výchozí hodnotou akce.

### Potvrzení podržením

Když administrátor u funkce zaškrtne **Potvrdit podržením** (systémové akce ho mají vždy),
krátký stisk nic neudělá, jen napíše **Hold to confirm**. Držte tlačítko (nebo ovladač):
plní se kroužek a po 1,5 s se akce provede - pustit můžete, jakmile se objeví *Confirmed*.

**Od 1.1 i na vlastní přání**: v nastavení každé akce, která něco dělá (všechny kromě
Reading a ZIGMon status), je přepínač s rukou **Hold to confirm (1.5 s)**. Zapnutý = stisk
tlačítka, stisk ovladače i dotyk lišty vyžadují stejné podržení s kroužkem; otáčení
ovladačem zůstává volné. Když podržení vyžaduje ZIGMon, přepínač je zapnutý a zamčený
(*ZIGMon requires it for this item*). Ruka je na tlačítku vždy, když se podržení uplatní.

### By hand (1.2, ZIGMon 5.59.3)

Tlačítko **Control** u zásuvky, světla nebo relé má přepínač **By hand**, stejný jako
tlačítka v ZIGMonu. Když tímto tlačítkem zařízení zapnete, ZIGMon ho převezme ručně a pravidla
a plány ho nechají být. Když ho jím vypnete, převezmou ho zpátky. Malá postavička na tlačítku
ukazuje, že je zařízení převzaté, ať už tímto tlačítkem, jiným, nebo tlačítkem v ZIGMonu.
Starší ZIGMon přepínač ignoruje.

### Světla: bílá a barva (1.3.3, ZIGMon 5.61)

Akce **Světlo** umí víc než zapnout/vypnout a jas, u všech světel stejně - žárovka Zigbee nebo lampa
modulu Light remotes brány ESP32:

- **Stisk klávesy** (podle nastavení): zapnout/vypnout, zapnout, vypnout, **jasněji**, **tmavěji**,
  **naplno**, **tepleji**, **chladněji**, **noční světlo**, **bílá**, nebo jeden **jas**, jedna
  **bílá** (2700-6500 K) či jedna **barva**. Nabízí se jen to, co světlo umí.
- **Na Stream Deck +**: otáčení mění jas, **teplotu barvy** (doprava chladněji) nebo **barvu**
  (odstín), podle volby; stisk ji zapne/vypne, přepne na další z jas → bílá → barva, dá noční světlo
  nebo plný jas, podle volby; dotyk pásku ji zapne/vypne. Pásek ukazuje hodnotu a její stupnici:
  sloupec pro jas, škálu bílých od teplé po studenou nebo barevné kolo, vždy v rozsahu světla.
- Lampa, která stav nehlásí (lampa modulu Light remotes: ZIGMon zná jen to, co poslal, a co zaslechl
  od původního ovladače), ukazuje úroveň jako **~47%**, kde vzhled úroveň ukazuje. Jasněji a tmavěji
  posouvají tuto předpokládanou hodnotu.

Barva žárovky Zigbee potřebuje ZIGMon 5.61 (nabídne odstín); starší ZIGMon prostě žádnou nenabídne.

### Deset nových akcí (1.3, ZIGMon 5.59.4)

Deset dalších akcí ukazuje, co ZIGMon 5.59.4 shrnuje za celý dům, a umí s tím pracovat. Každá
funguje na tlačítkách i na ovladačích Stream Decku + (s vlastním rozvržením dotykové lišty), má
vlastní kresbu v Classic i všech 60 vzhledů, barvy pro zapnuto / vypnuto, popisek, dlouhá jména
a volbu, co tlačítko ukazuje - přesně jako akce výše. V jejich nastavení je karta **Now**
s tím, co se na tlačítko nevejde (všechna otevřená okna, celý text poslední výstrahy, položky
místnosti...).

Potřebují **ZIGMon 5.59.4 nebo novější**: plugin se na ně ptá jen ZIGMonu, který je nabízí,
a se starším tlačítka napíšou **Needs ZIGMon 5.59.4 or newer** a nic nedělají. Souhrny domu se
nevybírají: stačí akci položit na tlačítko a ukáže je (pokud je ZIGMon tomuto decku dovolí vidět).

#### House power - příkon domu (1.3, ZIGMon 5.59.4)

Příkon domu teď velkým písmem (**452 W**, **1.84 kW**), pod ním dnešní **kWh** a graf za
**1 h, 6 h, 24 h nebo 7 dní** (ze ZIGMonu: minutová maxima pro 1 h, hodinové průměry měřených
zásuvek pro delší). Svítí, když něco odebírá. Stisk obnoví. Na ovladači **otočení = rozsah grafu**;
lišta ukazuje číslo nad grafem. Karta **Now** ho rozdělí na zásuvky a světla.

#### Network security - zabezpečení sítě (1.3, ZIGMon 5.59.4)

Nevyřízené výstrahy (**2 alerts**, za každou tečka) a blokované adresy (**14 blocked · 37 in
24 h**); štít **zčervená** při výstraze, a když žádná není, napíše zeleně **Quiet**. Karta **Now**
ukáže **text poslední výstrahy** (adresy a čísla ZIGMon skryje) a kdy přišla. Stisk **podržený
1,5 s potvrdí poslední výstrahu** - jako *viděno* v dashboardu; starší zůstanou. Potřebuje
oprávnění **System** pro tento deck (pro vše, nebo jménem pro *Network security*) a **vždy se
drží**; bez něj tlačítko dál vše ukazuje a po stisku napíše *needs System in ZIGMon*. Když žádná
výstraha nečeká, napíše *All clear*.

#### Heating everywhere - topení všude (1.3, ZIGMon 5.59.4)

Kolik vytápěných místností právě chce topit (**1/4**, za každou místnost dílek), jejich **společný
režim** - nebo **Mixed** - a nejnižší a nejvyšší teplota v místnostech (**18.5–21.0°**). Stisk:
**další režim** pro všechny místnosti (ukáže se hned a odejde 1,2 s po posledním stisku, jako
u termostatu; z Mixed začíná na Plan) nebo **jeden režim pro všechny** (Plan, Comfort, Eco,
Night, Max, Off nebo By hand). Otočení ovladačem režim posouvá stejně. Pod oprávněním *climate*
a jeho podržením.

#### Away / Home - pryč / doma (1.3, ZIGMon 5.59.4)

**Away** nebo **Home** (přepínač nepřítomnosti v topení; *by the dates*, když platí data
nepřítomnosti) se **zapnutými světly** a **místnostmi, které topí**. Stisk přepne. V nastavení můžete
navíc zaškrtnout **vypínače a světla, která se při odchodu vypnou**: odejdou po přepnutí na Away,
každé jako vlastní příkaz pod vlastním oprávněním - co tento deck vypínat nesmí, se přeskočí
(tlačítko řekne kolik), a co vyžaduje podržení, způsobí, že ho při odchodu vyžaduje i tlačítko
Away. Návrat domů nic zpátky nezapíná.

#### Windows & doors - okna a dveře (1.3, ZIGMon 5.59.4)

Kolik je **otevřených** a která - první jedno dvě na tlačítku, všechna na kartě **Now** - nebo
zeleně **Closed**. Za každé čidlo dílek. **Červeně, s plamenem na dlaždici, když je otevřené okno
v místnosti, která topí** (teplo jde ven oknem). Stisk obnoví.

#### Batteries - baterie (1.3, ZIGMon 5.59.4)

Kolik baterií je **slabých** (pod 20 %) a nejslabší jménem s procenty a baterkou nakreslenou podle
stavu - oranžově, červeně, když je některá pod 10 %; jinak zeleně **All OK**.

#### Zigbee network - síť Zigbee (1.3, ZIGMon 5.59.4)

Kolik zařízení Zigbee je **online**, nebo kolik je **offline** (oranžově), s tím, které **vypadlo**
naposledy a kdy, a pruhem online proti offline.

#### Timer - časovač (1.3, ZIGMon 5.59.4)

Na vypínači (zásuvka, světlo, relé): stisk ho **zapne na 5, 10, 15, 30, 60 nebo 120 minut** - nebo
na libovolný počet 1-720, který napíšete - a ZIGMon ho po nich **vypne** (i když počítač spí; je to
vlastní časovač ZIGMonu a přežije i restart). Během běhu ukazuje tlačítko **živé odpočítávání**
v ubývajícím kruhu; **další stisk vypne**, a tím časovač zruší. Na ovladači **otočení = minuty**
(5, 10, 15, 20... až 12 h), **stisk = spustit** (nebo zrušit). By hand a podržení fungují jako
u Control. Tlačítka **Control** na vypínači dostala také volbu stisku **Timer** se stejnými minutami
a odpočet ukazují u stavu.

#### Room - místnost (1.3, ZIGMon 5.59.4)

Místnost na jeden pohled: velká **teplota**, **vlhkost**, kolik jejích vypínačů je zapnutých
(**1/3**) a **topení** - režim a cíl (*Comfort → 21°*, oranžově, když chce topit). Stisk tlačítka
obnoví. Na ovladači Stream Decku + **otočení = procházení položek místnosti** (těch, které ZIGMon
tomuto decku dovolí vidět, v pořadí ZIGMonu); lišta ukáže vybranou se stavem a řadou teček
a **stisk ji přepne nebo spustí** podle jejích vlastních pravidel - vlastní oprávnění, vlastní
podržení.

#### SMS (1.3, ZIGMon 5.59.4)

Jedna akce, tři režimy (volby **Latest**, **Write** a **Status**):

- **Show latest** - kolik zpráv dnes přišlo, kdo poslal poslední (jméno kontaktu nebo `…123`)
  a kdy, s odznakem **nepřečtených**. Stisk ukáže poslední SMS s možností odpovědět
  v **desktopové aplikaci ZIGMon propojené s tímto Stream Deckem**.
- **Write new** - stisk otevře v té aplikaci novou zprávu, adresovanou číslům a skupinám kontaktů,
  které přidáte v nastavení (`+420 777 123 456` nebo `group:Rodina`, nejvýš 20), nebo nikomu.
  Deck seznam kontaktů nemá: čísla skupiny si dohledá ZIGMon sám.
- **Status** - odesílatel poslední SMS (skrytý) a dnešní počet, červeně *modem offline*, když brána
  nejde, a **Muted until 15:47**, dokud jsou výstrahy ztlumené. Stisk **podržený 1,5 s ztlumí
  všechny výstrahy** na 15 min - 4 h (podle volby) a během ztlumení ho zruší. Pod **System**, vždy
  s podržením.

*Show latest* a *Write new* potřebují oprávnění **sms** a ZIGMon je předá desktopové aplikaci
propojené s touto instalací Stream Decku (ZIGMon → Nastavení → Messages → Stream Deck). Když žádná
neběží, tlačítko napíše **No desktop app running** - *link one in ZIGMon*.

### Zdraví domu: Security alerts, Power & cost, Gateway health

Tři tlačítka pro ZIGMon, jehož hello uvádí `house-status` (starší: *Needs ZIGMon - a newer
version*). Každé má vlastní oprávnění Stream Decku v ZIGMonu (Nastavení → Messages → Stream Deck →
Permissions), **vypnuté, dokud ho správce nepovolí** - jen počet výstrah se řídí oprávněním
*ZIGMon's health* jako ostatní stavová tlačítka.

#### Security alerts - bezpečnostní výstrahy

**Otevřené bezpečnostní výstrahy**: co za posledních 24 hodin napočítala detekce průniků na
serveru vpředu (Suricata s pravidly Snortu) a výstrahy **Wi-Fi snifferů** bran ESP32 (zlé dvojče
vaší sítě, slabší dvojče, záplava deautentizací...). ZIGMon u nich potvrzení nevede, takže
*otevřená* znamená *vzniklá za posledních 24 hodin*. Barva podle nejzávažnější: **zelená** žádná
(*Quiet*), **modrá** nízká, **oranžová** střední, **červená** vysoká - zlé či slabší dvojče a
záplava deautentizací / disasociací jsou vždy vysoké a tlačítko zčervená hned, jak je brána
nahlásí (ZIGMon to na deck pošle okamžitě). Tři sloupky vedle štítu ukazují závažnost, řádek pod
počtem odkud (*1 Wi-Fi · 2 IDS*).

- **Krátký stisk** otevře nejnovější z nejzávažnějších výstrah v ZIGMonu v prohlížeči
  (`#alerts/<id>`: přehled otevřených výstrah s tou jednou nalistovanou a zvýrazněnou; u Suricaty
  *Public API → Blocked addresses*). Otevírá se jen vlastní adresa dashboardu s takovým odkazem.
- **Podržení** (1,5 s; kroužek se plní, až je zřejmé, že držíte) **ztlumí upozornění na výstrahy na
  hodinu** - SMS, push i Telegram; výstrahy se dál zaznamenávají. Ukáže to přeškrtnutý zvonek a
  *Muted · 52 min*; podržení během ztlumení ho zruší. Potřebuje oprávnění **Hush the alerts**
  (`alerts_mute`); bez něj tlačítko krátce ukáže **Not allowed** a nic nepošle.

#### Power & cost - příkon a cena

Příkon domu teď (měřené zásuvky a světla, které ZIGMon sčítá) s **grafem poslední hodiny**, bod za
minutu. **Stisk** ukáže **dnešek**: kWh od půlnoci z čítačů energie zásuvek a **kolik to stálo**
podle ceny za kWh a měny nastavené v ZIGMonu (Nastavení → Energy & charts) - bez ceny *no price set*. Další
stisk vrátí příkon. Potřebuje oprávnění **Power & cost** (`energy`).

#### Gateway health - zdraví bran

**Zelená, oranžová nebo červená** přes brány ESP32 a jejich rádia, s počtem v pořádku (**2/3**):

- **červená** - brána offline, jiný certifikát než spárovaný, rádio EFR32 neodpovídá nebo uvízlo v
  bootloaderu;
- **oranžová** - ještě nezastižena, zastaralá (5 minut bez odpovědi), za hodinu 3× vypadla,
  aktualizace firmwaru nebo rádia selhala či se vrátila, aktualizace rádia probíhá nebo čeká, málo
  paměti, slabá Wi-Fi (pod -80 dBm);
- **zelená** - nic z toho. Brána vypnutá v ZIGMonu se nepočítá.

**Stisk** ukáže postupně každou problémovou bránu - **jméno** velkým písmem, **důvod** pod ním,
*1 of 2* - asi na 5 sekund, pak zase počet (stisk mezitím vrátí hned); když je vše v pořádku,
napíše *All fine*. Jen jména, nikdy adresa. Potřebuje oprávnění **Gateway health** (`gateways`).

### Computed - spočítané hodnoty (1.3, ZIGMon 5.59.4)

Hodnota, kterou **ZIGMon spočítá přes celý dům**, ukázaná přesně jako Reading: velká hodnota
s jednotkou, trend, graf za 1 h / 6 h / 24 h / 7 dní, vaše žluté a červené meze, počet desetinných
míst i vlastní popisek, ve všech vzhledech a barvách a se stejnými poctivými stupnicemi. Například
celkový příkon všeho, příkon jen světel, kolik světel svítí, průměrná teplota uvnitř, nejchladnější
místnost, otevřená okna, zařízení offline, vybité baterie nebo dnešní spotřeba.

Místo seznamu stovek položek má nastavení **skládačku**:

1. **What (co)** - Power (příkon), Energy today (spotřeba dnes), Energy total (spotřeba celkem),
   Temperature, Rooms' temperature (teplota místností, jedna za místnost, uvnitř: nejchladnější nebo
   nejteplejší místnost), Humidity, Pressure, Light level (osvětlení), CO₂, Battery, Low battery
   (baterie na varovné hranici ZIGMonu nebo pod ní), Signal, On / off, Open (otevřeno) nebo Online.
2. **How (jak)** - Sum (součet), Average (průměr), Min, Max, Count (počet), On, Off, % on nebo
   Spread (rozpětí: nejvyšší mínus nejnižší), jen ty, které pro danou veličinu dávají smysl:
   součet teplot není.
3. **Where (kde)** - All (vše), Inside (uvnitř) nebo Outside (venku); nebo jeden druh (světla,
   zásuvky, vypínače, stmívače, termostaty, čidla, žaluzie) a/nebo jedna místnost.

Vybrat jde jen to, co ZIGMon ve vašem domě opravdu počítá; ostatní je zašedlé (bez barometru žádný
tlak, s jedním venkovním teploměrem žádné „nejchladnější venku“). Každá volba posune ty ostatní
na nejbližší hodnotu, která existuje, a nastavení ukáže její název a hodnotu teď. Řada **Popular**
nad tím vybere jedním klepnutím: celkový příkon, příkon světel, příkon zásuvek, svítící světla,
průměr uvnitř, nejchladnější místnost, otevřená okna, zařízení offline, vybité baterie, dnešní
spotřebu. *Now* jmenuje místnost nebo zařízení s krajní hodnotou (nejchladnější místnost, zařízení
s nejslabší baterií) a kolik členů hodnotu mělo.

Stisk obnoví. Hodnoty potřebují **ZIGMon 5.59.4** se spočítanými hodnotami (jeho hello říká
`calc`); u staršího tlačítko napíše **Needs ZIGMon 5.59.4 or newer**. Správce je povoluje pod
**view**: s *every thing* všechny, s *only these* každou jmenovitě (ve skupině *Computed*). Povolená
hodnota se vždy počítá ze všech svých členů, i těch, které tento deck jednotlivě vidět nesmí.

### Televize Samsung (1.3.2, ZIGMon se Samsung TV)

Čtyři akce pro televize Samsung (Tizen, od roku 2016), které ZIGMon ovládá po síti. Televizi nejdřív
přidejte a spárujte v ZIGMonu (**Settings → Devices → TVs**: *Add TV*, *Pair* a na televizi
**Allow**) a správce musí tomuto Stream Decku povolit novou kategorii **TVs** (`tv`) - bez ní je
televize vidět, ale stisk nic neudělá. V každé akci se nahoře vybere televize.

- **TV Power** - zapne (Wake-on-LAN), vypne, nebo přepne. Na tlačítku je stav: **On** (svítí, pod
  tím aplikace na obrazovce), **Standby**, **Off**. Co stisk dělá, se volí v *Options*
  (*On / off*, *Turn on*, *Turn off*).
- **TV Key** - jedna klávesa ovladače. V nastavení je **seznam všech kláves s ikonami a hledáním**
  (*volume*, *OK*, *HDMI*, *5*…): hlasitost, šipky a OK, Back, Home, Source, Menu, kanály, přehrávání,
  barevná tlačítka, čísla, vstupy HDMI. Hlasitost, kanály a šipky se **při podržení opakují**
  (lze vypnout přepínačem *Held down, repeat it*); s potvrzením podržením se neopakují - podržení
  potvrzuje jeden stisk.
- **TV App** - spustí aplikaci. V nastavení je seznam aplikací televize, oblíbené (hvězdička
  v ZIGMonu) nahoře; tlačítko ukazuje název aplikace a obecnou ikonu, a svítí, když je aplikace
  právě na obrazovce. Seznam aplikací načte ZIGMon, když je televize zapnutá.
- **TV Remote** - na **otočném ovladači Stream Decku +**: otočení = hlasitost (krok za cvaknutí),
  stisk = ztlumit (nebo OK, Home, Play - volí se v *Options*), dotyk pásku = zapnout / vypnout.
  Na **tlačítkách** je to místo křížového ovladače: vyberte *Up*, *Left*, *OK*, *Right*, *Down*
  (nebo Back, Home, hlasitost, kanál, Source, Power) a pět tlačítek do kříže nakreslí jeden
  d-pad - každé má rozsvícenou svou část.

Všechny čtyři umí všechny vzhledy, barvy (On i Off), velikosti textů a prvků i potvrzení
podržením jako ostatní akce. Vypnutá televize: klávesy a aplikace ZIGMon odmítne („TV is off“),
TV Power ji probudí. Starší ZIGMon bez televizí: tlačítko napíše **Needs ZIGMon - with TVs**.

### Apple TV a LG (1.3.3, ZIGMon 5.61)

ZIGMon 5.61 umí kromě Samsungů také **Apple TV** (tvOS 15 a novější; párování **PINem**, který
Apple TV ukáže na obrazovce - v ZIGMonu se zadá do čtyř políček) a televize **LG** s webOS
(párování potvrzením **Accept** na televizi). Stejné čtyři akce fungují pro všechny tři značky
a samy se přizpůsobí televizi, kterou vyberete:

- **TV Key** nabízí jen klávesy, které daná televize má, a pojmenuje je po svém. Apple TV:
  šipky, **Select** (místo OK), **Menu** (zpět), **Home** (tlačítko TV), **přepínač aplikací**
  (Home dvakrát), **Play / Pause**, přeskočit o 10 s vzad a vpřed, předchozí / další, hlasitost
  (ovládá televizi přes HDMI-CEC), kanály, Guide, spořič obrazovky. Čísla, barevná tlačítka ani
  ztlumení Apple TV nemá. LG: vše jako Samsung, Source se jmenuje **Inputs**, navíc *Recent apps*.
- **TV Remote** na otočném ovladači: stisk lze nastavit i na **Play / Pause**. Apple TV nemá
  ztlumení - pokud je vybráno *Mute*, stisk pošle Play / Pause. Dotyk pásku Apple TV probudí nebo
  uspí. Na tlačítkách se nabízejí jen místa, která televize má.
- **TV Power** u Apple TV ukazuje **On** nebo **Asleep** (spí) a stisk ji probudí nebo uspí;
  Wake-on-LAN se u Apple TV nepoužívá, probouzí se po síti.
- **TV App** u Apple TV spouští aplikaci podle bundle id (`com.netflix.Netflix`); seznam načte
  ZIGMon z Apple TV.

Psaní textu na Apple TV ZIGMon neumí (tvOS bere text jen z klávesnice aplikace Ovladač) a název
toho, co se právě přehrává, Apple TV po tomto protokolu neříká - na tlačítku je aplikace, kterou
spustil ZIGMon. Starší ZIGMon (bez značky a seznamu kláves) se bere jako Samsung, jako dřív.

### Open in ZIGMon app - okno v aplikaci (1.3.6, ZIGMon Notifier 1.4.7, ZIGMon 5.63)

Tlačítka Network security, Windows & doors, Batteries, Zigbee network, House power, Heating everywhere,
Away / Home, ZIGMon status, Room a SMS, tlačítka domu Security alerts, Power & cost a Gateway health (otevřou Network
security, House power a Zigbee network) - a také TV Remote a TV Power - mají volbu **A press of the key**:
*As it always did* (výchozí: všechna stávající tlačítka dělají, co dělala) nebo **Open in ZIGMon app**. Pak stisk
otevře okno tlačítka v ZIGMon Notifier, desktopové aplikaci na tomto počítači - přehled tématu (Away / Home otevře
topení; ZIGMon status, Room a SMS to, které je vybrané v „The window it opens“), u tlačítka televize vlastní
ovladač té televize - a stisk znovu, když je okno vpředu, ho zavře. Okno schované za jinými se přenese dopředu;
zavřené křížkem se otevře znovu. Dokud je otevřené, má tlačítko vpravo nahoře malou modrou tečku. Takový stisk
nic neposílá do ZIGMonu (žádné podržení ani potvrzení - okno má vlastní tlačítka).

Plugin spustí adresu aplikace `zigmon-notifier://toggle/<téma>` (nebo `.../tv?id=<id televize>`, jen správného
tvaru) přes `explorer.exe` - bez prohlížeče a bez okna konzole. Aplikace tu adresu registruje jen pro tohoto
uživatele Windows a jen dokud ZIGMon jejímu klíči povoluje **Topic windows** (nebo **TV remote**), čte z ní jen
pevné jméno a id a nic jiného neotevírá: viz `windows/NAVOD.md`, „Okna ze Stream Decku“. Kvůli tečce plugin
sleduje jeden malý soubor aplikace, `%LOCALAPPDATA%\ZIGMon Notifier\deck-open.json`, a jen dokud je takové
tlačítko zobrazené. Nic z toho neotevírá nic na síti. Bez aplikace (nebo mimo Windows) tlačítko ukáže výstrahu.

### Light Dial - otočný ovladač světla (1.3.6)

Ovladač Stream Decku + nad **jedním světlem, světly místnosti nebo světly scény**:

- **otočení** - jas (krok na cvaknutí 1, 2, 5, 10 nebo 20 %);
- **stisk a otočení** - teplota barvy (teplá až studená). Nastavíte-li *Colour temperature*, je to
  naopak: otočení mění teplotu barvy, stisk s otočením jas;
- **stisk** nebo **dotek** lišty - zapnout / vypnout (stisk, při kterém se otáčelo, nepřepíná).

Lišta se pohne hned při každém cvaknutí; ZIGMon dostane hodnotu, na které skončíte - po krátké pauze,
při dlouhém otáčení nejvýš asi třikrát za sekundu a vždy jen jeden příkaz naráz. Ukazuje název, jas,
u scény příkon jejích zásuvek a světel dohromady, u místnosti kolik jejích světel svítí. Světlo, které
stmívat nejde, napíše *Not dimmable*; stisk ho dál přepíná. Světla místnosti či scény se ovládají
každé **podle vlastního oprávnění** v ZIGMonu (*Dim* pro jas a teplotu barvy, *Switch* pro zapnutí);
světla, na která deck nesmí, zůstanou být. Místnosti a scény potřebují aktuální ZIGMon.

### Stránky místností (1.3.6)

SDK Stream Decku pluginu nedovolí vytvářet stránky ani přesouvat tlačítka; přepnout umí jen na profil
přibalený k pluginu, nakreslený předem pro jeden model decku. Stránka místnosti je proto stránka
tlačítek **Room Page**, která jednou rozmístíte, a plugin je plní:

1. Ve Stream Decku založte novou stránku (nebo profil).
2. Zaplňte ji tlačítky **Room Page** - jedno přetáhněte, pak ho zkopírujte a vložte na ostatní.
3. V nastavení dejte několika roli: **Room title** (název místnosti, teplota a rozsvícená světla;
   stisk = další stránka), **Previous room**, **Next room**, **Previous page**, **Next page**.
   Ostatní nechte jako **Slot**.
4. Případně zvolte místnost, kterou stránka začíná (jinak první).

Sloty se plní po řádcích zleva doprava zařízeními místnosti - jedno tlačítko na světlo, zásuvku, relé,
zámek, žaluzii nebo termostat, u zařízení, které jen měří, jeho nejlepší hodnota. Slot je tlačítko
toho zařízení: stisk ho přepne, zásuvka ukáže watty, ikona odpovídá druhu, zámek chce k odemčení dva
stisky. Víc zařízení než slotů: titulek ukáže tečky stránek a jeho stisk (nebo *Next page*) další.
Funguje na každém decku - XL (32), Stream Deck (15), Mini (6), + (8). Místnosti a jejich zařízení jsou
**Místnosti a topení** ZIGMonu; deck vidí jen to, co mu dovoluje *See the house*. Přechod mezi
místnostmi se ZIGMonu na nic nového neptá.

### Zámky: stav, baterie a dva stisky k odemčení (1.3.6)

Tlačítko Control na zámku brány (Yeelock) ukazuje **Locked**, **Unlocked**, **Jammed** (červeně,
pokud to zámek hlásí) nebo **Unknown** a vpravo nahoře baterii (červeně při 20 % a méně).
**Unlock** a **Open** chtějí **dva stisky do 1,5 s**: první ukáže *Press again to unlock*, druhý
odemkne. Kontroluje to i ZIGMon - odemkne až na druhý stisk téhož decku do 2,5 s - a staršímu ZIGMonu
se do druhého stisku nepošle nic. **Lock** je jeden stisk. Odemykání potřebuje v ZIGMonu oprávnění
**Unlock locks** (Nastavení → Zprávy → Stream Deck) navíc k *Locks*, které pak jen zamyká (instalace, která měla *Locks* už před 1.3.6, ho jednou dostala automaticky, takže jí odemykání funguje dál); je vypnuté,
dokud ho správce nepovolí, po zámcích nebo pro všechny. Každé odemčení se zapíše do událostí.

### Co tlačítka říkají

| Tlačítko | Význam |
|---|---|
| **Connect** | Ještě nespárováno - otevřete nastavení tlačítka. |
| velký kód | Párování: schvalte ho v ZIGMonu. |
| **Approve deck** | Tento Stream Deck ještě není v ZIGMonu schválený. |
| **Switched off** | Ovládání ze Stream Decku je v ZIGMonu vypnuté. |
| **ZIGMon offline** | Žádná odpověď; plugin to zkouší znovu (1 s, 2 s, ... až minuta). |
| **Certificate** | Certifikát serveru potřebuje rozhodnutí - viz výše. |
| **Disconnected** | Instalace byla v ZIGMonu odvolána - spárujte znovu. |
| zámek | Položka je vidět, ale tomuto decku není povolena. |
| ruka | Potvrzení podržením. |
| **Needs ZIGMon 5.59.4 or newer** | Jedna z akcí 1.3 se starším ZIGMonem. |
| **No desktop app running** | Tlačítko SMS: neběží žádná desktopová aplikace ZIGMon propojená s tímto Stream Deckem. |
| číslo v oválku | Nepřečtené SMS. |
| malá modrá tečka vpravo nahoře | (1.3.6) Okno tlačítka je otevřené v ZIGMon Notifier; stisk ho zavře. |

## Bezpečnost

- **Nic bez souhlasu ZIGMonu**: ZIGMon kontroluje každý příkaz - zapnuto, klíč, instalace,
  schválený deck, povolená položka pro svou schopnost, podržení, hodnota. Plugin jen kreslí,
  co ZIGMon hlásí, a žádá; sám nic nerozhoduje.
- **Klíč** (`zsd_...`) přijde jednou při schválení a ukládá se jen zašifrovaný přes Windows
  **DPAPI** pro aktuálního uživatele (PowerShell ProtectedData; klíč jde přes stdin, nikdy na
  příkazovou řádku). ZIGMon si drží jen jeho SHA-256. Posílá se jen v hlavičce, nikdy v adrese,
  a nikdy se nezapisuje do logu.
- **Jen https** (http jen na `localhost`), **přesměrování se nenásledují**, odpovědi mají
  omezenou velikost a kontroluje se každé pole; vše zobrazené na tlačítku je escapované.
- **Certifikáty**: ty, kterým věří Windows (a jméno musí sedět), nebo přesně ten, který jste
  si připnuli.
- **Odvolání** v ZIGMonu zastaví počítač při jeho dalším požadavku; **Disconnect**
  v nastavení zapomene klíč na tomto počítači.

## Aktualizace

Když má ZIGMon novější plugin, nastavení každé akce ukáže **Update to x.y.z**. Kliknutí
stáhne balíček ze ZIGMonu, ověří, že jeho manifest je **podepsaný release klíčem ZIGMonu**
(Ed25519; klíče jsou zabudované v pluginu) a že velikost a SHA-256 souboru odpovídají
podepsanému manifestu, uloží ho jako `%TEMP%\ZIGMon-x.y.z.streamDeckPlugin` a otevře ho -
Stream Deck se pak zeptá na instalaci. Co nesedí, se neotevře.

## Když něco nejde

- *There is no deck API at that address*: ZIGMon je starší než 5.59 nebo adresa není adresa
  dashboardu.
- *Too many requests*: párování je omezené na 10 pokusů za hodinu z jedné adresy a příkazy
  na 10 za sekundu; chvíli počkejte.
- *The saved key could not be read*: nastavení bylo přeneseno z jiného účtu nebo počítače -
  spárujte znovu.
- Log pluginu: `%APPDATA%\Elgato\StreamDeck\Plugins\com.zigmon.streamdeck.sdPlugin\logs`.

## Sestavení (pro vývojáře)

`streamdeck/build.sh` na Linuxu (Node.js 20+, python3) nainstaluje přesné závislosti, zabuduje
release klíče z `deploy/release-keys/`, nakreslí rozvržení a ikony, spustí testy, sbalí plugin,
vyzkouší ho se skutečným SDK proti falešné aplikaci Stream Deck, pak `streamdeck validate`
a `streamdeck pack` a zapíše `dist/com.zigmon.streamdeck.streamDeckPlugin` a `dist/plugin.json`
(podepisuje `tools/make-release.sh`). Stejné zdroje dávají stejné bajty.
