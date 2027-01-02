# MAGPIEdx gebruiken

MAGPIEdx is een app voor het analyseren van scrabblepartijen, gebouwd op
de MAGPIE-engine. Deze handleiding heeft twee delen:

- **Stappenplannen** lopen stap voor stap door wat mensen het vaakst
  doen.
- **Functies** leggen elk onderdeel in detail uit: wat het doet, hoe je de
  resultaten leest en welke instellingen ertoe doen.

In de app toont **Help ▸ MAGPIEdx gebruiken** deze handleiding. Het
zoekvak toont de secties die elk woord bevatten dat je typt, en markeert
ze in de tekst: Enter gaat naar de volgende, Shift+Enter naar de vorige.

<!--
De handleiding noemt de toetsen en menu's van het systeem waarop ze
draait. Schrijf toetsen zoals Windows ze schrijft (Ctrl+S, Ctrl+Shift+S,
Ctrl+klik): op een Mac toont de app ze zoals de Mac dat doet (⌘S, ⇧⌘S,
⌘-klik, en ⌃M voor de sneltoetsen die een Mac aan de Control-toets geeft),
en de onderdelen Partij ▸ … van het venster die de menubalk van de
Mac onder Archief heeft, zoals ze daar staan. Zet een passage voor maar één systeem
tussen de commentaren "mac" en "/mac", of "not-mac" en "/not-mac"
(Windows, Linux en het web), zoals hieronder; de app laat die van het
andere systeem weg (components/guide.rs).
-->

<!--mac-->
De menu's staan in de menubalk boven aan het scherm. Het menu **MAGPIEdx**
bevat Over MAGPIE, Zoek naar updates…, Instellingen… en Stop MAGPIEdx;
**Archief** bevat Nieuwe partij…, Open GCG…, Zoek
cross-tables-partij…, Volg Woogles-partij…, Bewaar GCG,
Deel… en Bijdragen…; **Weergave** bevat Zenmodus en Zoek anagrammen…; **Analyseer**
bevat Analyseer partij(en)…, Analyseer alle partijen in alle tabbladen…, Analyseer
huidige partij en Heropen overzicht; **Help** bevat MAGPIEdx gebruiken en Sneltoetsen. **Instellingen ▸
Uiterlijk** betekent MAGPIEdx ▸ Instellingen… en dan Uiterlijk.
<!--/mac-->

---

## Stappenplannen

### Aan de slag

1. Open **Instellingen ▸ Woordenlijsten** om de woordenlijsten te zien,
   gegroepeerd per taal met de nieuwste edities eerst.
2. Klik op de downloadknop van een woordenlijst om hem te downloaden.
3. Klik op de ronde knop naast de naam van een gedownloade woordenlijst om
   er je **standaardwoordenlijst** van te maken. Nieuwe partijen gebruiken
   standaard deze woordenlijst, net als partijen en posities die zelf geen
   woordenlijst noemen.
4. Laat **Bouw woordindexen automatisch** aan staan (Instellingen ▸
   Opzoektabellen). De eerste keer dat je een partij in een woordenlijst
   opent, bouwt MAGPIEdx de woordindex ervan, waardoor zetgeneratie en
   simulaties veel sneller gaan.

Als MAGPIE-DATA een nieuwe editie of correcties publiceert, toont de
sectie Woordenlijsten de nieuwe editie met een downloadknop, of een
oranje **↻ Werk bij** bij een woordenlijst die je al hebt. Er wordt niets
gedownload tot je klikt.

### De indeling aanpassen

Het venster bestaat uit panelen: de scores, de Geschiedenis, de Engine,
het bord en het plankje, de ongeziene letters en de Notities. Standaard
kiest MAGPIEdx de indeling in kolommen die het bord in je venster de
meeste ruimte geeft.

- **Een paneel verplaatsen:** sleep het aan de greep (⠿) in de hoek en
  laat het los waar je het wilt hebben.
- **Grootte aanpassen:** sleep de scheidingslijnen tussen panelen.
- **Tabbladen samenvoegen of splitsen:** sleep een tabblad (Geschiedenis
  of Engine) aan de naam. Laat het naast een paneel los om het een eigen
  vak te geven, of midden in het andere vak om ze samen te voegen.
- **Tekstgrootte:** klik in een paneel en druk op Ctrl+= of Ctrl+− (Ctrl+0
  zet de grootte terug). Op het bord verandert dit de grootte van de
  letters op de blokjes; op het plankje die van de hele rij.
- **Smalle vensters:** kolommen die niet passen, klappen in tot smalle
  balken aan de randen van het venster. Klik op de naam van een balk om
  hem uit te schuiven, of op **Houd open** om hem uit te klappen.
- **Panelen verbergen:** Instellingen ▸ Uiterlijk heeft Verberg de
  notities en Verberg de ongeziene letters.
