<p align="center"><img src="logo.svg" alt="Logo du Raytracer" width="180"></p>

# Raytracer 🌌

Un moteur de lancer de rayons (*raytracing*) en C++. Il génère des images "photoréalistes" à partir de scènes décrites en texte, avec gestion des transformations, de la transparence et un rendu accéléré par multithreading.

## 📋 Description

Raytracer simule la propagation de la lumière dans une scène 3D en lançant un rayon par pixel et en calculant ses intersections avec les objets de la scène. Le moteur supporte plusieurs primitives géométriques, différents types d'éclairage, la transparence avec réfraction récursive, et exploite tous les cœurs du processeur pour accélérer le rendu.

## ✨ Fonctionnalités

- 🧊 **Primitives géométriques** : sphère, plan, cylindre (infini/limité avec caps), cône (infini/limité avec base), disque, triangle, tore, tanglecube, ruban de Möbius, fractale (Mandelbulb), fichiers `.obj`
- 🔄 **Transformations** : translation, rotation, mise à l'échelle, cisaillement (shear) et matrice de transformation, appliquées à n'importe quelle primitive ou groupe
- 🎞️ **Animation** : rotation, déplacement, oscillation, balancier, pulsation et déformation (`morph`, ex. la puissance de la Mandelbulb, voir [scenes/mandelbulb_zoom.cfg](scenes/mandelbulb_zoom.cfg) : zoom arrière depuis sa surface pendant que ses bosses apparaissent) en fonction du temps, glissement d'une cage filaire le long de sa courbe (`flow`, voir [scenes/torus_knot_wire.cfg](scenes/torus_knot_wire.cfg) : nœud torique en fil de fer parcouru par des vagues de lumière, en boucle parfaite) ; rendu d'une image à un instant donné ou de toutes les images d'une vidéo
- 🌳 **Graphe de scène** : groupes imbriqués (`group:` … `end:`) et import d'une scène dans une scène (`include:`)
- 💡 **Éclairages multiples et colorés** : lumière ambiante, lumières directionnelles, lumières ponctuelles, occlusion ambiante, modèle de Phong (reflets spéculaires)
- 🌑 **Ombres portées** : pour les lumières directionnelles et ponctuelles (atténuées par les objets transparents)
- 🪟 **Matériaux** : transparence, réfraction, réflexion, damier et bruit de Perlin procéduraux, texture depuis un fichier, normal mapping, auto-éclairé (émissif), fil de fer d'un `.obj` avec vagues de couleur
- 🎥 **Caméra orientable** : position, champ de vision et rotation
- ✨ **Antialiasing** : suréchantillonnage N×N ou adaptatif
- ⚡ **Optimisations** : multithreading (compteur atomique), partitionnement de l'espace (BVH), clustering sur plusieurs machines
- 🖼️ **Export PPM** : génération d'images au format PPM binaire (P6), sans dépendance externe
- 📝 **Scènes en texte** : fichiers `.cfg` lisibles, avec messages d'erreur précis (numéro de ligne)

## 🛠️ Prérequis

Un seul programme, `./raytracer`, réunit l'éditeur de scènes et le rendu sans fenêtre.

- **Systèmes** : Linux et Windows
- **Outils** : CMake 3.20+, un compilateur C++17 (Clang / GCC, ou Visual Studio sous Windows) et GNU Make (sous Windows : `winget install ezwinports.make`)
- **Bibliothèques** : GLFW et Dear ImGui pour l'éditeur, téléchargées automatiquement à la première compilation ; sous Linux, paquets X11 et OpenGL de développement :
  `sudo apt install libx11-dev libxrandr-dev libxinerama-dev libxcursor-dev libxi-dev libgl1-mesa-dev`
- Le rendu en ligne de commande seul n'a aucune dépendance (`make cli`, voir plus bas)

1. **Compiler le projet**

```bash
make
```

1. **Ouvrir une scène dans l'éditeur, ou la rendre en image**

