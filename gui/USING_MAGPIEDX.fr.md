# Utiliser MAGPIEdx

MAGPIEdx est une application d'analyse de parties de jeux de lettres, construite sur le moteur MAGPIE.
Ce guide comporte deux parties :

- Les **parcours** décrivent pas à pas ce que l'on fait le plus
  souvent.
- Les **fonctionnalités** expliquent chaque outil en détail : ce qu'il fait,
  comment lire ses résultats et quels réglages comptent.

Dans l'application, **Aide ▸ Utiliser MAGPIEdx** affiche ce guide. Son champ de
recherche liste les sections qui contiennent chacun des mots que vous tapez et les
surligne dans le texte : Enter passe au résultat suivant, Shift+Enter au précédent.

<!--
Le guide parle des touches et des menus du système sur lequel il tourne.
Écrivez les touches comme Windows (Ctrl+S, Ctrl+Shift+S, Ctrl+clic) : sur
Mac, l'application les affiche comme le Mac (⌘S, ⇧⌘S, ⌘-clic, et ⌃M pour
les raccourcis qu'un Mac donne à la touche Contrôle), et les éléments
Partie ▸ de la fenêtre sous Fichier dans la barre des menus du Mac. Placez un passage propre à un seul système
entre les commentaires "mac" et "/mac", ou "not-mac" et "/not-mac"
(Windows, Linux et le web), comme ci-dessous ; l'application omet celui de
l'autre système (components/guide.rs).
-->

<!--mac-->
Les menus se trouvent dans la barre des menus, en haut de l'écran. Le menu
**MAGPIEdx** contient À propos de MAGPIE, Rechercher les mises à jour…,
Réglages… et Quitter ; **Fichier** contient Nouvelle partie…, Ouvrir un GCG…,
Chercher une partie cross-tables…, Suivre une partie Woogles…, Enregistrer le GCG, Partager… et
Contribuer… ; **Présentation** contient Mode zen et Recherche d'anagrammes… ;
**Analyser** contient Analyser une ou plusieurs parties…, Analyser toutes les
parties de tous les onglets…, Analyser la partie actuelle et Rouvrir la synthèse ;
**Aide** contient Utiliser MAGPIEdx et Raccourcis clavier. **Paramètres ▸
Apparence** désigne MAGPIEdx ▸ Réglages…, puis Apparence.
<!--/mac-->

---

## Parcours

### Mise en route

1. Ouvrez **Paramètres ▸ Dictionnaires** pour voir les dictionnaires, groupés par
   langue, les éditions les plus récentes en premier.
2. Cliquez sur le bouton de téléchargement d'un dictionnaire pour le télécharger.
3. Cliquez sur le bouton rond à côté du nom d'un dictionnaire téléchargé pour en
   faire votre **dictionnaire par défaut**. Les nouvelles parties utiliseront ce
   dictionnaire par défaut, de même que les parties et les positions qui n'indiquent
   pas leur propre dictionnaire.
4. Laissez **Construire les cartes de mots automatiquement** activé (Paramètres ▸
   Tables précalculées). La première fois que vous ouvrez une partie dans un
   dictionnaire, MAGPIEdx construit sa carte de mots, ce qui rend la génération
   des coups et les simulations beaucoup plus rapides.

Quand MAGPIE-DATA publie une nouvelle édition ou des corrections, la section
Dictionnaires affiche la nouvelle édition avec un bouton de téléchargement, ou un
**↻ Mettre à jour** orange sur un dictionnaire que vous avez déjà. Rien n'est
téléchargé tant que vous n'avez pas cliqué.

### Modifier la disposition

La fenêtre est composée de panneaux : les scores, l'Historique, le Moteur, la
grille et le tirage, les lettres non vues et les Notes. Par défaut, MAGPIEdx
choisit la disposition en colonnes qui donne le plus de place à la grille dans
votre fenêtre.

- **Déplacer un panneau :** faites-le glisser par sa poignée (⠿), dans son coin,
  et déposez-le là où vous le voulez.
- **Redimensionner :** faites glisser les séparateurs entre les panneaux.
- **Regrouper ou séparer des onglets :** faites glisser un onglet (Historique ou
  Moteur) par son nom. Déposez-le à côté d'un panneau pour lui donner un cadre à
  lui, ou au milieu de l'autre cadre pour les réunir.
- **Taille du texte :** cliquez dans un panneau, puis appuyez sur Ctrl+= ou
  Ctrl+− (Ctrl+0 la rétablit). Sur la grille, cela règle la taille des lettres
  des jetons ; dans le tirage, celle de toute la rangée.
- **Fenêtres étroites :** les colonnes qui ne tiennent pas se replient en barres
  étroites sur les bords de la fenêtre. Cliquez sur le nom d'une barre pour la
  faire sortir, ou sur **Garder ouverte** pour la déplier.
- **Masquer des panneaux :** Paramètres ▸ Apparence propose Masquer les notes et
  Masquer les lettres non vues.
- **Réinitialiser la disposition :** Paramètres ▸ Apparence ▸ **Réinitialiser la
  disposition**.
