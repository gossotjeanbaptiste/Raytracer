<p align="center">
  <img src="logo.svg" alt="Raytracer" width="128" height="128">
</p>

<h1 align="center">Raytracer</h1>

<p align="center">
  <b>Des images photoréalistes calculées rayon par rayon, sur le processeur.</b><br>
  Un moteur de lancer de rayons en C++ et son éditeur de scènes :<br>
  on décrit une scène en texte ou on la construit à la souris, puis on la rend en image, en vidéo ou en GIF.
</p>

<p align="center">
  <img alt="C++17" src="https://img.shields.io/badge/C%2B%2B-17-00599c?logo=cplusplus&logoColor=white">
  <img alt="CMake" src="https://img.shields.io/badge/CMake-3.20%2B-064f8c?logo=cmake&logoColor=white">
  <img alt="OpenGL" src="https://img.shields.io/badge/Éditeur-OpenGL%203.3%20%2B%20Dear%20ImGui-5586a4?logo=opengl&logoColor=white">
  <img alt="Plateformes" src="https://img.shields.io/badge/Windows%20%7C%20Linux-supportés-2e2e2e">
  <img alt="ffmpeg" src="https://img.shields.io/badge/Vidéo-ffmpeg-007808?logo=ffmpeg&logoColor=white">
  <img alt="Epitech" src="https://img.shields.io/badge/Epitech-G--OOP--400-0072ce">
</p>

---

<p align="center">
  <img src="screenshots/readme/epic.png" alt="Scène epic : fractale, nœud torique, verre, miroirs et textures" width="100%">
</p>

## À propos

**Raytracer** simule le trajet de la lumière : pour chaque pixel, un rayon part de la caméra, rencontre les objets de la scène, rebondit sur les miroirs, traverse le verre, et revient avec une couleur. Le résultat : des ombres, des reflets et des transparences exacts, là où un moteur de jeu se contente d'approximations.

Une scène est un simple fichier texte (`.cfg`), lisible et modifiable à la main. Le même programme, `./raytracer`, sert d'**éditeur** (pour placer les objets à la souris et voir le résultat tout de suite) et de **moteur de rendu sans fenêtre** (pour produire une image, toutes les images d'une animation, ou directement une vidéo).

Projet de deuxième année à Epitech (G-OOP-400), poursuivi bien au-delà du sujet : éditeur, animation, fractales, export vidéo.

## Points forts

