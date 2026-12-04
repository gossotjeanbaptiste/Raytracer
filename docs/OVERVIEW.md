# Vue d'ensemble technique

Un seul programme, `./raytracer`, réunit l'éditeur de scènes et le rendu sans fenêtre : [main.cpp](../main.cpp) ouvre l'éditeur sans option, et passe la main à [src/cli.cpp](../src/cli.cpp) avec `--output`, `--animate`, `--video` ou `--worker`.

- [SCENES.md](SCENES.md) : le format des fichiers `.cfg` (toutes les commandes) et le clustering.
- [EDITOR.md](EDITOR.md) : l'éditeur (vue, édition, animation, export vidéo, rendu, contrôles).
- [CHOIX_TECHNIQUES.md](CHOIX_TECHNIQUES.md) : le détail et la justification de chaque choix technique.
- [GLOSSAIRE_TECHNIQUE.md](GLOSSAIRE_TECHNIQUE.md) : le vocabulaire du domaine.

## Organisation du dépôt

```text
Raytracer/
├── main.cpp                 # Point d'entrée : éditeur, ou rendu sans fenêtre
├── CMakeLists.txt           # Compilation (appelée par le Makefile)
├── include/                 # Fichiers d'en-tête
│   ├── editor/              # Éditeur : document .cfg, vue GPU, application (App), gizmo...
│   ├── gpu/                 # Raytracing sur la carte graphique : scène aplatie, contexte OpenGL, shader
│   ├── lights/              # ILight, AmbientLight, DirectionalLight, PointLight, AmbientOcclusion, Phong
│   ├── materials/           # Material, MaterialPrimitive, textures (damier, Perlin, image), Image (PPM)
│   ├── network/             # Socket (POSIX), Cluster (maître / workers)
│   ├── primitives/          # IPrimitive, Sphere, Plane, Cone, Cylinder, Torus, Tanglecube, Mobius,
│   │                        # Mandelbulb, Group (BVH), Transform, Animation, Wireframe...
│   └── utility/             # Camera, Ray, Scene, SceneParser, Factory, ObjLoader, Video, multithreading
│       └── math/            # Point3D, Vector3D, Vector4D, Matrix4
├── src/                     # Implémentations (miroir de include/), cli.cpp : rendu sans fenêtre
│   └── editor/              # app_*.cpp : une partie de l'interface par fichier, viewport*.cpp : rendu OpenGL
├── tests/                   # Tests de l'éditeur (make tests)
├── resources/               # Icône du programme sous Windows
├── scenes/                  # Scènes d'exemple (.cfg)
│   ├── assets/              # Textures / normal maps (.ppm) et modèles (.obj) des démos
│   └── parts/               # Morceaux de scène faits pour être importés (include:)
├── screenshots/             # Rendu de chaque scène (.ppm), images du README (readme/)
└── docs/                    # Documentation technique
```

## Architecture

- **Interfaces** : `IPrimitive` (`hit`) et `ILight` (`illuminate`) sont des interfaces abstraites, implémentées par chaque primitive et chaque lumière (polymorphisme, principe ouvert / fermé).
- **Factory** : le parser crée primitives et lumières via un registre « mot-clé → fonction de création » ([factory.hpp](../include/utility/factory.hpp)) ; ajouter une primitive ne demande pas de modifier le parser.
- **Décorateur** : les transformations (`TransformedPrimitive`) et les matériaux (`MaterialPrimitive`) enveloppent n'importe quelle primitive sans la modifier.
- **Composite** : un `Group` de primitives est lui-même une primitive (graphe de scène, meshes `.obj`, cages filaires, racine de la scène).
- **Partitionnement de l'espace** : chaque `Group` range ses enfants bornés dans un BVH (boîtes englobantes). Sur la scène massive, le rendu passe de 11,6 s à 1,3 s. `RAYTRACER_NO_BVH=1 ./raytracer scene.cfg --output` le désactive pour comparer.
- **Multithreading** : les pixels sont distribués via un compteur atomique, ce qui équilibre automatiquement la charge entre les threads.
- **Carte graphique** ([gpu/](../include/gpu/)) : `RayTracer::render` essaie d'abord le GPU, puis rend sur le CPU si besoin. Chaque primitive, lumière et texture se décrit au GPU (`encodeGpu`), la scène devient des tableaux plats avec un seul BVH, et un compute shader OpenGL 4.3 refait le calcul du CPU en simple précision. Détails dans [CHOIX_TECHNIQUES.md](CHOIX_TECHNIQUES.md#30-raytracing-sur-la-carte-graphique).
- **Mémoire** : les objets de la scène sont tenus par des `std::shared_ptr`.
- **Animation** : la scène est relue à chaque instant (`RenderSettings::time`) ; les lignes `animate:` deviennent des transformations ou modifient les paramètres des primitives (`morph`, `flow`).
- **Export vidéo** ([video.cpp](../src/video.cpp)) : chaque image est rendue puis envoyée à ffmpeg par un tube, sans fichier intermédiaire ; la scène de l'image suivante est lue pendant le rendu de l'image courante. Le raytracer et l'éditeur partagent ce code.

## Commandes Make

Le Makefile appelle CMake, sous Linux comme sous Windows (dossier de compilation `build-linux/` ou `build/`).

| Commande | Rôle |
|--------|------|
| `make` | compiler `./raytracer` (éditeur et rendu sans fenêtre) |
| `make cli` | compiler sans l'éditeur (aucune dépendance), pour un serveur ou un worker du cluster ; `./raytracer SCENE` écrit alors directement `output.ppm` |
| `make tests` | compiler et lancer les tests : éditeur, réécriture à l'identique de toutes les scènes, rendus CPU comparés octet par octet à `screenshots/`, rendus GPU comparés à l'arrondi près (sautés sans carte graphique) |
| `make re` | tout recompiler |
| `make clean` | supprimer les fichiers compilés |
| `make fclean` | nettoyage complet (programme, dossier de compilation, dépendances téléchargées) |

Sans `make` : `cmake -S . -B build`, puis `cmake --build build --config Release`.