```bash
./raytracer scenes/demo.cfg
./raytracer scenes/demo.cfg --output
```

## 🎮 Utilisation

```bash
./raytracer [FICHIER_DE_SCENE]                          # éditeur de scènes
./raytracer FICHIER_DE_SCENE --output [IMAGE.ppm]       # rendu sans fenêtre (output.ppm par défaut)
```

Avec `--output`, l'image est écrite au format PPM binaire :

```text
Image generated: output.ppm (1920x1080)
```

En cas d'erreur (fichier introuvable, commande inconnue, paramètre invalide...), un message est affiché sur la sortie d'erreur avec le numéro de ligne et le programme quitte avec le code `84`.

Animation (lignes `animate:` de la scène, voir plus bas) :

```bash
./raytracer scenes/animation.cfg --output --time 1.5   # une image à t = 1,5 s
./raytracer scenes/animation.cfg --animate [DOSSIER]   # toutes les images dans frames/ (ou DOSSIER)
ffmpeg -framerate 24 -i frames/frame_%04d.ppm -c:v libx264 -pix_fmt yuv420p animation.mp4
./raytracer scenes/animation.cfg --time 1.5 --play     # l'éditeur, à t = 1,5 s, en lecture
```

Sans `--time`, une scène animée est rendue à t = 0 (animations au repos).

Pour afficher l'aide (code de sortie `0`) :

```bash
./raytracer -h
./raytracer --help
```

Le dossier [scenes/](scenes/) regroupe des exemples prêts à l'emploi (primitives, transformations, ombres, lumières colorées et ponctuelles, transparence, occlusion ambiante, rotation de caméra, antialiasing, tests de charge multithread...). [screenshots/](screenshots/) contient le rendu de chaque scène, sous le même nom (`scenes/demo.cfg` → `screenshots/demo.ppm`). La scène [scenes/showcase.cfg](scenes/showcase.cfg) réunit la plupart des fonctionnalités.

## 📁 Structure du Projet

```text
Raytracer/
├── main.cpp                 # Point d'entrée : éditeur, ou rendu sans fenêtre (--output, --animate, --worker)
├── CMakeLists.txt           # Compilation (appelée par le Makefile)
├── include/                 # Fichiers d'en-tête
│   ├── editor/              # Éditeur : document .cfg, vue GPU, application (App), gizmo...
│   ├── lights/              # ILight, AmbientLight, DirectionalLight, PointLight, AmbientOcclusion, Phong
│   ├── materials/           # Material, MaterialPrimitive, textures (damier, Perlin, image), Image (PPM)
│   ├── network/             # Socket (POSIX), Cluster (maître / workers)
│   ├── primitives/          # IPrimitive, Sphere, Plane, Cone, Cylinder, Torus, Tanglecube, Mobius, Mandelbulb, Group (BVH), Transform...
│   └── utility/             # Camera, Ray, Scene, SceneParser, Factory, ObjLoader, multithreading
│       └── math/            # Point3D, Vector3D, Vector4D, Matrix4
├── src/                     # Implémentations (miroir de include/), cli.cpp : rendu sans fenêtre
│   └── editor/              # app_*.cpp : une partie de l'interface par fichier, viewport*.cpp : rendu OpenGL
├── tests/                   # Tests de l'éditeur (make tests)
├── resources/               # Icône du programme sous Windows
├── scenes/                  # Fichiers de scène d'exemple (.cfg)
│   ├── assets/              # Textures / normal maps (.ppm) et modèles (.obj) des démos
│   └── parts/               # Morceaux de scène faits pour être importés (include:)
└── screenshots/             # Rendu de chaque scène (.ppm)
```

## 🗺️ Format des Scènes

Les scènes sont définies dans `scenes/` avec le format suivant (une instruction par ligne, `#` pour les commentaires). Le repère est : +X à droite, +Y en haut, la caméra regarde vers +Z par défaut. Les couleurs sont entre 0 et 255, l'`alpha` optionnel entre 0 (invisible) et 1 (opaque).

