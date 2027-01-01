# Jak korzystać z MAGPIEdx

MAGPIEdx to aplikacja do analizy partii gier słownych, zbudowana na
silniku MAGPIE. Ten przewodnik ma dwie części:

- **Krok po kroku** prowadzi kolejno przez to, co ludzie robią
  najczęściej.
- **Funkcje** szczegółowo objaśniają każde narzędzie: co robi, jak czytać
  jego wyniki i które ustawienia mają znaczenie.

W aplikacji ten przewodnik pokazuje **Pomoc ▸ Jak korzystać z MAGPIEdx**.
Jego pole wyszukiwania wyświetla sekcje zawierające każde wpisane słowo i
zaznacza je w tekście: Enter przechodzi do następnego wystąpienia,
Shift+Enter do poprzedniego.

<!--
Przewodnik mówi o klawiszach i menu systemu, na którym działa. Zapisuj
klawisze tak jak Windows (Ctrl+S, Ctrl+Shift+S, Ctrl+kliknięcie): na Macu
aplikacja pokazuje je tak jak Mac (⌘S, ⇧⌘S, ⌘-kliknięcie oraz ⌃M dla
skrótów, które Mac przypisuje klawiszowi Control), a pozycje Partia ▸ …
menu okna tak, jak występują w menu Plik na pasku menu Maca.
Fragment dotyczący tylko jednego systemu umieść między komentarzami "mac"
i "/mac" albo "not-mac" i "/not-mac" (Windows, Linux i wersja w
przeglądarce), jak poniżej; aplikacja pomija fragmenty drugiego systemu
(components/guide.rs).
-->

<!--mac-->
Menu znajdują się na pasku menu u góry ekranu. Menu **MAGPIEdx** zawiera O
programie MAGPIE, Sprawdź uaktualnienia…, Ustawienia… i Zakończ MAGPIEdx;
**Plik** zawiera Nowa partia…, Otwórz GCG…, Znajdź partię z
cross-tables…, Obserwuj partię z Woogles…,
Zachowaj GCG, Udostępnij… i Wspomóż…; **Widok** zawiera Tryb zen i
Wyszukiwanie anagramów…; **Analizuj** zawiera Analizuj partie…, Analizuj wszystkie
partie ze wszystkich kart…, Analizuj bieżącą partię i Otwórz ponownie podsumowanie; **Pomoc** zawiera Jak korzystać z MAGPIEdx i Skróty
klawiszowe. **Ustawienia ▸ Wygląd** oznacza MAGPIEdx ▸ Ustawienia…, a
następnie Wygląd.
<!--/mac-->

---

## Krok po kroku

### Pierwsza konfiguracja

1. Otwórz **Ustawienia ▸ Słowniki**, aby zobaczyć słowniki, pogrupowane
   według języka, z najnowszymi wydaniami na początku.
2. Kliknij przycisk pobierania przy słowniku, aby go pobrać.
3. Kliknij okrągły przycisk obok nazwy pobranego słownika, aby ustawić go
   jako **domyślny słownik**. Nowe partie domyślnie używają tego
   słownika, podobnie jak partie i pozycje, które nie określają własnego
   słownika.
4. Pozostaw włączoną opcję **Buduj mapy słów automatycznie** (Ustawienia ▸
   Tabele pomocnicze). Gdy po raz pierwszy otworzysz partię w danym
   słowniku, MAGPIEdx zbuduje jego mapę słów, która znacznie przyspiesza
   generowanie ruchów i symulacje.

Gdy MAGPIE-DATA opublikuje nowe wydanie lub poprawki, sekcja Słowniki
pokazuje nowe wydanie z przyciskiem pobierania albo bursztynowy przycisk
**↻ Aktualizuj** przy słowniku, który już masz. Nic nie jest pobierane,
dopóki nie klikniesz.

### Zmiana układu okna

Okno składa się z paneli: wyników, Historii, Silnika, planszy ze
stojakiem, niewidocznych płytek i Notatek. Domyślnie MAGPIEdx wybiera
taki układ kolumn, który daje planszy najwięcej miejsca w Twoim oknie.

- **Przenoszenie panelu:** przeciągnij go za uchwyt (⠿) w rogu i upuść
  tam, gdzie chcesz.
- **Zmiana rozmiaru:** przeciągaj separatory między panelami.
- **Łączenie i rozdzielanie kart:** przeciągnij kartę (Historia lub
  Silnik) za jej nazwę. Upuść ją obok panelu, aby dostała własne pole,
  albo na środek drugiego pola, aby je połączyć.
- **Rozmiar tekstu:** kliknij w panelu, a potem naciśnij Ctrl+= lub
  Ctrl+− (Ctrl+0 przywraca rozmiar). Na planszy zmienia to rozmiar liter
  na płytkach, a na stojaku – całego rzędu.
- **Wąskie okna:** kolumny, które się nie mieszczą, zwijają się w paski
  przy krawędziach okna. Kliknij nazwę paska, aby go wysunąć, albo
  **Pozostaw otwartą**, aby go rozwinąć.
- **Ukrywanie paneli:** w Ustawienia ▸ Wygląd są opcje Ukryj notatki i
  Ukryj niewidoczne płytki.
