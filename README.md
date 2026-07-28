# Raytracer 🌌

Un moteur de lancer de rayons (*raytracing*) en C++. Il génère des images "photoréalistes" à partir de scènes décrites en texte, avec gestion des transformations, de la transparence et un rendu accéléré par multithreading.

## 📋 Description

Raytracer simule la propagation de la lumière dans une scène 3D en lançant un rayon par pixel et en calculant ses intersections avec les objets de la scène. Le moteur supporte plusieurs primitives géométriques, différents types d'éclairage, la transparence avec réfraction récursive, et exploite tous les cœurs du processeur pour accélérer le rendu.

## ✨ Fonctionnalités

- 🧊 **Primitives géométriques** : sphère, plan, cylindre (infini/limité), cône (infini/limité), disque, triangle, tore
- 🔄 **Transformations** : rotation, translation et mise à l'échelle appliquées aux objets
- 💡 **Éclairages multiples** : lumière ambiante, lumière directionnelle, occlusion ambiante
- 🪟 **Transparence** : lancer de rayons récursif avec canal alpha par objet
- ⚡ **Rendu multithread** : répartition des pixels entre threads via une file de tâches atomique (load balancing automatique)
- 🖼️ **Export PPM** : génération d'images au format PPM (P3), sans dépendance externe
- 📝 **Scènes en texte** : fichiers `.cfg` lisibles et faciles à éditer à la main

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

Le programme demande ensuite le nom du fichier de sortie (par défaut `output.ppm`) :

```text
Output filename [output.ppm]: rendu.ppm
Image generated: rendu.ppm (1920x1080)
```

Pour afficher l'aide :

```bash
./raytracer -h
./raytracer --help
```

Le dossier [scenes/](scenes/) regroupe des exemples prêts à l'emploi (primitives, transformations, lumières colorées, transparence, occlusion ambiante, tests de charge multithread...), et [screenshots/](screenshots/) contient les rendus `.ppm` correspondants.

## 📁 Structure du Projet

```text
Raytracer/
├── main.cpp                # Point d'entrée : arguments, écriture du PPM
├── include/                 # Fichiers d'en-tête
│   ├── lights/              # ILight, AmbientLight, DirectionalLight, AmbientOcclusion
│   ├── primitives/          # IPrimitive, Sphere, Plane, Cone, Cylinder, Disk, Triangle, Torus...
│   └── utility/             # Camera, Color, Ray, Scene, SceneParser, multithreading
│       └── math/            # Point3D, Vector3D, Vector4D
├── src/                     # Implémentations (miroir de include/)
├── scenes/                  # Fichiers de scène d'exemple (.cfg)
└── screenshots/             # Rendus d'exemple (.ppm)
```

## 🗺️ Format des Scènes

Les scènes sont définies dans `scenes/` avec le format suivant (une instruction par ligne, `#` pour les commentaires) :

| Commande | Paramètres |
|---|---|
| `camera:` | `x y z fov largeur hauteur` |
| `sphere:` | `x y z rayon r g b [alpha]` |
| `plane:` | `x y z nx ny nz r g b [alpha]` |
| `cylinder:` / `limited_cylinder:` | `x y z rayon hauteur ax ay az r g b [alpha]` |
| `cone:` / `limited_cone:` | `x y z hauteur rayon_base ax ay az r g b [alpha]` |
| `disk:` | `x y z rayon nx ny nz r g b [alpha]` |
| `triangle:` | `x1 y1 z1 x2 y2 z2 x3 y3 z3 r g b [alpha]` |
| `torus:` | `x y z grand_rayon petit_rayon r g b [alpha]` |
| `ambient:` | `intensité r g b` |
| `directional:` | `dx dy dz intensité r g b` |
| `ambientocclusion:` | `intensité r g b nb_samples distance` |
| `transform: rotate/translate/scale` | `x y z` — s'applique à la primitive suivante |

Exemple :

```text
camera: 0 0 -7 72.0 1920 1080

sphere: -0.9 0.0 -2.5 0.30 255 0 0
sphere: -0.3 0.0 -2.5 0.30 0 255 0

plane: 0 2 -5 0 -1 0 200 200 200
cylinder: -0.5 0 -2.5 0.2 0.6 0 1 0 255 200 0

ambient: 0.3 255 255 255
directional: -1 -1 -1 0.7 255 255 255
```

D'autres exemples sont disponibles dans [scenes/demo.cfg](scenes/demo.cfg) et le reste du dossier [scenes/](scenes/).

## 🔧 Commandes Make

- `make` : Compiler le projet
- `make re` : Recompiler entièrement
- `make clean` : Nettoyer les fichiers objets
- `make fclean` : Nettoyage complet
- `make cs` : Vérifier le style de codage (coding style Epitech)
- `make unit_tests` : Compiler les tests unitaires (Criterion)
- `make tests_run` : Exécuter les tests et générer le rapport de couverture (gcovr)

## 🧠 Architecture

- `IPrimitive` et `ILight` sont des interfaces abstraites implémentées par chaque primitive/lumière concrète (polymorphisme, principe Open/Closed)
- Les objets de scène sont stockés via `std::shared_ptr` pour une gestion mémoire sûre
- Les transformations sont appliquées via un décorateur (`TransformedPrimitive`) plutôt qu'en modifiant chaque primitive
- Le rendu multithread distribue les pixels via un compteur atomique, équilibrant automatiquement la charge entre threads

Le détail et la justification de chaque choix technique sont disponibles dans [CHOIX_TECHNIQUES.md](CHOIX_TECHNIQUES.md), et le vocabulaire du domaine est expliqué dans [GLOSSAIRE_TECHNIQUE.md](GLOSSAIRE_TECHNIQUE.md).

## 👥 Contributeurs

- **Jean-Baptiste GOSSOT**
- **Victor JOST**
- **Nathan CLAUDEL**
- **Ethan WISS**

## 📄 Sujet

Le sujet original du projet est disponible ici : [G-OOP-400_raytracer.pdf](G-OOP-400_raytracer.pdf)
