# MAGPIEdx verwenden

MAGPIEdx ist eine App zur Analyse von Kreuzwortspielen, aufgebaut auf der
Engine MAGPIE. Dieses Handbuch hat zwei Teile:

- **Anleitungen** führen Schritt für Schritt durch das, was man am
  häufigsten tut.
- **Funktionen** erklären jedes Werkzeug im Detail: was es tut, wie du
  seine Ergebnisse liest und welche Einstellungen wichtig sind.

In der App zeigt **Hilfe ▸ MAGPIEdx verwenden** dieses Handbuch. Sein
Suchfeld listet die Abschnitte auf, die jedes eingegebene Wort enthalten,
und markiert die Wörter im Text: Enter springt zum nächsten Treffer,
Shift+Enter zum vorigen.

<!--
Das Handbuch spricht von den Tasten und Menüs des Systems, auf dem es
läuft. Schreib Tasten so, wie Windows sie schreibt (Ctrl+S, Ctrl+Shift+S,
Ctrl+Klick): Auf einem Mac zeigt die App sie so, wie der Mac sie schreibt
(⌘S, ⇧⌘S, ⌘-Klick, und ⌃M für die Kürzel, die ein Mac der Control-Taste
gibt), und die Einträge Partie ▸ des Fensters so, wie sie in der
Menüleiste des Mac unter Ablage stehen. Setze eine
Passage, die nur für ein System gilt, zwischen die Kommentare "mac" und
"/mac" oder "not-mac" und "/not-mac" (Windows, Linux und das Web), wie
unten; die App lässt die des anderen Systems weg (components/guide.rs).
-->

<!--mac-->
Die Menüs sind in der Menüleiste oben am Bildschirm. Das Menü **MAGPIEdx**
enthält Über MAGPIE, Nach Updates suchen …, Einstellungen … und MAGPIEdx
beenden; **Ablage** enthält Neue Partie …, GCG öffnen …,
cross-tables-Partie suchen …, Woogles-Partie verfolgen …, GCG sichern, Teilen … und Beitragen …; **Darstellung**
enthält Zen-Modus und Anagrammsuche …; **Analysieren** enthält Partie(n)
analysieren …, Alle Partien in allen Tabs analysieren …, Aktuelle Partie
analysieren und Übersicht wieder öffnen; **Hilfe** enthält
MAGPIEdx verwenden und Tastaturkurzbefehle. **Einstellungen ▸
Erscheinungsbild** bedeutet MAGPIEdx ▸ Einstellungen … und dann
Erscheinungsbild.
<!--/mac-->

---

## Anleitungen

### Einrichten

1. Öffne **Einstellungen ▸ Wortlisten**, um die Wortlisten zu sehen, nach
   Sprache gruppiert und mit den neuesten Ausgaben zuerst.
2. Klicke auf die Download-Schaltfläche einer Wortliste, um sie
   herunterzuladen.
3. Klicke auf die runde Schaltfläche neben dem Namen einer
   heruntergeladenen Wortliste, um sie zu deiner **Standard-Wortliste** zu
   machen. Neue Partien verwenden standardmäßig diese Wortliste, ebenso
   Partien und Stellungen, die keine eigene Wortliste nennen.
4. Lass **Wortkarten automatisch erstellen** eingeschaltet (Einstellungen ▸
   Nachschlagetabellen). Wenn du zum ersten Mal eine Partie in einer
   Wortliste öffnest, erstellt MAGPIEdx deren Wortkarte, die Zuggenerierung
   und Simulationen viel schneller macht.

Wenn MAGPIE-DATA eine neue Ausgabe oder Korrekturen veröffentlicht, zeigt
der Abschnitt Wortlisten die neue Ausgabe mit einer Download-Schaltfläche,
oder ein bernsteinfarbenes **↻ Aktualisieren** bei einer Wortliste, die du
schon hast. Nichts wird heruntergeladen, bevor du klickst.

### Das Layout anpassen

Das Fenster besteht aus Bereichen: den Punktständen, dem Verlauf, der
Engine, dem Brett mit dem Bänkchen, den ausstehenden Steinen und den
Notizen. Standardmäßig wählt MAGPIEdx die Anordnung der Spalten, die dem
Brett in deinem Fenster den meisten Platz gibt.

- **Bereich verschieben:** Zieh ihn am Griff (⠿) in seiner Ecke und leg ihn
  dort ab, wo du ihn haben willst.
- **Größe ändern:** Zieh die Trennlinien zwischen den Bereichen.
- **Tabs zusammenlegen oder trennen:** Zieh einen Tab (Verlauf oder Engine)
  an seinem Namen. Leg ihn neben einem Bereich ab, um ihm einen eigenen
  Kasten zu geben, oder in der Mitte des anderen Kastens, um beide
  zusammenzulegen.
- **Textgröße:** Klicke in einen Bereich und drücke dann Ctrl+= oder Ctrl+−
  (Ctrl+0 setzt sie zurück). Auf dem Brett ändert das die Größe der
  Buchstaben auf den Steinen, auf dem Bänkchen die der ganzen Reihe.
- **Schmale Fenster:** Spalten, die nicht hineinpassen, klappen zu Leisten
  an den Fensterrändern ein. Klicke auf den Namen einer Leiste, um sie
  herauszuschieben, oder auf **Offen lassen**, um sie auszuklappen.
- **Bereiche ausblenden:** Einstellungen ▸ Erscheinungsbild hat Notizen
  ausblenden und Ausstehende Steine ausblenden.
- **Layout zurücksetzen:** Einstellungen ▸ Erscheinungsbild ▸ **Layout
  zurücksetzen**.