- **Resetowanie układu:** Ustawienia ▸ Wygląd ▸ **Resetuj układ**.
- **Tylko partia:** tryb zen (Ctrl+Shift+Z) ukrywa wszystko oprócz
  planszy, stojaka i wyników. Zobacz [Tryb zen](#tryb-zen).

### Nowa partia lub import partii

**Nowa partia.** Wybierz **Partia ▸ Nowa partia…** (Ctrl+N) lub Nowa partia
w nowej karcie… (Ctrl+Shift+N). Wybierz słownik, planszę (zobacz [Układy
planszy](#układy-planszy)), zasadę sprawdzania, przeciwnika (innego gracza lub
MAGPIE) i imiona graczy. Jeśli wyświetlana partia ma niezapisane ruchy,
pozostaje w swojej karcie, a nowa partia otwiera się w innej.

**Plik GCG.** Upuść pliki GCG w dowolnym miejscu okna albo wybierz
**Partia ▸ Otwórz GCG…** (Ctrl+O) i upuść pliki na jego pole
upuszczania lub je wybierz. Do pola pod nim możesz też wkleić tekst GCG,
CGP albo link udostępniania. Kilka plików otwiera się w osobnych kartach.
Pliki upuszczone na okno otwierają się tak jak pliki z Findera (poniżej).

Na komputerze pliki GCG otwierają się też tak jak dokumenty: podaj je
przy uruchamianiu aplikacji (`magpiedx game1.gcg game2.gcg`)<!--mac--> albo
otwórz je w MAGPIEdx z Findera (dwukrotne kliknięcie, Otwórz za pomocą
albo upuszczenie na ikonę w Docku), niezależnie od tego, czy aplikacja
już działa<!--/mac-->. Każdy otwiera się w nowej karcie obok wyświetlanej, a
otwarte wcześniej partie pozostają, chyba że wyświetlana karta zawiera
tylko nową partię bez żadnego ruchu – wtedy zastępuje ją pierwszy plik.
Plik już otwarty w karcie, bez zmian, pokazuje tę kartę.

**Z pola wczytywania** na górnym pasku: wpisz lub wklej dowolną z
poniższych rzeczy i naciśnij Enter albo kliknij **Wczytaj**
(Ctrl+Shift+Enter lub Ctrl+kliknięcie na Wczytaj otwiera ją w nowej
karcie):

- identyfikator partii z cross-tables (jej numer, np. `62879`) albo link
  do niej:
  - jej strona, `cross-tables.com/annotated/62879`, z `www.` lub bez oraz
    z `http://` lub `https://` lub bez. Link zakończony na `#N`, jaki ma
    strona, gdy przechodzisz przez partię, otwiera tę samą pozycję: po
    pierwszych N zdarzeniach partii, liczonych tak, jak liczy je
    cross-tables (każdy ruch, wymiana, pauza, sprawdzenie i punkty za
    stojak na końcu)
  - stara strona, `cross-tables.com/annotated.php?u=62879`
  - jej plik GCG, np.
    `us-central1-xt-firebase.cloudfunctions.net/annotatedGcg?id=62879`
- identyfikator partii z Woogles (np. `ebqzNXZoR5`) albo jej link
  `woogles.io/game/…`. Link z `?turn=N`, jakie ma Woogles, gdy
  przechodzisz przez partię, otwiera się tam, gdzie Woogles: na początku
  N-tej kolejki partii, liczonej tak, jak liczy je Woogles (ruch i jego
  premia za sprawdzenie albo ostatni ruch i punkty za wyjście to jedna
  kolejka)
- adres URL dowolnego pliku GCG w sieci. W przeglądarce działa to tylko
  dla witryn, które pozwalają innym witrynom odczytywać swoje pliki; jeśli
  witryna na to nie pozwala, pobierz plik i otwórz go przez Otwórz GCG….
- CGP, który otwiera tę jedną pozycję
- link udostępniania MAGPIE, który otwiera udostępnioną pozycję lub
  partię
- na komputerze: ścieżka do pliku GCG lub CGP na Twoim komputerze. Plik z
  kilkoma CGP, po jednym w wierszu, wyświetla je do wyboru.

Partia, którą pole pobiera (partia z cross-tables lub Woogles albo adres
URL pliku GCG), jest wyszukiwana już podczas wpisywania lub wklejania i
po znalezieniu pojawia się pod polem: jej gracze i to, co witryna podaje o
miejscu i czasie partii (dla partii z cross-tables: turniej, runda i
data; dla partii z Woogles: rankingi graczy, turniej lub
liga i runda oraz dzień partii), jej słownik i wynik, z dopiskiem „na
razie” dla partii z Woogles, która wciąż trwa.
To tę partię otwiera Wczytaj: Enter, Wczytaj lub kliknięcie jej
(Ctrl+kliknięcie: w nowej karcie) otwiera ją bez ponownego pobierania.
Jeśli takiej partii nie ma, pole informuje o tym w tym samym miejscu.
Escape ukrywa ten podgląd, dopóki nie zmienisz tekstu.

Tekst GCG partii albo kilka CGP wklej zamiast tego do pola okna Otwórz
GCG….

**Z listy cross-tables.** Wybierz **Partia ▸ Znajdź partię z cross-tables…**
(Ctrl+U) albo link pod polem okna Otwórz GCG…, aby przeszukać partie zapisane w
cross-tables. Ostatnio przesłane są na początku.

- **Gracz** i **Przeciwnik** przyjmują część nazwiska albo gracza wybranego z
  nazwisk podpowiadanych podczas pisania. **Ułożone słowo** znajduje partie, w
  których ułożono słowo o co najmniej trzech literach, a **Słownik** partie z
  danym słownikiem.
- Kliknij partię, aby ją otworzyć (Ctrl+kliknięcie: w nowej karcie).
- Zaznacz kilka lub **Zaznacz wszystkie**, aby otworzyć każdą w osobnej karcie
  albo analizować je razem, jak w [Analizowanie wielu
  partii](#analizowanie-wielu-partii-na-komputerze). Pozostają zaznaczone, gdy
  szukasz innych.

**Karty.** Każda partia ma własną kartę na górnym pasku. Ctrl+Tab i
Ctrl+Shift+Tab przełączają między nimi, a Ctrl+W zamyka kartę, najpierw
pytając, jeśli partia ma niezapisane zmiany. W przeglądarce, która
zachowuje te klawisze dla siebie, są to Alt+K, Alt+J i Alt+W. Karty wracają po ponownym
uruchomieniu.

### Wprowadzanie partii

Wprowadzanie partii to wpisywanie jej ruchów, czy to z karty zapisu po
partii, czy na bieżąco w trakcie gry.

1. **Wpisz stojak.** Kliknij ołówek obok stojaka (Ctrl+R) i wpisz do 7
   płytek; blank oznacz jako ? lub . (kropkę). Albo naciśnij
   Ctrl+Shift+R (skrzyżowane strzałki), aby wylosować stojak z niewidocznych płytek.
   Stojak jest opcjonalny, ale bez niego jako stojak zapisywane są tylko
   położone płytki, a „Analizuj partię” nie może rzetelnie ocenić ruchu.
2. **Połóż ruch.** Kliknij pole startowe na planszy i wpisz litery.
   Kliknij to pole ponownie, aby iść w pionie zamiast w poziomie; Spacja
   przesuwa strzałkę dalej, zostawiając puste pole; Backspace cofa
   ostatnią płytkę. Shift z literą kładzie blank jako tę literę. Litery,
   dla których Twoja klawiatura nie ma klawisza, opisuje sekcja
   **Wpisywanie liter innych języków** w części Funkcje. Płytki można też
   klikać na stojaku, a potem na polu: kliknij kilka, a zostaną
   ponumerowane, i każde kliknięte pole przyjmie następną.
3. **Albo wymień.** Kliknij płytki ze stojaka do wymiany, a potem
   przycisk ⇄, który pojawia się w miejscu ołówka, gdy płytki są wybrane
   (**Ctrl+X**). Wymiana trafia na listę Ruchy, zaznaczona; podpowiedź
   przycisku mówi, co zostaje. Gdy w worku jest mniej niż 7 płytek,
   przycisk jest wyszarzony i to wyjaśnia. Z klawiatury:
   Ctrl+X, gdy nic nie jest wybrane, przechodzi do stojaka; tam wpisz
   litery do wymiany (albo Spacja na każdej płytce, Tab między nimi).
   Litera za każdym razem wybiera kolejną swoją płytkę, a gdy wszystkie są
   wybrane, zwalnia je, więc naciskanie jej raz po raz przełącza między
   nimi. Backspace zwalnia ostatnią, Escape wszystkie, a Enter lub Ctrl+X
   je wymienia. Wpisanie `ex IUV` lub `-IUV` w polu ruchu robi to samo.
4. **Dodaj go do listy lub zatwierdź.** Enter dodaje ruch do listy Ruchy
   i go zaznacza. Gdy otwarta jest karta Symulacja z symulacją, Enter zaznacza
   ruch na jej liście, a jeśli go tam nie ma, dodaje go i uruchamia symulację od
   nowa. **Ctrl+Enter** zatwierdza go w partii. Enter na ruchu z
   listy Ruchy lub Symulacja również go zatwierdza, a Ctrl+T zatwierdza
   najlepszy ruch.
5. **Kity.** Ruch tworzący słowa spoza słownika wywołuje pytanie, czy
   został zdjęty po sprawdzeniu, czy pozostał na planszy. Ruch, który
   pozostał, jest oznaczany `*`; zdjęty po sprawdzeniu jest zapisywany
   jako ruch i jego wycofanie.
6. **Sprawdzenia.** Kliknij prawym przyciskiem ruch w Historii, aby dodać
   mu premię za sprawdzenie, albo – przy sprawdzaniu z utratą kolejki –
   aby zapisać stratę kolejki sprawdzającego. Ctrl+Y robi to dla
   zaznaczonego ruchu, a gdy żaden nie jest zaznaczony – dla ostatniego
   wykonanego ruchu. Przy zasadzie z premią przycisk **+5** obok stojaka
   dodaje premię do wybranego ruchu.
7. **Notatki.** Pisz w panelu Notatki, aby dołączyć notatkę do ruchu,
   który zaraz zatwierdzisz, albo – po powrocie do wcześniejszej kolejki –
   do ruchu, który tam wykonano. Wpisz `$3` i naciśnij Tab, aby wstawić
   3. ruch z listy (także z punktami, jeśli włączysz Punkty przy $3 w
   notatkach w Ustawienia ▸ Wygląd). **Ctrl+;** przechodzi do
   notatek, a Ctrl+Enter zatwierdza tam ruch. Notatki są zapisywane w pliku GCG.
8. **Cofanie i kopiowanie.** **Ctrl+Z** cofa ostatnią zmianę: płytkę
   położoną na planszy, ruch, premię za sprawdzenie, notatkę, stojak lub
   partię zastąpioną inną. **Ctrl+C** kopiuje zaznaczony ruch, na przykład
   `13C HAT`.
9. **Przekroczenie czasu.** Po zakończeniu partii
   **Partia ▸ Kary za przekroczenie czasu…** albo kliknięcie prawym
   przyciskiem kolejki w Historii odejmuje punkty graczowi, który przekroczył
   czas.

Poruszaj się po partii strzałkami po obu stronach stojaka, klikając ruchy
w Historii albo skrótami Ctrl+B i Ctrl+F (Ctrl+Home i Ctrl+End
przechodzą do pierwszej i ostatniej pozycji). Kliknij dwukrotnie ruch w
Historii, aby zobaczyć jego kolejkę w Silniku.

### Analizowanie pozycji

1. Przejdź do kolejki, którą chcesz zbadać, i upewnij się, że stojak jest
   wpisany.
2. Otwórz karty panelu Silnik:
   - **Ruchy** (Ctrl+1) szereguje wszystkie ruchy według oceny
     statycznej. Zobacz [Generowanie ruchów](#generowanie-ruchów-ruchy).
   - **Symulacja** (Ctrl+2 lub Ctrl+M) symuluje najlepsze ruchy. Zobacz
     [Symulacja](#symulacja).
   - **Wnioskowanie** (Ctrl+3 lub Ctrl+L) wnioskuje, co zostawił
     przeciwnik. Zobacz [Wnioskowanie](#wnioskowanie).
   - **Zagrożenia** (Ctrl+4) pokazuje możliwe ruchy przeciwnika za
     najwięcej punktów. Zobacz [Zagrożenia](#zagrożenia).
   - **Przedkońcówka** (Ctrl+5 lub Ctrl+E) rozwiązuje przedkońcówkę, gdy
     w worku zostało tylko kilka płytek. Zobacz
     [Przedkońcówka](#przedkońcówka).
   - **Końcówka** (Ctrl+5 lub Ctrl+E) rozwiązuje końcówkę, gdy worek jest
     pusty, i zajmuje miejsce karty Symulacja. Zobacz
     [Końcówka](#końcówka).
3. Domyślnie karta sama rozpoczyna analizę, gdy ją otworzysz (można to
   wyłączyć w ustawieniach), raz na kolejkę.
   Od nowa uruchamia ją ponownie, a pasek pod ruchami ma przyciski
   Wstrzymaj i Zatrzymaj. Ctrl+P wstrzymuje lub wznawia trwającą analizę.
4. **Zmiana sposobu analizy.** Każda karta ma własne ustawienia:
   najczęściej używane ustawienia danego polecenia są na pasku pod jego
   ruchami (np. półruchy, ruchy i limit czasu symulacji), a pozostałe w
   jego sekcji Ustawień: Generowanie ruchów, Symulacja, RLAMC,
   Wnioskowanie oraz Końcówka i przedkońcówka. Aby karta nie startowała
   sama, wyłącz jej ustawienie **Symuluj po otwarciu karty Symulacja**,
   **Wnioskuj po otwarciu karty Wnioskowanie**, **Rozwiązuj po otwarciu
   karty Przedkońcówka** lub **Rozwiązuj po otwarciu karty Końcówka**;
   karta pokazuje wtedy tylko swój przycisk Symuluj, Wnioskuj lub
   Rozwiąż, którym uruchomisz analizę, kiedy zechcesz. Ruchy i Zagrożenia
   działają natychmiast i zawsze wypełniają się od razu.
5. **Analiza tylko niektórych ruchów.** Zaznacz je (kliknięcie,
   Ctrl+kliknięcie, Shift+kliknięcie lub przeciągnięcie) na liście Ruchy
   lub Symulacja, a następnie użyj paska, który się pojawi:
   - **Symuluj** uruchamia nową symulację tylko tych ruchów (na karcie
     Symulacja **Symuluj do** zamiast tego dodaje iteracje każdemu z
     nich).
   - **Przedkońcówka** rozwiązuje przedkońcówkę tylko dla tych ruchów,
     przy 1–4 płytkach w worku albo przy 5–7, gdy każdy z nich zostawia w
     worku 4 płytki lub mniej.
   - **Końcówka** rozwiązuje końcówkę tylko dla tych ruchów, przy pustym
     worku.
6. **Ręczna zmiana wyników.** Kliknij wynik w polu wyniku gracza i wpisz
   inny, aby zobaczyć, jak symulacja, końcówka lub przedkońcówka zmienia
   się przy innych wynikach. ↺ przywraca prawdziwy wynik. Zmienione wyniki
   nigdy nie zmieniają samej partii.

Zobacz [Funkcje](#funkcje), aby dowiedzieć się, jak czytać każdą kartę.

### Analizowanie partii

1. Otwórz lub wprowadź partię. Kolejka jest analizowana tylko wtedy, gdy
   partia zawiera stojak, z którego zagrano ruch. MAGPIE analizuje stojak
   w zapisanej postaci: jeśli zapisano tylko położone płytki (jak w
   niektórych plikach GCG dla stojaków przeciwnika i jak robi MAGPIEdx,
   gdy zatwierdzasz ruch bez wpisania stojaka), porównuje ruch tylko z
   ruchami, które dają te płytki, więc nota nic nie znaczy. Wpisz pełny
   stojak w kolejkach, na których Ci zależy.
2. Wybierz **Analizuj ▸ Analizuj bieżącą partię**, a potem obu graczy albo
   jednego. Ctrl+Shift+A analizuje ją dla ostatnio wybranych.
3. MAGPIEdx analizuje kolejki po kolei: symuluje, dopóki w worku są
   płytki, rozwiązuje przedkońcówki pod koniec, a końcówki, gdy worek jest
   pusty. W trakcie możesz przeglądać inne kolejki.
4. **Zmiana sposobu analizy.** Ustawienia ▸ Analiza zawierają własne
   ustawienia „Analizuj partię”: jak długo symuluje każdą kolejkę, jego metodę
   symulacji, jak długo symuluje z RLAMC, do ilu płytek w worku rozwiązuje
   przedkońcówkę, ile czasu poświęca na przedkońcówkę i końcówkę oraz jak
   oceniane są końcówki. Pozostałe ustawienia symulacji (półruchy, ruchy,
   wnioskowanie) pochodzą z Ustawienia ▸ Symulacja. Zobacz [Analiza
   partii](#analiza-partii).
5. Gdy kolejka zostanie przeanalizowana, jej ruch dostaje w Historii notę
   (✓, ?!, ?, ??, ! lub !!). Wskaż notę, aby zobaczyć najlepszy ruch.
6. Po zakończeniu dół Historii pokazuje sumy każdego gracza i wykres
   szansy na wygraną. **Otwórz ›** w wierszu Pełna analiza gracza otwiera
   jego raport na karcie Podsumowanie.

Analiza jest zapisywana jako raport, `game.analysis.json`, obok pliku
GCG, więc ponowne otwarcie partii pokazuje jej noty bez ponownego
uruchamiania czegokolwiek. Zobacz [Analiza partii](#analiza-partii), aby
dowiedzieć się, jak ustalane są noty.

### Analizowanie wielu partii (na komputerze)

1. Wybierz **Analizuj ▸ Analizuj partie…**. Dla partii, które masz już
   otwarte, wybierz **Analizuj ▸ Analizuj wszystkie partie ze wszystkich kart…** i przejdź do
   kroku 3.
2. Upuść pliki GCG lub folder na pole upuszczania, wybierz folder albo
   wpisz ścieżkę.
3. Wybierz **Obaj gracze każdej partii** albo zaznacz imiona jednego lub
   kilku graczy, aby analizować tylko ich ruchy.
4. Partie otwierają się pod plakietką przebiegu na pasku kart, z kartą
   **Σ Podsumowanie**, która wypełnia się w miarę analizowania kolejnych
   partii.

Podsumowanie to raport gracza ze wszystkich partii: jego sumy, wiersz dla
każdej partii, każda kolejka, największe błędy, przegapione skrable i
błyskotliwe ruchy. Partia, której raport już powstał przy tych samych
ustawieniach, nie jest analizowana ponownie. Partie są analizowane z
tymi samymi ustawieniami co „Analizuj partię” (Ustawienia ▸ Analiza).
Zobacz [Raporty i podsumowania](#raporty-i-podsumowania).

### Gra z MAGPIE

1. Wybierz **Nowa partia…** i w polu **Przeciwnik** wybierz **MAGPIE**.
2. Wybierz, kto zaczyna, a w **Zegary**, czy grać **Z limitem czasu**: czas
   początkowy dla Was obu (lub – po zaznaczeniu **MAGPIE zaczyna z innym
   czasem** – inny dla MAGPIE, aby dać jednej stronie przewagę) oraz opcjonalny
   dodatek czasu. Zobacz [Zegary](#zegary). **MAGPIE używa** określa, jak długo
   szuka swoich ruchów w partii bez limitu czasu: tyle, ile w Twoich
   ustawieniach analizy, albo według własnych ustawień, które się tam pojawiają.
3. MAGPIE rozdaje Ci stojak. Połóż swój ruch na planszy i naciśnij
   Ctrl+Enter (lub Enter, a potem jeszcze raz Enter). Aby wymienić,
   wybierz płytki i naciśnij przycisk ⇄ (Ctrl+X), a następnie zatwierdź,
   jak w sekcji [Wprowadzanie partii](#wprowadzanie-partii).
4. Wyszukiwanie MAGPIE widać na karcie MAGPIE panelu Silnik, razem z
   jego czasem. **Zagraj teraz** każe mu zagrać najlepszy ruch znaleziony
   do tej pory.
5. Aby zakończyć partię wcześniej, kliknij **Zakończ grę** u dołu
   Historii. Partia staje się wtedy zwykłą partią, którą możesz
   analizować lub edytować, z widocznymi stojakami MAGPIE, ale nie da się
   już wznowić gry.

W trakcie partii stojaki MAGPIE pozostają ukryte, a karta Ruchy ukrywa miejsca
i oceny ruchów. Gdy opcja **Zezwalaj na moje kity** jest włączona (domyślnie),
nic nie zdradza, że ruch jest kitem: MAGPIE decyduje, czy go sprawdzić. Może to
jednak zdradzić czekanie: ocena kitu trwa do 5 sekund, a poprawny ruch trafia na
planszę od razu.

MAGPIE samodzielnie decyduje, jak szukać każdego ruchu. Bez limitu czasu
poświęca na to tyle, ile „Analizuj partię” na jedną kolejkę. Aby dać mu własne
czasy, ustaw **MAGPIE używa** w oknie Nowa partia na **Własnych ustawień**
(w Ustawienia ▸ Analiza ▸ Gra z MAGPIE to **Wyszukiwanie ruchów MAGPIE**).
Zobacz [Gra z MAGPIE](#gra-z-magpie-1), aby dowiedzieć się,
jak MAGPIE wybiera ruchy.

### Transmisja partii (na komputerze)

Tryb transmisji zapisuje pliki dla nakładki na transmisję, podczas gdy
wprowadzasz partię, wpisując jej ruchy na bieżąco (zobacz [Wprowadzanie
partii](#wprowadzanie-partii)).

1. Otwórz **Ustawienia ▸ Transmisja**.
2. Wybierz folder wyjściowy, a potem włącz przełącznik. Po lewej stronie
   paska stanu pojawi się plakietka **Transmisja**.
3. Wybierz, kiedy publikować: **Po każdym zapisie** (domyślnie), **Po
   każdym zatwierdzeniu** i **Po ustawieniu stojaka**.
4. Wprowadzaj partię jak zwykle. Przy każdej publikacji MAGPIEdx zapisuje
   wyniki, niewidoczne płytki, ostatni ruch z jego definicją, blanki,
   statystyki graczy i obraz planszy. Co kilka sekund zapisuje też, nad
   czym pracuje silnik, jako tekst i jako obraz wyników.

Ustawienia ▸ Transmisja ustalają też nazwę i format każdego pliku,
kolumny pliku analizy oraz wygląd i rozmiar obu obrazów. Zobacz
[Tryb transmisji](#tryb-transmisji).

### Obserwowanie partii na Woogles (na komputerze)

1. Wybierz **Partia ▸ Obserwuj partię z Woogles…**.
2. Wklej link lub identyfikator partii i kliknij **Obserwuj** albo wybierz
   partię z listy **Trwające teraz**, na której najsilniejsze partie są na
   początku.
3. Albo kliknij **Obserwuj czołową partię**, aby obserwować partię, w
   której suma rankingów graczy jest największa. **Czołowa partia w** może
   ograniczyć wybór do jednego słownika.
4. Zaznacz **Obserwuj dalej czołową partię**, aby od razu przechodzić do
   następnej czołowej partii, gdy obserwowana się skończy.

Partia otwiera się we własnej karcie i aktualizuje się na bieżąco, w
miarę jak padają ruchy. Plakietka **Na żywo** po lewej stronie paska
stanu pokazuje obserwację; jeśli cofniesz się do wcześniejszej kolejki,
proponuje przejście do nowych kolejek, a × kończy obserwowanie.
Obserwowaną partię możesz analizować w trakcie gry.

### Wspomaganie birdtest (komputer)

[Birdtest](https://birdtest.org) wypróbowuje zmiany w MAGPIE, zlecając wielu
komputerom rozgrywanie partii i analizowanie pozycji. Twój może pomóc:

1. Wybierz **Partia ▸ Wspomóż…**.
2. Wklej swój **Klucz API**, jeśli masz konto birdtest i chcesz, aby praca
   była przypisana Tobie. Zostaw pole puste, aby pomagać anonimowo.
3. Wybierz, ile **Wątków** mu dać. Bez wyboru używane są wszystkie wątki
   komputera oprócz jednego, tak jak do analizy w MAGPIEdx. Daj mniej, aby
   zostawić więcej dla swojej analizy i innych programów.
4. Kliknij **Zacznij pracę dla birdtest**.

MAGPIE wykonuje zadania birdtest, dopóki go nie zatrzymasz lub nie zakończysz
programu, i pobiera to, czego zadanie potrzebuje. Możesz dalej korzystać z
MAGPIEdx. Etykieta **Praca dla birdtest** po lewej stronie paska stanu
pokazuje, że to działa; kliknij ją, aby zobaczyć zadanie, zatrzymać je lub
obserwować. Zatrzymanie zwraca niedokończone zadanie.

**Obserwuj na planszy** pokazuje pracę w osobnej karcie:

- **Partie** toczą się kolejka po kolejce, nie szybciej niż **Sekundy na
  kolejkę przy obserwowaniu**. Gdy MAGPIE rozgrywa długie partie jedna po
  drugiej, zaczynasz od tej, która właśnie trwa: plansza ją dogania, a potem
  pokazuje każdy ruch, gdy tylko zostanie wykonany.
- **Pary partii** pokazują pierwszą partię, a potem drugą, rozgrywaną tymi
  samymi płytkami przez graczy zamienionych miejscami. **Druga partia** na
  pasku stanu przełącza między nimi.
- **Stojaki początkowe** pokazują stojak, a potem najlepszy ruch MAGPIE, z
  pięcioma najlepszymi ruchami w Notatkach.

Gdy coś się skończy, jego miejsce zajmuje następna rozpoczynana praca, więc
widać część pracy, a nie całość. Wróć do wcześniejszej kolejki, a plansza
zostanie przy tej partii, dopóki nie wrócisz do jej ostatniej kolejki. × lub
zamknięcie karty kończy obserwowanie, a wcześniej pyta, czy praca ma trwać
dalej. Partii w słowniku, którego nie masz, nie można pokazać, dopóki nie
dodasz go w **Ustawienia ▸ Słowniki**.

Twój klucz jest przechowywany na tym komputerze w pliku `contribute.txt`, we
własnym folderze aplikacji, i tylko Ty możesz go odczytać. Nie ma go wśród
ustawień, które zapisuje **Eksportuj ustawienia…**. Aby go usunąć, wyczyść pole i zacznij
pracę ponownie.

### Zapisywanie i udostępnianie

- **Zapisz GCG** (Ctrl+S) zapisuje w pliku partii; **Zapisz GCG jako…**
  (Ctrl+Shift+S) pyta o nowy plik. Tytuł okna pokazuje \*, gdy partia ma
  niezapisane zmiany.
- **Partia ▸ Udostępnij…** tworzy link do wyświetlanej pozycji lub
  całej partii, kopiuje pozycję jako CGP lub partię jako GCG albo
  zapisuje plik GCG. **Otwórz link…** otwiera link, który ktoś Ci
  udostępnił.

### Dostosowywanie MAGPIEdx

- **Ustawienia** (Ctrl+,) zawierają wszystkie ustawienia, po jednej
  sekcji naraz. Pole wyszukiwania w ich nagłówku znajduje dowolne
  ustawienie po nazwie lub opisie. **Eksportuj ustawienia…** i
  **Importuj ustawienia…** przenoszą Twoje ustawienia na inny komputer.
  Ustawienia, których większość osób nigdy nie musi zmieniać, pojawiają się po
  kliknięciu **Pokaż zaawansowane** pod ustawieniami sekcji; **Zawsze pokazuj ustawienia
  zaawansowane** u góry pozostawia je widoczne. Wyszukiwanie znajduje je tak
  czy inaczej.
- **Pomoc ▸ Skróty klawiszowe** (Ctrl+/) wyświetla wszystkie skróty i
  pozwala je zmieniać. Zobacz [Skróty klawiszowe](#skróty-klawiszowe).
- **Ustawienia ▸ Wygląd** ustalają motyw, płytki, kolory, pola premiowe,
  opisy planszy, kolejność płytek na stojaku i czcionki oraz
  **Współrzędne**: standardowe (8D w poziomie, D8 w pionie: wiersze
  numerowane, kolumny oznaczone literami) lub francuskie (H4 w poziomie,
  4H w pionie: wiersze oznaczone literami, kolumny numerowane).
  Automatyczne, czyli domyślne, to francuskie dla partii we francuskim
  słowniku. Ruchy są wyświetlane, a także wpisywane w polu ruchu i w
  filtrze, w wyświetlanych współrzędnych; zapisane partie (GCG), pozycje
  (CGP) i linki udostępniania zawsze używają standardowych.
- **Ustawienia ▸ Resetowanie** przywraca to, co zaznaczysz: ustawienia,
  partie i karty, zachowane analizy oraz (na komputerze) pobrane
  słowniki.

### Aktualizacje (na komputerze)

MAGPIEdx sprawdza przy uruchomieniu, czy jest nowe wydanie, jeśli tak
ustawiono w Ustawienia ▸ Sesja, a **Partia ▸ Sprawdź aktualizacje…**
sprawdza od razu. **Aktualizuj teraz** na banerze pobiera instalator i go
otwiera, a **Co nowego** pokazuje informacje o wydaniu.

---

## Funkcje

### Generowanie ruchów (Ruchy)

Karta **Ruchy** wyświetla najlepsze ruchy dla stojaka, uszeregowane według
oceny statycznej: punktów ruchu plus wartości płytek, które zostawia (jego
zostawki), skorygowanych przez tabele korekt pozycyjnych słownika (PAT), które
ważą, co ruch otwiera lub blokuje na planszy, a pod koniec partii – przez
korekty przedkońcówki. PAT jest domyślnie włączone dla słowników, które mają
te tabele, na standardowej planszy. Kolumny to miejsce (#), ruch, jego punkty
(Pkt), zostawka (Zost), wartość zostawki (Wart, z korektą puli, jeśli jest),
korekta pozycyjna (Kor), surowa ocena (Sur: punkty i własna wartość zostawki,
bez korekty puli i korekty pozycyjnej) i ocena (Oc). Punkty, Wart i Kor
sumują się do Oc, z wyjątkiem korekt otwarcia lub przedkońcówki. Sur jest
ukryta, dopóki nie zaznaczysz jej w **Wyświetlane kolumny** (Ustawienia ▸
Generowanie ruchów). Karta Symulacja też może pokazać Wart, Kor, Sur i Oc, ale
na początku je ukrywa; są
pomijane w partii z MAGPIE, która ukrywa oceny, oraz w końcówce, gdzie ich
miejsce zajmuje korekta
końcówki. Kliknij nagłówek kolumny, aby sortować według niej, od najwyższych
do najniższych wartości; kliknij ponownie, aby odwrócić kolejność.

**Układanie kolumn.** Przeciągnij nagłówek kolumny, aby ją przenieść: linia
pokazuje, gdzie trafi, a Escape przywraca ją na miejsce. Kliknij nagłówek
prawym przyciskiem, aby przenieść kolumnę w lewo lub w prawo albo ją ukryć.
Gdy nagłówek jest aktywny, ← i → przenoszą jego kolumnę, a Delete ją ukrywa.
Listy Ruchy i Symulacja mają wspólną kolejność, ale każda pokazuje własne
kolumny. Kolumnę ruchu można przenosić, ale jest zawsze widoczna, a kolumny
półruchów symulacji przenoszą się i ukrywają razem. **Wyświetlane kolumny**, w
**Ustawienia ▸ Generowanie ruchów** dla listy Ruchy i w **Ustawienia ▸
Symulacja** dla listy Symulacja, ma pole dla każdej kolumny, które pokazuje
ukrytą znowu tam, gdzie była, i może osobno ukryć punkty (Pnpk) i szanse na
skrabla (Pnsk) półruchów. **Przywróć kolumny**, widoczne tam po każdej zmianie,
przywraca początkową kolejność i kolumny, które lista pokazywała na początku.

- **Ruchy** ustala, ile ruchów jest wyświetlanych. Ustawienia ▸
  Generowanie ruchów mogą wyświetlać inną liczbę zależnie od liczby płytek
  w worku.
- **Dodaj ruch** (lub Enter w polu ruchu) dodaje wpisany ruch na
  należnym mu miejscu.
- **Wyczyść listę** opróżnia listę do czasu użycia **Generuj** (Ctrl+G).
- **Filtr** (Ctrl+H) otwiera nad listą pole, które zostawia tylko
  wskazane ruchy, jak polecenie `shmoves` w wierszu poleceń: pole planszy
  (`8D`, lub `H4` we współrzędnych francuskich) dla ruchów zaczynających
  się tam, początkowe litery słowa (`ZO`, łącznie z literami, przez które
  przechodzi ruch), oba naraz (`4K OY`), `-` dla wymian i pauz (`- OO`
  dla wymian płytek zaczynających się od OO) albo liczbę (`5`) dla
  pierwszych ruchów. Działa na listach Ruchy, Symulacja, Przedkońcówka i
  Końcówka i jest ukryty, dopóki go nie otworzysz. Wiersz pod polem mówi,
  co filtr zostawia, a Escape lub **Wyczyść** opróżnia go i ukrywa.
- Zaznacz ruchy i użyj paska, który się pojawi: **Symuluj** symuluje
  tylko te ruchy (a **Przedkońcówka** lub **Końcówka** rozwiązuje dla nich
  przedkońcówkę lub końcówkę, gdy pozwala na to worek), **Zatwierdź**
  zatwierdza jeden z nich, a **Usuń** je usuwa.

Ocena statyczna jest szybka, ale nie patrzy w przód. Aby porządnie
porównać najlepsze ruchy, użyj symulacji.

### Symulacja

**Symulacja** rozgrywa każdego kandydata wiele razy, na kilka kolejek w
przód, i mierzy, jak wypada każdy z nich. Stojaki przeciwnika są
losowane z tego, co według wnioskowania zostawił (zobacz [Najpierw
wnioskowanie](#symulacja) poniżej), a losowo z niewidocznych płytek, gdy
nie ma z czego wnioskować lub wnioskowanie jest wyłączone.

Symulacja szereguje ruchy według **użyteczności łącznej**, ważonego
połączenia szansy na wygraną i oczekiwanej różnicy punktów (domyślnie
szansa na wygraną waży dwa razy więcej niż różnica punktów). Różnica
punktów jest skalowana tak, że każdy dodatkowy punkt liczy się tym
mniej, im większa jest już różnica. Szansa na wygraną wciąż rozstrzyga
większość wyborów, a różnica punktów rozróżnia ruchy, których szansa na
wygraną nie odróżnia, jak w partii prawie wygranej lub prawie
przegranej. Tabela domyślnie wyświetla ruchy w tej kolejności.

**Czytanie tabeli**

- **W%** i **OcS** to szansa ruchu na wygraną i jego średnia ocena z
  rozegrań. **Show the ± margins** (Ustawienia ▸ Symulacja,
  na początku wyłączone) dodaje obok każdej wartości jej margines błędu, przy
  ustawionym tam poziomie ufności.
- **UŁ**, widoczna, gdy jest zaznaczona w **Wyświetlane kolumny**
  (Ustawienia ▸ Symulacja), to użyteczność łączna ruchu w
  procentach.
- **Sortuj ruchy według** (Ustawienia ▸ Symulacja) wyświetla je zamiast
  tego według szansy na wygraną lub oceny z symulacji. Kliknięcie nagłówka kolumny
  sortuje według tej kolumny.
- **Oc** można pokazać w ten sam sposób. To ocena sprzed symulacji, taka jak na
  karcie Ruchy: wskaż ją, aby zobaczyć, z czego się składa.
- **Usuń** (lub Delete) usuwa zaznaczone ruchy z listy.
- **#** numeruje ruchy w pokazanej kolejności.
- **To samo co 13C OoN, 1 punkt mniej** zamiast wyników ruchu: tamten ruch
  kładzie te same litery na tych samych polach i zostawia te same płytki, więc
  ten nie może być wart więcej. Symulacja odrzuca go po kilku iteracjach, a on
  zostaje na końcu przy każdym sortowaniu. Kliknij uwagę, aby przejść do
  tamtego ruchu.
- **Użyteczność łączna: waga szansy na wygraną, waga różnicy punktów i
  skala różnicy punktów** (Ustawienia ▸ Symulacja) ustalają proporcje.
  Waga różnicy punktów równa 0 szereguje tylko według szansy na wygraną;
  skala różnicy punktów to różnica, w punktach, przy której liczy się ona
  mniej więcej w trzech czwartych swojej wagi.
- **Iter** to liczba iteracji, które dostał ruch.
- **Półruchy.** Każdy półruch po ruchu (P1 to odpowiedź przeciwnika, P2
  Twój następny ruch itd.) ma średnie punkty i szansę na skrabla tego,
  kto wtedy ma ruch. Pierwsze dwa mają kolumny; Ustawienia ▸ Symulacja
  ustalają, ile ich ma, albo pokazują wszystkie półruchy pod klikniętym
  ruchem.
- Mała kropka oznacza ruch faktycznie zagrany.

**Ustawienia pod tabelą**

- **Półruchy:** na ile kolejek w przód patrzy każde rozegranie.
- **Ruchy:** ile najlepszych ruchów jest symulowanych.
- **Limit czasu:** w sekundach lub brak. Bez limitu symulacja zatrzymuje
  się sama, gdy jest pewna, który ruch jest najlepszy, albo gdy ją
  zatrzymasz.
- **min.:** najmniejsza liczba iteracji, jaką dostaje ruch, zanim symulacja może
  go wykluczyć.
- **Metoda:** jak działa symulacja, MC, LAMC lub RLAMC. Ustawienia zawierają
  metodę domyślną i metodę dla małej liczby płytek w worku. Zobacz [Metody
  symulacji](#metody-symulacji-mc-lamc-i-rlamc).

**Więcej**

- **Najpierw wnioskowanie.** Domyślnie (**Najpierw wnioskuj o stojaku
  przeciwnika**, Ustawienia ▸ Symulacja) symulacja najpierw wnioskuje o
  stojaku przeciwnika z jego ostatniego ruchu i losuje jego stojaki z
  tego wnioskowania. Do tego czasu lista pokazuje ruchy, które będą
  symulowane, z wynikiem 0%. Karta Wnioskowanie pokazuje wtedy to samo
  wnioskowanie. Przy pierwszym ruchu partii albo gdy przeciwnik wyłożył
  wszystkie płytki, nie ma z czego wnioskować i stojaki są losowe.
- **Symuluj do.** Zaznacz ruchy i kliknij **Symuluj do**, aby
  zasymulować każdy z nich do liczby iteracji ustawionej w Ustawienia ▸
  Symulacja ▸ Symuluj zaznaczone ruchy do.
- **Mapa cieplna.** Gdy ruch jest zaznaczony, plansza pokazuje, gdzie jego
  rozegrania kładą płytki. **Półruch** wybiera, której kolejki po ruchu to
  dotyczy, a **Tylko skrable** liczy tylko skrable. **Wartości procentowe**
  wpisują na każdym polu jego udział. Kolory mapy są w
  Ustawienia ▸ Symulacja.
- **Księga otwarć** (na komputerze). Dla pierwszego ruchu partii
  symulacja pokazuje wyniki zasymulowane wcześniej, gdy księga otwarć
  słownika jest pobrana (plakietka **Księga** w oknie Słowniki).
  **Symuluj mimo to** uruchamia zamiast tego nową symulację.

### Metody symulacji: MC, LAMC i RLAMC

**Metoda** pod tabelą na karcie Symulacja wybiera, jak działa symulacja. Możesz
ją zmienić w każdej chwili:

- **MC** (Monte Carlo) to zwykła symulacja, używana domyślnie. Symuluje
  najlepsze ruchy według oceny statycznej, a w jej rozegraniach każdy gracz po
  prostu wykonuje najlepszy ruch według oceny statycznej.
- **LAMC** (Locally Adaptive Monte Carlo) najpierw przeszukuje wszystkie
  ruchy, aby znaleźć te warte symulacji, więc może znaleźć dobry ruch, który
  ocena statyczna stawia za nisko, aby go symulować. Jego rozegrania są takie
  jak w MC.
- **RLAMC** (Recursive Locally Adaptive Monte Carlo) wybiera ruchy do
  symulacji tak jak LAMC, a do tego każdy wybór gracza w rozegraniu jest
  osobnym małym wyszukiwaniem, prowadzonym z punktu widzenia tego gracza,
  tylko z płytkami, o których mógłby wiedzieć. Pod koniec partii najlepszy
  ruch statyczny często jest błędny, więc rozegrania MC mogą źle ocenić
  kandydata; RLAMC jest wolniejsze, ale jego wyniki są pod koniec partii
  średnio bardziej wiarygodne.

RLAMC to nowa, eksperymentalna funkcja z wieloma parametrami, których wartości
domyślne dobrano tak, aby dawały jak najlepsze wyniki w różnorodnych
pozycjach.

- **Ustawienia ▸ Symulacja ▸ Metoda symulacji** ustawiają metodę za ciebie:
  metodę **Domyślną** oraz metodę, na którą symulacje przechodzą, gdy w worku jest
  określona liczba płytek lub mniej (początkowo obie MC, przy 11 płytkach). RLAMC
  pomaga najbardziej przy małej liczbie płytek w worku. Metoda wybrana pod tabelą
  pozostaje, dopóki ustawienia nie wskażą innej, na przykład gdy worek opróżni się
  do tej liczby, albo do zamknięcia MAGPIEdx.
- **Czas:** RLAMC potrzebuje więcej czasu niż pozostałe, aby wyniki się
  ustabilizowały: na karcie Symulacja daj mu limit kilku minut albo żaden.
  „Analizuj partię” ma dla niego własny, dłuższy limit czasu.
- **Analizuj partię** ma własną metodę (Ustawienia ▸ Analiza): początkowo MC, a
  w późnej fazie partii RLAMC. **MAGPIE**, gdy z nim grasz, sam wybiera między
  MC a LAMC. Zobacz [Gra z MAGPIE](#gra-z-magpie-1).
- **Ustawienia ▸ RLAMC** zawierają szczegółowe ustawienia, w osobnej
  kolumnie dla każdego poziomu wyszukiwania. Większość osób nigdy nie
  musi ich zmieniać.

### Wnioskowanie

**Wnioskowanie** ustala, co przeciwnik prawdopodobnie zostawił, na
podstawie ruchu, który właśnie wykonał. Szuka każdego stojaka, jaki mógł
mieć, dla którego jego ruch był rozsądnym wyborem.

- Nagłówek podaje ruch, o którym wnioskowano, i liczbę stojaków, z
  których mógł powstać.
- **Litery zostawione** podaje szansę każdej litery na to, że jest na
  jego stojaku, jej szansę przy losowym dobraniu oraz różnicę (±). Kliknij
  nagłówek, aby sortować.
- Wnioskowanie wymaga ruchu przed daną kolejką, z którego można
  wnioskować.
- **Wnioskuj po otwarciu karty Wnioskowanie** (Ustawienia ▸
  Wnioskowanie, domyślnie włączone) można wyłączyć; karta pokazuje wtedy
  tylko przycisk Wnioskuj.
- Symulacje używają wnioskowania do losowania stojaków przeciwnika, więc
  dobre wnioskowanie zwiększa dokładność symulacji.
- **Wnioskuj siecią przekonań** (Ustawienia ▸ Wnioskowanie albo przełącznik
  **Sieć przekonań** na karcie; początkowo włączone) zgaduje siecią przekonań
  Zeroberry, portem w C sieci int3/zeroberry autorstwa Jeza Nga (wagi na
  licencji MIT), zamiast własnym wnioskowaniem MAGPIE. Jej wagi, z NWL23,
  przychodzą z danymi angielskiego słownika; w partii bez nich pole jest
  wyszarzone i podaje powód. Etykieta obok ruchu mówi, skąd pochodzi oszacowanie
  i dlaczego sieć nie została użyta, choć była włączona.
- Po cofniętym kicie karta podaje go oraz pokazane przez niego płytki, które
  przeciwnik nadal ma, narysowane jako płytki; stojaki pokazują te płytki jako
  pełne, a zgadywane jako same litery. Zaraz po kicie nic nie jest zgadywane o
  reszcie stojaka: to losowe dobranie (własne wnioskowanie MAGPIE, przy
  wyłączonej sieci przekonań, wnioskuje z kitu, jakby został na planszy, i o
  tym informuje). Kit pozostawiony na planszy jest podany, bo własne
  wnioskowanie MAGPIE traktuje go jak dopuszczalny ruch.

### Zagrożenia

**Zagrożenia** wyświetla najwyżej punktowane ruchy przeciwnika z płytek,
których nie widzisz. Każde zagrożenie jest pokazywane na planszy w
kolorze przeciwnika. **Wyświetlane zagrożenia** ustala, ile ich jest
wyświetlanych.

Gdy na planszy jest twój ruch, ułożony lub wybrany w innej karcie, są to
zagrożenia po tym ruchu, a plansza nadal go pokazuje.

### Przedkońcówka

**Przedkońcówka** to ostatnie kilka kolejek przed opróżnieniem worka. Gdy
w worku zostało tylko kilka płytek, obok karty Symulacja pojawia się
karta **Przedkońcówka** i ją rozwiązuje: dla każdego kandydata próbuje
każdego możliwego dobrania i rozwiązuje każdą wynikającą z niego
końcówkę. Gdy płytek w worku jest trochę więcej, rozwiązuje tylko ruchy,
które zostawiają ich wystarczająco mało.

Rozwiązanie nie zawsze jest dokładne. Jak daleko sięga, zależy od liczby
pozostałych płytek i od ustawień (Ustawienia ▸ Końcówka i
przedkońcówka), a tam, gdzie pełne obliczenie trwałoby zbyt długo,
stosuje rozsądne przybliżenia:

- **Głębokość końcówek** (domyślnie 3 półruchy): każda końcówka po
  opróżnieniu worka jest przeszukiwana na tyle ruchów w głąb, a wariant,
  który na tej głębokości wciąż trwa, jest dogrywany do końca ruchami za
  najwięcej punktów, więc jego wynik jest szacunkiem. 0 przeszukuje każdy
  wariant do końca partii, co jest dokładne, ale znacznie wolniejsze.
- **Limit czasu** (domyślnie brak): bez limitu każdy kandydat jest
  rozwiązywany w pełni. Z limitem rozwiązywanie przebiega etapami:
  najpierw szybko ocenia każdy ruch, potem coraz głębiej rozwiązuje
  najlepsze z nich, i zawsze ma odpowiedź z ostatniego ukończonego etapu.
- **Pesymistyczny przeciwnik** i **Zagnieżdżone przewidywanie** (domyślnie
  oba włączone) wybierają model przeciwnika: tak, jakby widział Twój
  stojak i kolejność płytek w worku, więc szansa na wygraną jest
  gwarantowaną dolną granicą; oraz rozwiązywanie także przedkońcówek
  przeciwnika, co daje lepsze decyzje kosztem wolniejszego rozwiązywania.

Dla większości przedkońcówek z 1 lub 2 płytkami w worku, a także w
niektórych innych sytuacjach, wykonalne jest pełne rozwiązanie z
końcówkami na 3 półruchy.

**Czytanie wyników**

- Ruchy są pogrupowane według głębokości rozwiązania i uszeregowane
  według szansy na wygraną. Każdy pokazuje swoje wygrane, remisy i
  przegrane we wszystkich dobraniach.
- Kliknij ruch, aby zobaczyć jego dobrania, w kolumnach karty Końcówka:
  W, R lub P (wygrana, remis lub przegrana) na pełnym tle, gdy różnica
  punktów dla dobrania jest dokładna, lub ≈, gdy jest
  szacunkiem, dobrane płytki, ile możliwych dobrań prowadzi w ten sposób
  (W), odpowiedź przeciwnika i jej punkty, gdy rozwiązanie znalazło
  najlepszy wariant, końcową różnicę punktów (lub wynik), wartość (ile
  różnicy punktów zyskuje lub traci końcówka tego dobrania) i głębokość
  przeszukania.
- Kliknij dobranie, aby otworzyć resztę jego wariantu, po jednym ruchu w
  wierszu, z różnicą punktów i wartością po każdym, jak na karcie
  Końcówka, i wybierz ruch, aby zobaczyć planszę po nim. Dobranie, dla
  którego rozwiązanie nie znalazło najlepszego wariantu, jest
  rozwiązywane dokładnie po otwarciu, co chwilę trwa: jego wiersz
  pokazuje wtedy dokładną różnicę punktów, odpowiedź
  i W, R lub P na pełnym tle.
- W trakcie działania tabela **W toku** pokazuje, nad czym pracuje
  rozwiązywanie.

**Ignoruj różnicę punktów** (początkowo włączone) sprawia, że
rozwiązywanie szuka tylko wygranych, co jest znacznie szybsze. Ustala
wtedy tylko, czy każde dobranie wygrywa, remisuje czy przegrywa, więc
tylko to pokazuje dobranie, dopóki go nie otworzysz. Wyłącz je, aby
rozwiązać każde dobranie wraz z różnicą punktów, co pomaga w partiach,
które nie są wyrównane, gdzie każdy ruch wygrywa albo każdy przegrywa.
Przy końcówkach o głębokości tylko kilku ruchów (plakietka **Końcówki na
N ruchów**) te różnice mogą odbiegać od dokładnych, które ustala
otwarcie dobrania.

### Końcówka

Gdy worek jest pusty, karta **Końcówka** zajmuje miejsce karty Symulacja
i rozwiązuje końcówkę: najlepszą sekwencję ruchów obu graczy do końca
partii.

- Każdy wariant podaje punkty pierwszego ruchu, **różnicę punktów** na
  końcu wariantu i **wartość** (różnicę punktów, którą zyskuje gracz na
  ruchu).
- Litera przed ruchem to jego wynik dla gracza na ruchu: W to wygrana,
  R to remis, P to przegrana. Na pełnym tle wariant jest w pełni rozwiązany
  dla tej głębokości. W pierścieniu wyszukiwanie może go jeszcze zmienić.
  Kropkowany pierścień oznacza, że rozwiązywanie jest wstrzymane, a
  kropkowany kwadrat, że zatrzymało się przed rozwiązaniem wariantu.
- **Głębokość** pokazuje, na ile ruchów w głąb sięga wyszukiwanie; rośnie
  w miarę rozwiązywania.
- Kliknij ruch, aby otworzyć jego wariant, po jednym ruchu w wierszu, z
  płytkami pozostałymi na stojaku gracza, który nie wyszedł. Kliknij
  ruch, aby zobaczyć go na planszy.
- **Wyświetlane warianty** ustala, ile wariantów jest wyświetlanych. Gdy
  najlepszy wariant zostanie znaleziony, solver po kolei przechodzi przez
  pozostałe.

### Analiza partii

**Analizuj partię** analizuje każdą kolejkę partii i ocenia każdy ruch.

**Jak analizowane są kolejki** (Ustawienia ▸ Analiza)

- Gdy w worku są płytki, kolejka jest symulowana przez ustawiony czas,
  domyślnie z RLAMC w późnej fazie partii.
- Przedkońcówka jest rozwiązywana dokładnie, gdy w worku jest najwyżej
  tyle płytek, ile ustawisz, a przy większej liczbie – symulowana.
- Przy pustym worku rozwiązywana jest końcówka.
- Kit jest analizowany tak, jakby został zdjęty po sprawdzeniu.
- **Twoje własne analizy się liczą.** Kolejka, dla której podczas przeglądania
  partii już uruchomiono Twoją symulację albo Twoje rozwiązanie przedkońcówki
  lub końcówki, jest oceniana według Twojej analizy, a nie analizowana
  ponownie, o ile analiza ta zawiera zagrany ruch (niezależnie od tego, czy
  spoilery są ukryte). Twoja symulacja musi mieć liczbę półruchów ustawioną w
  Ustawienia ▸ Symulacja, a Twoje rozwiązanie przedkońcówki – przy wyłączonym
  „Ignoruj różnicę punktów” – musi dobiec do końca. **Używaj moich
  symulacji**, **Używaj moich rozwiązań przedkońcówek** i **Używaj moich
  rozwiązań końcówek** wyłączają to dla każdego rodzaju analizy: „Analizuj
  partię” analizuje wtedy te kolejki sama, a jej analiza zastępuje Twoją.

**Noty** korzystają ze skali Macondo, według tego, ile szansy na wygraną
ruch stracił względem najlepszego znalezionego ruchu, od najmniejszej do
największej straty:

| Nota | Znaczenie     |
| ---- | ------------- |
| ✓    | optymalny     |
| ?!   | niedokładność |
| ?    | błąd          |
| ??   | poważny błąd  |

- **Partia już rozstrzygnięta.** Gdy w worku jest jeszcze więcej płytek
  niż na jeden stojak, a szansa najlepszego ruchu na wygraną wynosi
  praktycznie 0% lub 100%, każdy ruch ma prawie tę samą szansę na
  wygraną, więc utracona szansa nie odróżnia dobrego ruchu od złego.
  Wtedy o nocie decyduje **utracona ocena**: ruch, który zachowuje ocenę
  najlepszego ruchu z dokładnością do ułamka punktu, jest optymalny, a im
  więcej oceny traci, tym gorsza nota. Gdy w worku jest tyle płytek co na
  jeden stojak lub mniej, decyduje jak zwykle szansa na wygraną (a w
  końcówce różnica punktów).
- W końcówce ruch, który zmienia wynik partii, jest poważnym błędem:
  traci 100% szansy, gdy wygrana zamienia się w przegraną, a 50%, gdy
  wygrana zamienia się w remis lub remis w przegraną. Ruch, który
  zachowuje wynik, jest oceniany według kosztu w punktach: na skali
  szansy na wygraną przy 2,26 punktu za procent (poniżej 1 – optymalny,
  do 7 – niedokładność, do 16 – błąd, więcej – poważny błąd), albo zawsze
  jako optymalny, gdy **Oceniaj końcówki według** ma wartość Wygrana lub
  przegrana. Raport pokazuje oba: utraconą szansę na wygraną i utracone
  punkty jako utraconą ocenę.
- Optymalny ruch, który według zwykłej oceny statycznej był 10 punktów
  za najlepszym, jest **! świetny**, a taki, który był 20 punktów z tyłu
  – **!! błyskotliwy**.
- **Przegapiony skrabel** to kolejka, w której najlepszym ruchem był
  skrabel, a nie zagrano żadnego skrabla.

**Sumy.** Dół Historii pokazuje dla każdego gracza **wskaźnik błędów**
(jego niedokładności, błędy i poważne błędy liczone razem, przy czym
poważny błąd waży najwięcej), utraconą szansę na wygraną i utraconą ocenę
łącznie i na kolejkę oraz przegapione skrable. **Ukryj** chowa je.

**Wykres szansy na wygraną.** Pod sumami wykres pokazuje szansę
pierwszego gracza na wygraną po każdej kolejce, zacieniowany kolorem
prowadzącego, z kropką przy każdym błędzie. Kliknij kolejkę, aby do
niej przejść.

**Ustawienia ▸ Historia ▸ Oznaczenia ruchów** pokazuje noty dla
analizowanych graczy (domyślnie), dla obu graczy lub dla żadnego.

### Raporty i podsumowania

Każda analiza jest zapisywana jako raport, `game.analysis.json`, obok
pliku GCG partii (partia nigdy niezapisana trzyma raport w folderze
danych aplikacji). Otwarcie pliku GCG, który ma raport, pokazuje jego
noty bez ponownego uruchamiania czegokolwiek.

**Karta Podsumowanie** pokazuje raport jednego gracza, dla jednej partii
lub całego przebiegu:

- **Sumy**: wskaźnik błędów, utracona szansa na wygraną i utracona ocena
  oraz przegapione skrable, na partię i na kolejkę.
- **Partie**: jeden wiersz na partię. Kliknij partię, aby zobaczyć jej
  kolejki i wykres szansy na wygraną; kliknij kolejkę, aby zobaczyć
  planszę, niewidoczne płytki i najlepsze ruchy, a **Otwórz w tej
  kolejce ›**, aby otworzyć tam partię.
- **Największe błędy**, **przegapione skrable** i **błyskotliwe ruchy**,
  każdy z linkiem do swojej kolejki.
- **Kopiuj jako tekst** i **Kopiuj jako CSV** kopiują podsumowanie.
- **Analizuj ▸ Otwórz ponownie podsumowanie** (Ctrl+Shift+T) przywraca
  zamknięte podsumowanie.

### Gra z MAGPIE

MAGPIE otwiera partię z księgi otwarć słownika, gdy jest pobrana. Potem
symuluje, dopóki w worku jest więcej niż 4 płytki (często najpierw wnioskuje
o Twoim stojaku z Twojego ostatniego ruchu), rozwiązuje przedkońcówkę, gdy
zostało ich od 1 do 4, i rozwiązuje końcówkę, gdy worek jest pusty.

- **Samodzielnie decyduje, jak szukać,** na podstawie worka, wyniku i czasu,
  który ma: ile ruchów symulować i jak głęboko, czy wnioskować o Twoim stojaku i
  tak dalej. Ustawienia ▸ Symulacja nie zmieniają jego gry, poza wagami i skalą
  różnicy punktów użyteczności łącznej, a Ustawienia ▸ Wnioskowanie – poza
  marginesem.
- **Możesz wybrać** (Ustawienia ▸ Analiza ▸ Gra z MAGPIE), czy wnioskuje o Twoim
  stojaku, czy używa do tego sieci przekonań, czy gra z księgi otwarć i czy
  używa RLAMC w symulacjach. Każda z tych opcji ma wartość **Automatycznie**,
  **Włączone** lub **Wyłączone**. Sieć przekonań zgaduje Twój stojak także w
  przedkońcówce.
- **Bez limitu czasu** każde wyszukiwanie trwa tyle, ile w „Analizuj partię”
  (Ustawienia ▸ Analiza). **Wyszukiwanie ruchów MAGPIE ▸ Własnych ustawień**
  daje mu własne czasy. W późnej fazie partii symulacje MAGPIE trwają dłużej:
  gdy metoda „Analizuj partię” przechodzi na RLAMC albo według własnych
  ustawień. Używają wtedy RLAMC, jeśli ma ono wartość Automatycznie. Jeśli ma
  wartość Włączone, używają go wszystkie symulacje i trwają tak długo.
- **Z limitem czasu** MAGPIE rozdziela czas na każdy ruch według własnego
  zegara, wliczając dodatek czasu. Kończy wcześniej, gdy żaden inny ruch nie
  może być lepszy na tyle, by miało to znaczenie. RLAMC używa tylko wtedy, gdy
  ma ono wartość Włączone.
- **Podczas szukania** karta MAGPIE w panelu Silnik mówi też, jak wybrał swój
  ostatni ruch.
- **Kity.** Gdy **Zezwalaj na moje kity** jest włączone, MAGPIE decyduje, czy
  sprawdzić Twoje kity, oceniając je na podstawie położonych płytek;
  pozostawia kit na planszy, gdy bardziej mu się to opłaca. Wyłącz to
  ustawienie, a MAGPIE sprawdzi każdy kit.
- Panel Notatki służy do Twoich własnych notatek o partii; nie są one
  zapisywane w pliku GCG.

### Układy planszy

**Ustawienia ▸ Układy planszy** tworzy i zmienia plansze, na których można
rozegrać partię. Twoje układy są wymienione po lewej stronie, za standardowym.

- **Zacznij układ:** wybierz planszę standardową lub jedną ze swoich do zmiany
  albo **+ Nowa pusta plansza**, czyli planszę ze zwykłych pól.
- **Maluj:** wybierz pole (zwykłe, podwójna, potrójna lub poczwórna premia
  literowa, podwójna, potrójna lub poczwórna premia słowna albo zablokowane) i
  klikaj lub przeciągaj po planszy. **Każde kliknięcie maluje** maluje też
  lustrzane odbicia pola. **Pole startowe** przenosi ★, którą musi zakryć
  pierwszy ruch. Cofnij (Ctrl+Z) wycofuje pociągnięcie, a Wyczyść zamienia
  wszystkie pola na zwykłe.
- **Z klawiatury:** na planszy strzałki przesuwają, spacja maluje, a klawisze
  od 0 do 8 wybierają, co malować.
- **Zapisz:** wpisz nazwę (litery, cyfry, - i \_) i kliknij **Zapisz**. Pod
  inną nazwą **Zapisz jako nowy** zachowuje też stary układ. Planszy
  standardowej nie można zastąpić: zapisz jej zmiany pod własną nazwą.
- **Zagraj na nim:** **Nowa partia na tej planszy…** albo wybierz go jako
  Planszę w Nowa partia…. Nowe partie pozostają na ostatnio wybranej planszy.

Na zablokowane pole nie można położyć płytki, a słowo kończy się przy nim tak
jak na brzegu planszy.

MAGPIE nie może grać na planszy, na której jeden ruch mógłby pomnożyć płytkę
przez więcej niż 255, na przykład z sześcioma potrójnymi premiami słownymi w
jednym wierszu. Podczas malowania edytor podaje, które wiersze i kolumny
przekraczają limit, i nie zapisuje układu, dopóki jakieś przekraczają. Układ
zapisany we wcześniejszej wersji jest oznaczony na liście znakiem ⚠: usuń z
niego część premii i zapisz go albo usuń cały układ.

Plik GCG partii podaje nazwę układu, ale nie zawiera jego pól. Po zmianie
układu zapisane na nim partie otwierają się na planszy takiej, jaka jest
teraz, a ich ruchy są według niej liczone; po usunięciu nie otworzą się,
dopóki jakiś układ znów nie będzie miał tej nazwy. Aby otworzyć taką partię na
innym komputerze, utwórz tam ten sam układ. Linki do udostępniania działają
tylko dla planszy standardowej.

Na komputerze układy to pliki tekstowe w folderze `layouts` danych aplikacji,
a usunięcie pobranych słowników ich nie usuwa. W przeglądarce są przechowywane
razem z ustawieniami.

### Zegary

Partie z MAGPIE można grać z zegarem (**Zegary** w oknie Nowa partia lub
Ustawienia ▸ Analiza ▸ Gra z MAGPIE ▸ Gra z zegarem).

- **Czas początkowy**: ile czasu ma każdy gracz, w minutach.
- **MAGPIE zaczyna z innym czasem** (domyślnie wyłączone): zaznacz tę
  opcję, a pojawi się **Czas początkowy MAGPIE**, aby dać MAGPIE własny
  czas. Zmiana jednego z tych dwóch czasów nigdy nie zmienia drugiego.
- **Dodatek czasu**: sekundy dodawane po każdym ruchu.
- **Przekroczenie czasu**: gracz, który przekroczy swój czas, traci
  punkty za każdą rozpoczętą minutę ponad czas, odejmowane na koniec
  partii, a zbyt duże przekroczenie oznacza przegraną. Kara i to, jakie
  przekroczenie oznacza przegraną, to osobne ustawienia; ustaw to drugie
  na brak, aby przegrywać, gdy tylko skończy się czas na zegarze.

Zegary są widoczne pod wynikami i odliczają czas w kolejce każdego
gracza.

### Zasady sprawdzania

Każdy słownik ma domyślną zasadę: **sprawdzanie z utratą kolejki** dla
NWL i TWL, **premię za sprawdzenie** dla pozostałych. **Bez kitów** (kity
są odrzucane) to trzecia możliwość. Ustaw zasadę w oknie Nowa partia lub
w Ustawienia ▸ Historia.

- Przy zasadzie z **premią** kliknij prawym przyciskiem ruch (lub
  naciśnij Ctrl+Y), aby dodać do jego premii za sprawdzenie. Kliknij
  premię zaznaczonego ruchu, aby ją usunąć. Wysokość premii to osobne ustawienie.
- Przy **sprawdzaniu z utratą kolejki** kliknij prawym przyciskiem ruch,
  aby zapisać stratę kolejki sprawdzającego. Najpierw wpisz stojak
  sprawdzającego, ponieważ strata kolejki go zabiera.

### Tabele pomocnicze

Te pliki przyspieszają MAGPIE kosztem miejsca na dysku (z wyjątkiem
plików definicji, które dostarczają tylko definicji). Ich plakietki w
oknie **Słowniki** są zielone, gdy pliki są obecne, a kliknięcie
brakującej buduje lub pobiera dany plik.

- **Mapa słów**: znacznie przyspiesza generowanie ruchów i symulacje
  kosztem nieco miejsca na dysku. Domyślnie budowana automatycznie.
- **Księga otwarć**: wcześniej obliczone symulacje pierwszych ruchów.
- **Definicje** (Def): definicje słów, używane przez Wyszukiwanie
  anagramów, tryb transmisji i planszę (kliknij położoną płytkę, aby
  zobaczyć słowa, które przez nią przechodzą). CSW24, NWL23 i WOW24
  pobierają swoje automatycznie na komputerze.

⋯ na końcu wiersza słownika wyświetla jego pliki i ich rozmiary, każdy z
przyciskiem **Usuń**. **Importuj listę słów…** buduje słownik z pliku
tekstowego ze słowami.

### Wyszukiwanie anagramów

**Partia ▸ Wyszukiwanie anagramów…** (Ctrl+D) wyświetla anagramy
wpisanych liter w słowniku partii lub w innym wybranym słowniku. Blank
oznacz jako ? lub . (kropkę).

- **Anagramy** używają wszystkich liter; **Podanagramy** używają dwóch
  lub więcej, pogrupowane według długości.
- Przy każdym słowie po lewej stronie widać jego przedłużki z przodu, a
  po prawej przedłużki z tyłu i definicję. Kropki wokół słowa oznaczają
  jego wewnętrzne przedłużki (słowo pozostaje słowem bez pierwszej lub
  ostatniej litery).
- Kliknij słowo, aby je wyszukać.

### Wpisywanie liter innych języków

Niemieckie Ä, Ö i Ü, polskie Ą, Ć, Ę, Ł, Ń, Ó, Ś, Ź i Ż oraz katalońskie
Ç wpisuje się bezpośrednio na klawiaturze, która je ma: na planszy, na
stojaku i w polu ruchu.

- **Katalońskie płytki z kilku liter** mają własne klawisze, takie same
  jak na Woogles: **Q** wpisuje QU, **W** wpisuje L·L, **Y** wpisuje NY,
  a **K** wpisuje Ç. Kataloński nie ma płytek Q, W, Y ani K, więc nic się
  nie traci, a Shift z jednym z tych klawiszy kładzie blank jako tę
  płytkę. Na stojaku i w polu ruchu możesz też wpisać płytkę w całości
  (QU, NY, L·L) lub w nawiasach kwadratowych ([NY]).
- **Litera, dla której Twoja klawiatura nie ma klawisza:** gdy strzałka
  na planszy stoi na polu, kliknij **Wybierz literę…** pod polem ruchu
  (lub pod stojakiem w trybie zen) i wybierz ją. Kładzie się ją tak samo
  jak wpisaną literę: płytkę ze stojaka albo blank, jeśli takiej płytki
  na nim nie ma. Działają też systemowe sposoby wpisywania znaków
  diakrytycznych<!--not-mac-->, np. martwe klawisze klawiatury
  US-International (" a potem U daje Ü)<!--/not-mac--><!--mac-->, np. ⌥U, a
  potem U daje Ü, ale nie menu akcentów wywoływane przytrzymaniem klawisza
  na planszy<!--/mac-->.

Wiersz pod polem ruchu wyświetla klawisze dla słownika partii.

### Tryb zen

**Tryb zen** (Ustawienia ▸ Tryb zen lub Ctrl+Shift+Z) pokazuje tylko
planszę, stojak i wyniki, aby grać lub odtwarzać partię, nie mając w
polu widzenia niczego innego. **Wyjdź z zen** w rogu lub ponownie
Ctrl+Shift+Z przywraca wszystko tak, jak było.

- W trybie zen **Enter** od razu zagrywa położony ruch.
- **Ustawienia ▸ Tryb zen** wybiera, co pokazuje tryb zen:
  wyniki, zegary, płytki w worku i ostatni ruch (początkowo włączone)
  oraz opisy planszy i niewidoczne płytki (wyłączone).
- **Zen w partiach z MAGPIE** włącza tryb zen na początku każdej partii z
  MAGPIE.

### Tryb transmisji

Tryb transmisji (na komputerze) zapisuje pliki do folderu dla nakładek
na transmisję, podczas gdy wprowadzasz partię na bieżąco. Otwórz
**Ustawienia ▸ Transmisja**, wybierz folder wyjściowy i włącz jego przełącznik. Plakietka
**Transmisja** po lewej stronie paska stanu pokazuje, że tryb jest
włączony; kliknij ją, aby otworzyć te ustawienia. Wyczyszczenie folderu
wyłącza tryb.

**Kiedy publikuje.** **Po każdym zapisie** (domyślnie włączone), **Po
każdym zatwierdzeniu** i **Po ustawieniu stojaka**, które publikuje po
opuszczeniu pola stojaka, gdy wpiszesz stojak kolejki do zagrania.
Dowolne z nich mogą być włączone jednocześnie. Zapisywane są tylko
poniższe pliki; sama partia jest zapisywana tylko tam, gdzie ją zapiszesz.

**Publikowane:**

- wyniki, niewidoczne płytki i ich liczba
- ostatni ruch z definicją (jego współrzędne w zapisie WatchGCG lub
  francuskie, gdy włączone są współrzędne francuskie)
- blanki na planszy
- statystyki każdego gracza
- obraz planszy (`board.png` lub `.jpg`), wyglądający jak w aplikacji
  lub mający własny wygląd (ustawienia Obraz planszy)

**Co kilka sekund** (jak często – to osobne ustawienie):

- **plik analizy**: najlepsze ruchy trwającej symulacji, przedkońcówki
  lub końcówki (a gdy nic nie trwa – wyświetlanej), z nagłówkiem i
  kolumnami, których format ustawiasz dla każdej z tych trzech
- **obraz wyników** (`results.png`): wyświetlana karta silnika jako
  tabela jej najlepszych ruchów, w wyglądzie obrazu planszy; ile ruchów
  pokazuje oraz czy pokazuje półruchy i warianty końcówki, to osobne
  ustawienia

**Ustawienia ▸ Transmisja** ustalają też nazwę każdego pliku i format, w
jakim jest zapisywany, z pól w nawiasach klamrowych; plik z pustą nazwą
nie jest zapisywany. Definicja ostatniego ruchu pochodzi z definicji
słownika (jego plakietka **Def** w oknie Słowniki).

### Skróty klawiszowe

**Pomoc ▸ Skróty klawiszowe** (Ctrl+/) wyświetla wszystkie skróty i
tam można je zmieniać.

- Kliknij klawisz skrótu, a potem naciśnij wybrany klawisz<!--not-mac-->, z Ctrl lub
  Alt (albo sam klawisz funkcyjny). Backspace zostawia skrót bez
  klawisza<!--/not-mac--><!--mac-->, z ⌘, ⌃ lub ⌥ (albo sam klawisz funkcyjny). Delete
  zostawia skrót bez klawisza<!--/mac-->, a Escape zachowuje dotychczasowy klawisz.
- **Domyślny** obok skrótu przywraca jego pierwotny klawisz, a
  **Domyślne klawisze** przywracają je wszystkim skrótom.
- Menu pokazują skrót każdej pozycji obok niej.