- **Indeling resetten:** Instellingen ▸ Uiterlijk ▸ **Reset indeling**.
- **Alleen de partij zien:** de zenmodus (Ctrl+Shift+Z) verbergt alles
  behalve het bord, het plankje en de scores. Zie
  [Zenmodus](#zenmodus).

### Een partij beginnen of importeren

**Een nieuwe partij.** Kies **Partij ▸ Nieuwe partij…** (Ctrl+N), of Nieuwe
partij in nieuw tabblad… (Ctrl+Shift+N). Kies de woordenlijst, het bord (zie
[Bordindelingen](#bordindelingen)), de aanvechtregel, de tegenstander (een
andere speler, of MAGPIE) en de namen van de spelers. Heeft de getoonde partij
zetten die je niet hebt bewaard, dan blijft ze in haar tabblad en opent de
nieuwe partij in een ander.

**Een GCG-bestand.** Sleep GCG-bestanden ergens op het venster, of kies
**Partij ▸ GCG openen…** (Ctrl+O) en sleep bestanden naar het
sleepvak of kies ze. Je kunt ook GCG-tekst, een CGP of een deellink in het
vak eronder plakken. Meerdere bestanden openen elk in een eigen tabblad.
Bestanden die je op het venster sleept, openen zoals bestanden uit de
Finder (zie hieronder).

Op de desktop openen GCG-bestanden ook zoals documenten: noem ze als je de
app start (`magpiedx game1.gcg game2.gcg`)<!--mac-->, of open ze met
MAGPIEdx vanuit de Finder (dubbelklik, Open met, of sleep ze naar het
Dock-symbool), of de app nu al draait of niet<!--/mac-->. Elk bestand
opent in een nieuw tabblad naast het getoonde, en de partijen die je open
had blijven open, tenzij het getoonde tabblad alleen een nieuwe partij
bevat waarin nog niets is gelegd: die vervangt het eerste bestand. Een
bestand dat al ongewijzigd in een tabblad open is, toont dat tabblad.

**Vanuit het laadvak** in de bovenste balk: typ of plak een van deze en
druk op Enter of klik op **Laad** (Ctrl+Shift+Enter, of Ctrl+klik op Laad,
opent het in een nieuw tabblad):

- het id van een partij op cross-tables (het nummer, zoals `62879`), of een
  link ernaar:
  - de pagina, `cross-tables.com/annotated/62879`, met of zonder `www.`
    en `http://` of `https://`. Een link die eindigt op `#N`, zoals die
    van de pagina zodra je door de partij stapt, opent op dezelfde
    positie: na de eerste N gebeurtenissen van de partij, geteld zoals
    cross-tables ze telt (elke zet, ruil, pas, aanvechting en de punten
    voor de resterende letters aan het einde)
  - de oude pagina, `cross-tables.com/annotated.php?u=62879`
  - het GCG-bestand, zoals
    `us-central1-xt-firebase.cloudfunctions.net/annotatedGcg?id=62879`
- het id van een Woogles-partij (zoals `ebqzNXZoR5`) of de link
  `woogles.io/game/…`. Een link met `?turn=N`, zoals die van Woogles zelf
  als je door een partij stapt, opent waar Woogles opent: aan het begin
  van de N-de beurt van de partij, geteld zoals Woogles ze telt (een zet
  en zijn aanvechtbonus, of de laatste zet en de punten voor het uitgaan,
  zijn één beurt)
- de URL van een GCG-bestand op het web. In de browser werkt dit alleen
  voor sites die andere sites hun bestanden laten lezen; doet een site dat
  niet, download het bestand dan en open het met GCG openen….
- een CGP, die die ene positie opent
- een deellink van MAGPIE, die de gedeelde positie of partij opent
- op de desktop, het pad van een GCG- of CGP-bestand op je computer. Een
  bestand met meerdere CGP's, één per regel, toont ze zodat je er een kunt
  kiezen.

Een partij die het vak downloadt (een partij van cross-tables of Woogles,
of de URL van een GCG-bestand) wordt opgezocht terwijl je hem typt of
plakt, en verschijnt onder het vak zodra hij gevonden is: de spelers, en
wat de site zegt over waar en wanneer hij gespeeld is (bij cross-tables
het toernooi, de ronde en de datum; bij Woogles de ratings
van de spelers, het toernooi of de competitie en de ronde, en de dag
waarop hij gespeeld is), de woordenlijst en de score, met "tot nu toe"
voor een Woogles-partij die nog bezig is.
Dat is de partij die Laad opent: Enter, Laad of erop klikken (Ctrl+klik:
in een nieuw tabblad) opent hem zonder hem opnieuw te downloaden. Bestaat
zo'n partij niet, dan zegt het vak dat daar. Escape verbergt het tot je
de tekst verandert.

Plak de GCG-tekst van een partij, of meerdere CGP's, liever in het vak van
GCG openen….

**Uit de lijst van cross-tables.** Kies **Partij ▸
cross-tables-partij zoeken…** (Ctrl+U), of de link onder het vak van GCG
openen…, om de partijen te doorzoeken die op cross-tables zijn geannoteerd. De
laatst geüploade staan vooraan.

- **Speler** en **Tegenstander** nemen een deel van een naam, of een speler die
  je kiest uit de namen die tijdens het typen verschijnen. **Gelegd woord**
  vindt de partijen waarin een woord van drie of meer letters is gelegd, en
  **Woordenlijst** die met één bepaalde woordenlijst.
- Klik op een partij om die te openen (Ctrl+klik: in een nieuw tabblad).
- Selecteer er meerdere, of **Alles selecteren**, om ze elk in een eigen
  tabblad te openen, of om ze samen te analyseren zoals in [Veel partijen
  analyseren](#veel-partijen-analyseren-desktop). Ze blijven geselecteerd
  terwijl je naar andere zoekt.

**Tabbladen.** Elke partij heeft een eigen tabblad in de bovenste balk.
Ctrl+Tab en Ctrl+Shift+Tab gaan van het ene naar het andere, en Ctrl+W
sluit er een, na eerst te vragen als de partij niet-bewaarde wijzigingen
heeft. In een browser, die deze toetsen zelf gebruikt, zijn het Alt+K, Alt+J
en Alt+W. Je tabbladen komen terug als je de app opnieuw start.

### Een partij noteren

Noteren is de zetten van een partij invoeren, achteraf vanaf een
wedstrijdblad of terwijl de partij gespeeld wordt.

1. **Typ het plankje.** Klik op het potlood naast het plankje (Ctrl+R) en
   typ tot 7 letters; gebruik ? of . voor een blanco. Of druk op
   Ctrl+Shift+R (de gekruiste pijlen) om een willekeurig plankje uit de
   ongeziene letters te trekken.
   Het plankje is niet verplicht, maar zonder plankje worden alleen de
   gelegde letters als plankje vastgelegd, en kan Analyseer partij de zet
   niet eerlijk beoordelen.
2. **Leg de zet neer.** Klik op het beginvakje op het bord en typ de
   letters. Klik nog eens op het vakje om verticaal in plaats van
   horizontaal te gaan; Spatie zet de pijl een vakje verder en laat een
   vakje leeg; Backspace neemt de laatste letter terug. Shift met een
   letter legt de blanco als die letter. Voor letters waarvoor je
   toetsenbord geen toets heeft, zie **Letters uit andere talen typen**
   onder Functies. Je kunt ook op letters op het plankje klikken en dan op
   een vakje: klik er meerdere aan en ze worden genummerd, en elk vakje
   waarop je klikt krijgt de volgende.
3. **Of ruil.** Klik op de letters van het plankje die je terug wilt
   leggen, en dan op de knop ⇄ die de plaats van het potlood inneemt
   zolang er letters gepakt zijn (**Ctrl+X**). De ruil komt geselecteerd
   in de lijst Zetten; de tooltip van de knop zegt wat hij houdt. Met
   minder dan 7 letters in het zakje is de knop gedimd en zegt hij dat.
   Met het toetsenbord gaat Ctrl+X zonder gepakte letters naar het
   plankje; typ daar de letters die je terug wilt leggen (of Spatie op
   elke letter, Tab ertussen). Een letter pakt elke keer een blokje meer
   met die letter, en laat ze los zodra ze allemaal gepakt zijn, zodat je
   er steeds opnieuw op drukken doorheen loopt. Backspace laat de laatste
   los, Escape allemaal, en Enter of Ctrl+X ruilt ze. Typ `ex IUV` of
   `-IUV` in het zetvak om hetzelfde te doen.
4. **Zet hem in de lijst of leg hem.** Enter voegt de zet toe aan de lijst
   Zetten en selecteert hem. Staat het tabblad Sim open met een simulatie, dan
   selecteert Enter de zet in de lijst daarvan of, als hij er niet in staat,
   voegt hem toe en start de simulatie opnieuw. **Ctrl+Enter** legt hem in de partij. Enter
   op een zet in de lijst Zetten of Sim legt hem ook, en Ctrl+T legt de
   beste zet.
5. **Foutieve woorden.** Bij een zet die woorden vormt die niet in de
   woordenlijst staan, wordt gevraagd of hij is teruggenomen na aanvechten
   of is blijven liggen. Een zet die is blijven liggen, wordt gemarkeerd
   met `*`; een teruggenomen zet wordt vastgelegd als de zet en het
   terugnemen ervan.
6. **Aanvechten.** Klik met de rechtermuisknop op een zet in de
   Geschiedenis om hem een aanvechtbonus te geven, of, bij dubbel
   aanvechten, om de verloren beurt van de aanvechter vast te leggen.
   Ctrl+Y doet dat voor de geselecteerde zet of, als er geen is
   geselecteerd, voor de laatst gelegde zet. Bij een regel met bonus geeft
   de knop **+5** naast het plankje de geselecteerde zet de bonus.
7. **Notities.** Typ in het paneel Notities om een notitie te koppelen aan
   de zet die je gaat leggen of, als je terug bent bij een eerdere beurt,
   aan de zet die daar is gedaan. Typ `$3` en druk op Tab om de 3e zet van
   de lijst in te voegen (ook met de punten, als je Punten bij $3 in
   notities aanzet in Instellingen ▸ Uiterlijk). **Ctrl+;** gaat naar de
   notities, en Ctrl+Enter legt daar de zet. Notities worden in het GCG-bestand bewaard.
8. **Ongedaan maken en kopiëren.** **Ctrl+Z** maakt de laatste wijziging
   ongedaan: een letter op het bord, een zet, een aanvechtbonus, een
   notitie, een plankje of een partij die door een andere is vervangen.
   **Ctrl+C** kopieert de geselecteerde zet, als `13C HAT`.
9. **Tijdoverschrijding.** Als de partij voorbij is, trekt
   **Partij ▸ Straffen voor tijdoverschrijding…**, of een rechtsklik op een
   beurt in de Geschiedenis, punten af van een speler die over de tijd ging.

Ga vooruit en terug door de partij met de pijlen aan weerszijden van het
plankje, door op zetten in de Geschiedenis te klikken, of met Ctrl+B en
Ctrl+F (Ctrl+Home en Ctrl+End voor de eerste en laatste positie). Dubbelklik
op een zet in de Geschiedenis om die beurt in de Engine te zien.

### Een positie analyseren

1. Ga naar de beurt die je wilt bestuderen en zorg dat het plankje is
   ingevuld.
2. Open de tabbladen van het paneel Engine:
   - **Zetten** (Ctrl+1) rangschikt elke zet op statische waarde. Zie
     [Zetgeneratie](#zetgeneratie-zetten).
   - **Sim** (Ctrl+2, of Ctrl+M) simuleert de beste zetten. Zie
     [Simulatie](#simulatie-sim).
   - **Inschatting** (Ctrl+3, of Ctrl+L) schat in wat de tegenstander
     heeft gehouden. Zie [Inschatting](#inschatting).
   - **Dreigingen** (Ctrl+4) toont de mogelijke zetten van de tegenstander
     met de hoogste score. Zie [Dreigingen](#dreigingen).
   - **Voor-eindspel** (Ctrl+5, of Ctrl+E) lost het voor-eindspel op als
     er nog maar een paar letters in het zakje zitten. Zie
     [Voor-eindspel](#voor-eindspel).
   - **Eindspel** (Ctrl+5, of Ctrl+E) lost het eindspel op zodra het
     zakje leeg is, en neemt de plaats van het tabblad Sim in. Zie
     [Eindspel](#eindspel).
3. Een tabblad begint standaard vanzelf met zijn analyse als je het opent
   (dit kun je in de instellingen uitzetten), één keer per beurt.
   Begin opnieuw draait de analyse nog eens, en de balk onder de zetten
   heeft de knoppen Pauzeer en Stop.
   Ctrl+P pauzeert de lopende analyse of hervat hem.
4. **Verander hoe er geanalyseerd wordt.** Elk tabblad heeft eigen
   instellingen: de meest gebruikte voor die opdracht staan in de balk
   onder de zetten (bijvoorbeeld de beurten, zetten en tijdslimiet van een
   simulatie) en de rest staat in de bijbehorende sectie van Instellingen:
   Zetgeneratie, Simulatie, RLAMC, Inschatting, en Eindspel en
   voor-eindspel.
   Zet de instelling **Simuleer als het tabblad Sim opent**, **Schat in als
   het tabblad Inschatting opent**, **Los op als het tabblad
   Voor-eindspel opent** of **Los op als het tabblad Eindspel opent** uit
   om te voorkomen dat een tabblad vanzelf begint; het tabblad toont dan
   alleen de knop Simuleer, Schat in of Los op, zodat je zelf kiest
   wanneer het begint. Zetten en Dreigingen zijn
   direct klaar, en worden altijd meteen gevuld.
5. **Alleen enkele zetten analyseren.** Selecteer ze (klik, Ctrl+klik,
   Shift+klik of slepen) in Zetten of Sim, en gebruik dan de balk die
   verschijnt:
   - **Simuleer** start een nieuwe simulatie van alleen die zetten (in het
     tabblad Sim voegt **Simuleer tot** in plaats daarvan iteraties aan
     elk ervan toe).
   - **Voor-eindspel** lost het voor-eindspel op voor alleen die zetten,
     met 1 tot 4 letters in het zakje, of met 5 tot 7 als elk ervan 4 of
     minder letters in het zakje laat.
   - **Eindspel** lost het eindspel op voor alleen die zetten, met een
     leeg zakje.
6. **Scores met de hand aanpassen.** Klik op een score in het scorevak van
   de speler en typ een andere om te zien hoe een simulatie, eindspel of
   voor-eindspel verandert met andere scores. ↺ zet de echte score terug.
   Aangepaste scores veranderen de partij zelf nooit.

Zie [Functies](#functies) voor hoe je elk tabblad leest.

### Een partij analyseren

1. Open de partij of voer hem in. Een beurt wordt alleen geanalyseerd als
   de partij het plankje vastlegt waarmee de zet werd gelegd. MAGPIE
   analyseert het plankje zoals het is vastgelegd: als alleen de gelegde
   letters zijn vastgelegd (zoals sommige GCG-bestanden doen voor de
   plankjes van een tegenstander, en zoals MAGPIEdx doet als je een zet
   legt zonder het plankje te typen), vergelijkt het de zet alleen met de
   zetten die die letters vormen, zodat de beoordeling niets zegt. Typ het
   volledige plankje voor de beurten die je belangrijk vindt.
2. Kies **Analyseer ▸ Analyseer huidige partij** en dan beide spelers of
   één. Ctrl+Shift+A analyseert ze voor wie je het laatst koos.
3. MAGPIEdx analyseert elke beurt op volgorde: simulaties zolang er
   letters in het zakje zitten, voor-eindspeloplossingen tegen het einde,
   en eindspeloplossingen zodra het zakje leeg is. Je kunt intussen andere
   beurten bekijken.
4. **Verander hoe er geanalyseerd wordt.** Instellingen ▸ Analyse heeft de
   eigen instellingen van Analyseer partij: hoe lang het elke beurt simuleert,
   met welke methode, hoe lang het met RLAMC simuleert, tot hoeveel letters in
   het zakje het het voor-eindspel oplost, hoeveel tijd het aan een
   voor-eindspel en een eindspel besteedt, en hoe eindspelen worden
   beoordeeld. De simulaties halen hun andere instellingen (beurten, zetten,
   inschatting) uit Instellingen ▸ Simulatie. Zie
   [Partijanalyse](#partijanalyse).
5. Zodra een beurt klaar is, krijgt de zet een beoordeling in de
   Geschiedenis (✓, ?!, ?, ??, ! of !!). Wijs een beoordeling aan om de
   beste zet te zien.
6. Als het klaar is, toont de onderkant van de Geschiedenis de totalen van
   elke speler en een winkansgrafiek. **Open ›** op de rij Volledige
   analyse van een speler opent diens rapport in een tabblad Overzicht.

De analyse wordt als rapport bewaard, `game.analysis.json`, naast het
GCG-bestand, zodat de partij bij opnieuw openen de beoordelingen toont
zonder dat er iets opnieuw hoeft te draaien.
Zie [Partijanalyse](#partijanalyse) voor hoe beoordelingen tot stand komen.

### Veel partijen analyseren (desktop)

1. Kies **Analyseer ▸ Analyseer partij(en)…**. Kies voor de partijen die je
   al open hebt **Analyseer ▸ Analyseer alle partijen in alle tabbladen…** en ga
   verder met stap 3.
2. Sleep GCG-bestanden of een map naar het sleepvak, kies een map of typ
   een pad.
3. Kies **Beide spelers van elke partij**, of vink de namen van een of
   meer spelers aan om alleen hun zetten te analyseren.
4. De partijen openen onder het label van een reeks in de tabbladbalk, met
   een tabblad **Σ Overzicht** dat zich vult naarmate elke partij is
   geanalyseerd.

Het Overzicht is het rapport van een speler over alle partijen heen: de
totalen, een rij per partij, elke beurt, de grootste fouten, de gemiste
scrabbles (bingo's) en de briljante zetten. Een partij waarvan het rapport
al met dezelfde instellingen is gemaakt, wordt niet opnieuw geanalyseerd.
De partijen worden geanalyseerd met dezelfde instellingen als Analyseer
partij (Instellingen ▸ Analyse). Zie
[Rapporten en overzichten](#rapporten-en-overzichten).

### Spelen tegen MAGPIE

1. Kies **Nieuwe partij…** en zet **Tegenstander** op **MAGPIE**.
2. Kies wie begint, en onder **Klokken** of je **Met klok** speelt: de starttijd
   voor jullie allebei (of, door **MAGPIE begint met een andere tijd** aan te
   vinken, een andere voor MAGPIE, om een van beide een voordeel te geven), en
   eventueel toegevoegde tijd. Zie [Klokken](#klokken). **MAGPIE gebruikt** zegt
   hoelang het in een partij zonder klok naar zijn zetten zoekt: zo lang als je
   analyse-instellingen het hebben, of volgens eigen instellingen, die daar
   getoond worden.
3. MAGPIE deelt je plankje. Leg je zet op het bord en druk op Ctrl+Enter
   (of Enter, en dan nog eens Enter). Om te ruilen pak je de letters en
   druk je op de knop ⇄ (Ctrl+X), en dan leg je de ruil, zoals in
   [Een partij noteren](#een-partij-noteren).
4. De zoektocht van MAGPIE verschijnt in het tabblad MAGPIE van het paneel
   Engine, met de tijd. **Leg nu** laat MAGPIE de beste zet leggen die het
   tot dan toe heeft gevonden.
5. Klik op **Stop met spelen** onder aan de Geschiedenis om de partij
   vroeg te beëindigen. De partij wordt dan een gewone partij die je kunt
   analyseren of bewerken, met de plankjes van MAGPIE zichtbaar, maar je
   kunt niet verder spelen.

Tijdens de partij blijven de plankjes van MAGPIE verborgen, en verbergt het
tabblad Zetten de rang en waarde van de zetten. Met **Sta mijn foutieve
woorden toe** aan (de standaard) vertelt niets je dat een zet een foutief
woord is: MAGPIE beslist of het hem aanvecht. Het wachten kan het wel
verraden: een foutief woord beoordelen duurt tot 5 seconden, en een geldige zet
wordt meteen gelegd.

MAGPIE beslist zelf hoe het naar elke zet zoekt. Zonder klok doet het daar zo
lang over als Analyseer partij over een beurt. Om het eigen tijden te geven,
zet je **MAGPIE gebruikt** in Nieuwe partij op **Eigen instellingen** (in
Instellingen ▸ Analyse ▸ Spelen tegen MAGPIE heet het **MAGPIE zoekt zijn
zetten**). Zie
[Spelen tegen MAGPIE](#spelen-tegen-magpie-1) voor hoe MAGPIE zijn zetten
kiest.

### Een partij streamen (desktop)

De streammodus schrijft bestanden voor een stream-overlay terwijl je een
partij noteert en de zetten invoert terwijl ze gespeeld worden (zie
[Een partij noteren](#een-partij-noteren)).

1. Open **Instellingen ▸ Streamen**.
2. Kies een uitvoermap en zet dan de schakelaar aan. Er verschijnt een
   label **Streamen** links in de statusbalk.
3. Kies wanneer er gepubliceerd wordt: **Na elke keer bewaren** (de
   standaard), **Na elke gelegde zet**, en **Na het instellen van een
   plankje**.
4. Noteer de partij zoals gewoonlijk. Elke keer dat er gepubliceerd wordt,
   schrijft MAGPIEdx de scores, de ongeziene letters, de laatste zet met
   zijn betekenis, de blanco's, de statistieken van de spelers en een
   afbeelding van het bord. Om de paar seconden schrijft het ook waar de
   engine mee bezig is, als tekst en als resultaatafbeelding.

Instellingen ▸ Streamen bepaalt ook de naam en het formaat van elk
bestand, de kolommen van het analysebestand, en het uiterlijk en de
grootte van de twee afbeeldingen. Zie [Streammodus](#streammodus).

### Een partij volgen op Woogles (desktop)

1. Kies **Partij ▸ Woogles-partij volgen…**.
2. Plak de link of het id van een partij en klik op **Volg**, of kies er
   een uit **Nu bezig**, dat de sterkste partijen eerst toont.
3. Of klik op **Volg de toppartij** om de partij te volgen waarvan de
   ratings van de spelers samen het hoogst zijn. **Toppartij in** kan dat
   beperken tot één woordenlijst.
4. Vink **Blijf de toppartij volgen** aan om meteen door te gaan naar de
   volgende toppartij zodra de partij die je volgt afgelopen is.

De partij opent in een eigen tabblad en wordt bijgewerkt terwijl er
gelegd wordt. Een label **Live** links in de statusbalk toont dat je
volgt; ga je terug naar een eerdere beurt, dan biedt het de nieuwe beurten
aan, en × stopt het volgen. Je kunt een gevolgde partij analyseren terwijl
hij gespeeld wordt.

### Bijdragen aan birdtest (desktop)

[Birdtest](https://birdtest.org) probeert wijzigingen aan MAGPIE uit door veel
computers partijen te laten spelen en stellingen te laten analyseren. De jouwe
kan helpen:

1. Kies **Partij ▸ Bijdragen…**.
2. Plak je **API-sleutel**, als je een birdtest-account hebt en het werk op
   jouw naam wilt. Laat het vak leeg om anoniem bij te dragen.
3. Kies hoeveel **Threads** het krijgt. Als je niets kiest, worden ze op één
   na allemaal gebruikt, net als voor de analyse van MAGPIEdx. Geef het er
   minder om meer over te laten voor je eigen analyse en andere programma's.
4. Klik op **Begin met bijdragen**.

MAGPIE werkt de taken van birdtest af tot je het stopt of afsluit, en
downloadt wat een taak nodig heeft. Je kunt MAGPIEdx blijven gebruiken. Een
chip **Draagt bij** links in de statusbalk laat zien dat het aan staat; klik
erop om de taak te zien, te stoppen of mee te kijken. Bij het stoppen wordt de
onafgemaakte taak teruggegeven.

**Volg op het bord** toont het werk in een eigen tabblad:

- **Partijen** worden beurt voor beurt afgespeeld, niet sneller dan **Seconden
  per beurt bij het volgen**. Speelt MAGPIE lange partijen een voor een, dan
  begin je met de partij die bezig is: het bord haalt die in en toont daarna
  elke zet zodra die gespeeld wordt.
- **Partijparen** tonen de eerste partij en dan de tweede, die met dezelfde
  letters en omgewisselde plaatsen wordt gespeeld. **Andere partij**, in de
  statusbalk, wisselt ertussen.
- **Openingsplankjes** tonen het plankje, dan de beste zet van MAGPIE, met de
  vijf beste zetten in de Notities.

Als er een klaar is, neemt de volgende die begint de plaats in, dus je ziet een
deel van het werk en niet alles. Ga terug naar een eerdere beurt en het bord
blijft bij die partij tot je terugkeert naar de laatste beurt. × of het sluiten
van het tabblad stopt het volgen, en vraagt eerst of het bijdragen moet
doorgaan. Partijen in een woordenlijst die je niet hebt geïnstalleerd, kunnen
pas getoond worden als je die toevoegt in **Instellingen ▸ Woordenlijsten**.

Je sleutel wordt op deze computer bewaard in `contribute.txt`, in de eigen map
van de app, alleen door jou te lezen. Hij hoort niet bij de instellingen die
**Exporteer instellingen…** wegschrijft. Om hem te verwijderen maak je het vak leeg en
begin je opnieuw met bijdragen.

### Bewaren en delen

- **GCG opslaan** (Ctrl+S) bewaart de partij over het eigen bestand heen;
  **GCG opslaan als…** (Ctrl+Shift+S) vraagt om een nieuw bestand. De
  venstertitel toont \* zolang de partij niet-bewaarde wijzigingen heeft.
- **Partij ▸ Delen…** maakt een link naar de getoonde positie of naar de
  hele partij, kopieert de positie als CGP of de partij als GCG, of
  bewaart het GCG-bestand. **Open een link…** opent een link die iemand
  met je heeft gedeeld.

### MAGPIEdx naar je hand zetten

- **Instellingen** (Ctrl+,) bevat elke instelling, per sectie. Het zoekvak
  bovenin vindt elke instelling op naam of beschrijving. **Exporteer
  instellingen…** en **Importeer instellingen…** brengen je instellingen
  over naar een andere computer.
  De instellingen die de meeste mensen nooit hoeven te wijzigen, verschijnen
  als je onder de instellingen van een sectie op **Geavanceerd tonen** klikt; **Geavanceerde
  instellingen altijd tonen**, bovenaan, houdt ze zichtbaar. Het zoekvak vindt
  ze altijd.
- **Help ▸ Sneltoetsen** (Ctrl+/) toont elke sneltoets en laat je ze
  veranderen. Zie [Sneltoetsen](#sneltoetsen).
- **Instellingen ▸ Uiterlijk** bepaalt het thema, de blokjes, de kleuren,
  de premievakjes, de labels van het bord, de volgorde op het plankje en
  de lettertypen, en de **Coördinaten**: Standaard (8D horizontaal, D8
  verticaal: rijen genummerd, kolommen met letters) of Frans (H4
  horizontaal, 4H verticaal: rijen met letters, kolommen genummerd).
  Automatisch, de standaard, is Frans voor partijen in een Franse
  woordenlijst. Zetten worden getoond, en getypt in het zetvak en het
  filter, in de getoonde coördinaten; bewaarde partijen (GCG), posities
  (CGP) en deellinks gebruiken altijd standaardcoördinaten.
- **Instellingen ▸ Reset** zet terug wat je hiervan aanvinkt: de
  instellingen, de partijen en tabbladen, de bewaarde analyses, en (op de
  desktop) de gedownloade woordenlijsten.

### Up-to-date blijven (desktop)

MAGPIEdx zoekt bij het opstarten naar een nieuwe versie als Instellingen ▸
Sessie dat zegt, en **Partij ▸ Controleren op updates…** zoekt er
meteen naar. **Werk nu bij** in de banner downloadt het
installatieprogramma en opent het, en **Wat is er nieuw** toont de
releasenotes.

---

## Functies

### Zetgeneratie (Zetten)

Het tabblad **Zetten** toont de beste zetten voor het plankje, gerangschikt op
statische waarde: de score van de zet plus de waarde van de letters die hij
houdt (de rest), gecorrigeerd met de positiecorrectietabellen (PAT) van de
woordenlijst, die wegen wat de zet op het bord openlegt of blokkeert, en tegen
het einde van de partij met correcties voor het voor-eindspel. PAT staat
standaard aan voor de woordenlijsten die de tabellen hebben, op het
standaardbord. De kolommen zijn de rang (#), de zet, de score (Pt), de rest
(Rest), de restwaarde (RW, met eventuele poolcorrectie), de positiecorrectie
(Pos), de ruwe waarde (Ruw: de score en de eigen waarde van de rest, zonder
poolcorrectie of positiecorrectie) en de waarde (Wrd). De score, RW en Pos
tellen op tot Wrd, op een eventuele correctie voor de opening of het
voor-eindspel na. Ruw is verborgen tot je het aanvinkt in **Getoonde
kolommen** (Instellingen ▸ Zetgeneratie). Het tabblad Sim kan RW, Pos, Ruw en
Wrd ook tonen, maar verbergt ze in het begin; ze ontbreken in een partij tegen MAGPIE, die de waarden
verbergt, en in het eindspel, waar de
eindspelcorrectie hun plaats inneemt. Klik op een kolomkop om erop te
sorteren, van hoog naar laag; klik er nog eens op om de volgorde om te
draaien.

**De kolommen ordenen.** Sleep de kop van een kolom om de kolom te
verplaatsen: een lijn toont waar hij komt, en Escape zet hem terug. Rechtsklik
op een kop om de kolom naar links of rechts te verplaatsen of te verbergen.
Met de focus op een kop verplaatsen ← en → de kolom en verbergt Delete hem. De
lijsten Zetten en Sim delen één volgorde, maar elk toont zijn eigen kolommen.
De kolom van de zet kan verplaatst worden maar is altijd te zien, en de
beurtkolommen van een simulatie worden samen verplaatst en verborgen.
**Getoonde kolommen**, in **Instellingen ▸ Zetgeneratie** voor de lijst Zetten en
in **Instellingen ▸ Simulatie** voor de lijst Sim, heeft een vakje voor elke
kolom, dat een verborgen kolom weer toont waar hij stond, en kan de scores
(BnP) en scrabblekansen (BnS) per beurt apart verbergen. **Herstel kolommen**,
daar te zien zodra je iets verandert, zet de eerste volgorde en de kolommen
die de lijst eerst toonde terug.

- **Zetten** bepaalt hoeveel zetten er getoond worden. Instellingen ▸
  Zetgeneratie kan een ander aantal tonen afhankelijk van hoeveel letters
  er in het zakje zitten.
- **Voeg zet toe** (of Enter in het zetvak) voegt een zet toe die je
  typt, op zijn rang.
- **Wis lijst** maakt de lijst leeg tot **Genereer** (Ctrl+G).
- **Filter** (Ctrl+H) opent een vak boven de lijst dat alleen de zetten
  houdt die je noemt, zoals `shmoves` op de opdrachtregel: een vakje
  (`8D`, of `H4` in Franse coördinaten) voor de zetten die daar beginnen,
  de eerste letters van een woord (`ZO`, letters waar doorheen gelegd
  wordt inbegrepen), beide (`4K OY`), `-` voor ruilen en passen (`- OO`
  voor ruilen van letters die met OO beginnen), of een getal (`5`) voor de
  eerste zetten. Het werkt in Zetten, Sim, en de lijsten Voor-eindspel en
  Eindspel, en is verborgen tot je het opent. Een regel onder het vak zegt
  wat het houdt, en Escape of **Wis** maakt het leeg en verbergt het.
- Selecteer zetten en gebruik de balk die verschijnt: **Simuleer**
  simuleert alleen die zetten (of **Voor-eindspel** of **Eindspel** lost
  ze op, als het zakje dat toelaat), **Leg** legt er een, en
  **Verwijder** haalt ze weg.

Statische waarde is snel, maar kijkt niet vooruit. Gebruik een simulatie
om de beste zetten goed te vergelijken.

### Simulatie (Sim)

Een **simulatie** speelt elke kandidaat vele keren uit, een paar beurten
diep, en meet hoe elke kandidaat het doet. De plankjes van de
tegenstander worden getrokken uit wat de inschatting zegt dat hij heeft
gehouden (zie [Eerst inschatten](#simulatie-sim) hieronder), en lukraak
uit de ongeziene letters als er niets in te schatten valt of als de
inschatting uit staat.

De simulatie rangschikt zetten op **gecombineerde waarde**, een gewogen
mengsel van de winkans en het verwachte puntenverschil (standaard weegt
de winkans twee keer zo zwaar als het puntenverschil). Het puntenverschil
wordt zo geschaald dat elk extra punt minder telt naarmate het verschil
al groter is. De winkans beslist nog steeds de meeste keuzes, terwijl het
puntenverschil zetten scheidt die de winkans niet uit elkaar kan houden,
zoals in een partij die bijna gewonnen of verloren is. De tabel toont de
zetten standaard in die volgorde.

**De tabel lezen**

- **W%** en **SWrd** zijn de winkans en de gemiddelde waarde van de zet over
  zijn rollouts. **Show the ± margins** (Instellingen ▸ Simulatie,
  in het begin uit) zet naast elk de foutmarge, met het
  betrouwbaarheidsniveau dat daar is ingesteld.
- **GW**, getoond als het is aangevinkt in **Getoonde kolommen**
  (Instellingen ▸ Simulatie), is de gecombineerde waarde van de zet, als
  percentage.
- **Sorteer de zetten op** (Instellingen ▸ Simulatie) toont ze in plaats
  daarvan op winkans of simulatiewaarde. Klik op een kolomkop om op die kolom te
  sorteren.
- **Wrd** kan op dezelfde manier worden getoond. Dat is de waarde vóór de
  simulatie, zoals op het tabblad Zetten: wijs er een aan om te zien hoe die is
  opgebouwd.
- **Verwijder** (of Delete) haalt de geselecteerde zetten uit de lijst.
- **#** nummert de zetten in de getoonde volgorde.
- **Zelfde als 13C OoN, 1 punt minder** in plaats van de resultaten van een zet:
  die andere zet legt dezelfde letters op dezelfde vakjes en houdt dezelfde rest
  over, dus deze kan niet meer waard zijn. De simulatie laat hem na een paar
  iteraties afvallen, en hij blijft bij elke sortering achteraan. Klik op de
  opmerking om naar de andere zet te gaan.
- **Gecombineerde waarde: gewicht winkans, gewicht puntenverschil en
  schaal puntenverschil** (Instellingen ▸ Simulatie) bepalen het mengsel.
  Een gewicht puntenverschil van 0 rangschikt alleen op winkans; de schaal
  puntenverschil is het puntenverschil, in punten, waarbij het verschil
  voor ongeveer driekwart van zijn gewicht telt.
- **It** is het aantal iteraties dat de zet heeft gehad.
- **Beurten.** Elke beurt na de zet (B1 is het antwoord van de
  tegenstander, B2 je volgende zet, enzovoort) heeft de gemiddelde score
  en scrabblekans van wie dan aan de beurt is. De eerste twee
  hebben kolommen; Instellingen ▸ Simulatie bepaalt hoeveel, of toont in
  plaats daarvan elke beurt onder de zet waarop je klikt.
- Een kleine stip markeert de zet die werkelijk is gelegd.

**Instellingen onder de tabel**

- **Beurten:** hoeveel beurten elke rollout vooruitkijkt.
- **Zetten:** hoeveel van de beste zetten er gesimuleerd worden.
- **Tijdslimiet:** in seconden, of geen. Zonder limiet stopt de simulatie
  vanzelf zodra hij zeker weet welke zet de beste is, of als jij hem
  stopt.
- **min.:** het minste aantal iteraties dat een zet krijgt voordat de simulatie
  hem kan uitsluiten.
- **Methode:** hoe de simulatie werkt, MC, LAMC of RLAMC. De instellingen hebben
  de standaardmethode en de methode voor weinig letters in het zakje. Zie
  [Simulatiemethodes](#simulatiemethodes-mc-lamc-en-rlamc).

**Meer**

- **Eerst inschatten.** Standaard (**Schat eerst het plankje van de
  tegenstander in**, Instellingen ▸ Simulatie) schat een simulatie eerst
  het plankje van de tegenstander in op basis van diens laatste zet, en
  trekt de plankjes van de tegenstander uit die inschatting. Tot dan
  toont de lijst de zetten die gesimuleerd worden, op 0%. Het tabblad
  Inschatting toont dan dezelfde inschatting. Bij de eerste zet van de
  partij, of nadat de tegenstander al zijn letters heeft gelegd, valt er
  niets in te schatten, en dan zijn de plankjes lukraak.
- **Simuleer tot.** Selecteer zetten en klik op **Simuleer tot** om elk
  ervan te simuleren tot het aantal iteraties dat is ingesteld in
  Instellingen ▸ Simulatie ▸ Simuleer geselecteerde zetten tot.
- **Heatmap.** Met een zet geselecteerd toont het bord waar de rollouts ervan
  letters legden. **Beurt** kiest welke beurt na de zet, en **Alleen
  scrabbles** telt alleen scrabbles. **Percentages** schrijft op elk vakje zijn
  aandeel. De kleuren staan in Instellingen ▸
  Simulatie.
- **Openingsboek** (desktop). Voor de eerste zet van een partij toont een
  simulatie vooraf gesimuleerde resultaten als het openingsboek van de
  woordenlijst is gedownload (het label **Boek** in Woordenlijsten).
  **Simuleer toch** start in plaats daarvan een nieuwe simulatie.

### Simulatiemethodes: MC, LAMC en RLAMC

**Methode**, onder de tabel van het tabblad Sim, kiest hoe een simulatie werkt.
Je kunt die veranderen wanneer je wilt:

- **MC** (Monte Carlo) is de standaardsimulatie. Die simuleert de beste zetten
  op statische waarde, en in de rollouts legt elke speler gewoon de beste zet
  op statische waarde.
- **LAMC** (Locally Adaptive Monte Carlo) doorzoekt eerst alle zetten op wat
  het simuleren waard is, en kan zo een goede zet vinden die op statische
  waarde te laag staat om gesimuleerd te worden. De rollouts zijn die van MC.
- **RLAMC** (Recursive Locally Adaptive Monte Carlo) kiest de zetten om te
  simuleren zoals LAMC, en maakt ook van elke keuze van een speler binnen een
  rollout een eigen kleine zoektocht, gedaan vanuit het gezichtspunt van die
  speler, met alleen de letters die hij kan kennen. Laat in de partij is de
  beste statische zet vaak niet de juiste, zodat de rollouts van MC een
  kandidaat verkeerd kunnen beoordelen; RLAMC is trager, maar de resultaten
  zijn tegen het einde van de partij gemiddeld betrouwbaarder.

RLAMC is een nieuwe, experimentele functie met veel invoerwaarden, waarvan de
standaardwaarden zo zijn afgesteld dat ze over allerlei posities de beste
prestaties proberen te geven.

- **Instellingen ▸ Simulatie ▸ Simulatiemethode** stelt de methode voor je in:
  een **Standaard**, en de methode om op over te gaan zodra het zakje een bepaald
  aantal letters of minder bevat (eerst allebei MC, en 11 letters). Met weinig
  letters in het zakje helpt RLAMC het meest. Een methode die je onder de tabel
  kiest, blijft tot de instellingen om een andere vragen, zoals wanneer het zakje
  dat aantal bereikt, of tot je MAGPIEdx sluit.
- **Tijd:** RLAMC heeft meer tijd nodig dan de andere om tot een stabiel
  resultaat te komen: geef het in het tabblad Sim een limiet van een paar
  minuten, of geen. Analyseer partij heeft er een eigen, langere tijdslimiet
  voor.
- **Analyseer partij** heeft een eigen methode (Instellingen ▸ Analyse): eerst
  MC, en laat in de partij RLAMC. Als je tegen **MAGPIE** speelt, kiest het zelf
  tussen MC en LAMC. Zie [Spelen tegen MAGPIE](#spelen-tegen-magpie-1).
- **Instellingen ▸ RLAMC** heeft de gedetailleerde instellingen, een kolom
  per zoekniveau. De meeste mensen hoeven ze nooit te veranderen.

### Inschatting

**Inschatting** bepaalt wat de tegenstander waarschijnlijk heeft gehouden,
op basis van de zet die hij net heeft gelegd. Het zoekt elk plankje dat
hij kan hebben gehad waarvoor zijn zet een redelijke keuze was.

- De kop geeft de ingeschatte zet en hoeveel plankjes hem konden opleveren.
- **Gehouden letters** geeft voor elke letter de kans dat die op zijn
  plankje zit, de kans bij een lukrake trekking, en het verschil (Diff).
  Klik op een kolomkop om te sorteren.
- Inschatting heeft een zet vóór de beurt nodig om iets in te schatten.
- **Schat in als het tabblad Inschatting opent** (Instellingen ▸
  Inschatting, standaard aan) kan uitgezet worden, en het tabblad toont
  dan alleen de knop Schat in.
- Simulaties gebruiken de inschatting om de plankjes van de tegenstander
  te trekken, dus een goede inschatting maakt simulaties nauwkeuriger.
- **Schat in met het belief-netwerk** (Instellingen ▸ Inschatting, of de
  schakelaar **Belief-netwerk** van het tabblad; eerst aan) schat met
  Zeroberry's belief-netwerk, een C-port van het netwerk van int3/zeroberry door
  Jez Ng (gewichten MIT), in plaats van met MAGPIE's eigen inschatting. De
  gewichten, van NWL23, komen mee met de gegevens van een Engelse woordenlijst;
  in een partij zonder die gewichten is het vakje grijs en staat erbij waarom.
  Een label naast de zet zegt waar de schatting vandaan komt, en waarom het
  netwerk niet is gebruikt terwijl het aan stond.
- Na een teruggenomen foutief woord noemt het tabblad het woord en de getoonde
  letters die de tegenstander nog heeft, getekend als stenen; de plankjes
  tonen die letters als volle stenen en de geschatte als gewone letters.
  Direct na het foutieve woord wordt niets geschat over de rest van het
  plankje: dat is een lukrake trekking (MAGPIE's eigen inschatting, met het
  belief-netwerk uit, schat in op basis van het foutieve woord alsof het was
  blijven staan, en zegt dat ook). Een foutief woord dat op het bord bleef,
  wordt genoemd, omdat MAGPIE's eigen inschatting het als een geldige zet
  behandelt.

### Dreigingen

**Dreigingen** toont de zetten met de hoogste score die de tegenstander
kan leggen met de letters die jij niet kunt zien. Elke dreiging verschijnt
op het bord in de kleur van de tegenstander. **Getoonde dreigingen**
bepaalt hoeveel er getoond worden.

Ligt er een zet van jou op het bord, gelegd of geselecteerd in een ander
tabblad, dan zijn het de dreigingen na die zet, en het bord blijft hem tonen.

### Voor-eindspel

Het **voor-eindspel** zijn de laatste paar beurten voordat het zakje leeg
raakt. Als er nog maar een paar letters in het zakje zitten, verschijnt
het tabblad **Voor-eindspel** naast Sim en lost het op: voor elke
kandidaat probeert het elke mogelijke trekking en lost het elk eindspel op
dat daaruit volgt. Met wat meer letters in het zakje lost het alleen de
zetten op die er weinig genoeg overlaten.

Een oplossing is niet altijd exact. Hoe ver ze gaat, hangt af van hoeveel
letters er over zijn en van de instellingen (Instellingen ▸ Eindspel en
voor-eindspel), en waar het volledig berekenen van het antwoord te lang
zou duren, maakt ze redelijke benaderingen:

- **Eindspeldiepte** (standaard 3 beurten): elk eindspel nadat het zakje
  leeg is, wordt zoveel zetten diep doorzocht, en een variant die daar
  nog doorloopt, wordt tot het einde uitgespeeld met de zetten met de
  hoogste score, zodat het resultaat een schatting is. 0 doorzoekt elke
  variant tot het einde van de partij, wat exact maar veel trager is.
- **Tijdslimiet** (standaard geen): zonder limiet wordt elke kandidaat
  volledig opgelost. Met een limiet werkt de oplossing in fasen: eerst
  wordt elke zet snel beoordeeld, daarna worden de beste steeds dieper
  opgelost, en er is altijd een antwoord uit de laatste voltooide fase.
- **Pessimistische tegenstander** en **Geneste vooruitblik** (allebei
  standaard aan) bepalen hoe de tegenstander wordt gemodelleerd: alsof hij
  jouw plankje en de volgorde in het zakje kan zien, zodat een winkans een
  gegarandeerde ondergrens is; en door ook de eigen voor-eindspelen van de
  tegenstander op te lossen, voor betere beslissingen en tragere
  oplossingen.

Voor de meeste voor-eindspelen met 1 of 2 letters in het zakje, en in
sommige situaties, is een volledige oplossing met eindspelen van 3 beurten
haalbaar.

**De resultaten lezen**

- Zetten worden gegroepeerd op hoe diep ze zijn opgelost en gerangschikt op
  winkans. Elke zet toont zijn overwinningen, gelijke spelen en
  nederlagen over de trekkingen.
- Klik op een zet om de trekkingen te zien, in de kolommen van het
  tabblad Eindspel: een ingevulde W, G of V (winst, gelijkspel of
  verlies) als het puntenverschil van de trekking exact is of
  ≈ als het een schatting is, de getrokken letters, hoeveel van de
  mogelijke trekkingen zo uitvallen (G), het antwoord van de tegenstander
  en de score ervan als de oplossing de beste variant heeft gevonden, het
  eindverschil (of de uitslag), de waarde (hoeveel puntenverschil het
  eindspel van de trekking wint of verliest) en de diepte waartoe het is
  doorzocht.
- Klik op een trekking om de rest van de variant te openen, een zet per
  rij met het puntenverschil en de waarde na elke zet, zoals in het
  tabblad Eindspel, en kies een zet om het bord daarna te zien. Een
  trekking waarvan de oplossing de beste variant niet heeft gevonden,
  wordt exact opgelost als je hem opent, wat even duurt: de rij toont dan
  het exacte puntenverschil, het antwoord en een ingevulde W, G of V.
- Zolang het draait, toont de tabel **In uitvoering** waar de oplossing
  mee bezig is.

**Negeer puntenverschil** (eerst aan) laat de oplossing alleen naar
winst zoeken, wat veel sneller is. Het bewijst dan alleen of elke trekking
wint, gelijkspeelt of verliest, dus meer toont een trekking niet tot je
hem opent. Zet het uit om elke trekking op puntenverschil op te lossen,
wat helpt in partijen die niet spannend zijn, waarin elke zet wint of
elke zet verliest. Met eindspelen van maar een paar zetten diep (het label
**Eindspelen van n zet**) kunnen die verschillen afwijken van de exacte,
die het openen van een trekking vindt.

### Eindspel

Met een leeg zakje neemt het tabblad **Eindspel** de plaats van Sim in en
lost het het eindspel op: de beste reeks zetten voor beide spelers tot
het einde van de partij.

- Elke variant geeft de score van de eerste zet, het **puntenverschil**
  aan het einde van de variant en de **waarde** (het puntenverschil dat de
  speler aan de beurt wint).
- De letter voor een zet is de uitslag voor de speler aan de beurt: W voor
  winst, G voor gelijkspel, V voor verlies. Ingevuld is de variant voor die
  diepte volledig opgelost. In een ring kan de zoektocht hem nog
  veranderen. Een gestippelde ring betekent dat de oplossing is gepauzeerd,
  en een gestippeld vierkant dat ze stopte voordat de variant was opgelost.
- **Diepte** toont hoeveel zetten diep de zoektocht is gegaan; die groeit
  naarmate de oplossing doorgaat.
- Klik op een zet om de variant te openen, een rij per zet, met de letters
  die over zijn op het plankje van wie niet uitging. Klik op een zet om
  hem op het bord te zien.
- **Getoonde varianten** bepaalt hoeveel varianten er getoond worden.
  Zodra de beste variant is gevonden, werkt de oplosser de andere een
  voor een af.

### Partijanalyse

**Analyseer partij** analyseert elke beurt van een partij en beoordeelt
elke zet.

**Hoe beurten worden geanalyseerd** (Instellingen ▸ Analyse)

- Met letters in het zakje wordt een beurt gesimuleerd gedurende de tijd
  die je instelt, standaard met RLAMC laat in de partij.
- Een voor-eindspel wordt exact opgelost als het zakje zo weinig letters
  heeft als je instelt, en met meer letters gesimuleerd.
- Met een leeg zakje wordt het eindspel opgelost.
- Een foutief woord wordt geanalyseerd alsof het na aanvechten is
  teruggenomen.
- **Je eigen analyses tellen mee.** Een beurt die je al hebt gesimuleerd, of
  waarvan je het voor-eindspel of eindspel al hebt opgelost terwijl je door de
  partij ging, wordt beoordeeld met jouw analyse in plaats van opnieuw te
  worden geanalyseerd, zolang die de gelegde zet bevat (met of zonder
  verborgen spoilers). Je simulatie moet het aantal beurten hebben dat
  Instellingen ▸ Simulatie instelt, en je voor-eindspeloplossing moet, met
  Negeer puntenverschil uit, tot het einde gelopen hebben. **Hergebruik mijn
  simulaties**, **Hergebruik mijn voor-eindspeloplossingen** en **Hergebruik
  mijn eindspeloplossingen** zetten dit per soort uit: Analyseer partij
  analyseert die beurten dan zelf, en zijn analyse vervangt de jouwe.

**Beoordelingen** gebruiken de schaal van Macondo, naar hoeveel winkans
een zet verloor ten opzichte van de beste gevonden zet, van minst tot
meest:

| Beoordeling | Betekenis          |
| ----------- | ------------------ |
| ✓           | optimaal           |
| ?!          | onnauwkeurigheid   |
| ?           | fout               |
| ??          | blunder            |

- **Een partij die al beslist is.** Als het zakje nog meer dan een plankje
  letters bevat en de winkans van de beste zet zo goed als 0% of 100% is,
  heeft elke zet bijna dezelfde winkans, zodat verloren winkans een goede
  zet niet van een slechte kan onderscheiden. Daar beslist **verloren
  waarde** in plaats daarvan de beoordeling: een zet die de waarde van de
  beste zet op een fractie van een punt na behoudt, is optimaal, en hoe
  meer waarde hij opgeeft, hoe slechter de beoordeling. Met een plankje of
  minder in het zakje beslist de winkans (en in het eindspel het
  puntenverschil) zoals gewoonlijk.
- In een eindspel is een zet die de uitslag verandert een blunder: hij
  verliest 100% winkans als een winst een verlies wordt, 50% als een winst
  een gelijkspel wordt of een gelijkspel een verlies. Een zet die de
  uitslag behoudt, wordt beoordeeld op de punten die hij kost: de
  winkansschaal tegen 2,26 punten per procent (onder 1 optimaal, tot 7 een
  onnauwkeurigheid, tot 16 een fout, meer een blunder), of altijd
  optimaal met **Beoordeel eindspelen op** ingesteld op Winst of verlies.
  Het rapport toont beide: de verloren winkans en de verloren punten als
  verloren waarde.
- Een optimale zet die op gewone statische waarde 10 punten achter de
  beste lag, is **! sterk**, en een die 20 punten achter lag
  **!! briljant**.
- Een **gemiste scrabble** is een beurt waarin de beste zet een scrabble
  was en er geen scrabble werd gelegd.

**Totalen.** De onderkant van de Geschiedenis toont van elke speler de
**foutenindex** (de onnauwkeurigheden, fouten en blunders samen geteld,
waarbij een blunder het zwaarst telt), de verloren winkans en waarde in
totaal en per beurt, en de gemiste scrabbles. **Verberg** haalt ze weg.

**Winkansgrafiek.** Onder de totalen volgt de grafiek de winkans van de
beginnende speler na elke beurt, gekleurd in de kleur van wie voorstaat,
met een stip voor elke fout. Klik op een beurt om ernaartoe te gaan.

**Instellingen ▸ Geschiedenis ▸ Beoordelingstekens** toont de
beoordelingen voor de geanalyseerde spelers (de standaard), voor beide
spelers, of voor geen van beide.

### Rapporten en overzichten

Elke analyse wordt als rapport bewaard, `game.analysis.json`, naast het
GCG-bestand van de partij (een partij die nooit is bewaard, houdt haar
rapport in de gegevensmap van de app). Een GCG-bestand openen dat een
rapport heeft, toont de beoordelingen zonder dat er iets opnieuw draait.

Een **tabblad Overzicht** toont het rapport van één speler, voor één
partij of een hele reeks:

- **Totalen**: foutenindex, verloren winkans en waarde, en gemiste
  scrabbles, per partij en per beurt.
- **Partijen**: een rij per partij. Klik op een partij om de beurten en de
  winkansgrafiek te zien; klik op een beurt om het bord, de ongeziene
  letters en de beste zetten te zien, en op **Open bij deze beurt ›** om
  de partij daar te openen.
- **Grootste fouten**, **gemiste scrabbles** en **briljante zetten**, elk
  met een link naar de beurt.
- **Kopieer als tekst** en **Kopieer als CSV** kopiëren het overzicht.
- **Analyseer ▸ Heropen overzicht** (Ctrl+Shift+T) haalt een overzicht
  terug dat je hebt gesloten.

### Spelen tegen MAGPIE

MAGPIE opent uit het openingsboek van de woordenlijst, als dat gedownload is.
Daarna simuleert het zolang er meer dan 4 letters in het zakje zitten (vaak
schat het eerst je plankje in op basis van je laatste zet), lost het bij 1 tot
4 letters het voor-eindspel op, en lost het het eindspel op zodra het zakje
leeg is.

- **Het beslist zelf hoe het zoekt,** op basis van het zakje, de stand en de
  tijd die het heeft: hoeveel zetten het simuleert en hoe diep, of het je
  plankje inschat, enzovoort. Instellingen ▸ Simulatie verandert niet hoe het
  speelt, behalve de gewichten en de schaal van het puntenverschil van de
  gecombineerde waarde, en Instellingen ▸ Inschatting ook niet, behalve de
  marge.
- **Wat je kunt kiezen** (Instellingen ▸ Analyse ▸ Spelen tegen MAGPIE) is of
  het je plankje inschat, daarvoor het belief-netwerk gebruikt, uit het
  openingsboek speelt en RLAMC in zijn simulaties gebruikt. Elk staat op
  **Automatisch**, **Aan** of **Uit**. Het belief-netwerk raadt je plankje ook
  in het voor-eindspel.
- **Zonder klok** duurt elke zoektocht zo lang als die van Analyseer partij
  (Instellingen ▸ Analyse). **MAGPIE zoekt zijn zetten ▸ Eigen instellingen**
  geeft het eigen tijden. Laat in de partij duren de simulaties van MAGPIE
  langer: waar de methode van Analyseer partij overgaat op RLAMC, of zoals de
  eigen instellingen zeggen. Ze gebruiken dan RLAMC als dat op Automatisch
  staat. Staat het op Aan, dan gebruiken alle simulaties het en duren ze zo
  lang.
- **Met klok** verdeelt MAGPIE de tijd voor elke zet over zijn eigen klok, met
  de toegevoegde tijd meegerekend. Het stopt eerder als geen andere zet nog
  zoveel beter kan zijn dat het ertoe doet. Het gebruikt RLAMC alleen als dat op
  Aan staat.
- **Terwijl het zoekt,** zegt het tabblad MAGPIE van het paneel Engine ook hoe
  het zijn laatste zet heeft gekozen.
- **Foutieve woorden.** Met **Sta mijn foutieve woorden toe** aan beslist
  MAGPIE of het je foutieve woorden aanvecht, op basis van de letters die je
  hebt gelegd; het laat een foutief woord liggen als dat meer voor het waard
  is. Zet de instelling uit en het vecht elk foutief woord aan.
- Het paneel Notities is voor je eigen notities over de partij; die
  worden niet in het GCG-bestand bewaard.

### Bordindelingen

**Instellingen ▸ Bordindelingen** maakt en wijzigt de borden waarop een partij
gespeeld kan worden. Je bordindelingen staan links in een lijst, na de
standaardindeling.

- **Begin er een:** kies het standaardbord of een van de jouwe om te wijzigen,
  of **+ Nieuw leeg bord** voor een bord van gewone vakjes.
- **Kleur het:** kies een vakje (gewoon, dubbele, driedubbele of vierdubbele
  letterwaarde, dubbele, driedubbele of vierdubbele woordwaarde, of
  geblokkeerd) en klik of sleep op het bord. **Elke klik kleurt** kleurt ook
  de spiegelbeelden van een vakje. **Startvakje** verplaatst de ★, die de
  eerste zet moet bedekken. Herstel (Ctrl+Z) neemt een streek terug, en Wis
  maakt elk vakje gewoon.
- **Met het toetsenbord:** op het bord verplaatsen de pijltoetsen, kleurt
  spatie, en kiezen 0 tot 8 waarmee je kleurt.
- **Bewaar het:** typ een naam (letters, cijfers, - en \_) en klik op
  **Bewaar**. Onder een andere naam houdt **Bewaar als nieuw** ook de oude.
  Het standaardbord kan niet vervangen worden: bewaar je wijzigingen eraan
  onder een eigen naam.
- **Speel erop:** **Nieuwe partij erop…**, of kies het als Bord in Nieuwe
  partij…. Nieuwe partijen blijven op het laatst gekozen bord.

Op een geblokkeerd vakje komt geen letter, en een woord eindigt er zoals aan
de rand van het bord.

MAGPIE kan niet spelen op een bord waarop één zet een letter met meer dan 255
kan vermenigvuldigen, zoals met zes driedubbele woordwaarden in één rij.
Terwijl je kleurt, meldt de editor welke rijen en kolommen erboven zitten, en
hij bewaart de bordindeling pas als er geen meer zijn. Een bordindeling
die met een eerdere versie is bewaard, staat met ⚠ in de lijst: haal er
premievakjes uit en bewaar haar, of verwijder haar.

De GCG van een partij noemt de bordindeling maar bevat de vakjes niet. Als je
een bordindeling wijzigt, gaan de bewaarde partijen open op het bord zoals het
nu is, met de zetten daarop geteld; als je haar verwijdert, gaan ze niet open
tot een bordindeling weer die naam heeft. Om zo'n partij op een andere
computer te openen maak je daar dezelfde bordindeling. Deellinks zijn er
alleen voor het standaardbord.

Op de desktop zijn bordindelingen tekstbestanden in de map `layouts` van de
gegevens van de app, en ze blijven bewaard als je de gedownloade
woordenlijsten verwijdert. In een browser worden ze bij je instellingen
bewaard.

### Klokken

Partijen tegen MAGPIE kunnen met klok gespeeld worden (**Klokken** in
Nieuwe partij, of Instellingen ▸ Analyse ▸ Spelen tegen MAGPIE ▸ Speel met
klok).

- **Starttijd**: hoeveel tijd elke speler heeft, in minuten.
- **MAGPIE begint met een andere tijd** (standaard uit): vink het aan en
  **Starttijd van MAGPIE** verschijnt, om MAGPIE een eigen tijd te geven.
  Een van de twee tijden veranderen, verandert de andere nooit.
- **Increment**: seconden die na elke zet worden toegevoegd.
- **Tijdoverschrijding**: een speler die over zijn tijd gaat, verliest
  punten voor elke minuut (of deel ervan) te veel, afgetrokken aan het
  einde van de partij, en wie ver genoeg over de tijd gaat, verliest de
  partij. De straf, en hoe ver over de tijd je verliest, zijn aparte
  instellingen; zet de laatste op geen om te verliezen zodra de klok
  afloopt.

De klokken staan onder de scores en lopen tijdens de beurt van elke
speler.

### Aanvechtregels

Elke woordenlijst heeft een standaardregel: **dubbel aanvechten** voor NWL
en TWL, de **aanvechtbonus** voor de rest. **Alleen geldige woorden**
(foutieve woorden worden geweigerd) is de andere keuze. Stel de regel in
bij Nieuwe partij of in Instellingen ▸ Geschiedenis.

- Bij een regel met **bonus** klik je met de rechtermuisknop op een zet
  (of druk je op Ctrl+Y) om iets aan zijn aanvechtbonus toe te voegen.
  Klik op de bonus van de geselecteerde zet om hem weg te halen. De
  grootte van de bonus is een instelling.
- Bij **dubbel aanvechten** klik je met de rechtermuisknop op een zet om
  vast te leggen dat de aanvechter zijn beurt verloor. Typ eerst het
  plankje van de aanvechter, want de verloren beurt neemt dat over.

### Opzoektabellen

Deze bestanden maken MAGPIE sneller ten koste van meer opslagruimte
(behalve de betekenisbestanden, die alleen betekenissen leveren). Hun
labels in **Woordenlijsten** zijn groen als ze aanwezig zijn, en klikken
op een ontbrekend label bouwt of downloadt het bestand.

- **Woordindex**: maakt zetgeneratie en simulaties veel sneller, voor wat
  schijfruimte. Wordt standaard automatisch gebouwd.
- **Openingsboek**: vooraf berekende simulaties van eerste zetten.
- **Betekenissen** (Bet): betekenissen van woorden, gebruikt door
  Anagrammen zoeken, de streammodus en het bord (klik op een gelegde
  letter om de woorden erdoorheen te zien). CSW24, NWL23 en WOW24
  downloaden de hunne op de desktop automatisch.

De ⋯ aan het einde van de rij van een woordenlijst toont de bestanden en
hun grootte, elk met **Verwijder**. **Importeer een woordenbestand…**
bouwt een woordenlijst uit een tekstbestand met woorden.

### Anagrammen zoeken

**Partij ▸ Anagrammen zoeken…** (Ctrl+D) toont de anagrammen van de
letters die je typt, in de woordenlijst van de partij of een andere die je
kiest. Gebruik ? of . voor een blanco.

- **Anagrammen** gebruiken elke letter; **Subanagrammen** gebruiken er
  twee of meer, gegroepeerd op lengte.
- Elk woord toont links de letters waarmee het vooraan verlengd kan worden,
  en rechts de letters waarmee het achteraan verlengd kan worden en de
  betekenis. Puntjes om een woord geven aan dat het ook zonder zijn eerste
  of laatste letter een woord is.
- Klik op een woord om het op te zoeken.

### Letters uit andere talen typen

De Ä, Ö en Ü van het Duits, de Ą, Ć, Ę, Ł, Ń, Ó, Ś, Ź en Ż van het Pools,
en de Ç van het Catalaans typ je gewoon met de eigen toets op een
toetsenbord dat ze heeft, op het bord, op het plankje en in het zetvak.

- **De Catalaanse blokjes met meerdere letters** hebben eigen toetsen,
  dezelfde als op Woogles: **Q** typt QU, **W** typt L·L, **Y** typt NY en
  **K** typt Ç. Het Catalaans heeft geen blokje Q, W, Y of K, dus er gaat
  niets verloren, en Shift met een ervan legt de blanco als dat blokje.
  Op het plankje en in het zetvak kun je het blokje ook uitschrijven (QU,
  NY, L·L) of tussen haken zetten ([NY]).
- **Een letter waarvoor je toetsenbord geen toets heeft:** met de pijl
  van het bord op een vakje klik je op **Kies een letter…** onder het
  zetvak (of onder het plankje, in de zenmodus) en kies je de letter. Die
  wordt gelegd zoals een getypte letter: het blokje van het plankje, of de
  blanco als het plankje dat blokje niet heeft. De eigen manieren van je
  systeem om accenten te typen werken ook<!--not-mac-->, zoals de dode
  toetsen van het toetsenbord VS-internationaal (" en dan U voor
  Ü)<!--/not-mac--><!--mac-->, zoals ⌥U en dan U voor Ü, maar niet het
  accentmenu dat verschijnt als je een toets ingedrukt houdt op het
  bord<!--/mac-->.

De regel onder het zetvak toont de toetsen voor de woordenlijst van de
partij.

### Zenmodus

**Zenmodus** (Instellingen ▸ Zenmodus, of Ctrl+Shift+Z) toont alleen het bord,
het plankje en de scores, om een partij te spelen of na te spelen zonder
iets anders in beeld. **Verlaat zen** in de hoek, of nog eens
Ctrl+Shift+Z, haalt alles terug zoals het was.

- In zen legt **Enter** de zet die je hebt neergelegd meteen.
- **Instellingen ▸ Zenmodus** kiest wat zen toont: de scores,
  de klokken, de letters in het zakje en de laatste zet (eerst aan), en de
  labels van het bord en de ongeziene letters (uit).
- **Zen in partijen tegen MAGPIE** begint elke partij tegen MAGPIE in zen.

### Streammodus

De streammodus (desktop) schrijft bestanden naar een map voor
stream-overlays, terwijl je een partij noteert terwijl die gespeeld wordt.
Open **Instellingen ▸ Streamen**, kies een uitvoermap en zet de schakelaar aan. Een label **Streamen**
links in de statusbalk toont dat hij aan staat; klik erop om deze
instellingen te openen. De map leegmaken zet hem uit.

**Wanneer er gepubliceerd wordt.** **Na elke keer bewaren** (standaard
aan), **Na elke gelegde zet**, en **Na het instellen van een plankje**,
dat publiceert zodra je het plankjesvak verlaat nadat je het plankje hebt
getypt van de beurt die gespeeld moet worden. Ze kunnen allemaal tegelijk
aan staan. Alleen de bestanden hieronder worden geschreven; de partij zelf
wordt alleen bewaard waar jij hem bewaart.

**Gepubliceerd:**

- de scores, de ongeziene letters en hun aantal
- de laatste zet, met zijn betekenis (de coördinaat zoals WatchGCG die
  schrijft, of Frans met Franse coördinaten aan)
- de blanco's op het bord
- de statistieken van elke speler
- een afbeelding van het bord (`board.png`, of `.jpg`), zoals het er in de
  app uitziet of met een eigen uiterlijk (instellingen voor de
  bordafbeelding)

**Om de paar seconden** (hoe vaak is een instelling):

- het **analysebestand**: de beste zetten van de lopende simulatie,
  voor-eindspel of eindspel (anders van het getoonde), met een kop en
  kolommen waarvan je het formaat voor elk van de drie instelt
- de **resultaatafbeelding** (`results.png`): het getoonde tabblad van de
  Engine, als tabel van de beste zetten, in het uiterlijk van de
  bordafbeelding; hoeveel zetten ze toont, en of ze de beurten en de
  eindspelvarianten toont, zijn instellingen

**Instellingen ▸ Streamen** bepaalt ook de naam van elk bestand en het
formaat waarin het wordt geschreven, uit velden tussen accolades; een
bestand met een lege naam wordt niet geschreven. De betekenis van de
laatste zet komt uit de betekenissen van de woordenlijst (het label
**Bet** in Woordenlijsten).

### Sneltoetsen

**Help ▸ Sneltoetsen** (Ctrl+/) toont elke sneltoets, en daar verander je
ze.

- Klik op de toets van een sneltoets en druk dan op de toets die je
  wilt<!--not-mac-->, met Ctrl of Alt (of alleen een functietoets).
  Backspace laat de sneltoets zonder toets<!--/not-mac--><!--mac-->, met
  ⌘, ⌃ of ⌥ (of alleen een functietoets). Delete laat de sneltoets zonder
  toets<!--/mac-->, en Escape houdt de toets die hij had.
- **Standaard** naast een sneltoets zet de eerste toets ervan terug, en
  **Standaardtoetsen** zet die van elke sneltoets terug.
- De menu's tonen bij elk onderdeel de sneltoets ernaast.
