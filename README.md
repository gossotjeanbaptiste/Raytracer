# Raytracer 🌌

Un moteur de lancer de rayons (*raytracing*) en C++. Il génère des images "photoréalistes" à partir de scènes décrites en texte, avec gestion des transformations, de la transparence et un rendu accéléré par multithreading.

## 📋 Description

Raytracer simule la propagation de la lumière dans une scène 3D en lançant un rayon par pixel et en calculant ses intersections avec les objets de la scène. Le moteur supporte plusieurs primitives géométriques, différents types d'éclairage, la transparence avec réfraction récursive, et exploite tous les cœurs du processeur pour accélérer le rendu.

## ✨ Fonctionnalités

- 🧊 **Primitives géométriques** : sphère, plan, cylindre (infini/limité avec caps), cône (infini/limité avec base), disque, triangle, tore
- 🔄 **Transformations** : translation, rotation et mise à l'échelle, appliquées à n'importe quelle primitive (autour de sa propre position)
- 💡 **Éclairages multiples et colorés** : lumière ambiante, lumières directionnelles, lumières ponctuelles, occlusion ambiante
- 🌑 **Ombres portées** : pour les lumières directionnelles et ponctuelles (atténuées par les objets transparents)
- 🪟 **Transparence** : lancer de rayons récursif avec canal alpha par objet
- 🎥 **Caméra orientable** : position, champ de vision et rotation
- ✨ **Antialiasing** : suréchantillonnage N×N par pixel
- ⚡ **Rendu multithread** : répartition des pixels entre threads via un compteur atomique (load balancing automatique)
- 🖼️ **Export PPM** : génération d'images au format PPM binaire (P6), sans dépendance externe
- 📝 **Scènes en texte** : fichiers `.cfg` lisibles, avec messages d'erreur précis (numéro de ligne)

## 🛠️ Prérequis

- **Système d'exploitation** : Linux
- **Compilateur** : Clang++ (C++17, `-pthread`)
- **Bibliothèques** : aucune dépendance externe (STL uniquement)

1. **Compiler le projet**

```bash
make
```

1. **Lancer un rendu**

```bash
./raytracer scenes/demo.cfg
```

## 🎮 Utilisation

```bash
./raytracer <FICHIER_DE_SCENE>
```

L'image est écrite dans `output.ppm`, dans le dossier courant :

```text
Image generated: output.ppm (1920x1080)
```

En cas d'erreur (fichier introuvable, commande inconnue, paramètre invalide...), un message est affiché sur la sortie d'erreur avec le numéro de ligne et le programme quitte avec le code `84`.

Pour afficher l'aide (code de sortie `0`) :

```bash
./raytracer -h
./raytracer --help
```

Le dossier [scenes/](scenes/) regroupe des exemples prêts à l'emploi (primitives, transformations, ombres, lumières colorées et ponctuelles, transparence, occlusion ambiante, rotation de caméra, antialiasing, tests de charge multithread...). [screenshots/](screenshots/) contient le rendu de chaque scène, sous le même nom (`scenes/demo.cfg` → `screenshots/demo.ppm`). La scène [scenes/showcase.cfg](scenes/showcase.cfg) réunit la plupart des fonctionnalités.

## 📁 Structure du Projet

```text
Raytracer/
├── main.cpp                # Point d'entrée : arguments, écriture du PPM
├── include/                 # Fichiers d'en-tête
│   ├── lights/              # ILight, AmbientLight, DirectionalLight, PointLight, AmbientOcclusion
│   ├── primitives/          # IPrimitive, Sphere, Plane, Cone, Cylinder, Disk, Triangle, Torus...
│   └── utility/             # Camera, Ray, Scene, SceneParser, Factory, multithreading
│       └── math/            # Point3D, Vector3D, Vector4D
├── src/                     # Implémentations (miroir de include/)
├── scenes/                  # Fichiers de scène d'exemple (.cfg)
└── screenshots/             # Rendus d'exemple (.ppm)
```

## 🗺️ Format des Scènes

Les scènes sont définies dans `scenes/` avec le format suivant (une instruction par ligne, `#` pour les commentaires). Le repère est : +X à droite, +Y en haut, la caméra regarde vers +Z par défaut. Les couleurs sont entre 0 et 255, l'`alpha` optionnel entre 0 (invisible) et 1 (opaque).

| Commande | Paramètres |
|---|---|
| `camera:` (obligatoire, une seule fois) | `x y z fov largeur hauteur [rx ry rz]` — fov vertical en degrés, rotation en degrés |
| `antialiasing:` | `N` — N×N échantillons par pixel (1 à 16) |
| `background:` | `r g b` — couleur du fond |
| `sphere:` | `x y z rayon r g b [alpha]` |
| `plane:` | `x y z nx ny nz r g b [alpha]` |
| `cylinder:` / `limited_cylinder:` | `x y z rayon hauteur ax ay az r g b [alpha]` — la hauteur est ignorée pour le cylindre infini ; le limité part de (x, y, z) le long de l'axe |
| `cone:` / `limited_cone:` | `x y z hauteur rayon_base ax ay az r g b [alpha]` — (x, y, z) est le sommet, l'axe pointe vers la base |
| `disk:` | `x y z rayon nx ny nz r g b [alpha]` |
| `triangle:` | `x1 y1 z1 x2 y2 z2 x3 y3 z3 r g b [alpha]` |
| `torus:` | `x y z grand_rayon petit_rayon r g b [alpha]` |
| `ambient:` | `intensité r g b` |
| `directional:` | `dx dy dz intensité r g b` — direction dans laquelle la lumière voyage |
| `point:` | `x y z intensité r g b` |
| `ambientocclusion:` | `intensité r g b nb_samples distance` |
| `transform: rotate/translate/scale` | `x y z` — s'applique à la primitive suivante (cumulable) ; rotation en degrés |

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

D'autres exemples sont disponibles dans [scenes/demo.cfg](scenes/demo.cfg) et le reste du dossier [scenes/](scenes/).

## 🔧 Commandes Make

- `make` : Compiler le projet
- `make re` : Recompiler entièrement
- `make clean` : Nettoyer les fichiers objets
- `make fclean` : Nettoyage complet
- `make cs` : Vérifier le style de codage (coding style Epitech)
- `make debug` : Recompiler avec les symboles de debug (`-g3 -O0`)

## 🧠 Architecture

- `IPrimitive` (`hit`) et `ILight` (`illuminate`) sont des interfaces abstraites implémentées par chaque primitive/lumière concrète (polymorphisme, principe Open/Closed)
- **Design pattern Factory** : le parser crée primitives et lumières via un registre « mot-clé → fonction de création » ([factory.hpp](include/utility/factory.hpp)) ; ajouter une primitive ne demande pas de modifier le parser
- **Design pattern Décorateur** : les transformations sont appliquées via `TransformedPrimitive` plutôt qu'en modifiant chaque primitive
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