- **Ne voir que la partie :** le mode zen (Ctrl+Shift+Z) masque tout sauf la
  grille, le tirage et les scores. Voir [Mode zen](#mode-zen).

### Commencer ou importer une partie

**Une nouvelle partie.** Choisissez **Partie ▸ Nouvelle partie…** (Ctrl+N),
ou Nouvelle partie dans un nouvel onglet… (Ctrl+Shift+N). Choisissez le
dictionnaire, la grille (voir [Dispositions de
grille](#dispositions-de-grille)), la règle de contestation, l'adversaire (un
autre joueur, ou MAGPIE) et les noms des joueurs. Si la partie affichée a des
coups que vous n'avez pas enregistrés, elle reste dans son onglet et la nouvelle
partie s'ouvre dans un autre.

**Un fichier GCG.** Déposez des fichiers GCG n'importe où sur la fenêtre, ou
choisissez **Partie ▸ Ouvrir un GCG…** (Ctrl+O), puis déposez des fichiers sur
sa zone de dépôt ou sélectionnez-les. Vous pouvez aussi coller du texte GCG, un
CGP ou un lien de partage dans le champ situé en dessous. Plusieurs fichiers
s'ouvrent chacun dans son propre onglet. Les fichiers déposés sur la fenêtre
s'ouvrent comme ceux ouverts depuis le Finder (voir ci-dessous).

Sur ordinateur, les fichiers GCG s'ouvrent aussi comme des documents : indiquez-les
au lancement de l'application (`magpiedx game1.gcg game2.gcg`)<!--mac-->, ou
ouvrez-les avec MAGPIEdx depuis le Finder (double-clic, Ouvrir avec, ou en les
déposant sur son icône du Dock), que l'application soit déjà ouverte ou non<!--/mac-->.
Chacun s'ouvre dans un nouvel onglet à côté de celui affiché, et les parties que
vous aviez ouvertes restent, sauf si l'onglet affiché ne contient qu'une nouvelle
partie où rien n'a encore été joué : le premier fichier la remplace alors. Un
fichier déjà ouvert dans un onglet, sans modification, affiche cet onglet.

**Depuis le champ de chargement** de la barre du haut, tapez ou collez l'un des
éléments suivants, puis appuyez sur Enter ou cliquez sur **Charger**
(Ctrl+Shift+Enter, ou Ctrl+clic sur Charger, l'ouvre dans un nouvel onglet) :

- le numéro d'une partie cross-tables (par exemple `62879`), ou un lien vers
  elle :
  - sa page, `cross-tables.com/annotated/62879`, avec ou sans `www.` et
    `http://` ou `https://`. Un lien qui se termine par `#N`, comme celui de
    la page une fois que vous parcourez la partie, l'ouvre à la même position :
    après les N premiers événements de la partie, comptés comme cross-tables
    les compte (chaque coup, échange, passe, contestation et les points de
    fin de partie)
  - l'ancienne page, `cross-tables.com/annotated.php?u=62879`
  - son GCG, par exemple
    `us-central1-xt-firebase.cloudfunctions.net/annotatedGcg?id=62879`
- l'identifiant d'une partie Woogles (par exemple `ebqzNXZoR5`) ou son lien
  `woogles.io/game/…`. Un lien avec `?turn=N`, comme ceux de Woogles quand
  vous parcourez une partie, l'ouvre là où Woogles l'ouvre : au début du
  N-ième tour de la partie, compté comme Woogles les compte (un coup et son
  bonus de contestation, ou le dernier coup et les points de fin de partie,
  forment un seul tour)
- l'URL de n'importe quel fichier GCG sur le web. Dans le navigateur, cela ne
  fonctionne qu'avec les sites qui laissent d'autres sites lire leurs
  fichiers ; si ce n'est pas le cas, téléchargez le fichier et ouvrez-le avec
  Ouvrir un GCG….
- un CGP, qui ouvre cette position
- un lien de partage MAGPIE, qui ouvre la position ou la partie partagée
- sur ordinateur, le chemin d'un fichier GCG ou CGP sur votre ordinateur. Un
  fichier de plusieurs CGP, un par ligne, les liste pour que vous en choisissiez
  un.

Une partie que le champ télécharge (une partie cross-tables ou Woogles, ou l'URL
d'un GCG) est recherchée pendant que vous la tapez ou la collez, et s'affiche sous
le champ une fois trouvée : ses joueurs, et ce que le site dit du lieu et de la
date où elle a été jouée (pour une partie cross-tables, le tournoi, la ronde et
la date ; pour une partie Woogles, le classement des joueurs, son
tournoi ou sa ligue et sa ronde, et le jour où elle a été jouée), son
dictionnaire et son score, avec « pour l'instant » pour une partie Woogles encore
en cours.
C'est cette partie que Charger ouvre : Enter, Charger ou un clic dessus (Ctrl+clic :
dans un nouvel onglet) l'ouvre sans la télécharger de nouveau. S'il n'existe pas
de telle partie, le champ l'indique à cet endroit. Escape masque l'aperçu jusqu'à
ce que vous modifiiez le texte.

Collez plutôt le texte GCG d'une partie, ou plusieurs CGP, dans le champ
d'Ouvrir un GCG….

**Depuis la liste de cross-tables.** Choisissez **Partie ▸
Chercher une partie cross-tables…** (Ctrl+U), ou le lien sous le champ d'Ouvrir
un GCG…, pour chercher parmi les parties annotées sur cross-tables. Les
dernières mises en ligne viennent en tête.

- **Joueur** et **Adversaire** acceptent une partie du nom, ou un joueur choisi
  parmi les noms proposés pendant que vous tapez. **Mot joué** trouve les parties
  où un mot de trois lettres ou plus a été joué, et **Dictionnaire** celles d'un
  dictionnaire donné.
- Cliquez sur une partie pour l'ouvrir (Ctrl+clic : dans un nouvel onglet).
- Sélectionnez-en plusieurs, ou **Tout sélectionner**, pour ouvrir chacune dans
  son propre onglet, ou pour les analyser ensemble comme dans [Analyser
  plusieurs parties](#analyser-plusieurs-parties-sur-ordinateur). Elles restent
  sélectionnées pendant que vous en cherchez d'autres.

**Onglets.** Chaque partie a son propre onglet dans la barre du haut. Ctrl+Tab et
Ctrl+Shift+Tab passent de l'un à l'autre, et Ctrl+W en ferme un, en demandant
d'abord confirmation si la partie a des modifications non enregistrées. Dans un
navigateur, qui garde ces touches pour lui, ce sont Alt+K, Alt+J et Alt+W. Vos
onglets reviennent quand vous relancez l'application.

### Saisir une partie

Saisir une partie, c'est entrer ses coups, que ce soit après coup à partir d'une
feuille de marque ou pendant que la partie se joue.

1. **Tapez le tirage.** Cliquez sur le crayon à côté du tirage (Ctrl+R) et
   tapez jusqu'à 7 lettres ; utilisez ? ou . pour un joker. Ou appuyez sur
   Ctrl+Shift+R (les flèches croisées) pour faire un tirage au hasard parmi les lettres
   non vues.
   Le tirage est facultatif, mais sans lui, seules les lettres jouées sont
   enregistrées comme tirage, et Analyser la partie ne peut pas juger le coup
   équitablement.
2. **Posez le coup.** Cliquez sur la case de départ sur la grille et tapez les
   lettres. Cliquez de nouveau sur la case pour jouer verticalement plutôt
   qu'horizontalement ; Space fait avancer la flèche en laissant une case vide ;
   Backspace reprend la dernière lettre. Shift avec une lettre joue le joker comme
   cette lettre. Pour les lettres qui n'ont pas de touche sur votre clavier, voir
   **Saisir les lettres d'autres langues** dans les fonctionnalités. On peut aussi
   cliquer sur des lettres du tirage, puis sur une case : cliquez-en plusieurs et
   elles sont numérotées, et chaque case cliquée reçoit la suivante.
3. **Ou changez des lettres.** Cliquez sur les lettres du tirage à rejeter, puis
   sur le bouton ⇄ qui prend la place du crayon tant que des lettres sont
   sélectionnées (**Ctrl+X**). L'échange s'ajoute à la liste Coups, sélectionné ;
   l'infobulle du bouton indique ce qu'il garde. Avec moins de 7 lettres dans le
   sac, le bouton est grisé et l'indique. Au clavier, Ctrl+X sans rien de
   sélectionné va au tirage ; là, tapez les lettres à rejeter (ou Space sur
   chaque lettre, Tab pour passer de l'une à l'autre). Une lettre tapée
   sélectionne à chaque fois une lettre de plus de ce type et, une fois toutes
   sélectionnées, les relâche : en appuyant dessus à répétition, on les parcourt
   donc toutes. Backspace relâche la dernière, Escape toutes, et Enter ou Ctrl+X
   les change. Taper `ex IUV` ou `-IUV` dans le champ du coup fait la même chose.
4. **Listez-le ou validez-le.** Enter ajoute le coup à la liste Coups et le
   sélectionne. Quand l'onglet Simulation est ouvert avec une simulation, Enter
   sélectionne plutôt le coup dans sa liste ou, s'il n'y est pas, l'ajoute et
   relance la simulation. **Ctrl+Enter** le valide dans la partie. Enter sur un coup de la
   liste Coups ou Simulation le valide aussi, et Ctrl+T valide le meilleur coup.
5. **Mots non admis.** Un coup qui forme des mots absents du dictionnaire demande
   s'il a été annulé après contestation ou s'il est resté sur la grille. Celui qui
   est resté est marqué d'un `*` ; celui qui a été annulé est enregistré comme le
   coup suivi de son retrait.
6. **Contestations.** Faites un clic droit sur un coup dans l'Historique pour lui
   donner un bonus de contestation ou, avec la règle Double challenge, pour
   enregistrer le tour perdu par le contestataire. Ctrl+Y fait de même pour le
   coup sélectionné ou, si aucun ne l'est, pour le dernier coup joué.
   Avec une règle de bonus, le bouton **+5** à côté du tirage ajoute le bonus au
   coup sélectionné.
7. **Notes.** Tapez dans le panneau Notes pour attacher une note au coup que vous
   allez valider ou, si vous êtes revenu à un tour précédent, au coup qui y a été
   joué. Tapez `$3` puis Tab pour écrire le 3e coup de la liste (avec ses points
   aussi, si vous activez Points avec $3 dans les notes dans Paramètres ▸
   Apparence).
   **Ctrl+;** va aux notes, et Ctrl+Enter y valide le coup. Les notes sont
   enregistrées dans le GCG.
8. **Annuler et copier.** **Ctrl+Z** annule la dernière modification : une lettre
   posée sur la grille, un coup, un bonus de contestation, une note, un tirage ou
   une partie remplacée par une autre. **Ctrl+C** copie le coup sélectionné, sous
   la forme `13C HAT`.
9. **Dépassement de temps.** Une fois la partie finie,
   **Partie ▸ Pénalités de dépassement de temps…**, ou un clic droit sur un
   tour dans l'Historique, retire des points à un joueur qui a dépassé son
   temps.

Parcourez la partie avec les flèches de part et d'autre du tirage, en cliquant
sur les coups dans l'Historique, ou avec Ctrl+B et Ctrl+F (Ctrl+Home et Ctrl+End
pour la première et la dernière position). Un double-clic sur un coup de
l'Historique montre son tour dans le Moteur.

### Analyser une position

1. Allez au tour que vous voulez étudier et vérifiez que le tirage est saisi.
2. Ouvrez les onglets du panneau Moteur :
   - **Coups** (Ctrl+1) classe chaque coup selon son équité statique. Voir
     [Génération des coups](#génération-des-coups-coups).
   - **Simulation** (Ctrl+2, ou Ctrl+M) simule les meilleurs coups. Voir
     [Simulation](#simulation).
   - **Inférence** (Ctrl+3, ou Ctrl+L) infère ce que l'adversaire a gardé. Voir
     [Inférence](#inférence).
   - **Menaces** (Ctrl+4) affiche les coups possibles les plus payants de
     l'adversaire. Voir [Menaces](#menaces).
   - **Avant-fin** (Ctrl+5, ou Ctrl+E) résout l'avant-fin de partie quand il ne
     reste que quelques lettres dans le sac. Voir
     [Avant-fin de partie](#avant-fin-de-partie).
   - **Fin de partie** (Ctrl+5, ou Ctrl+E) résout la fin de partie une fois le
     sac vide, et prend la place de l'onglet Simulation. Voir
     [Fin de partie](#fin-de-partie).
3. Par défaut, un onglet lance son analyse de lui-même quand vous l'ouvrez (cela
   peut se désactiver dans les paramètres), une fois par tour.
   Relancer la lance de nouveau, et le bandeau sous les coups a des boutons Pause
   et Arrêter. Ctrl+P met en pause ou reprend l'analyse en cours.
4. **Modifier la façon d'analyser.** Chaque onglet a ses propres réglages : les
   plus courants pour cette commande se trouvent dans le bandeau sous ses coups
   (la profondeur, le nombre de coups et la limite de temps d'une simulation, par
   exemple), et les autres dans sa section des Paramètres : Génération des coups,
   Simulation, RLAMC, Inférence, et Fin et avant-fin de partie.
   Pour qu'un onglet ne se lance pas de lui-même, désactivez son réglage
   **Simuler à l'ouverture de l'onglet Simulation**, **Inférer à l'ouverture de
   l'onglet Inférence**, **Résoudre à l'ouverture de l'onglet Avant-fin** ou
   **Résoudre à l'ouverture de l'onglet Fin de partie** ; l'onglet n'affiche
   alors que son bouton Simuler, Inférer ou Résoudre, pour le lancer quand vous
   le choisissez. Coups et Menaces sont instantanés et se remplissent toujours
   immédiatement.
5. **N'analyser que certains coups.** Sélectionnez-les (clic, Ctrl+clic,
   Shift+clic ou glisser) dans Coups ou Simulation, puis utilisez la barre qui
   apparaît :
   - **Simuler** lance une nouvelle simulation de ces seuls coups (dans l'onglet
     Simulation, **Simuler à** ajoute plutôt des itérations à chacun d'eux).
   - **Avant-fin** résout l'avant-fin de partie sur ces seuls coups, avec 1 à 4
     lettres dans le sac, ou avec 5 à 7 quand chacun d'eux en laisse 4 ou moins
     dans le sac.
   - **Fin de partie** résout la fin de partie sur ces seuls coups, avec le sac
     vide.
6. **Modifier les scores à la main.** Cliquez sur un score dans le cadre des
   scores du joueur et tapez-en un autre pour voir comment une simulation, une fin
   de partie ou une avant-fin de partie change avec d'autres scores. ↺ remet le
   vrai score. Les scores modifiés ne changent jamais la partie elle-même.

Voir [Fonctionnalités](#fonctionnalités) pour savoir comment lire chaque onglet.

### Analyser une partie

1. Ouvrez ou saisissez la partie. Un tour n'est analysé que si la partie
   enregistre le tirage à partir duquel le coup a été joué. MAGPIE analyse le
   tirage tel qu'il est enregistré : si seules les lettres jouées ont été
   enregistrées (comme le font certains fichiers GCG pour les tirages d'un
   adversaire, et MAGPIEdx quand vous validez un coup sans saisir le tirage),
   il ne compare le coup qu'aux coups que ces lettres permettent, et la note n'a
   donc pas de sens. Saisissez le tirage complet pour les tours qui vous
   intéressent.
2. Choisissez **Analyser ▸ Analyser la partie actuelle**, puis les deux
   joueurs ou l'un d'eux. Ctrl+Shift+A l'analyse pour ceux que vous avez choisis
   en dernier.
3. MAGPIEdx analyse chaque tour dans l'ordre : des simulations tant que le sac
   contient des lettres, des résolutions d'avant-fin de partie vers la fin, et des
   résolutions de fin de partie une fois le sac vide. Vous pouvez consulter
   d'autres tours pendant l'analyse.
4. **Modifier la façon d'analyser.** Paramètres ▸ Analyse contient les
   réglages propres à Analyser la partie : combien de temps simuler chaque
   tour, sa méthode de simulation, combien de temps simuler avec RLAMC,
   jusqu'à combien de lettres dans le sac résoudre l'avant-fin de partie,
   combien de temps consacrer à une avant-fin et à une fin de partie, et
   comment noter les fins de partie. Les simulations prennent le reste de
   leurs réglages (profondeur, nombre de coups, inférence) dans Paramètres ▸
   Simulation. Voir [Analyse de partie](#analyse-de-partie).
5. À mesure que chaque tour se termine, son coup reçoit une note dans l'Historique
   (✓, ?!, ?, ??, ! ou !!). Pointez sur une note pour voir le meilleur coup.
6. Une fois l'analyse terminée, le pied de l'Historique affiche les totaux de
   chaque joueur et un graphique du % de victoire. **Ouvrir ›** sur la ligne
   Analyse complète d'un joueur ouvre son rapport dans un onglet Synthèse.

L'analyse est enregistrée sous forme de rapport, `game.analysis.json`, à côté du
GCG : rouvrir la partie affiche donc ses notes sans rien relancer.
Voir [Analyse de partie](#analyse-de-partie) pour savoir comment les notes sont
attribuées.

### Analyser plusieurs parties (sur ordinateur)

1. Choisissez **Analyser ▸ Analyser une ou plusieurs parties…**. Pour les
   parties déjà ouvertes, choisissez
   **Analyser ▸ Analyser toutes les parties de tous les onglets…** et passez à l'étape 3.
2. Déposez des fichiers GCG ou un dossier sur la zone de dépôt, choisissez un
   dossier, ou tapez un chemin.
3. Choisissez **Les deux joueurs de chaque partie**, ou cochez le nom d'un ou
   plusieurs joueurs pour n'analyser que leurs coups.
4. Les parties s'ouvrent sous la pastille d'une série dans la barre d'onglets,
   avec un onglet **Σ Synthèse** qui se remplit à mesure que chaque partie est
   analysée.

La Synthèse est le rapport d'un joueur sur l'ensemble des parties : ses totaux,
une ligne par partie, chaque tour, ses plus grosses erreurs, les scrabbles qu'il a
manqués et ses coups brillants. Une partie dont le rapport a déjà été établi avec
les mêmes réglages n'est pas analysée de nouveau. Les parties sont analysées avec
les mêmes réglages qu'Analyser la partie (Paramètres ▸ Analyse). Voir
[Rapports et synthèses](#rapports-et-synthèses).

### Jouer contre MAGPIE

1. Choisissez **Nouvelle partie…**, et réglez **Adversaire** sur **MAGPIE**.
2. Choisissez qui commence, et sous **Pendules** si vous jouez **Avec
   pendule** : le temps de départ de chacun (ou, en cochant **MAGPIE commence
   avec un temps différent**, un temps différent pour MAGPIE, pour avantager
   l'un des deux camps), et un incrément facultatif. Voir [Pendules](#pendules).
   **MAGPIE utilise** indique combien de temps il cherche ses coups dans une
   partie sans pendule : autant que dans vos réglages d'analyse, ou selon des
   réglages personnalisés, affichés là.
3. MAGPIE vous distribue votre tirage. Posez votre coup sur la grille et
   appuyez sur Ctrl+Enter (ou Enter, puis de nouveau Enter). Pour changer des
   lettres, sélectionnez-les et appuyez sur le bouton ⇄ (Ctrl+X), puis validez,
   comme dans [Saisir une partie](#saisir-une-partie).
4. La recherche de MAGPIE s'affiche dans l'onglet MAGPIE du panneau Moteur, avec
   son temps. **Jouer maintenant** lui fait jouer le meilleur coup qu'il a trouvé
   jusque-là.
5. Pour terminer la partie plus tôt, cliquez sur **Arrêter de jouer** au pied de
   l'Historique. La partie devient alors une partie ordinaire que vous pouvez
   analyser ou modifier, avec les tirages de MAGPIE visibles, mais vous ne
   pourrez pas reprendre le jeu.

Pendant la partie, les tirages de MAGPIE restent cachés, et l'onglet Coups
masque le rang et l'équité des coups. Avec **Autoriser mes mots non admis**
activé (par défaut), rien ne vous indique qu'un coup forme un mot non admis :
c'est MAGPIE qui décide s'il le conteste. L'attente peut toutefois vous mettre
sur la voie : il lui faut jusqu'à 5 secondes pour juger un mot non admis, alors
qu'un coup valable est joué aussitôt.

MAGPIE décide lui-même comment chercher chacun de ses coups. Sans pendule, il
y passe autant de temps qu'Analyser la partie sur un tour. Pour lui donner ses
propres durées, réglez **MAGPIE utilise**, dans Nouvelle partie, sur
**Réglages personnalisés** (dans Paramètres ▸ Analyse ▸ Jouer contre MAGPIE,
c'est **MAGPIE cherche ses coups**). Voir
[Jouer contre MAGPIE](#jouer-contre-magpie-1) pour savoir comment MAGPIE
choisit ses coups.

### Diffuser une partie (sur ordinateur)

Le mode diffusion écrit des fichiers pour une incrustation de diffusion en direct
pendant que vous saisissez une partie, en entrant ses coups à mesure qu'ils sont
joués (voir [Saisir une partie](#saisir-une-partie)).

1. Ouvrez **Paramètres ▸ Diffusion**.
2. Choisissez un dossier de sortie, puis activez l'interrupteur. Une pastille
   **Diffusion** apparaît à gauche de la barre d'état.
3. Choisissez quand publier : **Après chaque enregistrement** (par défaut),
   **Après chaque validation** et **Après la saisie d'un tirage**.
4. Saisissez la partie comme d'habitude. À chaque publication, MAGPIEdx écrit les
   scores, les lettres non vues, le dernier coup avec sa définition, les jokers,
   les statistiques des joueurs et une image de la grille. Toutes les quelques
   secondes, il écrit aussi ce sur quoi travaille le moteur, sous forme de texte
   et d'image de résultats.

Paramètres ▸ Diffusion règle aussi le nom et le format de chaque fichier, les
colonnes du fichier d'analyse, et l'aspect et la taille des deux images. Voir
[Mode diffusion](#mode-diffusion).

### Suivre une partie sur Woogles (sur ordinateur)

1. Choisissez **Partie ▸ Suivre une partie Woogles…**.
2. Collez le lien ou l'identifiant d'une partie et cliquez sur **Suivre**, ou
   choisissez-en une dans **En cours**, qui liste les parties les plus fortes en
   premier.
3. Ou cliquez sur **Suivre la meilleure partie** pour suivre la partie dont la
   somme des classements des joueurs est la plus élevée. **Meilleure partie dans**
   peut la limiter à un seul dictionnaire.
4. Cochez **Continuer à suivre la meilleure partie** pour passer directement à la
   meilleure partie suivante chaque fois que celle que vous suivez se termine.

La partie s'ouvre dans son propre onglet et se met à jour à mesure que les coups
sont joués. Une pastille **En direct** à gauche de la barre d'état indique le
suivi ; si vous revenez à un tour antérieur, elle propose les nouveaux tours, et ×
arrête le suivi. Vous pouvez analyser une partie suivie pendant qu'elle se joue.

### Contribuer à birdtest (bureau)

[Birdtest](https://birdtest.org) met à l'essai les changements de MAGPIE en
faisant jouer des parties et analyser des positions par de nombreux
ordinateurs. Le vôtre peut aider :

1. Choisissez **Partie ▸ Contribuer…**.
2. Collez votre **Clé d'API**, si vous avez un compte birdtest et voulez que
   le travail vous soit attribué. Laissez-la vide pour contribuer anonymement.
3. Choisissez combien de **Threads** lui donner. Tous ceux de l'ordinateur
   sauf un sont utilisés si vous ne choisissez pas, comme pour l'analyse de
   MAGPIEdx. Donnez-en moins pour en laisser davantage à vos propres analyses
   et aux autres programmes.
4. Cliquez sur **Commencer à contribuer**.

MAGPIE exécute les tâches de birdtest jusqu'à ce que vous l'arrêtiez ou
quittiez, en téléchargeant ce dont une tâche a besoin. Vous pouvez continuer à
utiliser MAGPIEdx. Une puce **Contribution** à gauche de la barre d'état
montre que c'est en cours ; cliquez dessus pour voir la tâche, arrêter ou
suivre le travail. L'arrêt rend la tâche inachevée.

**Suivre sur la grille** montre le travail dans un onglet à part :

- Les **parties** se jouent tour par tour, pas plus vite que **Secondes par
  tour en suivant**. Quand MAGPIE joue de longues parties une à la fois, vous
  commencez par celle en cours : la grille la rattrape, puis montre chaque
  coup dès qu'il est joué.
- Les **paires de parties** montrent la première partie puis la seconde, jouée
  avec les mêmes lettres et les places échangées. **Autre partie**, dans la
  barre d'état, passe de l'une à l'autre.
- Les **tirages d'ouverture** montrent le tirage, puis le meilleur coup de
  MAGPIE, avec ses cinq meilleurs coups dans les Notes.

Quand l'un d'eux est terminé, le prochain à commencer prend sa place : vous
voyez donc une partie du travail plutôt que tout. Revenez à un tour précédent,
et la grille reste sur cette partie jusqu'à ce que vous reveniez à son dernier
tour. × ou la fermeture de l'onglet arrête le suivi, après vous avoir demandé
si la contribution doit continuer. Les parties dans un dictionnaire que vous
n'avez pas installé ne peuvent pas être montrées avant que vous l'ajoutiez dans
**Paramètres ▸ Dictionnaires**.

Votre clé est conservée sur cet ordinateur dans `contribute.txt`, dans le
dossier de l'application, lisible par vous seul. Elle ne figure pas parmi les
réglages qu'écrit **Exporter les paramètres…**. Pour la supprimer, videz la case et
recommencez à contribuer.

### Enregistrer et partager

- **Enregistrer le GCG** (Ctrl+S) enregistre par-dessus le fichier de la partie ;
  **Enregistrer le GCG sous…** (Ctrl+Shift+S) en demande un nouveau. Le titre de
  la fenêtre affiche \* tant que la partie a des modifications non enregistrées.
- **Partie ▸ Partager…** crée un lien vers la position affichée ou vers la
  partie entière, copie la position en CGP ou la partie en GCG, ou enregistre le
  GCG. **Ouvrir un lien…** ouvre un lien que quelqu'un a partagé avec vous.

### Personnaliser MAGPIEdx

- **Paramètres** (Ctrl+,) contient tous les réglages, une section à la fois. Le
  champ de recherche de son en-tête trouve n'importe quel réglage par son nom ou
  sa description. **Exporter les paramètres…** et **Importer les
  paramètres…** transfèrent vos réglages vers un autre ordinateur.
  Les réglages que la plupart des gens n'ont jamais besoin de modifier
  s'affichent quand vous cliquez sur **Afficher les paramètres avancés**, sous
  les réglages d'une section ;
  **Toujours afficher les paramètres avancés**, tout en haut, les garde
  affichés. La recherche les trouve dans tous les cas.
- **Aide ▸ Raccourcis clavier** (Ctrl+/) liste tous les raccourcis et permet de
  les modifier. Voir [Raccourcis clavier](#raccourcis-clavier).
- **Paramètres ▸ Apparence** règle le thème, les jetons, les couleurs, les cases
  de couleur, les libellés de la grille, l'ordre du tirage et les polices, ainsi
  que les **coordonnées** : Standard (8D horizontal, D8 vertical : lignes
  numérotées, colonnes en lettres) ou Français (H4 horizontal, 4H vertical :
  lignes en lettres, colonnes numérotées). Automatique, le réglage par défaut,
  choisit Français pour les parties jouées avec un dictionnaire
  français. Les coups sont affichés, et se tapent dans le champ du coup et le
  filtre, dans les coordonnées affichées ; les parties enregistrées (GCG), les
  positions (CGP) et les liens de partage utilisent toujours les coordonnées
  standard.
- **Paramètres ▸ Réinitialisation** rétablit les éléments que vous cochez : les
  réglages, les parties et les onglets, les analyses conservées et (sur
  ordinateur) les dictionnaires téléchargés.

### Rester à jour (sur ordinateur)

MAGPIEdx recherche une nouvelle version au démarrage quand Paramètres ▸ Session
le demande, et **Partie ▸ Rechercher les mises à jour…** lance la recherche
tout de suite. **Mettre à jour maintenant**, dans le bandeau, télécharge le
programme d'installation et l'ouvre, et **Nouveautés** affiche les notes de
version.

---

## Fonctionnalités

### Génération des coups (Coups)

L'onglet **Coups** liste les meilleurs coups pour le tirage, classés par
équité statique : le score du coup plus la valeur des lettres qu'il garde (son
reliquat), corrigés par les tables d'ajustement positionnel (PAT) du
dictionnaire, qui pèsent ce que le coup ouvre ou ferme sur la grille, et, vers
la fin de la partie, par des ajustements d'avant-fin de partie. L'ajustement
positionnel est activé par défaut pour les dictionnaires qui ont ces tables,
sur la grille standard. Les colonnes sont le rang (N°), le coup, son score
(Pts), son reliquat (Rel), la valeur du reliquat (Val, avec son ajustement aux
lettres non vues, s'il y en a un), l'ajustement positionnel (AjP), son équité
brute (Brut : le score et la valeur propre du reliquat, sans ajustement aux
lettres non vues ni AjP) et son équité (Éq). Le score, Val et AjP
s'additionnent pour donner Éq, à l'exception de tout ajustement d'ouverture ou
d'avant-fin de partie. Brut est masqué tant qu'il n'est pas
coché dans **Colonnes affichées** (Paramètres ▸ Génération des coups). L'onglet
Simulation peut aussi afficher Val, AjP, Brut et Éq, qu'il masque au départ ; ils sont omis dans une partie contre MAGPIE, qui
masque les équités, et en fin de partie, où l'ajustement de fin de partie
prend leur place. Cliquez sur l'en-tête d'une colonne pour trier selon elle,
de la plus haute à la plus basse valeur ; cliquez de nouveau pour inverser
l'ordre.

**Disposer les colonnes.** Glissez l'en-tête d'une colonne pour la déplacer :
une ligne montre où elle ira, et Échap la remet en place. Faites un clic droit
sur un en-tête pour déplacer sa colonne à gauche ou à droite, ou pour la
masquer. Quand un en-tête a le focus, ← et → déplacent sa colonne et Suppr la
masque. Les listes Coups et Simulation partagent le même ordre, mais chacune
affiche ses propres colonnes. La colonne du coup peut se déplacer mais
s'affiche toujours, et les colonnes des coups d'anticipation d'une simulation
se déplacent et se masquent ensemble. **Colonnes affichées**, dans **Paramètres ▸
Génération des coups** pour la liste Coups et dans **Paramètres ▸ Simulation**
pour la liste Simulation, a une case pour chaque colonne, qui réaffiche une
colonne masquée où elle était, et peut masquer séparément les scores (CnP) et
les probabilités de scrabble (CnS) des coups d'anticipation. **Réinitialiser les
colonnes**, présent dès que vous changez quelque chose, rétablit l'ordre initial
et les colonnes que la liste affichait au départ.

- **Coups** règle le nombre de coups listés. Paramètres ▸ Génération des coups
  peut en lister un nombre différent selon le nombre de lettres dans le sac.
- **Ajouter le coup** (ou Enter dans le champ du coup) ajoute un coup que vous
  tapez, à son rang.
- **Vider la liste** vide la liste jusqu'à **Générer** (Ctrl+G).
- **Filtre** (Ctrl+H) ouvre un champ au-dessus de la liste qui ne garde que les
  coups que vous désignez, comme le fait `shmoves` en ligne de commande : une case
  (`8D`, ou `H4` en coordonnées françaises) pour les coups qui y commencent, les
  premières lettres d'un mot (`ZO`, lettres traversées comprises), les deux
  (`4K OY`), `-` pour les échanges et les passes (`- OO` pour les échanges de
  lettres commençant par OO), ou un nombre (`5`) pour les premiers coups. Il
  fonctionne dans Coups, Simulation, et les listes Avant-fin et Fin de partie, et
  reste masqué tant que vous ne l'ouvrez pas. Une ligne sous le champ indique ce
  qu'il garde, et Escape ou **Effacer** le vide et le masque.
- Sélectionnez des coups et utilisez la barre qui apparaît pour **Simuler** ces
  seuls coups (ou résoudre l'**Avant-fin** ou la **Fin de partie** sur eux, quand
  le sac le permet), en **Valider** un, ou les **Retirer**.

L'équité statique est rapide mais ne regarde pas plus loin. Utilisez une
simulation pour bien comparer les meilleurs coups.

### Simulation

Une **simulation** joue chaque candidat de nombreuses fois, sur quelques tours
de profondeur, et mesure ses performances. Les tirages de l'adversaire sont
tirés d'après ce que l'inférence dit qu'il a gardé (voir
[Inférence d'abord](#simulation) ci-dessous), et au hasard parmi les lettres
non vues quand il n'y a rien à inférer ou quand l'inférence est désactivée.

La simulation classe les coups par **utilité combinée**, un mélange pondéré de la
probabilité de gagner et de l'écart espéré (par défaut, le % de victoire pèse deux
fois plus que l'écart). L'écart est mis à l'échelle de sorte que chaque point
supplémentaire compte d'autant moins que l'écart est déjà grand. Le % de victoire
décide encore de la plupart des choix, tandis que l'écart départage les coups que
le % de victoire ne distingue pas, comme dans une partie presque gagnée ou
perdue. Le tableau liste les coups dans cet ordre par défaut.

**Lire le tableau**

- **%V** et **ÉqS** sont la probabilité de victoire et l'équité moyenne du coup sur
  ses parties simulées. **Show the ± margins** (Paramètres ▸ Simulation,
  désactivé au départ) met à côté de chacun sa marge d'erreur, au niveau de
  confiance réglé au même endroit.
- **UC**, affiché quand il est coché dans **Colonnes affichées** (Paramètres ▸
  Simulation), est l'utilité combinée du coup, en pourcentage.
- **Trier les coups par** (Paramètres ▸ Simulation) les liste plutôt par % de
  victoire ou par équité de simulation. Cliquer sur l'en-tête d'une colonne trie selon cette
  colonne.
- **Éq** peut être affichée de la même manière. C'est l'équité avant la
  simulation, comme dans l'onglet Coups : pointez-en une pour voir comment elle
  se calcule.
- **Retirer** (ou Delete) ôte de la liste les coups sélectionnés.
- **#** numérote les coups dans l'ordre affiché.
- **Identique à 13C OoN, 1 point de moins**, à la place des résultats d'un
  coup : cet autre coup pose les mêmes lettres sur les mêmes cases et garde le
  même reliquat, donc celui-ci ne peut pas valoir plus. La simulation l'écarte
  après quelques itérations, et il reste en dernier quel que soit le tri.
  Cliquez sur la note pour aller à l'autre coup.
- **Utilité combinée : poids du % de victoire, poids de l'écart et échelle de
  l'écart** (Paramètres ▸ Simulation) règlent le mélange. Un poids de l'écart de 0
  classe selon le seul % de victoire ; l'échelle de l'écart est l'écart, en
  points, auquel l'écart compte pour environ les trois quarts de son poids.
- **Itér** est le nombre d'itérations que le coup a reçues.
- **Coups d'anticipation.** Chaque coup d'anticipation après le coup (C1 est la
  réponse de l'adversaire, C2 votre coup suivant, et ainsi de suite) a le score
  moyen et la probabilité de scrabble de celui qui joue alors. Les deux premiers
  ont des colonnes ; Paramètres ▸ Simulation règle combien en ont, ou les affiche
  tous sous le coup sur lequel vous cliquez.
- Un petit point marque le coup réellement joué.

**Réglages sous le tableau**

- **Profondeur :** combien de tours chaque partie simulée anticipe.
- **Coups :** combien des meilleurs coups sont simulés.
- **Limite de temps :** en secondes, ou aucune. Sans limite, la simulation
  s'arrête d'elle-même une fois sûre du meilleur coup, ou quand vous l'arrêtez.
- **min :** le nombre minimal d'itérations que reçoit un coup avant que la
  simulation puisse l'écarter.
- **Méthode :** comment fonctionne la simulation, MC, LAMC ou RLAMC. Les
  paramètres contiennent la méthode par défaut et celle pour un sac presque
  vide. Voir [Méthodes de
  simulation](#méthodes-de-simulation-mc-lamc-et-rlamc).

**Plus**

- **Inférence d'abord.** Par défaut (**Inférer d'abord le tirage adverse**,
  Paramètres ▸ Simulation), une simulation infère d'abord le tirage de
  l'adversaire à partir de son dernier coup, et fait ses tirages d'après cette
  inférence. D'ici là, la liste montre les coups à simuler, à 0 %. L'onglet Inférence affiche alors la même inférence. Il n'y a rien à
  inférer au premier coup de la partie ni après un coup où l'adversaire a joué
  toutes ses lettres, et les tirages sont alors aléatoires.
- **Simuler à.** Sélectionnez des coups et cliquez sur **Simuler à** pour simuler
  chacun d'eux jusqu'au nombre d'itérations réglé dans Paramètres ▸ Simulation ▸
  Simuler les coups sélectionnés jusqu'à.
- **Carte de chaleur.** Quand un coup est sélectionné, la grille montre où ses
  parties simulées posent des lettres. **Coup** choisit le tour après le coup,
  et **Scrabbles seulement** ne compte que les scrabbles. **Pourcentages**
  écrit sur chaque case sa part. Ses couleurs sont
  dans Paramètres ▸ Simulation.
- **Bibliothèque d'ouvertures** (sur ordinateur). Pour le premier coup d'une
  partie, une simulation affiche des résultats simulés à l'avance quand la
  bibliothèque d'ouvertures du dictionnaire est téléchargée (le badge **Biblio**
  dans Dictionnaires). **Simuler plutôt** lance une nouvelle simulation à la
  place.

### Méthodes de simulation (MC, LAMC et RLAMC)

**Méthode**, sous le tableau de l'onglet Simulation, choisit comment fonctionne
une simulation. Vous pouvez en changer quand vous voulez :

- **MC** (Monte Carlo) est la simulation standard, et celle par défaut. Elle
  simule les meilleurs coups en équité statique, et dans ses parties simulées
  chaque joueur joue simplement le meilleur coup en équité statique.
- **LAMC** (Monte Carlo localement adaptatif) cherche d'abord parmi tous les
  coups ceux qui méritent d'être simulés : il peut donc trouver un bon coup
  que l'équité statique classe trop bas pour être simulé. Ses parties simulées
  sont celles de MC.
- **RLAMC** (Monte Carlo localement adaptatif récursif) choisit les coups à
  simuler comme LAMC, et fait aussi du choix de chaque joueur dans une partie
  simulée une petite recherche à part entière, menée du point de vue de ce
  joueur, avec les seules lettres qu'il peut connaître. Tard dans la partie,
  le meilleur coup statique est souvent mauvais, si bien que les parties
  simulées de MC peuvent mal juger un candidat ; RLAMC est plus lent, mais ses
  résultats sont en moyenne plus fiables vers la fin de la partie.

RLAMC est une fonctionnalité nouvelle et expérimentale, avec de nombreux
paramètres, dont les valeurs par défaut sont réglées pour donner les
meilleures performances sur des positions variées.

- **Paramètres ▸ Simulation ▸ Méthode de simulation** règle la méthode pour
  vous : une méthode **Par défaut**, et celle à laquelle passer dès que le sac
  contient un certain nombre de lettres ou moins (au départ MC pour les deux, et
  11 lettres). C'est avec peu de lettres dans le sac que RLAMC aide le plus. Une
  méthode choisie sous le tableau reste jusqu'à ce que les paramètres en
  demandent une autre, par exemple quand le sac descend à ce nombre, ou jusqu'à
  ce que vous fermiez MAGPIEdx.
- **Temps :** RLAMC a besoin de plus de temps que les autres pour se
  stabiliser : dans l'onglet Simulation, donnez-lui une limite de quelques
  minutes, ou aucune. Analyser la partie a pour lui une limite de temps plus
  longue, qui lui est propre.
- **Analyser la partie** a sa propre méthode (Paramètres ▸ Analyse) : au départ
  MC, puis RLAMC tard dans la partie. **MAGPIE**, quand vous jouez contre lui,
  choisit lui-même entre MC et LAMC. Voir [Jouer contre
  MAGPIE](#jouer-contre-magpie-1).
- **Paramètres ▸ RLAMC** contient les réglages détaillés, avec une colonne par
  niveau de recherche. La plupart des gens n'ont jamais besoin de les modifier.

### Inférence

L'**inférence** déduit ce que l'adversaire a probablement gardé, à partir du
coup qu'il vient de jouer. Elle cherche tous les tirages qu'il a pu avoir pour
lesquels son coup était un choix raisonnable.

- L'en-tête indique le coup inféré et combien de tirages ont pu le produire.
- **Lettres gardées** donne, pour chaque lettre, la probabilité qu'elle soit sur
  son tirage, sa probabilité pour un tirage au hasard, et la différence (Diff).
  Cliquez sur un en-tête pour trier.
- L'inférence a besoin d'un coup avant le tour pour inférer.
- **Inférer à l'ouverture de l'onglet Inférence** (Paramètres ▸ Inférence, activé
  par défaut) peut être désactivé ; l'onglet n'affiche alors que son bouton
  Inférer.
- Les simulations utilisent l'inférence pour faire les tirages de
  l'adversaire : une bonne inférence rend donc les simulations plus précises.
- **Inférer avec le réseau de croyances** (Paramètres ▸ Inférence, ou
  l'interrupteur **Réseau de croyances** de l'onglet ; activé au départ)
  estime avec le réseau de croyances de Zeroberry, un portage en C du réseau
  d'int3/zeroberry par Jez Ng (poids sous licence MIT), au lieu de l'inférence
  propre de MAGPIE. Ses poids, issus de NWL23, viennent avec les données d'un
  dictionnaire anglais ; dans une partie où ils manquent, la case est grisée et
  dit pourquoi. Une étiquette à côté du coup indique qui a fait l'estimation, et
  pourquoi le réseau n'a pas été utilisé alors qu'il était activé.
- Après un mot non admis repris, l'onglet le nomme et montre les lettres qu'il
  a révélées et que l'adversaire a encore, dessinées en jetons ; les tirages
  affichent ces lettres en jetons pleins et celles qui sont supposées en
  lettres simples. Juste après le mot non admis, rien n'est estimé sur le
  reste du tirage : c'est une pioche au hasard (l'inférence propre de MAGPIE,
  sans le réseau de croyances, infère à partir du mot non admis comme s'il
  avait été accepté, et le dit). Un mot non admis resté sur la grille est
  nommé, car l'inférence propre de MAGPIE le traite comme un coup valable.

### Menaces

**Menaces** liste les coups les plus payants de l'adversaire avec les lettres que
vous ne voyez pas. Chaque menace s'affiche sur la grille dans la couleur de
l'adversaire. **Menaces affichées** règle combien en sont listées.

Avec un de vos coups sur la grille, que vous l'ayez posé ou sélectionné dans
un autre onglet, les menaces sont celles qui suivent ce coup, et la grille
continue de le montrer.

### Avant-fin de partie

L'**avant-fin de partie** correspond aux derniers tours avant que le sac se vide.
Quand il ne reste que quelques lettres dans le sac, l'onglet **Avant-fin**
apparaît à côté de Simulation et la résout : pour chaque coup candidat, il essaie
tous les tirages possibles et résout chaque fin de partie qui en découle. Avec
quelques lettres de plus dans le sac, il ne résout que les coups qui en laissent
suffisamment peu.

Une résolution n'est pas toujours exacte. Jusqu'où elle va dépend du nombre de
lettres non vues et de ses réglages (Paramètres ▸ Fin et avant-fin de partie),
et là où calculer la réponse complète prendrait trop de temps, elle fait des
approximations raisonnables :

- **Profondeur des fins de partie** (3 coups par défaut) : chaque fin de partie
  après que le sac s'est vidé est explorée sur ce nombre de coups, et une suite
  qui continue au-delà est jouée jusqu'au bout avec les coups les plus payants :
  son résultat est donc une estimation. 0 explore chaque suite jusqu'à la fin de
  la partie, ce qui est exact mais beaucoup plus lent.
- **Limite de temps** (aucune par défaut) : sans limite, chaque candidat est
  entièrement résolu. Avec une limite, la résolution procède par étapes : elle
  juge d'abord rapidement chaque coup, puis résout les meilleurs de plus en plus
  profondément, et elle a toujours une réponse issue de la dernière étape
  terminée.
- **Adversaire pessimiste** et **Anticipation imbriquée** (tous deux activés par
  défaut) déterminent comment l'adversaire est modélisé : comme s'il pouvait voir
  votre tirage et l'ordre du sac, de sorte qu'une probabilité de victoire est
  une borne inférieure garantie ; et en résolvant aussi les propres avant-fins de
  partie de l'adversaire, pour de meilleures décisions et des résolutions plus
  lentes.

Pour la plupart des avant-fins de partie avec 1 ou 2 lettres dans le sac, et dans
certaines situations, une résolution complète avec des fins de partie à 3 coups
est réalisable.

**Lire les résultats**

- Les coups sont groupés selon la profondeur à laquelle ils ont été résolus et
  classés par % de victoire. Chacun affiche ses victoires, nuls et défaites sur
  l'ensemble des pioches.
- Cliquez sur un coup pour voir ses pioches, dans les colonnes de l'onglet Fin de
  partie : V, N ou D (victoire, nul ou défaite) sur fond plein quand l'écart de la
  pioche est exact ou ≈ quand c'est une estimation, les
  lettres piochées, combien des pioches possibles vont dans ce sens (Pds), la
  réponse de l'adversaire et son score quand la résolution a trouvé la meilleure
  suite, l'écart final (ou le résultat), la valeur (combien d'écart la fin de
  partie de la pioche fait gagner ou perdre) et la profondeur à laquelle elle a été
  explorée.
- Cliquez sur une pioche pour ouvrir le reste de sa suite, un coup par ligne avec
  l'écart et la valeur après chacun, comme dans l'onglet Fin de partie, et
  choisissez un coup pour voir la grille après lui. Une pioche dont la résolution
  n'a pas trouvé la meilleure suite est résolue exactement quand vous l'ouvrez, ce
  qui prend un instant : sa ligne affiche alors l'écart exact, la réponse et V, N ou D
  sur fond plein.
- Pendant la résolution, le tableau **En cours** montre ce sur quoi elle
  travaille.

**Ignorer l'écart** (activé au départ) fait chercher à la résolution uniquement
les victoires, ce qui est beaucoup plus rapide. Elle prouve alors seulement si
chaque pioche gagne, fait match nul ou perd, et c'est tout ce qu'une pioche
affiche tant que vous ne l'ouvrez pas. Désactivez-le pour résoudre chaque pioche
pour son écart, ce qui aide dans les parties qui ne sont pas serrées, où tous les
coups gagnent ou tous les coups perdent. Avec des fins de partie de quelques
coups seulement (la pastille **Fins de partie à n coups**), ces écarts peuvent
différer des écarts exacts, que l'ouverture d'une pioche permet de trouver.

### Fin de partie

Quand le sac est vide, l'onglet **Fin de partie** prend la place de Simulation et
résout la fin de partie : la meilleure suite de coups pour les deux joueurs
jusqu'à la fin de la partie.

- Chaque suite donne le score de son premier coup, l'**écart** à la fin de la
  suite et la **valeur** (l'écart que gagne le joueur dont c'est le tour).
- La lettre avant un coup est son résultat pour le joueur dont c'est le tour : V
  pour une victoire, N pour un nul, D pour une défaite. Sur fond plein, la suite
  est entièrement résolue pour cette profondeur. Dans un anneau, la recherche peut
  encore la changer. Un anneau en pointillé signifie que la résolution est en
  pause, et un carré en pointillé qu'elle s'est arrêtée avant de résoudre la suite.
- **Profondeur** indique sur combien de coups la recherche est allée ; elle
  augmente à mesure que la résolution se poursuit.
- Cliquez sur un coup pour ouvrir sa suite, un coup par ligne, avec les lettres
  restées dans le tirage de celui qui n'a pas fini. Cliquez sur un coup pour le
  voir sur la grille.
- **Suites affichées** règle combien de suites sont listées. Une fois la
  meilleure suite trouvée, le solveur traite les autres une par une.

### Analyse de partie

**Analyser la partie** analyse chaque tour d'une partie et note chaque coup.

**Comment les tours sont analysés** (Paramètres ▸ Analyse)

- Avec des lettres dans le sac, un tour est simulé pendant le temps que vous
  réglez, avec RLAMC tard dans la partie par défaut.
- Une avant-fin de partie est résolue exactement quand le sac contient aussi peu
  de lettres que vous l'avez réglé, et simulée au-delà.
- Avec le sac vide, la fin de partie est résolue.
- Un mot non admis est analysé comme s'il avait été annulé après contestation.
- **Vos propres analyses comptent.** Un tour que vous avez déjà simulé, ou
  dont vous avez résolu l'avant-fin ou la fin de partie, en parcourant la
  partie, est noté d'après votre analyse au lieu d'être analysé de nouveau,
  pourvu qu'elle contienne le coup joué (révélations masquées ou non). Votre
  simulation doit être à la profondeur que règle Paramètres ▸ Simulation, et
  votre résolution d'avant-fin de partie, avec Ignorer l'écart désactivé, doit
  être allée à son terme. **Réutiliser mes simulations**, **Réutiliser mes
  résolutions d'avant-fin de partie** et **Réutiliser mes résolutions de fin
  de partie** désactivent cela pour chaque type : Analyser la partie analyse
  alors ces tours lui-même, et son analyse remplace la vôtre.

Les **notes** suivent l'échelle de Macondo, selon le % de victoire qu'un coup a
perdu par rapport au meilleur coup trouvé, de la moins grave à la plus grave :

| Note | Signification |
| ---- | ------------- |
| ✓    | optimal       |
| ?!   | imprécision   |
| ?    | erreur        |
| ??   | gaffe         |

- **Une partie déjà décidée.** Quand le sac contient encore plus d'un
  tirage complet et que le % de victoire du meilleur coup est pratiquement
  de 0 % ou de 100 %, tous les coups ont presque le même % de victoire, et le
  % de victoire perdu ne permet pas de distinguer un bon coup d'un mauvais. Dans
  ce cas, c'est l'**équité perdue** qui décide de la note : un coup qui garde
  l'équité du meilleur coup à une fraction de point près est optimal, et plus il
  cède d'équité, plus sa note est mauvaise. Avec un tirage complet ou moins
  dans le sac, c'est le % de victoire (et, en fin de partie, l'écart) qui décide,
  comme d'habitude.
- En fin de partie, un coup qui change le résultat est une gaffe : il perd 100 %
  de victoire pour une victoire changée en défaite, 50 % pour une victoire changée
  en nul ou un nul changé en défaite. Celui qui garde le résultat est noté selon
  les points qu'il coûte : l'échelle du % de victoire à 2,26 points par
  pourcentage (moins de 1, optimal ; jusqu'à 7, une imprécision ; jusqu'à 16, une
  erreur ; au-delà, une gaffe), ou toujours optimal quand **Noter les fins de
  partie selon** est réglé sur Victoire ou défaite. Le rapport affiche les deux :
  le % de victoire perdu, et les points perdus sous forme d'équité perdue.
- Un coup optimal qui était à 10 points du meilleur en simple équité statique est
  **! très bon**, et un coup à 20 points derrière, **!! brillant**.
- Un **scrabble manqué** est un tour où le meilleur coup était un scrabble et où
  aucun scrabble n'a été joué.

**Totaux.** Le pied de l'Historique affiche l'**indice d'erreur** de chaque
joueur (ses imprécisions, erreurs et gaffes comptées ensemble, une gaffe comptant
le plus), son % de victoire et son équité perdus au total et par tour, et les
scrabbles qu'il a manqués. **Masquer** les cache.

**Graphique du % de victoire.** Sous les totaux, le graphique suit le % de
victoire du premier joueur après chaque tour, ombré de la couleur du joueur en
tête, avec un point pour chaque erreur. Cliquez sur un tour pour y aller.

**Paramètres ▸ Historique ▸ Marques de notation** affiche les notes pour les
joueurs analysés (par défaut), pour les deux joueurs, ou pour aucun.

### Rapports et synthèses

Chaque analyse est enregistrée sous forme de rapport, `game.analysis.json`, à côté
du GCG de la partie (une partie jamais enregistrée garde son rapport dans le
dossier de données de l'application). Ouvrir un GCG qui a un rapport affiche ses
notes sans rien relancer.

Un **onglet Synthèse** affiche le rapport d'un joueur, pour une partie ou pour
toute une série :

- **Totaux** : indice d'erreur, % de victoire et équité perdus, et scrabbles
  manqués, par partie et par tour.
- **Parties** : une ligne par partie. Cliquez sur une partie pour voir ses tours
  et son graphique du % de victoire ; cliquez sur un tour pour voir la grille, les
  lettres non vues et les meilleurs coups, et sur **Ouvrir à ce tour ›** pour y
  ouvrir la partie.
- **Plus grosses erreurs**, **Scrabbles manqués** et **Coups brillants**, chacun
  avec un lien vers son tour.
- **Copier en texte** et **Copier en CSV** copient la synthèse.
- **Analyser ▸ Rouvrir la synthèse** (Ctrl+Shift+T) rouvre une synthèse que vous
  avez fermée.

### Jouer contre MAGPIE

MAGPIE ouvre la partie avec la bibliothèque d'ouvertures du dictionnaire, quand
elle est téléchargée. Ensuite, il simule tant que le sac contient plus de 4
lettres (souvent après avoir inféré votre tirage d'après votre dernier coup),
résout l'avant-fin de partie quand il en reste de 1 à 4, et résout la fin de
partie une fois le sac vide.

- **Il décide lui-même comment chercher,** d'après le sac, le score et le temps
  dont il dispose : combien de coups simuler et à quelle profondeur, s'il faut
  inférer votre tirage, etc. Paramètres ▸ Simulation ne change pas sa façon de
  jouer, sauf les poids et l'échelle de l'écart de l'utilité combinée, ni
  Paramètres ▸ Inférence, sauf la marge.
- **Ce que vous pouvez choisir** (Paramètres ▸ Analyse ▸ Jouer contre MAGPIE),
  c'est s'il infère votre tirage, s'il se sert pour cela du réseau de croyances,
  s'il joue d'après la bibliothèque d'ouvertures et s'il utilise RLAMC dans ses
  simulations. Chacun est sur **Automatique**, **Activé** ou **Désactivé**. Le
  réseau de croyances devine aussi votre tirage dans l'avant-fin de partie.
- **Sans pendule**, chaque recherche dure aussi longtemps que celles d'Analyser
  la partie (Paramètres ▸ Analyse). **MAGPIE cherche ses coups ▸ Réglages
  personnalisés** lui donne ses propres durées. Tard dans la partie, les
  simulations de MAGPIE durent plus longtemps : quand la méthode d'Analyser la
  partie passe à RLAMC, ou selon les réglages personnalisés. Elles utilisent
  alors RLAMC s'il est sur Automatique. S'il est sur Activé, toutes les
  simulations l'utilisent et durent aussi longtemps.
- **Avec pendule**, MAGPIE répartit le temps de chaque coup sur sa propre
  pendule, en comptant l'incrément. Il s'arrête plus tôt quand aucun autre coup
  ne peut être assez meilleur pour que cela compte. Il n'utilise RLAMC que s'il
  est sur Activé.
- **Pendant qu'il cherche,** l'onglet MAGPIE du panneau Moteur dit aussi
  comment il a choisi son dernier coup.
- **Mots non admis.** Avec **Autoriser mes mots non admis** activé, MAGPIE
  décide s'il conteste vos mots non admis, en jugeant d'après les lettres que
  vous avez jouées ; il laisse un mot non admis sur la grille quand cela lui
  rapporte davantage. Désactivez le réglage et il conteste tous les mots non
  admis.
- Le panneau Notes sert à vos propres notes sur la partie ; elles ne sont pas
  enregistrées dans le GCG.

### Dispositions de grille

**Paramètres ▸ Dispositions de grille** crée et modifie les grilles sur
lesquelles une partie peut se jouer. Vos dispositions sont listées à gauche,
après la standard.

- **En commencer une :** choisissez la grille standard ou une des vôtres à
  modifier, ou **+ Nouvelle grille vierge** pour une grille de cases
  ordinaires.
- **La peindre :** choisissez une case (ordinaire, lettre double, triple ou
  quadruple, mot double, triple ou quadruple, ou bloquée) et cliquez ou
  glissez sur la grille. **Chaque clic peint** peint aussi les images miroir
  d'une case. **Case de départ** déplace l'★, que le premier coup doit
  couvrir. Annuler (Ctrl+Z) retire un trait, et Effacer rend toutes les cases
  ordinaires.
- **Au clavier :** sur la grille, les flèches déplacent, Espace peint, et 0 à
  8 choisissent quoi peindre.
- **L'enregistrer :** tapez un nom (lettres, chiffres, - et \_) et cliquez sur
  **Enregistrer**. Sous un autre nom, **Enregistrer comme nouvelle** garde
  aussi l'ancienne. La grille standard ne peut pas être remplacée :
  enregistrez vos modifications sous un nom à elles.
- **Y jouer :** **Nouvelle partie dessus…**, ou choisissez-la comme Grille
  dans Nouvelle partie…. Les nouvelles parties gardent la dernière grille
  choisie.

Aucune lettre ne va sur une case bloquée, et un mot s'y arrête comme au bord
de la grille.

MAGPIE ne peut pas jouer sur une grille où un seul coup pourrait multiplier une
lettre par plus de 255, par exemple avec six mots triples sur une même
ligne. Pendant que vous peignez, l'éditeur indique les lignes et les colonnes
en cause, et il n'enregistre pas la disposition tant qu'il en reste. Une
disposition enregistrée par une version antérieure est marquée ⚠ dans la
liste : retirez-lui des bonus et enregistrez-la, ou supprimez-la.

Le GCG d'une partie nomme sa disposition mais ne contient pas ses cases. Si
vous modifiez une disposition, ses parties enregistrées s'ouvrent sur la
grille telle qu'elle est maintenant, leurs coups comptés avec elle ; si vous
la supprimez, elles ne s'ouvriront plus tant qu'une disposition ne portera pas
de nouveau ce nom. Pour ouvrir une telle partie sur un autre ordinateur,
créez-y la même disposition. Les liens de partage ne valent que pour la grille
standard.

Sur ordinateur, les dispositions sont des fichiers texte dans le dossier
`layouts` des données de l'application, et supprimer les dictionnaires
téléchargés les conserve. Dans un navigateur, elles sont gardées avec vos
réglages.

### Pendules

Les parties contre MAGPIE peuvent se jouer avec pendule (**Pendules** dans
Nouvelle partie, ou Paramètres ▸ Analyse ▸ Jouer contre MAGPIE ▸ Jouer avec
pendule).

- **Temps de départ** : le temps dont dispose chaque joueur, en minutes.
- **MAGPIE commence avec un temps différent** (désactivé par défaut) : cochez-le
  et **Temps de départ de MAGPIE** apparaît, pour donner à MAGPIE un temps qui
  lui est propre. Modifier l'un des deux temps ne change jamais l'autre.
- **Incrément** : les secondes ajoutées après chaque coup.
- **Dépassement** : un joueur qui dépasse son temps perd des points pour chaque
  minute de dépassement (même entamée), retirés à la fin de la partie, et un
  dépassement suffisant lui fait perdre la partie. La pénalité, et le dépassement
  qui fait perdre, sont des réglages à part entière ; réglez ce dernier sur aucun
  pour perdre dès que la pendule arrive à zéro.

Les pendules s'affichent sous les scores et tournent pendant le tour de chaque
joueur.

### Règles de contestation

Chaque dictionnaire a une règle par défaut : la règle **Double challenge** pour
NWL et TWL, la règle **Challenge bonus** pour les autres. **Void** (les mots
non admis sont rejetés) est l'autre choix. Réglez la règle dans
Nouvelle partie ou dans Paramètres ▸ Historique.

- Avec une règle de **bonus**, faites un clic droit sur un coup (ou appuyez sur
  Ctrl+Y) pour augmenter son bonus de contestation. Cliquez sur le bonus du coup
  sélectionné pour le retirer. La taille du bonus est un réglage.
- Avec la règle **Double challenge**, faites un clic droit sur un coup
  pour enregistrer que le contestataire a perdu son tour. Saisissez d'abord le
  tirage du contestataire, puisque le tour perdu l'utilise.

### Tables précalculées

Ces fichiers rendent MAGPIE plus rapide au prix de davantage d'espace de stockage
(sauf les fichiers de définitions, qui fournissent seulement des définitions).
Leurs badges dans **Dictionnaires** sont verts quand ils sont présents, et
cliquer sur un badge manquant construit ou télécharge le fichier.

- **Carte de mots** : rend la génération des coups et les simulations beaucoup
  plus rapides, pour un peu d'espace disque. Construite automatiquement par
  défaut.
- **Bibliothèque d'ouvertures** : des simulations précalculées des premiers
  coups.
- **Définitions** (Déf) : les définitions des mots, utilisées par la Recherche
  d'anagrammes, le mode diffusion et la grille (cliquez sur une lettre jouée pour
  voir les mots qui la traversent). CSW24, NWL23 et WOW24 téléchargent les leurs
  automatiquement sur ordinateur.

Le ⋯ au bout de la ligne d'un dictionnaire liste ses fichiers et leurs tailles,
chacun avec **Supprimer**. **Importer une liste de mots…** construit un
dictionnaire à partir d'un fichier texte de mots.

### Recherche d'anagrammes

**Partie ▸ Recherche d'anagrammes…** (Ctrl+D) liste les anagrammes des lettres
que vous tapez, dans le dictionnaire de la partie ou dans un autre que vous
choisissez. Utilisez ? ou . pour un joker.

- Les **Anagrammes** utilisent toutes les lettres ; les **Sous-anagrammes** en
  utilisent deux ou plus, groupées par longueur.
- Chaque mot affiche ses rallonges avant à gauche, et ses rallonges arrière et sa
  définition à droite. Des points autour d'un mot indiquent ses rallonges
  internes (il reste un mot sans sa première ou sa dernière lettre).
- Cliquez sur un mot pour le rechercher.

### Saisir les lettres d'autres langues

Le Ä, le Ö et le Ü de l'allemand, le Ą, le Ć, le Ę, le Ł, le Ń, le Ó, le Ś, le Ź
et le Ż du polonais, et le Ç du catalan se tapent tels quels sur un clavier qui
les possède, sur la grille, dans le tirage et dans le champ du coup.

- **Les lettres de plusieurs caractères du catalan** ont leurs propres touches,
  les mêmes que sur Woogles : **Q** tape QU, **W** tape L·L, **Y** tape NY et
  **K** tape Ç. Le catalan n'a pas de lettre Q, W, Y ou K, donc rien n'est perdu,
  et Shift avec l'une d'elles joue le joker comme cette lettre. Dans le tirage
  et le champ du coup, vous pouvez aussi taper la lettre en entier (QU, NY, L·L)
  ou la mettre entre crochets ([NY]).
- **Une lettre qui n'a pas de touche sur votre clavier :** avec la flèche de la
  grille sur une case, cliquez sur **Choisir une lettre…** sous le champ du coup
  (ou sous le tirage, en mode zen) et choisissez-la. Elle se pose comme une
  lettre tapée : la lettre du tirage, ou son joker s'il n'en a pas. Les moyens
  propres à votre système pour taper les accents fonctionnent aussi<!--not-mac-->,
  comme les touches mortes du clavier US-International (" puis U pour
  Ü)<!--/not-mac--><!--mac-->, comme ⌥U puis U pour Ü, mais pas le menu des
  accents qui apparaît en maintenant une touche enfoncée sur la grille<!--/mac-->.

La ligne sous le champ du coup liste les touches pour le dictionnaire de la
partie.

### Mode zen

Le **mode zen** (Paramètres ▸ Mode zen, ou Ctrl+Shift+Z) n'affiche que la grille,
le tirage et les scores, pour jouer ou rejouer une partie sans rien d'autre en
vue. **Quitter le zen**, dans le coin, ou Ctrl+Shift+Z de nouveau, rétablit tout
comme avant.

- En mode zen, **Enter** joue immédiatement le coup que vous avez posé.
- **Paramètres ▸ Mode zen** choisit ce qu'affiche le mode zen : les
  scores, les pendules, les lettres dans le sac et le dernier coup (activés au
  départ), ainsi que les libellés de la grille et les lettres non vues
  (désactivés).
- **Mode zen dans les parties contre MAGPIE** lance chaque partie contre MAGPIE en
  mode zen.

### Mode diffusion

Le mode diffusion (sur ordinateur) écrit des fichiers dans un dossier pour des
incrustations de diffusion en direct, pendant que vous saisissez une partie à
mesure qu'elle se joue. Ouvrez
**Paramètres ▸ Diffusion**, choisissez un dossier de sortie et activez son
interrupteur. Une pastille **Diffusion** à gauche de la barre d'état indique
qu'il est activé ; cliquez dessus pour ouvrir ces réglages. Vider le champ du
dossier le désactive.

**Quand il publie.** **Après chaque enregistrement** (activé par défaut), **Après
chaque validation** et **Après la saisie d'un tirage**, qui publie dès que vous
quittez le champ du tirage après avoir tapé le tirage du tour à jouer.
Plusieurs peuvent être activés en même temps. Seuls les fichiers ci-dessous sont
écrits ; la partie elle-même n'est enregistrée que là où vous l'enregistrez.

**Publiés :**

- les scores, les lettres non vues et leur nombre
- le dernier coup, avec sa définition (ses coordonnées telles que WatchGCG les
  écrit, ou à la française avec les coordonnées françaises activées)
- les jokers sur la grille
- les statistiques de chaque joueur
- une image de la grille (`board.png`, ou `.jpg`), avec l'aspect qu'elle a dans
  l'application ou un aspect qui lui est propre (réglages de l'Image de la grille)

**Toutes les quelques secondes** (la fréquence est un réglage) :

- le **fichier d'analyse** : les meilleurs coups de la simulation, de l'avant-fin
  ou de la fin de partie en cours (sinon de celle affichée), avec un en-tête et
  des colonnes dont vous réglez les formats pour chacun des trois
- l'**image des résultats** (`results.png`) : l'onglet Moteur affiché, sous forme
  de tableau de ses meilleurs coups, avec l'aspect de l'image de la grille ; le
  nombre de coups qu'elle affiche, et si elle affiche les coups d'anticipation et
  les suites de fin de partie, sont des réglages

**Paramètres ▸ Diffusion** règle aussi le nom de chaque fichier et le format dans
lequel il est écrit, à partir de champs entre accolades ; un fichier dont le nom
est vide n'est pas écrit. La définition du dernier coup provient des définitions
du dictionnaire (son badge **Déf** dans Dictionnaires).

### Raccourcis clavier

**Aide ▸ Raccourcis clavier** (Ctrl+/) liste tous les raccourcis, et c'est là
qu'on les modifie.

- Cliquez sur la touche d'un raccourci, puis appuyez sur la touche voulue<!--not-mac-->,
  avec Ctrl ou Alt (ou une touche de fonction seule). Backspace laisse le
  raccourci sans touche<!--/not-mac--><!--mac-->, avec ⌘, ⌃ ou ⌥ (ou une touche de
  fonction seule). Delete laisse le raccourci sans touche<!--/mac-->, et Escape
  garde la touche qu'il avait.
- **Par défaut**, à côté d'un raccourci, remet sa première touche, et **Touches
  par défaut** remet celles de tous les raccourcis.
- Les menus affichent le raccourci de chaque élément à côté de lui.