- **Nur die Partie sehen:** Der Zen-Modus (Ctrl+Shift+Z) blendet alles außer
  Brett, Bänkchen und Punktständen aus. Siehe [Zen-Modus](#zen-modus).

### Eine Partie beginnen oder importieren

**Eine neue Partie.** Wähle **Partie ▸ Neue Partie…** (Ctrl+N) oder Neue
Partie in neuem Tab… (Ctrl+Shift+N). Wähle die Wortliste, das Brett (siehe
[Brettlayouts](#brettlayouts)), die Anfechtungsregel, den Gegner (einen
anderen Spieler oder MAGPIE) und die Namen der Spieler. Hat die angezeigte
Partie Züge, die du nicht gespeichert hast, bleibt sie in ihrem Tab, und die
neue Partie öffnet sich in einem anderen.

**Eine GCG-Datei.** Zieh GCG-Dateien irgendwo auf das Fenster, oder wähle
**Partie ▸ GCG öffnen…** (Ctrl+O) und leg Dateien auf seiner Ablagefläche
ab oder wähle sie aus. Du kannst auch GCG-Text, ein CGP oder einen Link zum
Teilen in das Feld darunter einfügen. Mehrere Dateien öffnen sich in je
einem eigenen Tab. Aufs Fenster gezogene Dateien öffnen sich so wie Dateien
aus dem Finder (siehe unten).

Auf dem Desktop öffnen sich GCG-Dateien auch so wie Dokumente: Nenne sie
beim Start der App (`magpiedx game1.gcg game2.gcg`)<!--mac--> oder öffne
sie im Finder mit MAGPIEdx (Doppelklick, Öffnen mit oder auf das Dock-Symbol
ziehen), ob die App schon läuft oder nicht<!--/mac-->. Jede öffnet sich in
einem neuen Tab neben dem angezeigten, und die Partien, die du offen hattest,
bleiben, es sei denn, der angezeigte Tab enthält nur eine neue Partie ohne
gelegten Zug; diesen Tab ersetzt dann die erste Datei. Ist eine Datei schon
unverändert in einem Tab offen, wird dieser Tab angezeigt.

**Über das Ladefeld** in der oberen Leiste: Tippe oder füge eines der
folgenden Dinge ein und drücke Enter oder klicke auf **Laden**
(Ctrl+Shift+Enter oder Ctrl+Klick auf Laden öffnet es in einem neuen Tab):

- die ID einer cross-tables-Partie (ihre Nummer, etwa `62879`) oder einen
  Link darauf:
  - ihre Seite, `cross-tables.com/annotated/62879`, mit oder ohne `www.`
    und `http://` oder `https://`. Ein Link, der auf `#N` endet, wie der
    Link der Seite, sobald du durch die Partie gehst, öffnet bei derselben
    Stellung: nach den ersten N Ereignissen der Partie, so gezählt, wie
    cross-tables sie zählt (jeder Zug, jeder Tausch, jedes Passen, jede
    Anfechtung und die Punkte für die Reststeine am Ende)
  - die alte Seite, `cross-tables.com/annotated.php?u=62879`
  - ihre GCG-Datei, etwa
    `us-central1-xt-firebase.cloudfunctions.net/annotatedGcg?id=62879`
- die ID einer Woogles-Partie (etwa `ebqzNXZoR5`) oder ihren Link
  `woogles.io/game/…`. Ein Link mit `?turn=N`, wie ihn Woogles selbst hat,
  wenn du durch eine Partie gehst, öffnet dort, wo Woogles es tut: am Anfang
  des N-ten Zugs der Partie, so gezählt, wie Woogles zählt (ein Zug und sein
  Anfechtungsbonus, oder der letzte Zug und die Punkte fürs Ausspielen, sind
  ein Zug)
- die URL einer beliebigen GCG-Datei im Web. Im Browser klappt das nur bei
  Websites, die anderen Websites erlauben, ihre Dateien zu lesen; erlaubt
  eine es nicht, lade die Datei herunter und öffne sie mit GCG öffnen….
- ein CGP, das genau diese eine Stellung öffnet
- einen Link zum Teilen von MAGPIE, der die geteilte Stellung oder Partie
  öffnet
- auf dem Desktop den Pfad einer GCG- oder CGP-Datei auf deinem Computer.
  Eine Datei mit mehreren CGPs, eines pro Zeile, listet sie auf, damit du
  eines wählen kannst.

Eine Partie, die das Feld herunterlädt (eine Partie von cross-tables oder
Woogles oder die URL einer GCG-Datei), wird schon beim Tippen oder
Einfügen gesucht und erscheint unter dem Feld, sobald sie gefunden ist:
ihre Spieler und was die Website darüber sagt, wo und wann sie gespielt
wurde (bei einer cross-tables-Partie Turnier, Runde und Datum; bei einer Woogles-Partie die Spielerwertungen, ihr Turnier oder
ihre Liga mit Runde und der Tag, an dem sie gespielt wurde), ihre Wortliste
und ihr Punktstand, mit „bisher“ bei einer Woogles-Partie, die noch läuft.
Diese Partie öffnet Laden: Enter, Laden oder ein Klick auf sie (Ctrl+Klick:
in einem neuen Tab) öffnet sie, ohne sie erneut herunterzuladen. Gibt es
keine solche Partie, sagt das Feld das stattdessen an dieser Stelle. Escape
blendet sie aus, bis du den Text änderst.

Den GCG-Text einer Partie oder mehrere CGPs fügst du stattdessen in das
Feld von GCG öffnen… ein.

**Aus der Liste von cross-tables.** Wähle **Partie ▸
cross-tables-Partie suchen…** (Ctrl+U) oder den Link unter dem Feld von GCG
öffnen…, um die auf cross-tables kommentierten Partien zu durchsuchen. Die
zuletzt hochgeladenen stehen zuerst.

- **Spieler** und **Gegner** nehmen einen Teil des Namens oder einen Spieler,
  den du aus den Vorschlägen beim Tippen wählst. **Gelegtes Wort** findet die
  Partien, in denen ein Wort mit mindestens drei Buchstaben gelegt wurde, und
  **Wortliste** die mit einer bestimmten Wortliste.
- Klicke auf eine Partie, um sie zu öffnen (Ctrl+Klick: in einem neuen Tab).
- Wähle mehrere aus, oder **Alle auswählen**, um jede in einem eigenen Tab zu
  öffnen oder um sie zusammen zu analysieren wie unter [Viele Partien
  analysieren](#viele-partien-analysieren-desktop). Sie bleiben ausgewählt,
  während du nach anderen suchst.

**Tabs.** Jede Partie hat ihren eigenen Tab in der oberen Leiste. Ctrl+Tab
und Ctrl+Shift+Tab wechseln zwischen ihnen, und Ctrl+W schließt einen, mit
einer Rückfrage, wenn die Partie ungespeicherte Änderungen hat. Im Browser,
der diese Tasten für sich behält, sind es Alt+K, Alt+J und Alt+W. Deine Tabs
sind nach einem Neustart wieder da.

### Eine Partie erfassen

Eine Partie erfassen heißt, ihre Züge einzugeben, ob nachträglich von einem
Wertungsbogen oder während die Partie gespielt wird.

1. **Das Bänkchen eintippen.** Klicke auf den Stift neben dem Bänkchen
   (Ctrl+R) und tippe bis zu 7 Steine; ? oder . steht für einen Blanko. Oder
   drücke Ctrl+Shift+R (die gekreuzten Pfeile), um ein zufälliges Bänkchen aus den
   ausstehenden Steinen zu ziehen.
   Das Bänkchen ist optional, aber ohne es werden nur die gelegten Steine
   als Bänkchen festgehalten, und „Partie analysieren“ kann den Zug nicht
   fair beurteilen.
2. **Den Zug legen.** Klicke auf das Startfeld auf dem Brett und tippe die
   Buchstaben. Klicke noch einmal auf das Feld, um senkrecht statt
   waagerecht zu legen; die Leertaste schiebt den Pfeil weiter und lässt ein
   Feld leer; Backspace nimmt den letzten Stein zurück. Shift mit einem
   Buchstaben legt den Blanko als diesen Buchstaben. Für Buchstaben, für
   die deine Tastatur keine Taste hat, siehe **Buchstaben anderer Sprachen
   eingeben** unter Funktionen. Du kannst auch auf Steine im Bänkchen und
   dann auf ein Feld klicken: Klickst du mehrere an, werden sie nummeriert,
   und jedes angeklickte Feld bekommt den nächsten.
3. **Oder tauschen.** Klicke auf die Steine des Bänkchens, die du
   zurückgeben willst, und dann auf die Schaltfläche ⇄, die den Platz des
   Stifts einnimmt, solange Steine gewählt sind (**Ctrl+X**). Der Tausch
   kommt ausgewählt in die Liste Züge; der Tooltip der Schaltfläche sagt,
   was er behält. Mit weniger als 7 Steinen im Säckchen ist die
   Schaltfläche abgeblendet und sagt das. Mit der Tastatur springt Ctrl+X,
   wenn nichts gewählt ist, zum Bänkchen; tippe dort die Buchstaben, die du
   zurückgeben willst (oder die Leertaste auf jedem Stein, Tab zwischen
   ihnen). Ein Buchstabe wählt jedes Mal einen weiteren seiner Steine, und
   wenn alle gewählt sind, gibt er sie wieder frei, sodass wiederholtes
   Drücken sie durchgeht. Backspace gibt den letzten frei, Escape alle, und
   Enter oder Ctrl+X tauscht sie. `ex IUV` oder `-IUV` im Zugfeld zu tippen
   bewirkt dasselbe.
4. **Auflisten oder übernehmen.** Enter fügt den Zug der Liste Züge hinzu
   und wählt ihn aus. Ist der Tab Sim mit einer Simulation offen, wählt Enter
   den Zug stattdessen in deren Liste aus oder fügt ihn, wenn er dort fehlt,
   hinzu und startet die Simulation neu. **Ctrl+Enter** übernimmt ihn in die Partie. Enter auf
   einem Zug in der Liste Züge oder Sim übernimmt ihn ebenfalls, und Ctrl+T
   übernimmt den besten Zug.
5. **Ungültige Wörter.** Bei einem Zug, der Wörter bildet, die nicht in der
   Wortliste stehen, wirst du gefragt, ob er nach Anfechtung zurückgenommen
   wurde oder liegen blieb. Ein Zug, der liegen blieb, wird mit `*`
   markiert; ein nach Anfechtung zurückgenommener wird als der Zug und seine
   Rücknahme festgehalten.
6. **Anfechtungen.** Klicke im Verlauf mit der rechten Maustaste auf einen
   Zug, um ihm einen Anfechtungsbonus zu geben, oder, bei Double Challenge,
   um den verlorenen Zug des Anfechtenden festzuhalten. Ctrl+Y tut das für
   den ausgewählten Zug oder, wenn keiner ausgewählt ist, für den zuletzt
   gelegten. Bei einer Regel mit Bonus gibt die Schaltfläche **+5** neben dem
   Bänkchen dem ausgewählten Zug den Bonus.
7. **Notizen.** Tippe im Bereich Notizen, um dem Zug, den du gleich
   übernimmst, eine Notiz anzuhängen oder, wenn du zu einer früheren Stellung
   zurückgegangen bist, dem dort gemachten Zug. Tippe `$3` und drücke Tab,
   um den 3. Zug der Liste einzufügen (auch mit seinen Punkten, wenn du unter
   Einstellungen ▸ Erscheinungsbild „Punkte bei $3 in Notizen“ einschaltest). **Ctrl+;** führt zu
   den Notizen, und Ctrl+Enter übernimmt dort den Zug. Notizen werden in der
   GCG-Datei gespeichert.
8. **Rückgängig machen und kopieren.** **Ctrl+Z** macht die letzte Änderung
   rückgängig: einen aufs Brett gelegten Stein, einen Zug, einen
   Anfechtungsbonus, eine Notiz, ein Bänkchen oder eine durch eine andere
   ersetzte Partie. **Ctrl+C** kopiert den ausgewählten Zug, etwa als
   `13C HAT`.
9. **Zeitüberschreitung.** Nach dem Ende der Partie zieht
   **Partie ▸ Strafpunkte für Zeitüberschreitung …** oder ein Rechtsklick auf
   einen Zug im Verlauf einem Spieler, der seine Zeit überschritten hat,
   Punkte ab.

Geh in der Partie vor und zurück mit den Pfeilen links und rechts vom
Bänkchen, durch Klicken auf Züge im Verlauf oder mit Ctrl+B und Ctrl+F
(Ctrl+Home und Ctrl+End für die erste und die letzte Stellung). Ein
Doppelklick auf einen Zug im Verlauf zeigt ihn in der Engine.

### Eine Stellung analysieren

1. Geh zu dem Zug, den du untersuchen willst, und sorg dafür, dass das
   Bänkchen eingetippt ist.
2. Öffne die Tabs des Bereichs Engine:
   - **Züge** (Ctrl+1) ordnet jeden Zug nach statischer Equity. Siehe
     [Zuggenerierung](#zuggenerierung-züge).
   - **Sim** (Ctrl+2 oder Ctrl+M) simuliert die besten Züge. Siehe
     [Simulation](#simulation-sim).
   - **Rückschluss** (Ctrl+3 oder Ctrl+L) erschließt, was der Gegner
     behalten hat. Siehe [Rückschluss](#rückschluss).
   - **Drohungen** (Ctrl+4) zeigt die Züge des Gegners mit den meisten
     möglichen Punkten. Siehe [Drohungen](#drohungen).
   - **Vorendspiel** (Ctrl+5 oder Ctrl+E) löst das Vorendspiel, wenn nur
     noch wenige Steine im Säckchen sind. Siehe
     [Vorendspiel](#vorendspiel-peg).
   - **Endspiel** (Ctrl+5 oder Ctrl+E) löst das Endspiel, sobald das
     Säckchen leer ist, und nimmt den Platz des Tabs Sim ein. Siehe
     [Endspiel](#endspiel).
3. Ein Tab startet seine Analyse standardmäßig von selbst, wenn du ihn
   öffnest (das lässt sich in den Einstellungen ausschalten), einmal pro Zug.
   Neu starten führt sie erneut aus, und die Leiste unter den Zügen hat die
   Schaltflächen Pausieren und Stoppen. Ctrl+P pausiert die laufende Analyse
   oder setzt sie fort.
4. **Ändern, wie analysiert wird.** Jeder Tab hat eigene Einstellungen; die
   gebräuchlichsten für diesen Befehl stehen in der Leiste unter seinen
   Zügen (bei einer Simulation etwa Vorausschau, Züge und Zeitlimit), der
   Rest in seinem Abschnitt der Einstellungen: Zuggenerierung, Simulation,
   RLAMC, Rückschluss sowie Endspiel und Vorendspiel. Damit ein Tab nicht
   von selbst startet, schalte seine Einstellung aus: **Simulieren, wenn der
   Sim-Tab geöffnet wird**, **Erschließen, wenn der Tab Rückschluss geöffnet
   wird**, **Lösen, wenn der Vorendspiel-Tab geöffnet wird** oder **Lösen,
   wenn der Endspiel-Tab geöffnet wird**; der Tab zeigt dann nur seine
   Schaltfläche Simulieren, Erschließen oder Lösen, damit du ihn startest,
   wann du willst. Züge und Drohungen sind sofort fertig und füllen sich
   immer gleich.
5. **Nur einige Züge analysieren.** Wähle sie in Züge oder Sim aus (Klick,
   Ctrl+Klick, Shift+Klick oder Ziehen) und nutze dann die Leiste, die
   erscheint:
   - **Simulieren** startet eine neue Simulation nur dieser Züge (im Tab
     Sim fügt **Sim bis** stattdessen jedem von ihnen Iterationen hinzu).
   - **Vorendspiel** löst das Vorendspiel nur für diese Züge, mit 1 bis 4
     Steinen im Säckchen, oder mit 5 bis 7, wenn jeder von ihnen 4 oder
     weniger im Säckchen lässt.
   - **Endspiel** löst das Endspiel nur für diese Züge, bei leerem
     Säckchen.
6. **Punktstände von Hand ändern.** Klicke im Punktstand-Kasten eines
   Spielers auf seinen Punktstand und tippe einen anderen, um zu sehen, wie
   sich eine Simulation, ein Endspiel oder ein Vorendspiel mit anderen
   Punktständen ändert. ↺ stellt den echten Punktstand wieder her.
   Geänderte Punktstände ändern nie die Partie selbst.

Unter [Funktionen](#funktionen) steht, wie du jeden Tab liest.

### Eine Partie analysieren

1. Öffne die Partie oder gib sie ein. Ein Zug wird nur analysiert, wenn die
   Partie das Bänkchen festhält, von dem aus er gelegt wurde. MAGPIE
   analysiert das Bänkchen so, wie es festgehalten ist: Wurden nur die
   gelegten Steine festgehalten (wie es manche GCG-Dateien bei den
   Bänkchen eines Gegners tun und wie MAGPIEdx es tut, wenn du einen Zug
   übernimmst, ohne das Bänkchen einzutippen), vergleicht es den Zug nur mit
   den Zügen, die diese Steine ergeben, und die Bewertung ist nicht
   aussagekräftig. Tippe für die Züge, die dir wichtig sind, das volle
   Bänkchen ein.
2. Wähle **Analysieren ▸ Aktuelle Partie analysieren** und dann beide
   Spieler oder einen. Ctrl+Shift+A analysiert sie für die zuletzt
   gewählten.
3. MAGPIEdx analysiert jeden Zug der Reihe nach: Simulationen, solange das
   Säckchen Steine hat, Vorendspiel-Lösungen gegen Ende und
   Endspiel-Lösungen, sobald das Säckchen leer ist. Währenddessen kannst du
   dir andere Züge ansehen.
4. **Ändern, wie analysiert wird.** Einstellungen ▸ Analyse hat die eigenen
   Einstellungen von „Partie analysieren“: wie lange es jeden Zug simuliert,
   seine Sim-Methode, wie lange es mit RLAMC simuliert, bis zu wie vielen
   Steinen im Säckchen es das Vorendspiel löst, wie viel Zeit es für ein
   Vorendspiel und ein Endspiel aufwendet und wie Endspiele bewertet werden.
   Die Simulationen nehmen ihre übrigen Einstellungen (Vorausschau, Züge,
   Rückschluss) aus Einstellungen ▸ Simulation. Siehe
   [Partieanalyse](#partieanalyse).
5. Sobald ein Zug fertig ist, bekommt er im Verlauf eine Bewertung (✓, ?!,
   ?, ??, ! oder !!). Zeig auf eine Bewertung, um den besten Zug zu sehen.
6. Wenn alles fertig ist, zeigt der Fuß des Verlaufs die Summen jedes
   Spielers und eine Gewinnchance-Grafik. **Öffnen ›** in der Zeile
   Vollständige Analyse eines Spielers öffnet seinen Bericht in einem Tab
   Übersicht.

Die Analyse wird als Bericht, `game.analysis.json`, neben der GCG-Datei
gespeichert, sodass die Partie beim erneuten Öffnen ihre Bewertungen zeigt,
ohne dass etwas erneut läuft. Unter [Partieanalyse](#partieanalyse) steht,
wie die Bewertungen entschieden werden.

### Viele Partien analysieren (Desktop)

1. Wähle **Analysieren ▸ Partie(n) analysieren…**. Für die Partien, die du
   schon geöffnet hast, wähle
   **Analysieren ▸ Alle Partien in allen Tabs analysieren…** und mach bei Schritt 3
   weiter.
2. Leg GCG-Dateien oder einen Ordner auf der Ablagefläche ab, wähle einen
   Ordner oder tippe einen Pfad.
3. Wähle **Beide Spieler jeder Partie** oder hake die Namen eines oder
   mehrerer Spieler an, um nur deren Züge zu analysieren.
4. Die Partien öffnen sich unter einem Chip des Durchlaufs in der Tableiste,
   mit einem Tab **Σ Übersicht**, der sich füllt, während jede Partie
   analysiert wird.

Die Übersicht ist der Bericht eines Spielers über alle Partien: seine
Summen, eine Zeile pro Partie, jeder Zug, seine größten Fehler, die Bingos,
die er verpasst hat, und seine Glanzzüge. Eine Partie, deren Bericht schon
mit denselben Einstellungen erstellt wurde, wird nicht erneut analysiert.
Die Partien werden mit denselben Einstellungen analysiert wie bei „Partie
analysieren“ (Einstellungen ▸ Analyse). Siehe
[Berichte und Übersichten](#berichte-und-übersichten).

### Gegen MAGPIE spielen

1. Wähle **Neue Partie…** und stell **Gegner** auf **MAGPIE**.
2. Wähle, wer anfängt, und unter **Uhren**, ob **Mit Uhr** gespielt wird: die
   Startzeit für euch beide (oder, wenn du **MAGPIE beginnt mit einer anderen
   Zeit** anhakst, eine andere für MAGPIE, um einer Seite einen Vorteil zu
   geben) und eine optionale Zeitzugabe. Siehe [Uhren](#uhren). **MAGPIE
   verwendet** sagt, wie lange es in einer Partie ohne Uhr nach seinen Zügen
   sucht: so lange wie in deinen Analyse-Einstellungen oder nach eigenen
   Einstellungen, die dort erscheinen.
3. MAGPIE teilt dir dein Bänkchen zu. Leg deinen Zug auf das Brett und
   drücke Ctrl+Enter (oder Enter und dann noch einmal Enter). Zum Tauschen
   wähle die Steine, drücke die Schaltfläche ⇄ (Ctrl+X) und übernimm dann,
   wie unter [Eine Partie erfassen](#eine-partie-erfassen).
4. MAGPIEs Suche erscheint im Tab MAGPIE des Bereichs Engine, mit seiner
   Zeit. **Jetzt legen** lässt es den besten Zug legen, den es bisher
   gefunden hat.
5. Um die Partie vorzeitig zu beenden, klicke unten im Verlauf auf **Spiel
   beenden**. Die Partie wird dann zu einer gewöhnlichen Partie, die du
   analysieren oder bearbeiten kannst, mit sichtbaren Bänkchen von MAGPIE,
   aber du kannst nicht weiterspielen.

Während der Partie bleiben MAGPIEs Bänkchen verborgen, und der Tab Züge
verbirgt Rang und Equity der Züge. Mit **Meine ungültigen Wörter zulassen**
eingeschaltet (der Standard) zeigt dir nichts, dass ein Zug ein ungültiges
Wort ist: MAGPIE entscheidet, ob es ihn anficht. Die Wartezeit kann es
aber verraten: Ein ungültiges Wort zu beurteilen dauert bis zu 5 Sekunden, ein
gültiger Zug wird sofort gelegt.

MAGPIE entscheidet selbst, wie es nach jedem Zug sucht. Ohne Uhr nimmt es sich
so viel Zeit wie „Partie analysieren“ für einen Zug. Um ihm eigene Zeiten zu
geben, stell **MAGPIE verwendet** unter Neue Partie auf **Eigene
Einstellungen** (in Einstellungen ▸ Analyse ▸ Gegen MAGPIE spielen heißt es
**MAGPIE durchsucht seine Züge**).
Unter [Gegen MAGPIE spielen](#gegen-magpie-spielen-1) steht, wie MAGPIE seine
Züge wählt.

### Eine Partie streamen (Desktop)

Der Streaming-Modus schreibt Dateien für ein Stream-Overlay, während du eine
Partie erfasst und ihre Züge eingibst, sobald sie gespielt werden (siehe
[Eine Partie erfassen](#eine-partie-erfassen)).

1. Öffne **Einstellungen ▸ Streaming**.
2. Wähle einen Ausgabeordner und schalte dann den Schalter ein. Links in der
   Statusleiste erscheint ein Chip **Streaming**.
3. Wähle, wann veröffentlicht wird: **Nach jedem Speichern** (der
   Standard), **Nach jedem Übernehmen** und **Nach dem Festlegen des
   Bänkchens**.
4. Erfasse die Partie wie gewohnt. Bei jeder Veröffentlichung schreibt
   MAGPIEdx die Punktstände, die ausstehenden Steine, den letzten Zug mit
   seiner Bedeutung, die Blankos, die Statistiken der Spieler und ein Bild
   des Bretts. Alle paar Sekunden schreibt es außerdem, woran die Engine
   gerade arbeitet, als Text und als Ergebnisbild.

Einstellungen ▸ Streaming legt außerdem Name und Format jeder Datei fest,
die Spalten der Analysedatei sowie Aussehen und Größe der beiden Bilder.
Siehe [Streaming-Modus](#streaming-modus).

### Eine Partie auf Woogles verfolgen (Desktop)

1. Wähle **Partie ▸ Woogles-Partie verfolgen…**.
2. Füge den Link oder die ID einer Partie ein und klicke auf **Verfolgen**,
   oder wähle eine aus **Läuft gerade**, wo die stärksten Partien zuerst
   stehen.
3. Oder klicke auf **Top-Partie verfolgen**, um die Partie zu verfolgen,
   deren Spielerwertungen zusammen am höchsten sind. **Top-Partie in** kann
   sie auf eine Wortliste beschränken.
4. Hake **Weiter der Top-Partie folgen** an, um immer, wenn die verfolgte
   Partie endet, direkt zur nächsten Top-Partie zu wechseln.

Die Partie öffnet sich in einem eigenen Tab und aktualisiert sich, während
Züge gelegt werden. Ein Chip **Live** links in der Statusleiste zeigt das
Verfolgen an; gehst du zu einem früheren Zug zurück, bietet er die neuen
Züge an, und × beendet das Verfolgen. Du kannst eine verfolgte Partie
analysieren, während sie gespielt wird.

### Zu birdtest beitragen (Desktop)

[Birdtest](https://birdtest.org) erprobt Änderungen an MAGPIE, indem viele
Computer Partien spielen und Stellungen analysieren. Deiner kann helfen:

1. Wähle **Partie ▸ Beitragen…**.
2. Füge deinen **API-Schlüssel** ein, wenn du ein birdtest-Konto hast und die
   Arbeit dir zugerechnet werden soll. Lass das Feld leer, um anonym
   beizutragen.
3. Wähle, wie viele **Threads** es bekommt. Ohne Auswahl werden alle bis auf
   einen verwendet, wie bei der Analyse von MAGPIEdx. Gib ihm weniger, damit
   mehr für deine eigene Analyse und andere Programme bleibt.
4. Klicke auf **Beitragen starten**.

MAGPIE arbeitet die Aufgaben von birdtest ab, bis du es beendest oder das
Programm schließt, und lädt herunter, was eine Aufgabe braucht. Du kannst
MAGPIEdx weiter benutzen. Ein Chip **Trägt bei** links in der Statusleiste
zeigt, dass es läuft; klicke darauf, um die Aufgabe zu sehen, zu beenden oder
mitzuverfolgen. Beim Beenden wird die unfertige Aufgabe zurückgegeben.

**Auf dem Brett verfolgen** zeigt die Arbeit in einem eigenen Tab:

- **Partien** laufen Zug für Zug ab, nicht schneller als **Sekunden pro Zug
  beim Verfolgen**. Spielt MAGPIE lange Partien eine nach der anderen,
  beginnst du mit der laufenden: Das Brett holt sie ein und zeigt dann jeden
  Zug, sobald er gespielt wird.
- **Partiepaare** zeigen die erste Partie und dann die zweite, die mit
  denselben Steinen und vertauschten Plätzen gespielt wird. **Andere Partie**
  in der Statusleiste wechselt zwischen ihnen.
- **Eröffnungsbänkchen** zeigen das Bänkchen, dann MAGPIEs besten Zug, mit
  seinen fünf besten Zügen in den Notizen.

Ist eine Arbeit fertig, tritt die nächste, die beginnt, an ihre Stelle; du
siehst also einen Teil der Arbeit, nicht alles. Geh zu einem früheren Zug
zurück, und das Brett bleibt bei dieser Partie, bis du zu ihrem letzten Zug
zurückkehrst. × oder das Schließen des Tabs beendet das Verfolgen und fragt
vorher, ob das Beitragen weitergehen soll. Partien in einer Wortliste, die du
nicht installiert hast, können erst gezeigt werden, wenn du sie unter
**Einstellungen ▸ Wortlisten** hinzufügst.

Dein Schlüssel liegt auf diesem Computer in `contribute.txt`, im eigenen
Ordner der App, nur für dich lesbar. Er gehört nicht zu den Einstellungen, die
**Einstellungen exportieren…** schreibt. Um ihn zu entfernen, leere das Feld und starte das
Beitragen neu.

### Speichern und teilen

- **GCG speichern** (Ctrl+S) speichert über die Datei der Partie; **GCG
  speichern unter…** (Ctrl+Shift+S) fragt nach einer neuen. Der Fenstertitel
  zeigt \*, solange die Partie ungespeicherte Änderungen hat.
- **Partie ▸ Teilen…** erstellt einen Link zur angezeigten Stellung oder
  zur ganzen Partie, kopiert die Stellung als CGP oder die Partie als GCG
  oder speichert die GCG-Datei. **Link öffnen…** öffnet einen Link, den
  jemand mit dir geteilt hat.

### MAGPIEdx anpassen

- **Einstellungen** (Ctrl+,) enthält jede Einstellung, einen Abschnitt nach
  dem anderen. Das Suchfeld in der Kopfzeile findet jede Einstellung nach
  Name oder Beschreibung. **Einstellungen exportieren…** und
  **Einstellungen importieren…** übertragen deine Einstellungen auf einen anderen Computer.
  Die Einstellungen, die die meisten nie ändern müssen, erscheinen, wenn du
  unter den Einstellungen eines Abschnitts auf **Erweiterte anzeigen** klickst; **Erweiterte
  Einstellungen immer anzeigen**, ganz oben, lässt sie immer erscheinen. Das
  Suchfeld findet sie in jedem Fall.
- **Hilfe ▸ Tastenkürzel** (Ctrl+/) listet jedes Tastenkürzel auf und lässt
  dich sie ändern. Siehe [Tastenkürzel](#tastenkürzel).
- **Einstellungen ▸ Erscheinungsbild** legt Design, Steine, Farben,
  Prämienfelder, Brettbeschriftung, Reihenfolge im Bänkchen und Schriften
  fest, sowie **Koordinaten**: Standard (8D waagerecht, D8 senkrecht: Zeilen
  nummeriert, Spalten mit Buchstaben) oder Französisch (H4 waagerecht, 4H
  senkrecht: Zeilen mit Buchstaben, Spalten nummeriert). Automatisch, der
  Standard, ist Französisch bei Partien in einer französischen Wortliste.
  Züge werden in den angezeigten Koordinaten gezeigt und im Zugfeld und im
  Filter eingetippt; gespeicherte Partien (GCG), Stellungen (CGP) und Links
  zum Teilen verwenden immer die Standardkoordinaten.
- **Einstellungen ▸ Zurücksetzen** stellt zurück, was du davon anhakst: die
  Einstellungen, die Partien und Tabs, die aufbewahrten Analysen und (auf
  dem Desktop) die heruntergeladenen Wortlisten.

### Auf dem neuesten Stand bleiben (Desktop)

MAGPIEdx sucht beim Start nach einer neuen Version, wenn Einstellungen ▸
Sitzung es so festlegt, und **Partie ▸ Nach Updates suchen…** sucht
sofort. **Jetzt aktualisieren** im Banner lädt das Installationsprogramm
herunter und öffnet es, und **Neuerungen** zeigt die Versionshinweise.

---

## Funktionen

### Zuggenerierung (Züge)

Der Tab **Züge** listet die besten Züge für das Bänkchen auf, geordnet nach
statischer Equity: die Punkte des Zugs plus der Wert der Steine, die er behält
(seine Restbank), angepasst durch die Positionskorrektur-Tabellen (PAT) der
Wortliste, die gewichten, was der Zug auf dem Brett öffnet oder zumacht, und
gegen Ende der Partie durch Vorendspiel-Korrekturen. PAT ist standardmäßig
eingeschaltet für die Wortlisten, die diese Tabellen haben, auf dem
Standardbrett. Die Spalten sind der Rang (#), der Zug, seine Punkte (Pkt),
seine Restbank (Rest), der Wert der Restbank (RW, mit ihrer Poolanpassung,
falls vorhanden), die Positionskorrektur (Pos), seine Roh-Equity (Roh: die
Punkte und der eigene Wert der Restbank, ohne Poolanpassung oder
Positionskorrektur) und seine Equity (Eq). Punkte, RW und Pos ergeben zusammen
Eq, abgesehen von einer Eröffnungs- oder Vorendspiel-Korrektur. Roh ist
ausgeblendet, bis es in **Angezeigte Spalten** (Einstellungen ▸ Zuggenerierung)
angehakt ist. Auch der Tab Sim kann RW, Pos, Roh und Eq zeigen, blendet sie
aber anfangs aus; sie fehlen in
einer Partie gegen MAGPIE, die die Equity verbirgt, und im Endspiel, wo die
Endspiel-Korrektur ihren Platz
einnimmt. Klicke auf eine Spaltenüberschrift, um danach zu sortieren, von hoch
nach niedrig; klicke noch einmal, um die Reihenfolge umzukehren.

**Spalten anordnen.** Zieh eine Spaltenüberschrift, um die Spalte zu
verschieben: Eine Linie zeigt, wohin sie kommt, und Escape setzt sie zurück.
Ein Rechtsklick auf eine Überschrift verschiebt ihre Spalte nach links oder
rechts oder blendet sie aus. Hat eine Überschrift den Fokus, verschieben ← und
→ ihre Spalte, und Entf blendet sie aus. Die Listen Züge und Sim haben
dieselbe Reihenfolge, aber jede zeigt ihre eigenen Spalten. Die Spalte des
Zugs lässt sich verschieben, ist aber immer zu sehen, und die
Folgezug-Spalten einer Simulation werden gemeinsam verschoben und
ausgeblendet. **Angezeigte Spalten**, in **Einstellungen ▸ Zuggenerierung** für
die Liste Züge und in **Einstellungen ▸ Simulation** für die Liste Sim, hat für
jede Spalte ein Kästchen, das eine ausgeblendete dort wieder einblendet, wo
sie war, und kann die Punkte (ZnP) und Bingo-Chancen (ZnB) der Folgezüge
getrennt ausblenden. **Spalten zurücksetzen** erscheint dort, sobald du etwas
änderst, und stellt die anfängliche Reihenfolge und die anfangs gezeigten
Spalten der Liste wieder her.

- **Züge** legt fest, wie viele Züge aufgelistet werden. Einstellungen ▸
  Zuggenerierung kann je nachdem, wie viele Steine im Säckchen sind, eine
  andere Anzahl auflisten.
- **Zug hinzufügen** (oder Enter im Zugfeld) fügt einen Zug hinzu, den du
  eintippst, an seinem Rang.
- **Liste leeren** leert die Liste bis **Generieren** (Ctrl+G).
- **Filter** (Ctrl+H) öffnet über der Liste ein Feld, das nur die Züge
  behält, die du nennst, wie es `shmoves` auf der Kommandozeile tut: ein
  Feld (`8D`, oder `H4` in französischen Koordinaten) für die Züge, die dort
  beginnen, die ersten Buchstaben eines Worts (`ZO`, durchlegte Buchstaben
  eingeschlossen), beides (`4K OY`), `-` für Tausch und Passen (`- OO` für
  Tausche von Steinen, die mit OO beginnen) oder eine Zahl (`5`) für die
  ersten Züge. Er funktioniert in den Listen Züge, Sim, Vorendspiel und
  Endspiel und bleibt verborgen, bis du ihn öffnest. Eine Zeile unter dem
  Feld sagt, was er behält, und Escape oder **Leeren** leert und verbirgt
  ihn.
- Wähle Züge aus und nutze die erscheinende Leiste, um nur diese Züge zu
  **Simulieren** (oder das **Vorendspiel** oder **Endspiel** über sie zu
  lösen, wenn das Säckchen es zulässt), einen zu **Übernehmen** oder sie zu
  **Entfernen**.

Statische Equity ist schnell, schaut aber nicht voraus. Nutze eine
Simulation, um die besten Züge richtig zu vergleichen.

### Simulation (Sim)

Eine **Simulation** spielt jeden Kandidaten viele Male ein paar Züge tief
aus und misst, wie gut er abschneidet. Die Bänkchen des Gegners werden aus
dem gezogen, was er laut Rückschluss behalten hat (siehe
[Zuerst Rückschluss](#simulation-sim) unten), und zufällig aus den
ausstehenden Steinen, wenn es nichts zu erschließen gibt oder der
Rückschluss ausgeschaltet ist.

Die Simulation ordnet die Züge nach **Gesamtnutzen**, einer gewichteten
Mischung aus Gewinnchance und erwarteter Differenz (standardmäßig zählt die
Gewinnchance doppelt so viel wie die Differenz). Die Differenz wird so
skaliert, dass jeder zusätzliche Punkt umso weniger zählt, je größer die
Differenz schon ist. Die Gewinnchance entscheidet weiterhin die meisten
Fragen, während die Differenz Züge unterscheidet, die die Gewinnchance
nicht auseinanderhalten kann, etwa in einer fast gewonnenen oder fast
verlorenen Partie. Die Tabelle listet die Züge standardmäßig in dieser
Reihenfolge.

**Die Tabelle lesen**

- **G%** und **SEq** sind die Gewinnchance und die mittlere Equity des Zugs
  über seine Rollouts. **Show the ± margins** (Einstellungen ▸ Simulation,
  anfangs aus) setzt neben jeden Wert seine Fehlermarge, mit dem dort
  eingestellten Konfidenzniveau.
- **GN**, angezeigt, wenn es in **Angezeigte Spalten** (Einstellungen ▸
  Simulation) angehakt ist, ist der Gesamtnutzen des Zugs, in Prozent.
- **Züge ordnen nach** (Einstellungen ▸ Simulation) listet sie stattdessen
  nach Gewinnchance oder Sim-Equity. Ein Klick auf eine Spaltenüberschrift
  sortiert nach dieser Spalte.
- **Eq** lässt sich ebenso einblenden. Das ist die Equity vor der Simulation,
  wie im Tab Züge: Zeige darauf, um zu sehen, wie sie sich zusammensetzt.
- **Entfernen** (oder Delete) nimmt die ausgewählten Züge aus der Liste.
- **#** nummeriert die Züge in der gezeigten Reihenfolge.
- **Wie 13C OoN, 1 Punkt weniger** anstelle der Ergebnisse eines Zugs: Der
  andere Zug legt dieselben Buchstaben auf dieselben Felder und behält
  denselben Rest, also kann dieser nicht mehr wert sein. Die Simulation
  verwirft ihn nach wenigen Iterationen, und er bleibt bei jeder Sortierung
  hinten. Ein Klick auf den Hinweis führt zum anderen Zug.
- **Gesamtnutzen: Gewicht der Gewinnchance, Gewicht der Differenz und Skala
  der Differenz** (Einstellungen ▸ Simulation) legen die Mischung fest. Ein
  Gewicht der Differenz von 0 ordnet nur nach Gewinnchance; die Skala der
  Differenz ist die Differenz in Punkten, bei der die Differenz etwa drei
  Viertel ihres Gewichts zählt.
- **It** ist die Anzahl der Iterationen, die der Zug bekommen hat.
- **Folgezüge.** Jeder Folgezug nach dem Zug (Z1 ist die Antwort des
  Gegners, Z2 dein nächster Zug usw.) hat die mittleren Punkte und die
  Bingo-Chance dessen, der dann am Zug ist. Die ersten beiden haben
  Spalten; Einstellungen ▸ Simulation legt fest, wie viele es sind, oder zeigt
  stattdessen alle Folgezüge unter dem Zug, auf den du klickst.
- Ein kleiner Punkt markiert den tatsächlich gelegten Zug.

**Einstellungen unter der Tabelle**

- **Vorausschau:** wie viele Züge jeder Rollout vorausschaut.
- **Züge:** wie viele der besten Züge simuliert werden.
- **Zeitlimit:** in Sekunden oder keins. Ohne Limit hört die Simulation von
  selbst auf, sobald sie sicher ist, welcher Zug der beste ist, oder wenn du
  sie stoppst.
- **min.:** wie viele Iterationen ein Zug mindestens bekommt, bevor die
  Simulation ihn ausschließen kann.
- **Methode:** wie die Simulation arbeitet, MC, LAMC oder RLAMC. Die
  Einstellungen enthalten die Standardmethode und die Methode für wenige Steine
  im Säckchen. Siehe [Sim-Methoden](#sim-methoden-mc-lamc-und-rlamc).

**Mehr**

- **Zuerst Rückschluss.** Standardmäßig (**Zuerst das Bänkchen des Gegners
  erschließen**, Einstellungen ▸ Simulation) erschließt eine Simulation
  zuerst das Bänkchen des Gegners aus seinem letzten Zug und zieht seine
  Bänkchen aus diesem Rückschluss. Bis dahin zeigt die Liste die Züge, die
  simuliert werden, mit 0 %. Der Tab Rückschluss zeigt dann denselben
  Rückschluss. Beim ersten Zug der Partie oder nachdem der Gegner alle seine
  Steine gelegt hat, gibt es nichts zu erschließen, und die Bänkchen sind
  dann zufällig.
- **Sim bis.** Wähle Züge aus und klicke auf **Sim bis**, um jeden von ihnen
  bis zu der Anzahl an Iterationen zu simulieren, die unter Einstellungen ▸
  Simulation ▸ Ausgewählte Züge simulieren bis eingestellt ist.
- **Heatmap.** Ist ein Zug ausgewählt, zeigt das Brett, wohin seine Rollouts
  Steine gelegt haben. **Folgezug** wählt, welcher Zug nach dem Zug, und **Nur
  Bingos** zählt nur Bingos. **Prozentwerte** schreibt auf jedes Feld seinen
  Anteil. Ihre Farben stehen in Einstellungen ▸ Simulation.
- **Eröffnungsbuch** (Desktop). Beim ersten Zug einer Partie zeigt eine
  Simulation vorab simulierte Ergebnisse, wenn das Eröffnungsbuch der
  Wortliste heruntergeladen ist (das Abzeichen **Buch** unter Wortlisten).
  **Stattdessen simulieren** startet stattdessen eine frische Simulation.

### Sim-Methoden: MC, LAMC und RLAMC

**Methode** unter der Tabelle des Tabs Sim wählt, wie eine Simulation arbeitet.
Du kannst sie jederzeit ändern:

- **MC** (Monte Carlo) ist die normale Simulation und der Standard. Sie
  simuliert die besten Züge nach statischer Equity, und in ihren Rollouts legt
  jeder Spieler einfach den besten Zug nach statischer Equity.
- **LAMC** (Locally Adaptive Monte Carlo) sucht zuerst unter allen Zügen die,
  die eine Simulation lohnen, und kann so einen guten Zug finden, den die
  statische Equity für eine Simulation zu weit unten einordnet. Seine Rollouts
  sind die von MC.
- **RLAMC** (Recursive Locally Adaptive Monte Carlo) wählt die zu
  simulierenden Züge wie LAMC und macht außerdem die Wahl jedes Spielers
  innerhalb eines Rollouts zu einer eigenen kleinen Suche, aus Sicht dieses
  Spielers, nur mit den Steinen, die er kennen könnte. Spät in der Partie ist
  der statisch beste Zug oft falsch, sodass die Rollouts von MC einen
  Kandidaten falsch einschätzen können; RLAMC ist langsamer, aber seine
  Ergebnisse sind gegen Ende der Partie im Schnitt verlässlicher.

RLAMC ist eine neue, experimentelle Funktion mit vielen Parametern, deren
Standardwerte so abgestimmt sind, dass sie über viele verschiedene Stellungen
hinweg möglichst gute Ergebnisse liefern.

- **Einstellungen ▸ Simulation ▸ Sim-Methode** stellt die Methode für dich ein:
  den **Standard** und die Methode, zu der gewechselt wird, sobald höchstens eine
  bestimmte Zahl von Steinen im Säckchen ist (anfangs beide MC, bei 11 Steinen).
  Bei wenigen Steinen im Säckchen hilft RLAMC am meisten. Eine unter der Tabelle
  gewählte Methode bleibt, bis die Einstellungen eine andere vorsehen, etwa wenn
  das Säckchen diese Zahl erreicht, oder bis du MAGPIEdx schließt.
- **Zeit:** RLAMC braucht mehr Zeit als die anderen, um sich einzupendeln: Gib
  ihm im Tab Sim ein Limit von einigen Minuten oder keines. „Partie analysieren“
  hat dafür ein eigenes, längeres Zeitlimit.
- **„Partie analysieren“** hat eine eigene Methode (Einstellungen ▸ Analyse):
  anfangs MC, dann RLAMC spät in der Partie. Wenn du gegen **MAGPIE** spielst,
  wählt es selbst zwischen MC und LAMC. Siehe [Gegen MAGPIE
  spielen](#gegen-magpie-spielen-1).
- **Einstellungen ▸ RLAMC** hat die Detaileinstellungen, eine Spalte für
  jede Suchebene. Die meisten Leute müssen sie nie ändern.

### Rückschluss

**Rückschluss** ermittelt, was der Gegner wahrscheinlich behalten hat, aus
dem Zug, den er gerade gelegt hat. Er sucht jedes Bänkchen, das der Gegner
gehabt haben könnte und für das sein Zug eine vernünftige Wahl war.

- Die Überschrift nennt den erschlossenen Zug und wie viele Bänkchen ihn
  hervorgebracht haben könnten.
- **Behaltene Buchstaben** gibt für jeden Buchstaben die Wahrscheinlichkeit
  an, dass er auf dem Bänkchen des Gegners ist, seine Wahrscheinlichkeit bei
  einer zufälligen Ziehung und den Unterschied (Diff). Klicke auf eine
  Überschrift, um zu sortieren.
- Der Rückschluss braucht einen Zug vor dem aktuellen Zug, aus dem er
  schließen kann.
- **Erschließen, wenn der Tab Rückschluss geöffnet wird** (Einstellungen ▸
  Rückschluss, standardmäßig eingeschaltet) lässt sich ausschalten; der Tab
  zeigt dann nur seine Schaltfläche Erschließen.
- Simulationen ziehen die Bänkchen des Gegners anhand des Rückschlusses,
  ein guter Rückschluss macht Simulationen also genauer.
- **Rückschluss mit dem Belief-Netz** (Einstellungen ▸ Rückschluss oder der
  Schalter **Belief-Netz** des Tabs; anfangs ein) schätzt mit Zeroberrys
  Belief-Netz, einer C-Portierung des Netzes von int3/zeroberry von Jez Ng
  (Gewichte unter MIT-Lizenz), statt mit MAGPIEs eigenem Rückschluss. Seine
  Gewichte, aus NWL23, kommen mit den Daten einer englischen Wortliste; in einer
  Partie ohne sie ist das Kästchen ausgegraut und sagt, warum. Ein Hinweis neben
  dem Zug sagt, woher die Schätzung stammt, und warum das Netz nicht verwendet
  wurde, obwohl es eingeschaltet war.
- Nach einem zurückgenommenen ungültigen Wort nennt der Tab das Wort und die
  gezeigten Steine, die der Gegner noch hat, als Steine gezeichnet; die
  Bänkchen zeigen diese Steine voll und die geschätzten als einfache
  Buchstaben. Direkt nach dem ungültigen Wort wird über den Rest des Bänkchens
  nichts geschätzt: Er ist eine zufällige Ziehung (MAGPIEs eigener
  Rückschluss, bei ausgeschaltetem Belief-Netz, schließt aus dem ungültigen
  Wort, als wäre es liegen geblieben, und sagt das auch). Ein ungültiges Wort,
  das auf dem Brett liegen blieb, wird genannt, da MAGPIEs eigener Rückschluss
  es als gültigen Zug behandelt.

### Drohungen

**Drohungen** listet die Züge des Gegners mit den meisten Punkten auf, aus
den Steinen, die du nicht sehen kannst. Jede Drohung erscheint auf dem
Brett in der Farbe des Gegners. **Angezeigte Drohungen** legt fest, wie
viele aufgelistet werden.

Liegt ein Zug von dir auf dem Brett, gelegt oder in einem anderen Tab
ausgewählt, sind es die Drohungen nach diesem Zug, und das Brett zeigt ihn
weiter an.

### Vorendspiel (PEG)

Das **Vorendspiel** sind die letzten paar Züge, bevor das Säckchen leer
wird. Wenn nur noch wenige Steine im Säckchen sind, erscheint der Tab
**Vorendspiel** neben Sim und löst es: Für jeden Kandidaten probiert er jede
mögliche Ziehung aus und löst jedes Endspiel, das daraus entsteht. Mit ein
paar Steinen mehr im Säckchen löst er nur die Züge, die wenig genug übrig
lassen.

Eine Lösung ist nicht immer exakt. Wie weit sie geht, hängt davon ab, wie
viele Steine übrig sind, und von ihren Einstellungen (Einstellungen ▸
Endspiel und Vorendspiel), und wo es zu lange dauern würde, die Antwort
vollständig zu berechnen, macht sie vernünftige Näherungen:

- **Endspieltiefe** (standardmäßig 3 Züge): Jedes Endspiel, nachdem das
  Säckchen leer ist, wird so viele Züge tief durchsucht, und eine Zugfolge,
  die dort noch weitergeht, wird mit den punktbesten Zügen zu Ende gespielt,
  sodass ihr Ergebnis eine Schätzung ist. 0 durchsucht jede Zugfolge bis
  zum Ende der Partie, was exakt, aber viel langsamer ist.
- **Zeitlimit** (standardmäßig keins): Ohne Limit wird jeder Kandidat
  vollständig gelöst. Mit einem Limit arbeitet die Lösung in Stufen: Erst
  beurteilt sie jeden Zug schnell, dann löst sie die besten davon immer
  tiefer, und sie hat immer eine Antwort aus der letzten Stufe, die sie
  abgeschlossen hat.
- **Pessimistischer Gegner** und **Verschachtelte Vorausschau** (beide
  standardmäßig eingeschaltet) legen fest, wie der Gegner modelliert wird:
  als könnte er dein Bänkchen und die Reihenfolge im Säckchen sehen, sodass
  eine Gewinnchance eine garantierte Untergrenze ist; und indem auch die
  eigenen Vorendspiele des Gegners gelöst werden, für bessere Entscheidungen
  und langsameres Lösen.

Bei den meisten Vorendspielen mit 1 oder 2 Steinen im Säckchen, und in
manchen Situationen, ist eine vollständige Lösung mit Endspielen von 3
Zügen machbar.

**Die Ergebnisse lesen**

- Die Züge sind danach gruppiert, wie tief sie gelöst wurden, und nach
  Gewinnchance geordnet. Jeder zeigt seine Siege, Unentschieden und
  Niederlagen über die Ziehungen.
- Klicke auf einen Zug, um seine Ziehungen zu sehen, in den Spalten des Tabs
  Endspiel: ein ausgefülltes S, U oder N (Sieg, Unentschieden oder
  Niederlage), wenn die Differenz der Ziehung exakt ist, oder ≈, wenn sie
  eine Schätzung ist, die gezogenen Steine, wie viele der möglichen
  Ziehungen so verlaufen (Anz), die Antwort des Gegners und ihre Punkte,
  wenn die Lösung die beste Zugfolge gefunden hat, die Enddifferenz (oder
  das Ergebnis), der Wert (wie viel Differenz das Endspiel der Ziehung
  gewinnt oder verliert) und die Tiefe, bis zu der gesucht wurde.
- Klicke auf eine Ziehung, um den Rest ihrer Zugfolge zu öffnen, ein Zug
  pro Zeile mit Differenz und Wert nach jedem, wie im Tab Endspiel, und wähle
  einen Zug, um das Brett danach zu sehen. Eine Ziehung, deren beste
  Zugfolge die Lösung nicht gefunden hat, wird beim Öffnen exakt gelöst, was
  einen Moment dauert: Ihre Zeile zeigt dann die exakte Differenz, die
  Antwort und ein ausgefülltes S, U oder N.
- Während sie läuft, zeigt die Tabelle **In Arbeit**, woran die Lösung
  gerade arbeitet.

**Differenz ignorieren** (anfangs eingeschaltet) lässt die Lösung nur nach
Siegen suchen, was viel schneller ist. Sie beweist dann nur, ob jede
Ziehung gewinnt, unentschieden ausgeht oder verliert, und mehr zeigt eine
Ziehung nicht, bis du sie öffnest. Schalte es aus, um jede Ziehung mit ihrer
Differenz zu lösen; das hilft in Partien, die nicht knapp sind, in denen
jeder Zug gewinnt oder jeder Zug verliert. Bei Endspielen, die nur wenige
Züge tief gehen (der Chip **Endspiele mit n Zügen**), können diese
Differenzen von den exakten abweichen, die das Öffnen einer Ziehung
ermittelt.

### Endspiel

Bei leerem Säckchen nimmt der Tab **Endspiel** den Platz von Sim ein und
löst das Endspiel: die beste Zugfolge beider Spieler bis zum Ende der
Partie.

- Jede Zugfolge nennt die Punkte ihres ersten Zugs, die **Differenz** am
  Ende der Zugfolge und den **Wert** (die Differenz, die der Spieler am Zug
  gewinnt).
- Der Buchstabe vor einem Zug ist sein Ergebnis für den Spieler am Zug: S für
  Sieg, U für Unentschieden, N für Niederlage. Ausgefüllt ist die Zugfolge für
  diese Tiefe vollständig gelöst. In einem Ring kann die Suche sie noch ändern.
  Ein gepunkteter Ring bedeutet, dass das Lösen angehalten ist, ein gepunktetes
  Quadrat, dass es aufgehört hat, bevor die Zugfolge gelöst war.
- **Tiefe** zeigt, wie viele Züge tief die Suche gegangen ist; sie wächst,
  während das Lösen weiterläuft.
- Klicke auf einen Zug, um seine Zugfolge zu öffnen, ein Zug pro Zeile, mit
  den Steinen, die auf dem Bänkchen dessen bleiben, der nicht ausgespielt
  hat. Klicke auf einen Zug, um ihn auf dem Brett zu sehen.
- **Angezeigte Zugfolgen** legt fest, wie viele Zugfolgen aufgelistet
  werden. Sobald die beste Zugfolge gefunden ist, arbeitet der Löser die
  anderen eine nach der anderen ab.

### Partieanalyse

**„Partie analysieren“** analysiert jeden Zug einer Partie und bewertet
jeden Zug.

**Wie Züge analysiert werden** (Einstellungen ▸ Analyse)

- Mit Steinen im Säckchen wird ein Zug so lange simuliert, wie du
  einstellst, standardmäßig spät in der Partie mit RLAMC.
- Ein Vorendspiel wird exakt gelöst, wenn das Säckchen höchstens so viele
  Steine hat, wie du einstellst, und mit mehr simuliert.
- Bei leerem Säckchen wird das Endspiel gelöst.
- Ein ungültiges Wort wird analysiert, als wäre es nach Anfechtung
  zurückgenommen worden.
- **Deine eigenen Analysen zählen.** Ein Zug, den du beim Durchgehen der
  Partie schon simuliert oder dessen Vorendspiel oder Endspiel du schon gelöst
  hast, wird nach deiner Analyse bewertet statt erneut analysiert, solange sie
  den gelegten Zug enthält (ob Spoiler verborgen sind oder nicht). Deine
  Simulation muss die Vorausschau haben, die Einstellungen ▸ Simulation
  festlegt, und deine Vorendspiel-Lösung muss, bei ausgeschaltetem „Differenz
  ignorieren“, bis zum Ende gelaufen sein. **Meine Simulationen
  wiederverwenden**, **Meine Vorendspiel-Lösungen wiederverwenden** und
  **Meine Endspiel-Lösungen wiederverwenden** schalten das für jede Art aus:
  „Partie analysieren“ analysiert diese Züge dann selbst, und seine Analyse
  ersetzt deine.

**Bewertungen** verwenden Macondos Skala, danach, wie viel Gewinnchance ein
Zug gegenüber dem besten gefundenen Zug verloren hat, von wenig nach viel:

| Bewertung | Bedeutung       |
| --------- | --------------- |
| ✓         | optimal         |
| ?!        | Ungenauigkeit   |
| ?         | Fehler          |
| ??        | Patzer          |

- **Eine schon entschiedene Partie.** Wenn das Säckchen noch mehr als ein
  Bänkchen voll Steine enthält und die Gewinnchance des besten Zugs fast 0 %
  oder 100 % ist, hat jeder Zug fast dieselbe Gewinnchance, sodass die
  verlorene Gewinnchance einen guten Zug nicht von einem schlechten
  unterscheiden kann. Dort entscheidet stattdessen die **verlorene Equity**
  die Bewertung: Ein Zug, der bis auf einen Bruchteil eines Punkts die
  Equity des besten Zugs behält, ist optimal, und je mehr Equity er
  aufgibt, desto schlechter seine Bewertung. Mit einem Bänkchen voll Steine
  oder weniger im Säckchen entscheidet wie gewohnt die Gewinnchance (und im
  Endspiel die Differenz).
- Im Endspiel ist ein Zug, der das Ergebnis ändert, ein Patzer: Er verliert
  100 % Gewinnchance, wenn ein Sieg zur Niederlage wird, 50 %, wenn ein Sieg
  zum Unentschieden oder ein Unentschieden zur Niederlage wird. Ein Zug, der
  das Ergebnis hält, wird nach den Punkten bewertet, die er kostet: auf der
  Skala der Gewinnchance mit 2,26 Punkten pro Prozent (unter 1 optimal, bis
  7 eine Ungenauigkeit, bis 16 ein Fehler, darüber ein Patzer), oder immer
  optimal, wenn **Endspiele bewerten nach** auf Sieg oder Niederlage steht.
  Der Bericht zeigt beides, die verlorene Gewinnchance und die verlorenen
  Punkte als verlorene Equity.
- Ein optimaler Zug, der nach einfacher statischer Equity 10 Punkte hinter
  dem besten lag, ist **! sehr gut**, und einer, der 20 Punkte dahinter lag,
  **!! brillant**.
- Ein **verpasstes Bingo** ist ein Zug, bei dem der beste Zug ein Bingo war,
  aber kein Bingo gelegt wurde.

**Summen.** Der Fuß des Verlaufs zeigt für jeden Spieler den
**Fehlerindex** (seine Ungenauigkeiten, Fehler und Patzer zusammengezählt,
wobei ein Patzer am meisten zählt), seine verlorene Gewinnchance und
verlorene Equity insgesamt und pro Zug sowie die Bingos, die er verpasst
hat. **Ausblenden** blendet sie aus.

**Gewinnchance-Grafik.** Unter den Summen verfolgt die Grafik die
Gewinnchance des ersten Spielers nach jedem Zug, schattiert in der Farbe
des Führenden, mit einem Punkt für jeden Fehler. Klicke auf einen Zug, um
zu ihm zu gehen.

**Einstellungen ▸ Verlauf ▸ Bewertungszeichen** zeigt die Bewertungen für
die analysierten Spieler (der Standard), für beide Spieler oder für keinen.

### Berichte und Übersichten

Jede Analyse wird als Bericht, `game.analysis.json`, neben der GCG-Datei
der Partie gespeichert (eine nie gespeicherte Partie behält ihren Bericht im
Datenordner der App). Öffnest du eine GCG-Datei mit Bericht, erscheinen ihre
Bewertungen, ohne dass etwas erneut läuft.

Ein **Tab Übersicht** zeigt den Bericht eines Spielers, für eine Partie oder
einen ganzen Durchlauf:

- **Summen**: Fehlerindex, verlorene Gewinnchance und Equity sowie verpasste
  Bingos, pro Partie und pro Zug.
- **Partien**: eine Zeile pro Partie. Klicke auf eine Partie, um ihre Züge
  und ihre Gewinnchance-Grafik zu sehen; klicke auf einen Zug, um das Brett,
  die ausstehenden Steine und die besten Züge zu sehen, und auf **Bei diesem
  Zug öffnen ›**, um die Partie dort zu öffnen.
- **Größte Fehler**, **Verpasste Bingos** und **Glanzzüge**, jeweils mit
  einem Link zu ihrem Zug.
- **Als Text kopieren** und **Als CSV kopieren** kopieren die Übersicht.
- **Analysieren ▸ Übersicht wieder öffnen** (Ctrl+Shift+T) holt eine
  Übersicht zurück, die du geschlossen hast.

### Gegen MAGPIE spielen

MAGPIE eröffnet aus dem Eröffnungsbuch der Wortliste, wenn es heruntergeladen
ist. Danach simuliert es, solange mehr als 4 Steine im Säckchen sind (oft
erschließt es vorher aus deinem letzten Zug dein Bänkchen), löst mit 1 bis 4
Steinen das Vorendspiel und löst das Endspiel, sobald das Säckchen leer ist.

- **Es entscheidet selbst, wie es sucht,** nach dem Säckchen, dem Punktstand und
  der Zeit, die es hat: wie viele Züge es wie tief simuliert, ob es dein
  Bänkchen erschließt und so weiter. Einstellungen ▸ Simulation ändert nicht,
  wie es spielt, bis auf die Gewichte und die Skala der Differenz des
  Gesamtnutzens, und Einstellungen ▸ Rückschluss auch nicht, bis auf die Spanne.
- **Was du wählen kannst** (Einstellungen ▸ Analyse ▸ Gegen MAGPIE spielen): ob
  es dein Bänkchen erschließt, dafür das Belief-Netz verwendet, aus dem
  Eröffnungsbuch legt und in seinen Simulationen RLAMC verwendet. Jedes davon
  steht auf **Automatisch**, **Ein** oder **Aus**. Das Belief-Netz errät dein
  Bänkchen auch im Vorendspiel.
- **Ohne Uhr** dauert jede Suche so lange wie bei „Partie analysieren“
  (Einstellungen ▸ Analyse). **MAGPIE durchsucht seine Züge ▸ Eigene
  Einstellungen** gibt ihm eigene Zeiten. Spät in der Partie dauern MAGPIEs
  Simulationen länger: wo die Methode von „Partie analysieren“ zu RLAMC wechselt
  oder wie es die eigenen Einstellungen sagen. Sie verwenden dann RLAMC, wenn es
  auf Automatisch steht. Steht es auf Ein, verwenden es alle Simulationen und
  dauern so lange.
- **Mit Uhr** teilt MAGPIE die Zeit für jeden Zug von seiner eigenen Uhr ein und
  rechnet die Zeitzugabe mit. Es hört früher auf, wenn kein anderer Zug mehr so
  viel besser sein kann, dass es darauf ankommt. RLAMC verwendet es nur, wenn
  das auf Ein steht.
- **Während es sucht,** sagt der MAGPIE-Tab im Bereich Engine auch, wie es
  seinen letzten Zug gewählt hat.
- **Ungültige Wörter.** Mit **Meine ungültigen Wörter zulassen** eingeschaltet
  entscheidet MAGPIE, ob es deine ungültigen Wörter anficht, und urteilt dabei
  nach den Steinen, die du gelegt hast; es lässt ein ungültiges Wort liegen,
  wenn ihm das mehr bringt. Schalte die Einstellung aus, und es ficht jedes
  ungültige Wort an.
- Der Bereich Notizen ist für deine eigenen Notizen zur Partie; sie werden
  nicht in der GCG-Datei gespeichert.

### Brettlayouts

**Einstellungen ▸ Brettlayouts** erstellt und ändert die Bretter, auf denen eine
Partie gespielt werden kann. Deine Layouts stehen links, nach dem
Standardlayout.

- **Eines beginnen:** Wähle das Standardbrett oder eines deiner Layouts zum
  Ändern, oder **+ Neues leeres Brett** für ein Brett aus einfachen Feldern.
- **Bemalen:** Wähle ein Feld (einfach, doppelter, dreifacher oder vierfacher
  Buchstabenwert, doppelter, dreifacher oder vierfacher Wortwert oder
  Sperrfeld) und klicke oder ziehe auf dem Brett. **Jeder Klick bemalt**
  bemalt auch die Spiegelbilder eines Felds. **Startfeld** verschiebt den ★,
  den der erste Zug bedecken muss. Rückgängig (Ctrl+Z) nimmt einen Strich
  zurück, und Leeren macht alle Felder einfach.
- **Mit der Tastatur:** Auf dem Brett bewegen die Pfeiltasten, die Leertaste
  malt, und 0 bis 8 wählen, womit gemalt wird.
- **Speichern:** Gib einen Namen ein (Buchstaben, Ziffern, - und \_) und
  klicke auf **Speichern**. Unter einem anderen Namen behält **Als neues
  speichern** auch das alte. Das Standardbrett lässt sich nicht ersetzen:
  Speichere deine Änderungen daran unter einem eigenen Namen.
- **Darauf spielen:** **Neue Partie darauf…**, oder wähle es als Brett in Neue
  Partie…. Neue Partien bleiben auf dem zuletzt gewählten Brett.

Auf ein Sperrfeld kommt kein Stein, und ein Wort endet dort wie am Rand des
Bretts.

MAGPIE kann nicht auf einem Brett spielen, auf dem ein einziger Zug einen Stein
mit mehr als 255 multiplizieren könnte, etwa mit sechs dreifachen Wortwerten
in einer Zeile. Beim Bemalen nennt der Editor die betroffenen Zeilen und
Spalten, und er speichert das Layout erst, wenn keine mehr darüber liegt. Ein
mit einer früheren Version gespeichertes Layout ist in der Liste mit ⚠
markiert: Entferne einige Bonusfelder und speichere es, oder lösche es.

Die GCG-Datei einer Partie nennt ihr Layout, enthält aber seine Felder nicht.
Änderst du ein Layout, öffnen sich seine gespeicherten Partien auf dem Brett,
wie es jetzt ist, und ihre Züge werden danach gewertet; löschst du es, öffnen
sie sich nicht, bis wieder ein Layout diesen Namen hat. Um eine solche Partie
auf einem anderen Computer zu öffnen, erstelle dort dasselbe Layout. Links zum
Teilen gibt es nur für das Standardbrett.

Auf dem Desktop sind Layouts Textdateien im Ordner `layouts` der App-Daten,
und sie bleiben erhalten, wenn du die heruntergeladenen Wortlisten entfernst.
Im Browser werden sie mit deinen Einstellungen aufbewahrt.

### Uhren

Partien gegen MAGPIE können mit Uhr gespielt werden (**Uhren** unter Neue
Partie, oder Einstellungen ▸ Analyse ▸ Gegen MAGPIE spielen ▸ Mit Uhr
spielen).

- **Startzeit**: wie viel Bedenkzeit jeder Spieler hat, in Minuten.
- **MAGPIE beginnt mit einer anderen Zeit** (standardmäßig aus): Hakst du
  es an, erscheint **MAGPIEs Startzeit**, um MAGPIE eine eigene Zeit zu
  geben. Eine der beiden Zeiten zu ändern, ändert nie die andere.
- **Inkrement**: Sekunden, die nach jedem Zug hinzukommen.
- **Zeitüberschreitung**: Ein Spieler, der seine Zeit überschreitet,
  verliert Punkte für jede angefangene Minute darüber, abgezogen am Ende der
  Partie, und wer weit genug überzieht, verliert die Partie. Die Zeitstrafe
  und wie viel Überschreitung zum Partieverlust führt, sind eigene
  Einstellungen; stell Letztere auf keins, damit verliert, wessen Uhr
  abläuft.

Die Uhren erscheinen unter den Punktständen und laufen, während der
jeweilige Spieler am Zug ist.

### Anfechtungsregeln

Jede Wortliste hat eine Standardregel: **Zugverlust (Double Challenge)**
für NWL und TWL, den **Anfechtungsbonus** für die übrigen. **Nur gültige
Wörter (Void)** (ungültige Wörter werden abgelehnt) ist die andere Wahl.
Stell die Regel unter Neue Partie oder Einstellungen ▸ Verlauf ein.

- Bei einer Regel mit **Bonus** klicke mit der rechten Maustaste auf einen
  Zug (oder drücke Ctrl+Y), um seinen Anfechtungsbonus zu erhöhen. Ein Klick
  auf den Bonus des ausgewählten Zugs nimmt ihn weg. Die Höhe des Bonus ist eine Einstellung.
- Bei **Double Challenge** klicke mit der rechten Maustaste auf einen Zug,
  um festzuhalten, dass der Anfechtende seinen Zug verloren hat. Tippe
  vorher das Bänkchen des Anfechtenden ein, denn der verlorene Zug
  übernimmt es.

### Nachschlagetabellen

Diese Dateien machen MAGPIE schneller, auf Kosten von mehr Speicherplatz
(außer den Bedeutungsdateien, die nur Bedeutungen liefern). Ihre Abzeichen
unter **Wortlisten** sind grün, wenn sie vorhanden sind, und ein Klick auf
ein fehlendes erstellt die Datei oder lädt sie herunter.

- **Wortkarte**: macht Zuggenerierung und Simulationen viel schneller, für
  etwas Speicherplatz. Wird standardmäßig automatisch erstellt.
- **Eröffnungsbuch**: vorab berechnete Simulationen erster Züge.
- **Bedeutungen** (Bed.): Wortbedeutungen, verwendet von der
  Anagrammsuche, dem Streaming-Modus und dem Brett (klicke auf einen
  gelegten Stein, um die Wörter zu sehen, die durch ihn gehen). CSW24, NWL23
  und WOW24 laden ihre auf dem Desktop automatisch herunter.

Das ⋯ am Ende der Zeile einer Wortliste listet ihre Dateien und deren Größe
auf, jede mit **Löschen**. **Wortliste aus Datei importieren…** erstellt
eine Wortliste aus einer Textdatei mit Wörtern.

### Anagrammsuche

**Partie ▸ Anagrammsuche…** (Ctrl+D) listet die Anagramme der Buchstaben
auf, die du tippst, in der Wortliste der Partie oder einer anderen, die du
wählst. ? oder . steht für einen Blanko.

- **Anagramme** verwenden jeden Buchstaben; **Subanagramme** verwenden zwei
  oder mehr, nach Länge gruppiert.
- Jedes Wort zeigt links seine Fronthooks und rechts seine Backhooks und
  seine Bedeutung. Punkte um ein Wort zeigen seine inneren Hooks (es bleibt
  ein Wort ohne seinen ersten oder letzten Buchstaben).
- Klicke auf ein Wort, um es nachzuschlagen.

### Buchstaben anderer Sprachen eingeben

Das Ä, Ö und Ü des Deutschen, das Ą, Ć, Ę, Ł, Ń, Ó, Ś, Ź und Ż des
Polnischen und das Ç des Katalanischen tippst du auf einer Tastatur, die
sie hat, einfach als sie selbst, auf dem Brett, im Bänkchen und im Zugfeld.

- **Die Steine des Katalanischen mit mehreren Buchstaben** haben eigene
  Tasten, dieselben wie auf Woogles: **Q** tippt QU, **W** tippt L·L, **Y**
  tippt NY und **K** tippt Ç. Das Katalanische hat keinen Stein Q, W, Y oder
  K, also geht nichts verloren, und Shift mit einer davon legt den Blanko
  als diesen Stein. Im Bänkchen und im Zugfeld kannst du den Stein auch
  ausschreiben (QU, NY, L·L) oder in eckige Klammern setzen ([NY]).
- **Ein Buchstabe, für den deine Tastatur keine Taste hat:** Steht der
  Pfeil des Bretts auf einem Feld, klicke unter dem Zugfeld (oder im
  Zen-Modus unter dem Bänkchen) auf **Buchstaben wählen…** und wähle ihn
  aus. Er wird wie ein getippter Buchstabe gelegt: als Stein des Bänkchens
  oder als dessen Blanko, wenn es keinen solchen Stein hat. Auch die eigenen
  Wege deines Systems, Akzente einzugeben, funktionieren<!--not-mac-->, etwa
  die Tottasten der Tastatur US-International (" und dann U für Ü)<!--/not-mac--><!--mac-->,
  etwa ⌥U und dann U für Ü, aber nicht das Akzentmenü durch Gedrückthalten
  einer Taste auf dem Brett<!--/mac-->.

Die Zeile unter dem Zugfeld listet die Tasten für die Wortliste der Partie
auf.

### Zen-Modus

Der **Zen-Modus** (Einstellungen ▸ Zen-Modus oder Ctrl+Shift+Z) zeigt nur das
Brett, das Bänkchen und die Punktstände, um eine Partie zu spielen oder
nachzuspielen, ohne dass sonst etwas zu sehen ist. **Zen verlassen** in der
Ecke, oder noch einmal Ctrl+Shift+Z, bringt alles so zurück, wie es war.

- Im Zen-Modus legt **Enter** den Zug, den du hingelegt hast, sofort.
- **Einstellungen ▸ Zen-Modus** wählt, was der Zen-Modus
  zeigt: die Punktstände, die Uhren, die Steine im Säckchen und den letzten
  Zug (anfangs eingeschaltet) sowie die Brettbeschriftung und die
  ausstehenden Steine (ausgeschaltet).
- **Zen-Modus in Partien gegen MAGPIE** startet jede Partie gegen MAGPIE im
  Zen-Modus.

### Streaming-Modus

Der Streaming-Modus (Desktop) schreibt Dateien für Stream-Overlays in einen
Ordner, während du eine Partie erfasst, die gerade gespielt wird. Öffne
**Einstellungen ▸ Streaming**, wähle einen
Ausgabeordner und schalte seinen Schalter ein. Ein Chip **Streaming** links
in der Statusleiste zeigt, dass er eingeschaltet ist; klicke darauf, um
diese Einstellungen zu öffnen. Den Ordner zu leeren, schaltet ihn aus.

**Wann er veröffentlicht.** **Nach jedem Speichern** (standardmäßig
eingeschaltet), **Nach jedem Übernehmen** und **Nach dem Festlegen des
Bänkchens**, was veröffentlicht, sobald du das Feld des Bänkchens verlässt,
nachdem du das Bänkchen des Zugs eingetippt hast, der zu legen ist. Beliebig
viele davon können gleichzeitig eingeschaltet sein. Nur die Dateien unten
werden geschrieben; die Partie selbst wird nur dort gespeichert, wo du sie
speicherst.

**Veröffentlicht:**

- die Punktstände, die ausstehenden Steine und ihre Anzahl
- der letzte Zug mit seiner Bedeutung (seine Koordinate so, wie WatchGCG sie
  schreibt, oder französisch, wenn französische Koordinaten eingeschaltet
  sind)
- die Blankos auf dem Brett
- die Statistiken jedes Spielers
- ein Bild des Bretts (`board.png` oder `.jpg`), das so aussieht wie in der
  App oder ein eigenes Aussehen hat (Einstellungen des Brettbilds)

**Alle paar Sekunden** (wie oft, ist eine Einstellung):

- die **Analysedatei**: die besten Züge der laufenden Simulation, des
  laufenden Vorendspiels oder Endspiels (sonst der angezeigten Analyse), mit
  einer Überschrift und Spalten, deren Formate du für jede der drei
  festlegst
- das **Ergebnisbild** (`results.png`): der angezeigte Tab der Engine, als
  Tabelle seiner besten Züge, im Aussehen des Brettbilds; wie viele Züge es
  zeigt und ob es die Folgezüge und die Zugfolgen des Endspiels zeigt, sind
  Einstellungen

**Einstellungen ▸ Streaming** legt außerdem den Namen jeder Datei und das
Format fest, in dem sie geschrieben wird, aus Feldern in geschweiften
Klammern; eine Datei, deren Name leer ist, wird nicht geschrieben. Die
Bedeutung des letzten Zugs stammt aus den Bedeutungen der Wortliste (ihr
Abzeichen **Bed.** unter Wortlisten).

### Tastenkürzel

**Hilfe ▸ Tastenkürzel** (Ctrl+/) listet jedes Tastenkürzel auf, und dort
änderst du sie auch.

- Klicke auf die Taste eines Kürzels und drücke dann die gewünschte
  Taste<!--not-mac-->, mit Ctrl oder Alt (oder eine Funktionstaste allein).
  Backspace lässt das Kürzel ohne Taste<!--/not-mac--><!--mac-->, mit ⌘, ⌃
  oder ⌥ (oder eine Funktionstaste allein). Delete lässt das Kürzel ohne
  Taste<!--/mac-->, und Escape behält die Taste, die es hatte.
- **Standard** neben einem Kürzel stellt seine erste Taste wieder her, und
  **Standardtasten** stellt die aller Kürzel wieder her.
- Die Menüs zeigen das Kürzel jedes Eintrags daneben.