- **Une douzaine de primitives** : sphère, plan, cylindre et cône (infinis ou limités), disque, triangle, tore, tanglecube, ruban de Möbius, fractale Mandelbulb, et n'importe quel modèle `.obj`.
- **Une lumière réaliste** : lumières ambiante, directionnelles et ponctuelles colorées, ombres portées (adoucies par les objets transparents), reflets de Phong, occlusion ambiante.
- **Des matériaux variés** : miroir, verre avec réfraction, damier et marbre procéduraux, textures et normal maps depuis une image, objets auto-éclairés, et cages en fil de fer parcourues par des vagues de lumière.
- **Des scènes structurées** : translations, rotations, mises à l'échelle, cisaillements et matrices sur n'importe quel objet, groupes imbriqués, import d'une scène dans une autre.
- **De l'animation** : rotation, déplacement, oscillation, balancier, pulsation, déformation d'un paramètre (la puissance d'une fractale…) et glissement d'une cage filaire le long de sa courbe, en boucle parfaite.
- **L'export vidéo** : toute une animation en **MP4** (pour un logiciel de montage) ou en **GIF animé**, directement depuis la ligne de commande ou l'éditeur, grâce à ffmpeg.
- **Un éditeur complet** : vue 3D fidèle au raytracer (ombres et reflets en mode Qualité), gizmo de déplacement / rotation / échelle, inspecteur de chaque paramètre, annuler / rétablir, lecture de l'animation, rendu raytracé progressif dans la vue. Le fichier `.cfg` est réécrit à l'identique, commentaires compris.
- **Sur la carte graphique** : le raytracing (image, vidéo, GIF, onglet Rendu de l'éditeur) tourne sur le GPU quand il y en a un (OpenGL 4.3), de 1,2 à 5,7 fois plus vite que sur le processeur selon la scène, pour la même image à l'arrondi près. Sans carte graphique compatible, le processeur prend le relais automatiquement ; avec `--hybrid`, les deux travaillent en même temps (scène epic : 10,6 s → 5,7 s).
- **Rapide** : tous les cœurs du processeur, partitionnement de l'espace (BVH : 11,6 s → 1,3 s sur la scène massive), antialiasing adaptatif, et rendu réparti sur plusieurs machines (cluster).
- **Sobre** : la vue de l'éditeur est dessinée par le GPU et ne redessine que lorsque quelque chose change ; au repos, il ne consomme quasiment rien, même sur un portable.

<p align="center">
  <img src="screenshots/readme/torus_knot_wire.gif" alt="Nœud torique en fil de fer parcouru par des vagues de lumière" width="49%">
  <img src="screenshots/readme/mandelbulb_zoom.gif" alt="Zoom arrière sur une Mandelbulb dont la puissance augmente" width="49%">
</p>

<p align="center">
  <img src="screenshots/readme/editor.png" alt="L'éditeur de scènes" width="100%">
</p>

Toute la documentation technique (format des scènes, éditeur, architecture, choix techniques) est dans [**docs/**](docs/) : commencer par [docs/OVERVIEW.md](docs/OVERVIEW.md).

## Installation

Le projet tourne sous **Windows** et **Linux**.

### Windows

1. Installer les outils, depuis un terminal PowerShell :

```powershell
winget install Microsoft.VisualStudio.2022.Community   # compilateur C++17 (MSVC)
winget install Kitware.CMake                           # CMake 3.20 ou plus
winget install ezwinports.make                         # GNU Make
winget install Git.Git                                 # pour cloner le dépôt
winget install Gyan.FFmpeg                             # (optionnel) export en vidéo ou en GIF
```

   Dans l'installeur de Visual Studio, cocher la charge de travail **« Développement Desktop en C++ »** (les *Build Tools for Visual Studio* suffisent aussi).

2. Ouvrir un **nouveau** terminal (pour que le `PATH` soit à jour), cloner le dépôt puis compiler depuis la racine :

```powershell
make
.\raytracer.exe scenes\epic.cfg
```

Rien d'autre à installer pour l'éditeur : OpenGL est fourni par les pilotes graphiques. Le mode cluster (`--worker`) n'est pas disponible sous Windows.

### Linux

1. Installer **CMake** (3.20 ou plus), un compilateur **C++17** (Clang ou GCC), **GNU Make**, et les paquets de développement X11 et OpenGL :

```sh
sudo apt install cmake build-essential libx11-dev libxrandr-dev libxinerama-dev libxcursor-dev libxi-dev libgl1-mesa-dev
```

2. Cloner le dépôt puis compiler depuis la racine :

```sh
make
./raytracer scenes/epic.cfg
```

3. (Optionnel) Pour l'export en vidéo ou en GIF, installer [**ffmpeg**](https://ffmpeg.org/) : `sudo apt install ffmpeg`.

### Dans les deux cas

Le programme `raytracer` (`raytracer.exe` sous Windows) apparaît à la racine. La première compilation a besoin d'internet : GLFW et Dear ImGui sont téléchargés automatiquement. Sans `make` : `cmake -S . -B build`, puis `cmake --build build --config Release`.

Le rendu sur la carte graphique ne demande rien de plus que ses pilotes (OpenGL 4.3 : toute carte NVIDIA, AMD ou Intel depuis 2012 environ). Sous Linux, il passe par EGL (`libegl1`, installé avec les pilotes) et fonctionne aussi sur un serveur sans écran.

## Utilisation

### L'éditeur

```sh
./raytracer scenes/epic.cfg    # ouvrir une scène (ou la glisser sur la fenêtre)
./raytracer --new              # partir d'une scène vide
```

Glisser pour tourner autour de la scène, molette pour zoomer, clic pour sélectionner un objet, `W` / `E` / `R` pour le déplacer, le tourner ou le redimensionner. Une scène animée affiche une barre de lecture, avec le bouton **Exporter la vidéo…**. Toutes les commandes sont dans [docs/EDITOR.md](docs/EDITOR.md).

### Le rendu sans fenêtre

```sh
./raytracer scenes/epic.cfg --output                            # image PPM (output.ppm)
./raytracer scenes/animation.cfg --output image.ppm --time 1.5  # l'animation à t = 1,5 s
./raytracer scenes/torus_knot_wire.cfg --video noeud.mp4        # toute l'animation en vidéo
./raytracer scenes/torus_knot_wire.cfg --video noeud.gif        # ... ou en GIF animé
./raytracer scenes/animation.cfg --animate images/              # toutes les images, en PPM
```

| Option | Rôle |
|--------|------|
| `--output [FICHIER]` | rend une image PPM (`output.ppm` par défaut) |
| `--time SECONDES` | instant de l'animation à rendre (avec `--output`) ou à afficher (éditeur) |
| `--video FICHIER` | rend toute l'animation en `.mp4` (H.264) ou en `.gif`, avec ffmpeg |
| `--animate [DOSSIER]` | rend toutes les images de l'animation en PPM (`frames/` par défaut) |
| `--cpu` | rend sur le processeur seulement (par défaut, la carte graphique est utilisée quand il y en a une) |
| `--hybrid` | rend sur la carte graphique et le processeur en même temps (ils se partagent l'image) |
| `--antialiasing N` | remplace l'antialiasing de la scène (`N` de 1 à 16, ou `adaptive PROFONDEUR SEUIL`), par exemple pour un export vidéo plus rapide |
| `--worker PORT` | aide au rendu d'une autre machine (cluster, hors Windows) |
| `--new` | ouvre l'éditeur sur une scène vide |
| `-h`, `--help` | affiche l'aide |

Chaque rendu indique où il a été calculé (`GPU: NVIDIA GeForce RTX 4060` ou `CPU (15 threads)`) et, le cas échéant, pourquoi la carte graphique n'a pas été utilisée. `RAYTRACER_GPU=0` dans l'environnement désactive la carte graphique comme `--cpu`.

La durée et le nombre d'images par seconde d'une animation viennent de la ligne `animation: DURÉE FPS` de la scène. En cas d'erreur dans une scène, le fichier et le numéro de ligne sont affichés, et le programme quitte avec le code `84`.

### Écrire une scène

```text
camera: 0 1.5 -8 60 1920 1080 12 0 0
antialiasing: 2

material: reflection 0.4
sphere: -1.6 0 0 0.8 230 60 60
transform: rotate 0 0 30
limited_cylinder: 0 -0.8 0 0.5 1.6 0 1 0 60 200 60
plane: 0 -0.8 0 0 1 0 220 220 220

ambient: 0.25 255 255 255
directional: -1 -1.5 1 0.8 255 255 255
```

Toutes les commandes sont décrites dans [docs/SCENES.md](docs/SCENES.md), et le dossier [scenes/](scenes/) contient une scène par fonctionnalité.

## Pour les développeurs

```sh
make tests    # compile et lance les tests (éditeur, scènes réécrites à l'identique, rendus comparés à screenshots/)
make cli      # compile sans l'éditeur, sans aucune dépendance (serveur, worker du cluster)
make re       # recompile tout
```

Sans `make` : `cmake -S . -B build`, puis `cmake --build build --config Release`.

L'organisation du code, l'architecture (interfaces, Factory, Décorateur, Composite, BVH) et toutes les commandes Make sont dans [docs/OVERVIEW.md](docs/OVERVIEW.md). Le détail et la justification de chaque choix technique sont dans [docs/CHOIX_TECHNIQUES.md](docs/CHOIX_TECHNIQUES.md), et le vocabulaire du domaine dans [docs/GLOSSAIRE_TECHNIQUE.md](docs/GLOSSAIRE_TECHNIQUE.md).

## 👥 L'équipe

Ce projet a été développé par :

- **Jean-Baptiste Gossot**
- **Victor Jost**
- **Nathan Claudel**
- **Ethan Wiss**

## Contact

Pour une question ou un retour, contactez **Jean-Baptiste GOSSOT** :

- E-mail : [gossotjeanbaptiste@gmail.com](mailto:gossotjeanbaptiste@gmail.com) ou [jean-baptiste.gossot@epitech.eu](mailto:jean-baptiste.gossot@epitech.eu)
- Portfolio : [gossotjeanbaptiste.github.io](https://gossotjeanbaptiste.github.io)

## Crédits & Licences

- Raytracer est un projet pédagogique réalisé à **Epitech** à partir du sujet G-OOP-400 ([G-OOP-400_raytracer.pdf](G-OOP-400_raytracer.pdf)). Le sujet appartient à Epitech.
- L'éditeur s'appuie sur [**GLFW**](https://www.glfw.org/) (licence zlib) et [**Dear ImGui**](https://github.com/ocornut/imgui) (licence MIT), téléchargés à la compilation.
- L'export vidéo utilise [**ffmpeg**](https://ffmpeg.org/), installé à part et appelé comme programme externe ; il n'est pas inclus dans ce dépôt.
- Le nœud torique (`scenes/assets/torus_knot.obj`), les textures et les autres modèles des démos ont été générés pour ce projet.