| Commande | Paramètres |
|---|---|
| `camera:` (obligatoire, une seule fois) | `x y z fov largeur hauteur [rx ry rz]` — fov vertical en degrés, rotation en degrés |
| `antialiasing:` | `N` — N×N échantillons par pixel (1 à 16), ou `adaptive PROFONDEUR SEUIL` — subdivise un pixel (jusqu'à PROFONDEUR fois, 1 à 6) seulement si les couleurs diffèrent de plus de SEUIL (1 à 255) |
| `background:` | `r g b` — couleur du fond |
| `sphere:` | `x y z rayon r g b [alpha]` |
| `plane:` | `x y z nx ny nz r g b [alpha]` |
| `cylinder:` / `limited_cylinder:` | `x y z rayon hauteur ax ay az r g b [alpha]` — la hauteur est ignorée pour le cylindre infini ; le limité part de (x, y, z) le long de l'axe |
| `cone:` / `limited_cone:` | `x y z hauteur rayon_base ax ay az r g b [alpha]` — (x, y, z) est le sommet, l'axe pointe vers la base |
| `disk:` | `x y z rayon nx ny nz r g b [alpha]` |
| `triangle:` | `x1 y1 z1 x2 y2 z2 x3 y3 z3 r g b [alpha]` |
| `torus:` | `x y z grand_rayon petit_rayon r g b [alpha]` — dans le plan XY |
| `tanglecube:` | `x y z échelle r g b [alpha]` |
| `mobius:` | `x y z rayon demi_largeur r g b [alpha]` — dans le plan XY |
| `mandelbulb:` | `x y z échelle puissance itérations r g b [alpha]` — fractale (puissance 1 à 16, itérations 1 à 64) |
| `obj:` | `FICHIER.obj x y z échelle r g b [alpha]` — `v` et `f` (`v`, `v/vt`, `v//vn`, `v/vt/vn`, indices négatifs, polygones) |
| `ambient:` | `intensité r g b` |
| `directional:` | `dx dy dz intensité r g b` — direction dans laquelle la lumière voyage |
| `point:` | `x y z intensité r g b` |
| `ambientocclusion:` | `intensité r g b nb_samples distance` |
| `transform: rotate/translate/scale` | `x y z` — s'applique à la primitive (ou au groupe / à l'include) suivant ; rotation en degrés |
| `transform: shear` | `xy xz yx yz zx zy` — x' = x + xy·y + xz·z, y' = yx·x + y + yz·z, z' = zx·x + zy·y + z |
| `transform: matrix` | `m00 m01 m02 m10 m11 m12 m20 m21 m22 [tx ty tz]` — partie linéaire ligne par ligne + translation |
| `material: reflection` | `R` — 0 (mat) à 1 (miroir) |
| `material: refraction` | `IOR` — indice de réfraction (verre ≈ 1.5), avec un `alpha` < 1 |
| `material: phong` | `KS BRILLANCE` — reflet spéculaire |
| `material: chessboard` / `perlin` | `r g b r g b TAILLE` — texture procédurale (damier 3D / marbre) |
| `material: texture` | `FICHIER.ppm planar\|spherical\|cylindrical ÉCHELLE` |
| `material: normalmap` | `FICHIER.ppm planar\|spherical\|cylindrical ÉCHELLE FORCE` |
| `material: emissive` | (sans paramètre) — auto-éclairé : la couleur s'affiche telle quelle, sans tenir compte des lumières |
| `material: wireframe` | `RAYON [PAS]` — `obj:` seulement : le mesh devient une cage de fils (cylindres + sphères aux sommets) de ce rayon (unités du fichier) ; un tube rangé anneau par anneau (comme `assets/torus_knot.obj`) garde un anneau sur PAS |
| `material: wave` | `r g b NOMBRE NETTETÉ` — avec `wireframe` sur un tube : la couleur passe de celle de l'objet à `r g b` en NOMBRE vagues le long du tube, crêtes plus fines quand NETTETÉ grandit |
| `animate: rotate` | `RX RY RZ` — degrés par seconde autour du pivot de l'objet |
| `animate: translate` | `X Y Z` — unités par seconde |
| `animate: oscillate` | `X Y Z PÉRIODE` — va-et-vient : décalage (X Y Z) · sin(2π t / PÉRIODE) |
| `animate: swing` | `RX RY RZ PÉRIODE` — balancier : rotation (RX RY RZ) · sin(2π t / PÉRIODE) |
| `animate: pulse` | `AMPLITUDE PÉRIODE` — échelle 1 + AMPLITUDE · sin(2π t / PÉRIODE), \|AMPLITUDE\| < 1 |
| `animate: morph` | `PARAMÈTRE VALEUR PÉRIODE` — un paramètre de la primitive (nom de sa syntaxe : `power`, `radius`, `r`...) va jusqu'à VALEUR et revient, une fois par PÉRIODE (primitives seulement) |
| `animate: flow` | `VITESSE` — `obj:` avec `wireframe` sur un tube : la cage et ses vagues glissent le long du tube, en degrés par seconde (360 = tout le tube) ; boucle parfaite quand la distance parcourue est un nombre entier de vagues |
| `animation:` | `DURÉE FPS` — durée de la boucle (secondes) et images par seconde de `--animate` et de l'éditeur (défaut : 4 s, 30 fps) |
| `group:` … `end:` | `[x y z]` — groupe (imbricable) ; le point optionnel est le pivot des rotations / scales |
| `include:` | `FICHIER.cfg` — importe primitives et lumières d'une autre scène (sa caméra est ignorée) |
| `cluster:` | `HÔTE PORT` — machine qui aide au rendu (voir ci-dessous) |

