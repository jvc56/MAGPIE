# Ús de MAGPIEdx

MAGPIEdx és una aplicació d'anàlisi de jocs de paraules encreuades
construïda sobre el motor MAGPIE. Aquesta guia té dues parts:

- **Tasques habituals** explica pas a pas les coses que es fan més
  sovint.
- **Funcions** explica cada eina en detall: què fa, com llegir-ne els
  resultats i quins paràmetres de configuració hi compten.

A l'aplicació, **Ajuda ▸ Ús de MAGPIEdx** mostra aquesta guia. El seu
quadre de cerca llista les seccions que contenen totes les paraules que
escrius i les marca al text: Enter va a la següent, Shift+Enter a
l'anterior.

<!--
La guia parla de les tecles i els menús del sistema on s'executa. Escriu
les tecles com ho fa Windows (Ctrl+S, Ctrl+Shift+S, Ctrl+clic): en un Mac
l'aplicació les mostra com ho fa el Mac (⌘S, ⇧⌘S, ⌘-clic, i ⌃M per a les
dreceres en què el Mac fa servir la tecla Control), i els elements
Partida ▸ de la finestra que la barra de menús del Mac té a
Arxiu, com a tals. Posa un passatge que sigui per a un sol
sistema entre els comentaris "mac" i "/mac", o "not-mac" i "/not-mac"
(Windows, Linux i el web), com a sota; l'aplicació omet el de l'altre
(components/guide.rs).
-->

<!--mac-->
Els menús són a la barra de menús, a la part superior de la pantalla. El menú
**MAGPIEdx** té Quant a MAGPIE, Comprova si hi ha actualitzacions…,
Configuració… i Surt; **Arxiu** té Partida nova…, Obre un GCG…, Cerca una
partida de cross-tables…, Segueix una partida de Woogles…, Desa el GCG, Comparteix… i Contribueix…; **Mostra**
té Mode zen i Cerca d'anagrames…; **Analitza** té Analitza partides…, Analitza totes les
partides de totes les pestanyes…, Analitza la partida actual i Torna a obrir el resum;
**Ajuda** té Ús de
MAGPIEdx i Dreceres de teclat. **Configuració ▸ Aparença** vol dir MAGPIEdx ▸
Configuració… i després Aparença.
<!--/mac-->

---

## Tasques habituals

### Posada en marxa

1. Obre **Configuració ▸ Diccionaris** per veure els diccionaris, agrupats
   per llengua i amb les edicions més noves primer.
2. Fes clic al botó de baixada d'un diccionari per baixar-lo.
3. Fes clic al botó rodó que hi ha al costat del nom d'un diccionari
   baixat per fer-lo el teu **diccionari per defecte**. Les partides noves
   faran servir aquest diccionari per defecte, igual que les partides i
   les posicions que no indiquen cap diccionari propi.
4. Deixa activat **Crea els mapes de paraules automàticament**
   (Configuració ▸ Taules de consulta). La primera vegada que obres una
   partida amb un diccionari, MAGPIEdx en crea el mapa de paraules, que fa
   molt més ràpides la generació de jugades i les simulacions.

Quan MAGPIE-DATA publica una edició nova o correccions, la secció
Diccionaris mostra l'edició nova amb un botó de baixada, o un
**↻ Actualitza** de color ambre en un diccionari que ja tens. No es baixa
res fins que hi fas clic.

### Canviar la disposició

La finestra està formada per plafons: les puntuacions, l'Historial, el
Motor, el tauler i el faristol, les fitxes no vistes i les Notes. Per
defecte, MAGPIEdx tria la disposició de columnes que dona més espai al
tauler dins la teva finestra.

- **Moure un plafó:** arrossega'l per la nansa (⠿) de la cantonada i
  deixa'l anar on el vulguis.
- **Canviar la mida:** arrossega els separadors entre plafons.
- **Combinar o separar pestanyes:** arrossega una pestanya (Historial o
  Motor) pel nom. Deixa-la anar al costat d'un plafó per donar-li un
  requadre propi, o al mig de l'altre requadre per ajuntar-los.
- **Mida del text:** fes clic en un plafó i prem Ctrl+= o Ctrl+− (Ctrl+0
  la restableix). Al tauler, això canvia la mida de les lletres de les
  fitxes; al faristol, la de tota la fila.
- **Finestres estretes:** les columnes que no hi caben es pleguen en
  barres a les vores de la finestra. Fes clic al nom d'una barra per
  fer-la lliscar cap a fora, o a **Mantén oberta** per desplegar-la.
- **Amagar plafons:** Configuració ▸ Aparença té Amaga les notes i Amaga
  les fitxes no vistes.
- **Restablir la disposició:** Configuració ▸ Aparença ▸ **Restableix la
  disposició**.