Les lignes `transform:`, `animate:` et `material:` s'accumulent et s'appliquent à la **prochaine** primitive, au prochain `group:` ou au prochain `include:`. Elles s'enchaînent dans l'ordre d'écriture ; une ligne `animate:` est une transformation qui dépend du temps, au repos à t = 0. Un `group:` avec un pivot et `animate: rotate` fait tourner son contenu autour du pivot (orbite). [scenes/animation.cfg](scenes/animation.cfg) en montre un exemple. Un matériau défini sur un groupe sert de matériau par défaut à ses enfants. Les chemins de fichiers sont relatifs au fichier de scène. Les lumières ne sont pas affectées par les groupes et les transformations.

Exemple :

```text
camera: 0 1.5 -8 60 1920 1080 12 0 0
antialiasing: 2

sphere: -1.6 0 0 0.8 230 60 60
transform: rotate 0 0 30
limited_cylinder: 0 -0.8 0 0.5 1.6 0 1 0 60 200 60
plane: 0 -0.8 0 0 1 0 220 220 220

ambient: 0.25 255 255 255
directional: -1 -1.5 1 0.8 255 255 255
point: 2 3 -2 0.5 255 220 180
```

D'autres exemples sont disponibles dans [scenes/demo.cfg](scenes/demo.cfg) et le reste du dossier [scenes/](scenes/) : une scène par fonctionnalité (`material_*`, `texture_*`, `transform_*`, `scene_graph`, `import_scene`, `obj_file`, `mandelbulb`...).

## 🖧 Clustering (rendu sur plusieurs machines)

Sur chaque machine qui aide, depuis la racine du dépôt :

```bash
./raytracer --worker 4242
```

Dans la scène rendue par la machine principale, une ligne par worker : `cluster: 192.168.1.20 4242`. La machine principale envoie la scène aux workers, puis distribue des blocs de 8 lignes depuis une file commune ; elle rend aussi des blocs elle-même. Un worker injoignable est ignoré (avertissement), et le bloc d'un worker qui tombe en cours de route est remis dans la file : l'image est toujours complète. Les fichiers utilisés par la scène (`include:`, `obj:`, textures) doivent exister aux mêmes chemins relatifs sur les workers. Exemple : [scenes/cluster_demo.cfg](scenes/cluster_demo.cfg).

Pour mesurer le gain du partitionnement de l'espace : `RAYTRACER_NO_BVH=1 ./raytracer scene.cfg --output` désactive le BVH (le temps de rendu est affiché à la fin).

## 🖌️ Éditeur de scènes

`./raytracer` sans option ouvre l'éditeur graphique (GLFW + Dear ImGui + OpenGL 3.3), dont les sources sont dans [src/editor/](src/editor/). Le viewport est **rasterisé par le GPU**, ce qui coûte très peu même sur un GPU intégré ; le raytracer, lui, tourne sur le CPU et seulement à la demande.

```bash
./raytracer scenes/epic.cfg   # ou glisser un .cfg sur la fenêtre
```

- **Viewport** : mêmes positions, transformations, couleurs et éclairage que le raytracer (sans ombres ni reflets), avec les textures (damier, Perlin, images, normal maps) et un maillage du tanglecube et de la Mandelbulb.
- **Sélection** : clic dans la vue ou dans la liste de gauche.
- **Gizmo** : `W` déplacer, `E` tourner, `R` mettre à l'échelle. `Ctrl` pendant le glissement donne des pas fixes (0,1 ou 15°). La rotation et l'échelle sont réécrites en lignes `transform: scale` puis `transform: rotate`.
- **Inspecteur** : tous les paramètres de l'objet sélectionné (position, rayon, couleur...), ses lignes `transform:`, `animate:` et `material:` (ajout, suppression, type, valeurs, fichier de texture), la caméra (« Prendre la vue actuelle »).
- **Animation** : une barre de lecture apparaît en bas de la vue dès que la scène contient des lignes `animate:` (lecture / pause avec `Espace`, Stop pour revenir à t = 0, curseur de temps, vitesse, boucle). Pendant la lecture, seules des matrices de mouvement sont envoyées au GPU (≈ 2 ms par image sur un GPU intégré) ; une Mandelbulb qui se déforme est remaillée en arrière-plan, en résolution réduite. En mode Qualité, les ombres suivent les objets, les reflets sont mis à jour à la pause. Le gizmo modifie la position de repos : il n'est affiché qu'à t = 0 pour un objet animé. L'onglet Rendu raytrace l'instant affiché.
- **Scène** : ajouter (toutes les primitives, lumières, groupe), dupliquer (`Ctrl+D`), supprimer (`Suppr`), annuler / rétablir (`Ctrl+Z` / `Ctrl+Y`). Chaque modification est vérifiée par le parser du raytracer ; une erreur s'affiche en rouge.
- **Rendu** (onglet) : raytracing progressif sur le CPU (aperçu en basse résolution puis image finale), avec la caméra du fichier ou la vue actuelle, un nombre de threads réglable (4 par défaut), pause quand la fenêtre n'est pas active, affichage dans la vue, export en PPM. Avec la caméra du fichier à 100 % de résolution, l'image finale est identique, octet par octet, à celle de `./raytracer SCENE --output`.
- **Fichiers** : « Nouveau » (`Ctrl+N`, ou `./raytracer --new`) crée une scène avec une caméra, deux lumières et un sol ; elle est enregistrée dans le fichier choisi au premier « Enregistrer ». « Enregistrer sous... » (`Ctrl+Maj+S`) écrit dans un autre fichier. « Ouvrir... » affiche la fenêtre de choix de fichier du système (zenity ou kdialog sous Linux), on peut aussi taper le chemin puis Entrée ou glisser un `.cfg` sur la fenêtre ; « Recharger » relit le fichier depuis le disque. Le `.cfg` est lu et réécrit à l'identique ; seules les lignes modifiées changent, et les commentaires sont conservés. Une confirmation est demandée avant de perdre des modifications.
- **Rendu de la vue** (barre d'état) : *Économe* (pas d'ombres ni de reflets) ou *Qualité* : anticrénelage MSAA 4x, ombres de toutes les lumières (jusqu'à 8 par type) atténuées par les objets transparents comme dans le raytracer, ombres exactes des plans, reflets miroir des plans et reflets des autres objets via une carte d'environnement capturée depuis leur centre. *Auto* choisit Qualité sur un GPU dédié et Économe sinon, mais les deux modes peuvent être forcés : un GPU intégré puissant peut tourner en Qualité. Les ombres et cartes de reflets ne sont recalculées que quand la scène change ; les objets hors du champ de la caméra ne sont pas dessinés.
- **Économie d'énergie** : la fenêtre ne redessine que lorsque quelque chose change, avec la synchronisation verticale activée ; au repos elle ne consomme quasiment rien. Le GPU est détecté au démarrage ; sur un GPU intégré, le viewport reste en mode économe.
- **Interface** : taille réglable (Auto, 100 à 300 %) dans la barre d'état ou avec `Ctrl +` / `Ctrl -` / `Ctrl 0`, mémorisée dans `editor_settings.ini`, à côté de l'exécutable. `F1` masque toute l'interface pour ne garder que la vue.
- **Contrôles de la vue** : glisser pour orbiter, clic droit / molette (ou `Maj` + glisser) pour déplacer, molette pour zoomer, `F` pour cadrer la sélection, `C` pour revenir à la caméra du fichier, `F5` pour lancer le rendu, `Ctrl+S` pour enregistrer.

## 🔧 Commandes Make

Le Makefile appelle CMake, sous Linux comme sous Windows (dossier de compilation `build-linux/` ou `build/`).

- `make` : Compiler `./raytracer` (éditeur + rendu sans fenêtre)
- `make cli` : Compiler sans l'éditeur (aucune dépendance), pour un serveur ou un worker du cluster ; `./raytracer SCENE` écrit alors directement `output.ppm`
- `make tests` : Compiler et lancer les tests de l'éditeur
- `make re` : Recompiler entièrement
- `make clean` : Nettoyer les fichiers compilés
- `make fclean` : Nettoyage complet (programme, dossier de compilation et dépendances téléchargées)
- Sans `make` : `cmake -S . -B build` puis `cmake --build build --config Release`

## 🧠 Architecture

- `IPrimitive` (`hit`) et `ILight` (`illuminate`) sont des interfaces abstraites implémentées par chaque primitive/lumière concrète (polymorphisme, principe Open/Closed)
- **Design pattern Factory** : le parser crée primitives et lumières via un registre « mot-clé → fonction de création » ([factory.hpp](include/utility/factory.hpp)) ; ajouter une primitive ne demande pas de modifier le parser
- **Design pattern Décorateur** : les transformations (`TransformedPrimitive`) et les matériaux (`MaterialPrimitive`) enveloppent n'importe quelle primitive sans la modifier
- **Design pattern Composite** : un `Group` de primitives est lui-même une primitive (graphe de scène, meshes `.obj`, racine de la scène)
- **Partitionnement de l'espace** : chaque `Group` range ses enfants bornés dans un BVH (boîtes englobantes) ; sur la scène massive le rendu passe de 11,6 s à 1,3 s
- Les objets de scène sont stockés via `std::shared_ptr` pour une gestion mémoire sûre
- Le rendu multithread distribue les pixels via un compteur atomique, équilibrant automatiquement la charge entre threads

Le détail et la justification de chaque choix technique sont disponibles dans [CHOIX_TECHNIQUES.md](CHOIX_TECHNIQUES.md), et le vocabulaire du domaine est expliqué dans [GLOSSAIRE_TECHNIQUE.md](GLOSSAIRE_TECHNIQUE.md).

## 👥 Contributeurs

- **Jean-Baptiste GOSSOT**
- **Victor JOST**
- **Nathan CLAUDEL**
- **Ethan WISS**

## 📄 Sujet

Le sujet original du projet est disponible ici : [G-OOP-400_raytracer.pdf](G-OOP-400_raytracer.pdf)