- **Veure només la partida:** el mode zen (Ctrl+Shift+Z) ho amaga tot
  excepte el tauler, el faristol i les puntuacions. Consulta
  [Mode zen](#mode-zen).

### Començar o importar una partida

**Una partida nova.** Tria **Partida ▸ Partida nova…** (Ctrl+N), o Partida
nova en una pestanya nova… (Ctrl+Shift+N). Tria el diccionari, el tauler
(consulta [Disposicions de tauler](#disposicions-de-tauler)), la regla
d'impugnació, el contrincant (un altre jugador, o MAGPIE) i els noms dels
jugadors. Si la partida que es mostra té jugades que no has desat, es queda
a la seva pestanya i la partida nova s'obre en una altra.

**Un fitxer GCG.** Deixa anar fitxers GCG a qualsevol lloc de la
finestra, o tria **Partida ▸ Obre un GCG…** (Ctrl+O) i deixa anar els
fitxers a la seva zona de destinació o tria'ls. També pots enganxar text
GCG, un CGP o un enllaç compartit al quadre de sota. Si són diversos
fitxers, cadascun s'obre en una pestanya pròpia. Els fitxers que deixes
anar a la finestra s'obren com els fitxers del Finder (a sota).

A l'escriptori, els fitxers GCG també s'obren com ho fan els documents:
indica'ls quan inicies l'aplicació (`magpiedx game1.gcg game2.gcg`)<!--mac-->, o
obre'ls amb MAGPIEdx des del Finder (doble clic, Obre amb, o deixant-los
anar a la seva icona del Dock), tant si ja s'està executant com si no<!--/mac-->.
Cadascun s'obre en una pestanya nova al costat de la que es mostra, i les
partides que tenies obertes es mantenen, tret que la pestanya que es
mostra només contingui una partida nova sense cap jugada, que el primer
fitxer substitueix. Un fitxer que ja és obert en una pestanya, sense
canvis, mostra aquella pestanya.

**Des del quadre Carrega** de la barra superior, escriu o enganxa
qualsevol d'aquests elements i prem Enter o fes clic a **Carrega**
(Ctrl+Shift+Enter, o Ctrl+clic a Carrega, l'obre en una pestanya nova):

- l'identificador d'una partida de cross-tables (el seu número, com ara
  `62879`), o un enllaç a la partida:
  - la seva pàgina, `cross-tables.com/annotated/62879`, amb `www.` i
    `http://` o `https://` o sense. Un enllaç que acaba amb `#N`, com el
    de la pàgina quan avances per la partida, s'obre a la mateixa
    posició: després dels N primers esdeveniments de la partida, comptats
    com els compta cross-tables (cada jugada, canvi, passada, impugnació i
    els punts del faristol del final)
  - la pàgina antiga, `cross-tables.com/annotated.php?u=62879`
  - el seu GCG, com ara
    `us-central1-xt-firebase.cloudfunctions.net/annotatedGcg?id=62879`
- l'identificador d'una partida de Woogles (com ara `ebqzNXZoR5`) o el
  seu enllaç `woogles.io/game/…`. Un enllaç amb `?turn=N`, com els de
  Woogles quan avances per una partida, s'obre on ho fa Woogles: a
  l'inici del torn N de la partida, comptat com els compta Woogles (una
  jugada i la seva bonificació per impugnació, o l'última jugada i els
  punts per acabar, són un sol torn)
- l'URL de qualsevol fitxer GCG del web. Al navegador, això només
  funciona amb els llocs que deixen que altres llocs llegeixin els seus
  fitxers; si un no ho permet, baixa el fitxer i obre'l amb Obre un
  GCG….
- un CGP, que obre aquella posició
- un enllaç compartit de MAGPIE, que obre la posició o la partida que
  comparteix
- a l'escriptori, el camí d'un fitxer GCG o CGP del teu ordinador. Un
  fitxer amb diversos CGP, un per línia, els llista perquè en triïs un.

Una partida que el quadre baixa (una partida de cross-tables o de
Woogles, o l'URL d'un GCG) es busca mentre l'escrius o l'enganxes, i es
mostra sota el quadre quan es troba: els seus jugadors, i el que diu el
lloc d'on i quan es va jugar (l'esdeveniment, la ronda i la data d'una
partida de cross-tables; les puntuacions de rànquing dels
jugadors d'una partida de Woogles, el seu torneig o lliga i ronda, i el
dia que es va jugar), el seu diccionari i la seva puntuació, amb «de
moment» per a una partida de Woogles que encara s'està jugant.
Aquesta és la partida que obre Carrega: Enter, Carrega o un clic sobre la
partida (Ctrl+clic: en una pestanya nova) l'obren sense tornar-la a
baixar. Si no hi ha cap partida així, el quadre ho diu allà mateix.
Escape l'amaga fins que canvies el text.

En canvi, enganxa el text GCG d'una partida, o diversos CGP, al quadre
d'Obre un GCG….

**De la llista de cross-tables.** Tria **Partida ▸
Cerca una partida de cross-tables…** (Ctrl+U), o l'enllaç de sota el quadre
d'Obre un GCG…, per cercar entre les partides anotades a cross-tables. Primer
surten les pujades més recentment.

- **Jugador** i **Contrincant** accepten una part del nom, o un jugador triat
  dels noms que se suggereixen mentre escrius. **Paraula jugada** troba les
  partides on s'ha jugat una paraula de tres lletres o més, i **Diccionari** les
  d'un diccionari concret.
- Fes clic en una partida per obrir-la (Ctrl+clic: en una pestanya nova).
- Selecciona'n unes quantes, o **Selecciona-ho tot**, per obrir cadascuna en
  una pestanya pròpia, o per analitzar-les juntes com a [Analitzar moltes
  partides](#analitzar-moltes-partides-escriptori). Continuen seleccionades
  mentre en cerques d'altres.

**Pestanyes.** Cada partida té la seva pròpia pestanya a la barra
superior. Ctrl+Tab i Ctrl+Shift+Tab passen d'una a l'altra, i Ctrl+W en
tanca una, i abans pregunta si la partida té canvis no desats. En un
navegador, que es reserva aquestes tecles, són Alt+K, Alt+J i Alt+W. Les teves
pestanyes tornen quan reinicies l'aplicació.

### Anotar una partida

Anotar és introduir les jugades d'una partida, ja sigui després, a partir
d'un full d'anotació, o mentre es juga.

1. **Escriu el faristol.** Fes clic al llapis que hi ha al costat del
   faristol (Ctrl+R) i escriu fins a 7 fitxes; fes servir ? o . per a un
   escarràs. O prem Ctrl+Shift+R (les fletxes creuades) per agafar un faristol a
   l'atzar de les fitxes no vistes.
   El faristol és opcional, però sense ell només es registren com a
   faristol les fitxes jugades, i l'anàlisi de la partida no pot jutjar
   bé la jugada.
2. **Posa la jugada.** Fes clic a la casella inicial del tauler i escriu
   les lletres. Fes clic una altra vegada a la casella per anar en
   vertical en lloc d'horitzontal; Espai avança la fletxa i deixa una
   casella buida; Backspace desfà l'última fitxa. Shift amb una lletra
   juga l'escarràs com aquella lletra. Per a les lletres que el teu teclat
   no té, consulta **Escriure lletres d'altres llengües** a Funcions.
   També pots fer clic a fitxes del faristol i després a una casella: si
   en fas clic a diverses, es numeren, i cada casella on fas clic rep la
   següent.
3. **O canvia fitxes.** Fes clic a les fitxes del faristol que vols
   retornar, i després al botó ⇄ que ocupa el lloc del llapis mentre hi
   ha fitxes agafades (**Ctrl+X**).
   El canvi va a la llista Jugades, seleccionat; la informació emergent
   del botó diu què et quedes. Amb menys de 7 fitxes al sac, el botó
   està atenuat i ho indica. Des del teclat, Ctrl+X sense res agafat va
   al faristol; allà, escriu les lletres que vols retornar (o Espai sobre
   cada fitxa, Tab entre elles). Una lletra n'agafa una fitxa més cada
   vegada, i quan ja estan totes agafades les deixa anar, de manera que
   si la prems una vegada i una altra les vas recorrent. Backspace deixa
   anar l'última, Escape totes, i Enter o Ctrl+X les canvia. Escriure `ex IUV` o `-IUV` al quadre de jugada fa
   el mateix.
4. **Llista-la o confirma-la.** Enter afegeix la jugada a la llista
   Jugades i la selecciona. Si la pestanya Simulació és oberta amb una
   simulació, Enter selecciona la jugada a la llista de la simulació o, si no
   hi és, l'hi afegeix i torna a començar la simulació. **Ctrl+Enter** la confirma a la partida.
   Enter sobre una jugada de la llista Jugades o Simulació també la
   confirma, i Ctrl+T confirma la millor jugada.
5. **Mots no vàlids.** Una jugada que forma paraules que no són al
   diccionari pregunta si s'ha retirat per impugnació o s'ha quedat al
   tauler. La que s'ha quedat es marca amb `*`; la que s'ha retirat per
   impugnació es registra com la jugada i la seva retirada.
6. **Impugnacions.** Fes clic amb el botó dret a una jugada de
   l'Historial per donar-li una bonificació per impugnació, o, amb
   impugnació doble, per registrar el torn perdut de qui ha impugnat.
   Ctrl+Y fa una cosa o l'altra per a la jugada seleccionada o, si no n'hi
   ha cap, per a l'última jugada feta. Amb una regla de bonificació, el
   botó **+5** al costat del faristol afegeix la bonificació a la jugada
   seleccionada.
7. **Notes.** Escriu al plafó Notes per afegir una nota a la jugada que
   estàs a punt de confirmar o, si has tornat a un torn anterior, a la
   jugada que s'hi va fer. Escriu `$3` i prem Tab per escriure-hi la 3a
   jugada de la llista (també amb els seus punts, si actives Punts amb $3 a les
   notes a Configuració ▸ Aparença). **Ctrl+;** va a les
   notes, i Ctrl+Enter hi confirma la jugada. Les notes es desen al GCG.
8. **Desfer i copiar.** **Ctrl+Z** desfà l'últim canvi: una fitxa posada al
   tauler, una jugada, una bonificació per impugnació, una nota, un
   faristol o una partida substituïda per una altra. **Ctrl+C** copia la
   jugada seleccionada, com ara `13C HAT`.
9. **Excés de temps.** Quan la partida s'ha acabat,
   **Partida ▸ Penalitzacions per excés de temps…**, o un clic dret sobre un
   torn de l'Historial, resta punts a qui ha excedit el seu temps.

Mou-te endavant i enrere per la partida amb les fletxes que hi ha a
banda i banda del faristol, fent clic a les jugades de l'Historial, o amb
Ctrl+B i Ctrl+F (Ctrl+Home i Ctrl+End per a la primera i l'última
posició). Fes doble clic en una jugada de l'Historial per veure'n el torn
al Motor.

### Analitzar una posició

1. Ves al torn que vols estudiar i assegura't que el faristol està
   escrit.
2. Obre les pestanyes del plafó Motor:
   - **Jugades** (Ctrl+1) ordena totes les jugades per valoració
     estàtica. Consulta
     [Generació de jugades](#generació-de-jugades-pestanya-jugades).
   - **Simulació** (Ctrl+2, o Ctrl+M) simula les millors jugades.
     Consulta [Simulació](#simulació-pestanya-simulació).
   - **Deducció** (Ctrl+3, o Ctrl+L) dedueix què s'ha guardat el
     contrincant. Consulta [Deducció](#deducció-pestanya-deducció).
   - **Amenaces** (Ctrl+4) mostra les jugades possibles del contrincant
     que més puntuen. Consulta [Amenaces](#amenaces).
   - **Prefinal** (Ctrl+5, o Ctrl+E) resol el prefinal quan només queden
     unes quantes fitxes al sac. Consulta
     [Prefinal](#prefinal-pestanya-prefinal).
   - **Final** (Ctrl+5, o Ctrl+E) resol el final un cop el sac és buit, i
     ocupa el lloc de la pestanya Simulació. Consulta [Final](#final).
3. Per defecte, una pestanya comença l'anàlisi tota sola quan l'obres
   (ho pots desactivar a la configuració), un cop per torn.
   Repeteix la torna a executar, i la franja sota les jugades té els
   botons Pausa i Atura. Ctrl+P posa en pausa o reprèn l'anàlisi en curs.
4. **Canviar com analitza.** Cada pestanya té la seva pròpia
   configuració: els paràmetres més habituals d'aquella ordre són a la
   franja sota les jugades (els torns, les jugades i el límit de temps
   d'una simulació, per exemple) i la resta són a la seva secció de
   Configuració: Generació de jugades, Simulació, RLAMC, Deducció, i
   Final i prefinal. Perquè una pestanya no comenci sola, desactiva-hi el
   paràmetre **Simula quan s'obre la pestanya Simulació**, **Dedueix quan
   s'obre la pestanya Deducció**, **Resol quan s'obre la pestanya
   Prefinal** o **Resol quan s'obre la pestanya Final**; llavors la
   pestanya només mostra el botó Simula, Dedueix o Resol, perquè la
   comencis quan vulguis. Jugades i Amenaces són
   instantànies, i sempre s'omplen de seguida.
5. **Analitzar només algunes jugades.** Selecciona-les (clic, Ctrl+clic,
   Shift+clic o arrossegant) a Jugades o Simulació, i fes servir la barra
   que apareix:
   - **Simula** fa una simulació nova només d'aquestes jugades (a la
     pestanya Simulació, **Simula fins a** afegeix iteracions a cadascuna).
   - **Prefinal** resol el prefinal només sobre aquestes jugades, amb d'1
     a 4 fitxes al sac, o amb de 5 a 7 quan cadascuna en deixa 4 o menys
     al sac.
   - **Final** resol el final només sobre aquestes jugades, amb el sac
     buit.
6. **Editar les puntuacions manualment.** Fes clic en una puntuació del
   requadre de puntuació del jugador i escriu-ne una altra per veure com
   canvia una simulació, un final o un prefinal amb puntuacions
   diferents. ↺ torna a posar la puntuació real. Les puntuacions editades
   mai no canvien la partida en si.

Consulta [Funcions](#funcions) per saber com llegir cada pestanya.

### Analitzar una partida

1. Obre o introdueix la partida. Un torn només s'analitza quan la partida
   registra el faristol des del qual es va fer la jugada. MAGPIE analitza
   el faristol tal com està registrat: si només es van registrar les
   fitxes jugades (com fan alguns fitxers GCG amb els faristols del
   contrincant, i com fa MAGPIEdx quan confirmes una jugada sense escriure
   el faristol), només compara la jugada amb les jugades que formen
   aquelles fitxes, i la qualificació no té sentit. Escriu el faristol
   complet dels torns que t'interessen.
2. Tria **Analitza ▸ Analitza la partida actual**, i després els dos
   jugadors o només un. Ctrl+Shift+A l'analitza per als que has triat l'última
   vegada.
3. MAGPIEdx analitza cada torn en ordre: simulacions mentre el sac té
   fitxes, resolucions del prefinal a prop del final, i resolucions del
   final un cop el sac és buit. Mentrestant pots mirar altres torns.
4. **Canviar com analitza.** Configuració ▸ Anàlisi té la configuració pròpia
   de l'anàlisi de la partida: quant de temps simula cada torn, el seu mètode
   de simulació, quant de temps simula amb RLAMC, fins a quantes fitxes al sac
   resol el prefinal, quant de temps dedica a un prefinal i a un final, i com
   es qualifiquen els finals. Les simulacions prenen la resta de la
   configuració (torns, jugades, deducció) de Configuració ▸ Simulació.
   Consulta [Anàlisi de la partida](#anàlisi-de-la-partida).
5. A mesura que s'acaba cada torn, la seva jugada rep una qualificació a
   l'Historial (✓, ?!, ?, ??, ! o !!). Posa el punter sobre una
   qualificació per veure la millor jugada.
6. Quan acaba, el peu de l'Historial mostra els totals de cada jugador i
   un gràfic del % de victòria. **Obre ›** a la fila Anàlisi completa
   d'un jugador n'obre l'informe en una pestanya de Resum.

L'anàlisi es desa com un informe, `game.analysis.json`, al costat del GCG,
de manera que si tornes a obrir la partida se'n veuen les qualificacions
sense tornar a executar res. Consulta
[Anàlisi de la partida](#anàlisi-de-la-partida) per saber com es decideixen
les qualificacions.

### Analitzar moltes partides (escriptori)

1. Tria **Analitza ▸ Analitza partides…**. Per a les partides que ja tens
   obertes, tria **Analitza ▸ Analitza totes les partides de totes les pestanyes…** i ves al
   pas 3.
2. Deixa anar fitxers GCG o una carpeta a la zona de destinació, tria una
   carpeta o escriu un camí.
3. Tria **Els dos jugadors de cada partida**, o marca els noms d'un o més
   jugadors per analitzar només les seves jugades.
4. Les partides s'obren sota l'etiqueta d'una sèrie a la franja de
   pestanyes, amb una pestanya **Σ Resum** que s'omple a mesura que
   s'analitza cada partida.

El Resum és l'informe d'un jugador sobre totes les partides: els seus
totals, una fila per partida, tots els torns, els seus errors més grans,
els scrabbles que no va veure i les seves jugades brillants. Una partida
l'informe de la qual ja es va fer amb la mateixa configuració no es torna
a analitzar. Les partides s'analitzen amb la mateixa configuració que
l'anàlisi de la partida (Configuració ▸ Anàlisi). Consulta
[Informes i resums](#informes-i-resums).

### Jugar contra MAGPIE

1. Tria **Partida nova…**, i posa **Contrincant** a **MAGPIE**.
2. Tria qui juga primer, i a **Rellotges** si vols jugar **Amb control de
   temps**: el temps inicial per a tots dos (o, marcant **MAGPIE comença amb un
   temps diferent**, un de diferent per a MAGPIE, per donar avantatge a una de
   les dues bandes), i un increment opcional. Consulta [Rellotges](#rellotges).
   **MAGPIE fa servir** diu quant de temps cerca les seves jugades en una
   partida sense control de temps: tant com a la teva configuració de l'anàlisi,
   o segons una configuració pròpia, que es mostra allà mateix.
3. MAGPIE et reparteix el faristol. Posa la teva jugada al tauler i prem
   Ctrl+Enter (o Enter, i després Enter una altra vegada). Per canviar
   fitxes, agafa-les i prem el botó ⇄ (Ctrl+X), i després confirma, com a
   [Anotar una partida](#anotar-una-partida).
4. La cerca de MAGPIE es mostra a la pestanya MAGPIE del plafó Motor, amb
   el seu temps. **Juga ara** fa que jugui la millor jugada que ha trobat
   fins ara.
5. Per acabar la partida abans d'hora, fes clic a **Deixa de jugar** al
   peu de l'Historial. Llavors la partida es converteix en una partida
   normal que pots analitzar o editar, amb els faristols de MAGPIE a la
   vista, però ja no podràs continuar jugant.

Durant la partida, els faristols de MAGPIE queden amagats, i la pestanya
Jugades amaga la posició i la valoració de les jugades. Amb **Permet els meus
mots no vàlids** activat (per defecte), res no t'indica que una jugada és un
mot no vàlid: MAGPIE decideix si la impugna. L'espera, però, et pot
donar una pista: jutjar un mot no vàlid li pren fins a 5 segons, i una jugada
vàlida es col·loca de seguida.

MAGPIE decideix tot sol com cerca cada jugada. Sense control de temps, hi
dedica tant de temps com l'anàlisi de la partida a un torn. Per donar-li uns
temps propis, posa **MAGPIE fa servir**, a Partida nova, a **Configuració
pròpia** (a Configuració ▸ Anàlisi ▸ Jugar contra MAGPIE es diu **MAGPIE cerca
les seves jugades**).
Consulta [Jugar contra MAGPIE](#jugar-contra-magpie-1) per saber com tria
MAGPIE les seves jugades.

### Retransmetre una partida (escriptori)

El mode de retransmissió escriu fitxers per a una superposició de
retransmissió mentre anotes una partida, introduint-ne les jugades a
mesura que es fan (consulta [Anotar una partida](#anotar-una-partida)).

1. Obre **Configuració ▸ Retransmissió**.
2. Tria una carpeta de sortida, i després activa l'interruptor. Apareix
   una etiqueta **Retransmissió** a l'esquerra de la barra d'estat.
3. Tria quan es publica: **Després de cada desament** (per defecte),
   **Després de cada confirmació** i **Després de definir un faristol**.
4. Anota la partida com sempre. Cada vegada que publica, MAGPIEdx escriu
   les puntuacions, les fitxes no vistes, l'última jugada amb la seva
   definició, els escarrassos, les estadístiques dels jugadors i una
   imatge del tauler. Cada pocs segons també escriu el que està fent el
   motor, com a text i com a imatge dels resultats.

Configuració ▸ Retransmissió també defineix el nom i el format de cada
fitxer, les columnes del fitxer d'anàlisi, i l'aspecte i la mida de les
dues imatges. Consulta [Mode de retransmissió](#mode-de-retransmissió).

### Seguir una partida de Woogles (escriptori)

1. Tria **Partida ▸ Segueix una partida de Woogles…**.
2. Enganxa l'enllaç o l'identificador d'una partida i fes clic a
   **Segueix**, o tria'n una d'**En joc ara**, que llista primer les
   partides més fortes.
3. O fes clic a **Segueix la millor partida** per seguir la partida amb
   la suma de puntuacions de rànquing dels jugadors més alta. **Millor
   partida amb** la pot limitar a un sol diccionari.
4. Marca **Continua seguint la millor partida** per passar directament a
   la millor partida següent cada vegada que s'acabi la que segueixes.

La partida s'obre en una pestanya pròpia i s'actualitza a mesura que es
fan les jugades. Una etiqueta **En directe** a l'esquerra de la barra
d'estat indica el seguiment; si tornes a un torn anterior, t'ofereix els
torns nous, i × deixa de seguir-la. Pots analitzar una partida que
segueixes mentre es juga.

### Contribuir a birdtest (escriptori)

[Birdtest](https://birdtest.org) prova canvis a MAGPIE fent que molts
ordinadors juguin partides i analitzin posicions. El teu hi pot ajudar:

1. Tria **Partida ▸ Contribueix…**.
2. Enganxa la teva **Clau d'API**, si tens un compte de birdtest i vols que se
   t'atribueixi la feina. Deixa-la buida per contribuir de manera anònima.
3. Tria quants **Fils** li dones. Si no ho tries, es fan servir tots els de
   l'ordinador menys un, com per a l'anàlisi de MAGPIEdx. Dona-n'hi menys per
   deixar-ne més per a les teves anàlisis i altres programes.
4. Fes clic a **Comença a contribuir**.

MAGPIE fa les tasques de birdtest fins que l'aturis o surtis, i baixa el que
cada tasca necessita. Pots continuar fent servir MAGPIEdx. Una etiqueta
**Contribuint** a l'esquerra de la barra d'estat mostra que està activat;
fes-hi clic per veure la tasca, aturar-la o seguir la feina. En aturar-ho es
retorna la tasca inacabada.

**Segueix al tauler** mostra la feina en una pestanya pròpia:

- Les **partides** es juguen torn a torn, no més de pressa que **Segons per
  torn en seguir**. Quan MAGPIE juga partides llargues d'una en una, comences
  per la que s'està jugant: el tauler l'atrapa i després mostra cada jugada
  quan es fa.
- Les **parelles de partides** mostren la primera partida i després la segona,
  que es juga amb les mateixes fitxes i els llocs intercanviats. **Altra
  partida**, a la barra d'estat, passa de l'una a l'altra.
- Els **faristols d'obertura** mostren el faristol i després la millor jugada
  de MAGPIE, amb les seves cinc millors jugades a les Notes.

Quan una s'acaba, la següent que comença n'ocupa el lloc, de manera que veus
una part de la feina i no tota. Torna a un torn anterior i el tauler es queda
amb aquella partida fins que tornis a l'últim torn. × o tancar la pestanya
deixa de seguir, i abans et pregunta si la contribució ha de continuar. Les
partides en un diccionari que no tens instal·lat no es poden mostrar fins que
l'afegeixis a **Configuració ▸ Diccionaris**.

La teva clau es guarda en aquest ordinador a `contribute.txt`, a la carpeta
pròpia de l'aplicació, i només la pots llegir tu. No és entre la configuració
que escriu **Exporta la configuració…**. Per eliminar-la, buida la casella i torna a començar
a contribuir.

### Desar i compartir

- **Desa el GCG** (Ctrl+S) desa sobre el fitxer de la partida; **Desa el
  GCG com a…** (Ctrl+Shift+S) en demana un de nou. El títol de la finestra
  mostra \* mentre la partida té canvis no desats.
- **Partida ▸ Comparteix…** crea un enllaç a la posició que es mostra o a
  tota la partida, copia la posició com a CGP o la partida com a GCG, o
  desa el GCG. **Obre un enllaç…** obre un enllaç que algú t'ha compartit.

### Personalitzar MAGPIEdx

- **Configuració** (Ctrl+,) té tots els paràmetres, una secció cada
  vegada. El quadre de cerca de la capçalera troba qualsevol paràmetre pel
  nom o la descripció. **Exporta la configuració…** i **Importa la
  configuració…** porten la teva configuració a un altre ordinador.
  La configuració que la majoria de la gent no necessita canviar mai es mostra
  quan fas clic a **Mostra l'avançada**, sota la configuració d'una secció; **Mostra sempre la
  configuració avançada**, a dalt de tot, la deixa sempre a la vista. El quadre
  de cerca la troba igualment.
- **Ajuda ▸ Dreceres de teclat** (Ctrl+/) llista totes les dreceres i et
  permet canviar-les. Consulta [Dreceres de teclat](#dreceres-de-teclat).
- **Configuració ▸ Aparença** defineix el tema, les fitxes, els colors,
  les caselles de bonificació, els rètols del tauler, l'ordre del
  faristol i els tipus de lletra, i les **Coordenades**: Estàndard (8D
  horitzontal, D8 vertical: files numerades, columnes amb lletres) o
  Francesa (H4 horitzontal, 4H vertical: files amb lletres, columnes
  numerades). Automàtica, el valor per defecte, fa servir la Francesa
  per a les partides amb un diccionari francès. Les jugades es
  mostren, i s'escriuen al quadre Jugada i al filtre, en les coordenades
  que es mostren; les partides desades (GCG), les posicions (CGP) i els
  enllaços compartits sempre fan servir les estàndard.
- **Configuració ▸ Restabliment** torna a l'estat inicial el que marquis
  d'aquesta llista: la configuració, les partides i les pestanyes, les
  anàlisis guardades i (a l'escriptori) els diccionaris baixats.

### Estar al dia (escriptori)

MAGPIEdx comprova si hi ha una versió nova en iniciar-se quan
Configuració ▸ Sessió ho indica, i **Partida ▸
Comprova si hi ha actualitzacions…** ho comprova ara mateix. L'**Actualitza ara** del
bàner baixa l'instal·lador i l'obre, i **Novetats** mostra les notes de
la versió.

---

## Funcions

### Generació de jugades (pestanya Jugades)

La pestanya **Jugades** llista les millors jugades per al faristol, ordenades
per valoració estàtica: la puntuació de la jugada més el valor de les fitxes
que es queden (el seu romanent), ajustada per les taules d'ajust posicional
(PAT) del diccionari, que ponderen el que la jugada obre o tanca al tauler, i,
a prop del final de la partida, pels ajustos de prefinal. PAT està activat per
defecte per als diccionaris que tenen les taules, al tauler estàndard. Les
columnes són la posició (#), la jugada, la seva puntuació (Pts), el seu
romanent (Rom), el valor del romanent (VRom, amb el seu ajust per les fitxes
no vistes, si n'hi ha), l'ajust posicional (AjP), la seva valoració bruta
(Brut: la puntuació i el valor propi del romanent, sense ajust per les fitxes
no vistes ni AjP) i la seva valoració (Val). La puntuació, VRom i AjP sumen
Val, excepte qualsevol ajust d'obertura o de prefinal. Brut queda
amagada fins que la marques a **Columnes visibles** (Configuració ▸ Generació
de jugades). La pestanya Simulació també pot mostrar VRom, AjP, Brut i Val,
que amaga al principi; s'ometen en una
partida contra MAGPIE, que
amaga les valoracions, i al final, on l'ajust de final n'ocupa el lloc. Fes
clic a la capçalera d'una columna per ordenar per aquella columna, de més alt
a més baix; torna-hi a fer clic per invertir l'ordre.

**Ordenar les columnes.** Arrossega la capçalera d'una columna per moure-la:
una línia mostra on anirà, i Escapada la torna al seu lloc. Fes clic dret en
una capçalera per moure'n la columna a l'esquerra o a la dreta, o per
amagar-la. Amb el focus en una capçalera, ← i → en mouen la columna i Suprimir
l'amaga. Les llistes Jugades i Simulació comparteixen l'ordre, però cadascuna
mostra les seves columnes. La columna de la jugada es pot moure però sempre es
mostra, i les columnes de torns d'una simulació es mouen i s'amaguen juntes.
**Columnes visibles**, a **Configuració ▸ Generació de jugades** per a la llista
Jugades i a **Configuració ▸ Simulació** per a la llista Simulació, té una
casella per a cada columna, que torna a mostrar una columna amagada on era, i
pot amagar per separat les puntuacions (TnP) i les probabilitats d'scrabble
(TnS) dels torns. **Restableix les columnes**, que hi apareix quan canvies
alguna cosa, recupera l'ordre inicial i les columnes que la llista mostrava al
principi.

- **Jugades** defineix quantes jugades es llisten. Configuració ▸
  Generació de jugades pot llistar-ne un nombre diferent segons quantes
  fitxes hi ha al sac.
- **Afegeix la jugada** (o Enter al quadre Jugada) afegeix una jugada que
  escrius, a la posició que li correspon.
- **Buida la llista** buida la llista fins que fas **Genera** (Ctrl+G).
- **Filtre** (Ctrl+H) obre un quadre sobre la llista que només hi deixa
  les jugades que indiques, com fa `shmoves` a la línia d'ordres: una
  casella (`8D`, o `H4` en coordenades franceses) per a les jugades que
  hi comencen, les primeres lletres d'una paraula (`ZO`, incloses les
  lletres del tauler per on passa), les dues coses (`4K OY`), `-` per
  als canvis i les passades (`- OO` per als canvis de fitxes que
  comencen per OO), o un nombre (`5`) per a les primeres jugades.
  Funciona a Jugades, Simulació i les llistes Prefinal i Final, i està
  amagat fins que l'obres. Una línia sota el quadre diu què hi deixa, i
  Escape o **Esborra** el buida i l'amaga.
- Selecciona jugades i fes servir la barra que apareix per simular
  només aquestes jugades amb **Simula** (o resoldre'n el prefinal o el
  final amb **Prefinal** o **Final**, quan el sac ho permet), confirmar-ne
  una amb **Confirma**, o treure-les amb **Treu**.

La valoració estàtica és ràpida però no mira endavant. Fes servir una
simulació per comparar bé les millors jugades.

### Simulació (pestanya Simulació)

Una **simulació** juga cada candidata fins al final moltes vegades, uns
quants torns endavant, i mesura com funciona cadascuna. Els faristols del
contrincant es treuen del que la deducció diu que s'ha guardat (consulta
[Deduir primer](#simulació-pestanya-simulació) a sota), i de les fitxes no
vistes a l'atzar quan no hi ha res de què deduir o quan la deducció està
desactivada.

La simulació ordena les jugades per **utilitat combinada**, una barreja
ponderada de la probabilitat de guanyar i la diferència esperada (per
defecte, el % de victòria pesa el doble que la diferència). La diferència
s'escala de manera que cada punt de més compta menys com més gran és ja
la diferència. El % de victòria continua decidint la majoria
d'eleccions, mentre que la diferència separa jugades que el % de victòria no
pot distingir, com en una partida gairebé guanyada o perduda. Per defecte,
la taula llista les jugades en aquest ordre.

**Llegir la taula**

- **%V** i **ValS** són la probabilitat de victòria i la valoració mitjana
  de la jugada en les seves partides simulades. **Show the ± margins**
  (Configuració ▸ Simulació, desactivat al principi) posa al costat de cada
  valor el seu marge d'error, amb el nivell de confiança que s'hi defineix.
- **UC**, que es mostra quan està marcada a **Columnes visibles**
  (Configuració ▸ Simulació), és la utilitat combinada de la
  jugada, com a percentatge.
- **Ordena les jugades per** (Configuració ▸ Simulació) les llista per %
  de victòria o per valoració de la simulació. Fer clic a la capçalera d'una columna
  ordena per aquella columna.
- **Val** es pot mostrar de la mateixa manera. És la valoració abans de la
  simulació, com a la pestanya Jugades: assenyala'n una per veure com se suma.
- **Treu** (o Delete) treu de la llista les jugades seleccionades.
- **#** numera les jugades en l'ordre mostrat.
- **Igual que 13C OoN, 1 punt menys**, en lloc dels resultats d'una jugada:
  l'altra jugada posa les mateixes lletres a les mateixes caselles i deixa les
  mateixes fitxes al faristol, o sigui que aquesta no pot valer més. La
  simulació la descarta després d'unes quantes iteracions, i es queda al final
  sigui quin sigui l'ordre. Fes clic a la nota per anar a l'altra jugada.
- **Utilitat combinada: pes del % de victòria, pes de la diferència i
  escala de la diferència** (Configuració ▸ Simulació) defineixen la
  barreja. Un pes de la diferència de 0 ordena només pel % de victòria;
  l'escala de la diferència és la diferència, en punts, a la qual la
  diferència compta aproximadament tres quartes parts del seu pes.
- **Iter** és el nombre d'iteracions que ha tingut la jugada.
- **Torns.** Cada torn després de la jugada (T1 és la resposta del
  contrincant, T2 la teva jugada següent, i així successivament) té la
  puntuació mitjana i la probabilitat d'scrabble de qui juga en aquell
  moment. Els dos primers tenen columnes; Configuració ▸ Simulació
  defineix quants en tenen, o mostra tots els torns sota la jugada on facis
  clic.
- Un puntet marca la jugada que es va fer realment.

**Paràmetres sota la taula**

- **Torns:** quants torns mira endavant cada partida simulada.
- **Jugades:** quantes de les millors jugades se simulen.
- **Límit de temps:** en segons, o cap. Sense límit, la simulació s'atura
  tota sola quan està segura de quina és la millor jugada, o quan
  l'atures.
- **mín.:** el mínim d'iteracions que té una jugada abans que la simulació la
  pugui descartar.
- **Mètode:** com funciona la simulació, MC, LAMC o RLAMC. La configuració té el
  mètode per defecte i el mètode per a quan queden poques fitxes al sac. Consulta
  [Mètodes de simulació](#mètodes-de-simulació-mc-lamc-i-rlamc).

**Més**

- **Deduir primer.** Per defecte (**Dedueix primer el faristol del
  contrincant**, Configuració ▸ Simulació), una simulació primer dedueix
  el faristol del contrincant a partir de la seva última jugada, i en
  treu els faristols d'aquesta deducció. Fins llavors, la llista mostra
  les jugades que simularà, amb un 0%. La pestanya Deducció mostra
  llavors la mateixa deducció. No hi ha res a deduir a la primera jugada
  de la partida ni després que el contrincant hagi jugat totes les seves
  fitxes, i llavors els faristols són a l'atzar.
- **Simula fins a.** Selecciona jugades i fes clic a **Simula fins a**
  per simular cadascuna fins al nombre d'iteracions definit a
  Configuració ▸ Simulació ▸ Simula les jugades seleccionades fins a.
- **Mapa de calor.** Amb una jugada seleccionada, el tauler mostra on posen
  fitxes les seves partides simulades. **Torn** tria quin torn després de la
  jugada, i **Només scrabbles** compta només els scrabbles. **Percentatges**
  escriu a cada casella la seva part. Els colors són a
  Configuració ▸ Simulació.
- **Llibre d'obertures** (escriptori). Per a la primera jugada d'una
  partida, una simulació mostra resultats simulats per endavant quan el
  llibre d'obertures del diccionari està baixat (la insígnia **Llibre** a
  Diccionaris). **Simula igualment** fa una simulació nova.

### Mètodes de simulació: MC, LAMC i RLAMC

**Mètode**, sota la taula de la pestanya Simulació, tria com funciona una
simulació. El pots canviar quan vulguis:

- **MC** (Monte Carlo) és la simulació estàndard, i la que hi ha per defecte.
  Simula les millors jugades per valoració estàtica, i a les seves partides
  simulades cada jugador simplement fa la millor jugada per valoració
  estàtica.
- **LAMC** (Monte Carlo localment adaptatiu) cerca primer entre totes les
  jugades les que val la pena simular, i així pot trobar una bona jugada que
  la valoració estàtica posa massa avall per simular-la. Les seves partides
  simulades són les de MC.
- **RLAMC** (Monte Carlo localment adaptatiu recursiu) tria les jugades per
  simular com LAMC, i també fa que l'elecció de cada jugador dins d'una
  partida simulada sigui una petita cerca pròpia, feta des del punt de vista
  d'aquell jugador, només amb les fitxes que pot conèixer. Cap al final de la
  partida, la millor jugada estàtica sovint no és la correcta, de manera que
  les partides simulades de MC poden jutjar malament una candidata; RLAMC és
  més lent, però de mitjana els seus resultats són més fiables cap al final de
  la partida.

RLAMC és una funció nova i experimental amb molts paràmetres, els valors per
defecte dels quals estan ajustats per intentar donar el millor rendiment en
una varietat de posicions.

- **Configuració ▸ Simulació ▸ Mètode de simulació** posa el mètode per tu: un
  mètode **Per defecte**, i el mètode al qual es passa quan al sac hi ha un cert
  nombre de fitxes o menys (d'entrada MC tots dos, i 11 fitxes). RLAMC ajuda més
  amb poques fitxes al sac. Un mètode que triïs sota la taula es manté fins que
  la configuració en demana un altre, com quan el sac arriba a aquest nombre, o
  fins que tanques MAGPIEdx.
- **Temps:** RLAMC necessita més temps que els altres per estabilitzar-se: a la
  pestanya Simulació, dona-li un límit d'uns quants minuts, o cap. L'anàlisi de
  la partida té per a ell un límit de temps propi més llarg.
- **L'anàlisi de la partida** té el seu propi mètode (Configuració ▸ Anàlisi):
  d'entrada MC, i després RLAMC cap al final de la partida. **MAGPIE**, quan hi
  jugues, tria tot sol entre MC i LAMC. Consulta [Jugar contra
  MAGPIE](#jugar-contra-magpie-1).
- **Configuració ▸ RLAMC** té els paràmetres detallats, una columna per a
  cada nivell de cerca. La majoria de gent no els ha de canviar mai.

### Deducció (pestanya Deducció)

**Deducció** esbrina què s'ha guardat probablement el contrincant, a
partir de la jugada que acaba de fer. Busca tots els faristols que podia
tenir per als quals la seva jugada era una elecció raonable.

- La capçalera indica la jugada deduïda i quants faristols la podrien
  haver produït.
- **Lletres guardades** dona la probabilitat que cada lletra sigui al seu
  faristol, la seva probabilitat amb una robada a l'atzar, i la
  diferència (±). Fes clic a una capçalera per ordenar.
- La deducció necessita una jugada abans del torn de la qual deduir.
- **Dedueix quan s'obre la pestanya Deducció** (Configuració ▸
  Deducció, activat per defecte) es pot desactivar, i llavors la pestanya
  només mostra el botó Dedueix.
- Les simulacions fan servir la deducció per treure els faristols del
  contrincant, així que una bona deducció fa les simulacions més
  precises.
- **Dedueix amb la xarxa de creences** (Configuració ▸ Deducció, o l'interruptor
  **Xarxa de creences** de la pestanya; activat d'entrada) estima amb la
  xarxa de creences de Zeroberry, una versió en C de la xarxa d'int3/zeroberry
  de Jez Ng (pesos amb llicència MIT), en lloc de la deducció pròpia de MAGPIE.
  Els pesos, de NWL23, arriben amb les dades d'un diccionari anglès; en una
  partida sense ells la casella és grisa i diu per què. Una etiqueta al costat
  de la jugada diu qui ha fet l'estimació, i per què no s'ha fet servir la xarxa
  quan estava activada.
- Després d'un mot no vàlid retirat, la pestanya l'anomena i mostra les fitxes
  que ha ensenyat i que el contrincant encara té, dibuixades com a fitxes; els
  faristols posen aquestes fitxes plenes i les estimades com a lletres soles.
  Just després del mot no vàlid, no s'estima res de la resta del faristol: és
  una robada a l'atzar (la deducció pròpia de MAGPIE, amb la xarxa de creences
  desactivada, dedueix a partir del mot no vàlid com si s'hagués quedat al
  tauler, i ho diu). Un mot no vàlid que s'ha quedat al tauler s'anomena,
  perquè la deducció pròpia de MAGPIE el tracta com una jugada vàlida.

### Amenaces

**Amenaces** llista les jugades del contrincant que més puntuen amb les
fitxes que no veus. Cada amenaça es mostra al tauler amb el color del
contrincant. **Amenaces visibles** defineix quantes se'n
llisten.

Amb una jugada teva al tauler, posada o seleccionada en una altra pestanya,
les amenaces són les de després d'aquesta jugada, i el tauler la continua
mostrant.

### Prefinal (pestanya Prefinal)

El **prefinal** són els últims torns abans que el sac es buidi. Quan
només queden unes quantes fitxes al sac, la pestanya **Prefinal** apareix
al costat de Simulació i el resol: per a cada jugada candidata, prova
totes les robades possibles i resol cada final que en resulta. Amb unes
quantes fitxes més al sac, només resol les jugades que en deixen prou
poques.

Una resolució no sempre és exacta. Fins on arriba depèn de quantes fitxes
queden i de la seva configuració (Configuració ▸ Final i prefinal), i quan
calcular la resposta completa trigaria massa, fa aproximacions
raonables:

- **Profunditat dels finals** (3 torns per defecte): cada final després
  que el sac es buidi es cerca fins a aquest nombre de jugades de
  profunditat, i una línia que encara continua en aquell punt es juga
  fins al final amb les jugades que més puntuen, de manera que el seu
  resultat és una estimació. 0 cerca cada línia fins al final de la
  partida, cosa que és exacta però molt més lenta.
- **Límit de temps** (cap per defecte): sense límit, cada candidata es
  resol del tot. Amb límit, la resolució treballa per fases: primer jutja
  ràpidament cada jugada, després resol les millors cada vegada amb més
  profunditat, i sempre té una resposta de l'última fase que ha acabat.
- **Contrincant pessimista** i **Anticipació imbricada** (tots dos
  activats per defecte) trien com es modela el contrincant: com si
  pogués veure el teu faristol i l'ordre del sac, de manera que una
  probabilitat de victòria és un límit inferior garantit; i resolent
  també els prefinals propis del contrincant, per prendre millors
  decisions a canvi de resolucions més lentes.

Una resolució completa amb finals de 3 torns és viable per a la majoria
de prefinals amb 1 o 2 fitxes al sac, i en algunes altres situacions.

**Llegir els resultats**

- Les jugades s'agrupen segons la profunditat amb què s'han resolt i
  s'ordenen per % de victòria. Cadascuna mostra les seves victòries,
  empats i derrotes en totes les robades.
- Fes clic a una jugada per veure'n les robades, amb les columnes de la
  pestanya Final: V, E o D (victòria, empat o derrota) sobre fons ple quan
  la diferència de la robada és exacta o ≈ quan
  és una estimació, les fitxes robades, quantes de les robades possibles
  van per aquest camí (P), la resposta del contrincant i la seva
  puntuació quan la resolució ha trobat la millor línia, la diferència
  final (o el resultat), el valor (quanta diferència guanya o perd el
  final de la robada) i la profunditat fins a la qual s'ha cercat.
- Fes clic a una robada per obrir la resta de la seva línia, una jugada
  per fila amb la diferència i el valor després de cadascuna, com a la
  pestanya Final, i tria una jugada per veure el tauler després
  d'aquella jugada. Una robada la millor línia de la qual la resolució
  no ha trobat es resol exactament quan l'obres, cosa que triga una
  estona: llavors la seva fila mostra la diferència exacta, la resposta
  i V, E o D sobre fons ple.
- Mentre s'executa, la taula **En curs** mostra en què està treballant
  la resolució.

**Ignora la diferència** (activat d'entrada) fa que la resolució només
busqui victòries, cosa que és molt més ràpida. Llavors només demostra si
cada robada guanya, empata o perd, i això és tot el que mostra una robada
fins que l'obres. Desactiva-ho per resoldre la diferència de cada robada,
cosa que ajuda en partides que no estan ajustades, on totes les jugades
guanyen o totes perden. Amb finals de només unes quantes jugades de
profunditat (l'etiqueta **finals de *n* jugades**), aquestes diferències
poden ser diferents de les exactes, que es troben en obrir una robada.

### Final

Amb el sac buit, la pestanya **Final** ocupa el lloc de Simulació i
resol el final: la millor seqüència de jugades per a tots dos jugadors
fins al final de la partida.

- Cada línia dona la puntuació de la seva primera jugada, la
  **diferència** al final de la línia i el **valor** (la diferència que
  guanya el jugador que té el torn).
- La lletra davant d'una jugada és el seu resultat per al jugador que té
  el torn: V de victòria, E d'empat, D de derrota. Sobre fons ple, la línia
  està completament resolta per a aquella profunditat. Dins d'un anell, la
  cerca encara la pot canviar. Un anell de punts vol dir que la resolució
  està en pausa, i un quadrat de punts que s'ha aturat abans de resoldre la
  línia.
- **Profunditat** mostra fins a quantes jugades de profunditat ha arribat
  la cerca; augmenta a mesura que la resolució continua.
- Fes clic a una jugada per obrir-ne la línia, una fila per jugada, amb
  les fitxes que queden al faristol de qui no ha acabat. Fes clic a una
  jugada per veure-la al tauler.
- **Línies visibles** defineix quantes línies es llisten. Un cop trobada
  la millor línia, el resolutor treballa les altres una per una.

### Anàlisi de la partida

**L'anàlisi de la partida** analitza cada torn d'una partida i qualifica
cada jugada.

**Com s'analitzen els torns** (Configuració ▸ Anàlisi)

- Amb fitxes al sac, un torn se simula durant el temps que defineixis,
  amb RLAMC cap al final de la partida per defecte.
- Un prefinal es resol exactament quan el sac té tan poques fitxes com
  defineixis, i se simula si en té més.
- Amb el sac buit, es resol el final.
- Un mot no vàlid s'analitza com si s'hagués retirat per impugnació.
- **Les teves pròpies anàlisis compten.** Un torn que ja has simulat, o el
  prefinal o el final del qual ja has resolt, mentre recorries la partida, es
  qualifica amb la teva anàlisi en lloc de tornar-lo a analitzar, sempre que
  tingui la jugada feta (amb les jugades següents amagades o no). La teva
  simulació ha de ser amb els torns que defineix Configuració ▸ Simulació, i
  la teva resolució del prefinal, amb Ignora la diferència desactivat, ha
  d'haver arribat al final. **Reutilitza les meves simulacions**, **Reutilitza
  les meves resolucions de prefinal** i **Reutilitza les meves resolucions de
  final** ho desactiven per a cada tipus: llavors l'anàlisi de la partida
  analitza aquests torns ella mateixa, i la seva anàlisi substitueix la teva.

**Les qualificacions** fan servir l'escala de Macondo, segons quant % de
victòria ha perdut una jugada respecte a la millor jugada trobada, de
menys a més:

| Qualificació | Significat  |
| ------------ | ----------- |
| ✓            | òptima      |
| ?!           | imprecisió  |
| ?            | error       |
| ??           | errada greu |

- **Una partida ja decidida.** Quan el sac encara té més d'un faristol de
  fitxes i el % de victòria de la millor jugada és pràcticament del 0 % o
  del 100 %, totes les jugades tenen gairebé el mateix % de victòria, de
  manera que el % de victòria perdut no pot distingir una bona jugada
  d'una de dolenta. Llavors, el que decideix la qualificació és la
  **valoració perduda**: una jugada que conserva tota la valoració de la
  millor jugada excepte una fracció de punt és òptima, i com més
  valoració cedeix, pitjor és la seva qualificació. Amb un faristol o
  menys al sac, decideix el % de victòria (i, al final, la diferència),
  com sempre.
- En un final, una jugada que canvia el resultat és una errada greu:
  perd un 100 % de victòria si converteix una victòria en una derrota, i
  un 50 % si converteix una victòria en un empat o un empat en una
  derrota. La que manté el resultat es qualifica pels punts que costa:
  l'escala del % de victòria a 2,26 punts per cada 1 % (menys d'1,
  òptima; fins a 7, imprecisió; fins a 16, error; més, errada greu), o
  sempre òptima amb **Qualifica els finals per** posat a Victòria o
  derrota. L'informe mostra totes dues coses: el % de victòria perdut i
  els punts perduts com a valoració perduda.
- Una jugada òptima que, per simple valoració estàtica, quedava 10 punts
  per darrere de la millor és **! bona**, i una que en quedava 20 per
  darrere, **!! brillant**.
- Un **scrabble no vist** és un torn en què la millor jugada era un
  scrabble i no se'n va jugar cap.

**Totals.** El peu de l'Historial mostra l'**índex d'errors** de cada
jugador (les seves imprecisions, errors i errades greus comptats
conjuntament, amb les errades greus comptant més), el seu % de victòria i
la seva valoració perduts en total i per torn, i els scrabbles que no va
veure. **Amaga** els treu de la vista.

**Gràfic del % de victòria.** Sota els totals, el gràfic segueix el % de
victòria del primer jugador després de cada torn, ombrejat amb el color
de qui va al davant, amb un punt per a cada error. Fes clic a un torn per
anar-hi.

**Configuració ▸ Historial ▸ Marques de qualificació** mostra les
qualificacions per als jugadors analitzats (per defecte), per a tots dos
jugadors, o per a cap.

### Informes i resums

Cada anàlisi es desa com un informe, `game.analysis.json`, al costat del
GCG de la partida (una partida que mai no s'ha desat guarda el seu
informe a la carpeta de dades de l'aplicació). Si obres un GCG que té
informe, se'n veuen les qualificacions sense tornar a executar res.

Una **pestanya de Resum** mostra l'informe d'un jugador, per a una
partida o per a tota una sèrie:

- **Totals**: índex d'errors, % de victòria i valoració perduts, i
  scrabbles no vistos, per partida i per torn.
- **Partides**: una fila per partida. Fes clic a una partida per veure'n
  els torns i el gràfic del % de victòria; fes clic a un torn per veure
  el tauler, les fitxes no vistes i les millors jugades, i a **Obre en
  aquest torn ›** per obrir-hi la partida.
- **Errors més grans**, **scrabbles no vistos** i **jugades brillants**,
  cadascun amb un enllaç al seu torn.
- **Copia com a text** i **Copia com a CSV** copien el resum.
- **Analitza ▸ Torna a obrir el resum** (Ctrl+Shift+T) recupera un resum
  que has tancat.

### Jugar contra MAGPIE

MAGPIE obre amb el llibre d'obertures del diccionari, quan està baixat.
Després, simula mentre el sac té més de 4 fitxes (sovint dedueix primer el teu
faristol a partir de la teva última jugada), resol el prefinal quan en queden
d'1 a 4, i resol el final un cop el sac és buit.

- **Decideix tot sol com cerca,** segons el sac, la puntuació i el temps que té:
  quantes jugades simula i amb quina profunditat, si dedueix el teu faristol,
  etcètera. Configuració ▸ Simulació no canvia com juga, tret dels pesos i de
  l'escala de la diferència de la utilitat combinada, i Configuració ▸ Deducció
  tampoc, tret del marge.
- **El que pots triar** (Configuració ▸ Anàlisi ▸ Jugar contra MAGPIE) és si
  dedueix el teu faristol, si ho fa amb la xarxa de creences, si juga segons el
  llibre d'obertures i si fa servir RLAMC a les seves simulacions. Cada opció és
  a **Automàtic**, **Activat** o **Desactivat**. La xarxa de creences també
  endevina el teu faristol en el prefinal.
- **Sense control de temps**, cada cerca dura tant com les de l'anàlisi de la
  partida (Configuració ▸ Anàlisi). **MAGPIE cerca les seves jugades ▸
  Configuració pròpia** li dona uns temps propis. Cap al final de la partida,
  les simulacions de MAGPIE duren més: quan el mètode de l'anàlisi de la partida
  passa a RLAMC, o segons la configuració pròpia. Llavors fan servir RLAMC si és
  a Automàtic. Si és a Activat, totes les simulacions el fan servir i duren
  igual de temps.
- **Amb control de temps**, MAGPIE reparteix el temps de cada jugada a partir
  del seu propi rellotge, comptant-hi l'increment. S'atura abans quan cap altra
  jugada no pot ser prou millor perquè importi. Només fa servir RLAMC quan és a
  Activat.
- **Mentre cerca,** la pestanya MAGPIE del plafó Motor també diu com ha triat
  la seva última jugada.
- **Mots no vàlids.** Amb **Permet els meus mots no vàlids** activat, MAGPIE
  decideix si impugna els teus mots no vàlids, jutjant a partir de les fitxes
  que has jugat; deixa passar un mot no vàlid quan això li val més. Si
  desactives el paràmetre, impugna tots els mots no vàlids.
- El plafó Notes és per a les teves pròpies notes sobre la partida; no es
  desen al GCG.

### Disposicions de tauler

**Configuració ▸ Disposicions de tauler** crea i canvia els taulers on es pot
jugar una partida. Les teves disposicions són a la llista de l'esquerra,
després de l'estàndard.

- **Comença'n una:** tria el tauler estàndard o un dels teus per canviar-lo, o
  **+ Tauler en blanc nou** per a un tauler de caselles normals.
- **Pinta'l:** tria una casella (normal, doble, triple o quàdruple de lletra,
  doble, triple o quàdruple de paraula, o bloquejada) i fes clic o arrossega
  al tauler. **Cada clic pinta** també pinta les imatges simètriques d'una
  casella. **Casella de sortida** mou la ★, que la primera jugada ha de
  cobrir. Desfés (Ctrl+Z) retira un traç, i Esborra fa normals totes les
  caselles.
- **Amb el teclat:** al tauler, les fletxes mouen, l'espai pinta, i de 0 a 8
  tries què pintes.
- **Desa'l:** escriu un nom (lletres, xifres, - i \_) i fes clic a **Desa**.
  Amb un altre nom, **Desa com a nova** també conserva l'antiga. El tauler
  estàndard no es pot substituir: desa'n els canvis amb un nom propi.
- **Juga-hi:** **Partida nova amb aquest tauler…**, o tria'l com a Tauler a
  Partida nova…. Les partides noves es queden amb l'últim tauler triat.

En una casella bloquejada no hi va cap fitxa, i una paraula s'hi acaba com a
la vora del tauler.

MAGPIE no pot jugar en un tauler on una sola jugada podria multiplicar una
fitxa per més de 255, per exemple amb sis triples de paraula en una mateixa
fila. Mentre pintes, l'editor diu quines files i columnes se'n passen, i no
desa la disposició fins que no n'hi ha cap. Una disposició desada amb una
versió anterior surt marcada amb ⚠ a la llista: treu-li bonificacions i
desa-la, o suprimeix-la.

El GCG d'una partida anomena la seva disposició però no en conté les caselles.
Si canvies una disposició, les seves partides desades s'obren al tauler tal
com és ara, amb les jugades puntuades segons ell; si la suprimeixes, no
s'obriran fins que una disposició torni a tenir aquest nom. Per obrir una
partida així en un altre ordinador, crea-hi la mateixa disposició. Els
enllaços per compartir són només per al tauler estàndard.

A l'escriptori, les disposicions són fitxers de text a la carpeta `layouts` de
les dades de l'aplicació, i es conserven si elimines els diccionaris baixats.
En un navegador, es guarden amb la teva configuració.

### Rellotges

Les partides contra MAGPIE es poden jugar amb rellotge (**Rellotges** a
Partida nova, o Configuració ▸ Anàlisi ▸ Jugar contra MAGPIE ▸ Juga amb
rellotge).

- **Temps inicial**: quant de temps té cada jugador, en minuts.
- **MAGPIE comença amb un temps diferent** (desactivat per defecte):
  marca-ho i apareix **Temps inicial de MAGPIE**, per donar a MAGPIE un
  temps propi. Canviar un dels dos temps mai no canvia l'altre.
- **Increment**: segons que s'afegeixen després de cada jugada.
- **Temps extra**: un jugador que supera el seu temps perd punts per cada
  minut (o fracció) de temps extra, que es resten al final de la partida,
  i si se n'excedeix prou perd la partida. La penalització, i quant temps
  extra fa perdre, són paràmetres propis; posa aquest últim a cap per
  perdre tan bon punt el rellotge arriba a zero.

Els rellotges es mostren sota les puntuacions i corren durant el torn de
cada jugador.

### Regles d'impugnació

Cada diccionari té una regla per defecte: **impugnació doble** per a NWL
i TWL, la **bonificació per impugnació** per a la resta. **Sense
impugnació** (es rebutgen els mots no vàlids) és l'altra opció. Defineix
la regla a Partida nova o a Configuració ▸ Historial.

- Amb una regla de **bonificació**, fes clic amb el botó dret a una
  jugada (o prem Ctrl+Y) per afegir-ne a la bonificació per impugnació.
  Fes clic a la bonificació de la jugada seleccionada per treure-la.
  La mida de la bonificació és un paràmetre.
- Amb **impugnació doble**, fes clic amb el botó dret a una jugada per
  registrar que qui ha impugnat ha perdut el torn. Escriu primer el
  faristol de qui ha impugnat, ja que el torn perdut se l'emporta.

### Taules de consulta

Aquests fitxers fan MAGPIE més ràpid a canvi de més espai
d'emmagatzematge (excepte els fitxers de definicions, que només
proporcionen definicions). Les seves insígnies a **Diccionaris** són
verdes quan hi són, i si fas clic a una que falta, es crea o es baixa.

- **Mapa de paraules**: fa molt més ràpides la generació de jugades i les
  simulacions, a canvi d'una mica d'espai de disc. Es crea
  automàticament per defecte.
- **Llibre d'obertures**: simulacions precalculades de les primeres
  jugades.
- **Definicions** (Defs): definicions de paraules, que fan servir la Cerca
  d'anagrames, el mode de retransmissió i el tauler (fes clic a una fitxa
  jugada per veure les paraules que hi passen). CSW24, NWL23 i WOW24
  baixen les seves automàticament a l'escriptori.

El ⋯ al final de la fila d'un diccionari llista els seus fitxers i les
seves mides, cadascun amb **Suprimeix**. **Importa una llista de
paraules…** crea un diccionari a partir d'un fitxer de text amb paraules.

### Cerca d'anagrames

**Partida ▸ Cerca d'anagrames…** (Ctrl+D) llista els anagrames de les
lletres que escrius, amb el diccionari de la partida o un altre que
triïs. Fes servir ? o . per a un escarràs.

- Els **anagrames** fan servir totes les lletres; els **subanagrames** en
  fan servir dues o més, agrupats per llargada.
- Cada paraula mostra els seus ganxos anteriors a l'esquerra, i els seus
  ganxos posteriors i la definició a la dreta. Uns punts al voltant d'una
  paraula indiquen els seus ganxos interiors (continua sent una paraula
  sense la primera o l'última lletra).
- Fes clic a una paraula per consultar-la.

### Escriure lletres d'altres llengües

L'Ä, l'Ö i l'Ü de l'alemany, l'Ą, la Ć, l'Ę, la Ł, l'Ń, l'Ó, l'Ś, la Ź i
la Ż del polonès, i la Ç del català s'escriuen tal qual amb un teclat que
les tingui, al tauler, al faristol i al quadre de jugada.

- **Les fitxes del català de més d'una lletra** tenen tecles pròpies, les
  mateixes que a Woogles: **Q** escriu QU, **W** escriu L·L, **Y** escriu
  NY i **K** escriu Ç. El català no té cap fitxa Q, W, Y ni K, així que
  no es perd res, i Shift amb una d'aquestes tecles juga l'escarràs com
  aquella fitxa. Al faristol i al quadre de jugada també pots escriure la
  fitxa sencera (QU, NY, L·L) o posar-la entre claudàtors ([NY]).
- **Una lletra que el teu teclat no té:** amb la fletxa del tauler sobre
  una casella, fes clic a **Tria una lletra…** sota el quadre de jugada
  (o sota el faristol, en mode zen) i tria-la. Es col·loca com una lletra
  escrita: la fitxa del faristol, o el seu escarràs si no la té. Les
  maneres pròpies del teu sistema d'escriure accents també funcionen<!--not-mac-->,
  com les tecles mortes del teclat US-International (" i després U per a
  Ü)<!--/not-mac--><!--mac-->, com ⌥U i després U per a Ü, però no el menú
  d'accents que apareix en mantenir premuda una tecla al tauler<!--/mac-->.

La línia sota el quadre de jugada llista les tecles per al diccionari de
la partida.

### Mode zen

El **mode zen** (Configuració ▸ Mode zen, o Ctrl+Shift+Z) mostra només el
tauler, el faristol i les puntuacions, per jugar o reproduir una partida
sense res més a la vista. **Surt del zen**, a la cantonada, o
Ctrl+Shift+Z una altra vegada, ho torna a mostrar tot com estava.

- En mode zen, **Enter** juga de seguida la jugada que has posat.
- **Configuració ▸ Mode zen** tria què mostra el mode zen: les
  puntuacions, els rellotges, les fitxes al sac i l'última jugada
  (activats d'entrada), i els rètols del tauler i les fitxes no vistes
  (desactivats).
- **Mode zen a les partides contra MAGPIE** comença cada partida contra
  MAGPIE en mode zen.

### Mode de retransmissió

El mode de retransmissió (escriptori) escriu fitxers en una carpeta per a
superposicions de retransmissió, mentre anotes una partida a mesura que
es juga. Obre
**Configuració ▸ Retransmissió**, tria una carpeta de sortida i activa'n
l'interruptor. Una etiqueta **Retransmissió** a l'esquerra de la barra
d'estat indica que està activat; fes-hi clic per obrir aquesta
configuració. Si esborres la carpeta, es desactiva.

**Quan publica.** **Després de cada desament** (activat per defecte),
**Després de cada confirmació** i **Després de definir un faristol**, que
publica quan surts del quadre del faristol després d'escriure el faristol
del torn que s'ha de jugar. N'hi pot haver qualsevol activat alhora. Només
s'escriuen els fitxers de sota; la partida en si només es desa on la
desis tu.

**Es publica:**

- les puntuacions, les fitxes no vistes i quantes n'hi ha
- l'última jugada, amb la seva definició (la seva coordenada tal com
  l'escriu WatchGCG, o en francès amb les coordenades franceses activades)
- els escarrassos del tauler
- les estadístiques de cada jugador
- una imatge del tauler (`board.png`, o `.jpg`), amb l'aspecte que té a
  l'aplicació o amb un aspecte propi (paràmetres d'Imatge del tauler)

**Cada pocs segons** (la freqüència és un paràmetre):

- el **fitxer d'anàlisi**: les millors jugades de la simulació, el
  prefinal o el final en curs (si no, del que es mostra), amb una
  capçalera i unes columnes el format de les quals defineixes per a
  cadascun dels tres
- la **imatge dels resultats** (`results.png`): la pestanya del Motor que
  es mostra, com una taula de les seves millors jugades, amb l'aspecte de
  la imatge del tauler; quantes jugades mostra, i si mostra els torns i
  les línies del final, són paràmetres

**Configuració ▸ Retransmissió** també defineix el nom de cada fitxer i
el format amb què s'escriu, a partir de camps entre claus; un fitxer amb
el nom buit no s'escriu. La definició de l'última jugada surt de les
definicions del diccionari (la seva insígnia **Defs** a Diccionaris).

### Dreceres de teclat

**Ajuda ▸ Dreceres de teclat** (Ctrl+/) llista totes les dreceres, i és on
les pots canviar.

- Fes clic a la tecla d'una drecera i després prem la tecla que vulguis<!--not-mac-->, amb Ctrl o
  Alt (o una tecla de funció sola). Backspace deixa la drecera sense
  tecla<!--/not-mac--><!--mac-->, amb ⌘, ⌃ o ⌥ (o una tecla de funció sola). Delete
  deixa la drecera sense tecla<!--/mac-->, i Escape manté la tecla que tenia.
- **Per defecte**, al costat d'una drecera, en torna a posar la primera
  tecla, i **Tecles per defecte** torna a posar les de totes les
  dreceres.
- Els menús mostren la drecera de cada element al costat.
