# Format des scènes

Une scène est un fichier texte `.cfg`, avec une instruction par ligne et `#` pour les commentaires. En cas d'erreur (commande inconnue, paramètre invalide…), le raytracer affiche le fichier et le numéro de ligne sur la sortie d'erreur, puis quitte avec le code `84`.

Le repère : +X à droite, +Y en haut, et la caméra regarde vers +Z par défaut. Les couleurs vont de 0 à 255. L'`alpha` optionnel va de 0 (invisible) à 1 (opaque).

## Exemple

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

Le dossier [scenes/](../scenes/) contient une scène par fonctionnalité (`material_*`, `texture_*`, `transform_*`, `scene_graph`, `import_scene`, `obj_file`, `mandelbulb`…), et [screenshots/](../screenshots/) le rendu de chacune, sous le même nom (`scenes/demo.cfg` → `screenshots/demo.ppm`). [scenes/showcase.cfg](../scenes/showcase.cfg) réunit la plupart des fonctionnalités, et [scenes/epic.cfg](../scenes/epic.cfg) presque toutes les primitives et tous les matériaux.

## Réglages

| Commande | Paramètres |
|---|---|
| `camera:` (obligatoire, une seule fois) | `x y z fov largeur hauteur [rx ry rz]` : fov vertical en degrés, rotation en degrés |
| `antialiasing:` | `N` : N×N échantillons par pixel (1 à 16), ou `adaptive PROFONDEUR SEUIL` : subdivise un pixel (jusqu'à PROFONDEUR fois, 1 à 6) seulement si les couleurs diffèrent de plus de SEUIL (1 à 255) |
| `background:` | `r g b` : couleur du fond |
| `animation:` | `DURÉE FPS` : durée de la boucle (secondes) et images par seconde de `--animate`, `--video` et de l'éditeur (défaut : 4 s, 30 fps) |
| `cluster:` | `HÔTE PORT` : machine qui aide au rendu (voir [Clustering](#clustering-rendu-sur-plusieurs-machines)) |

## Primitives

| Commande | Paramètres |
|---|---|
| `sphere:` | `x y z rayon r g b [alpha]` |
| `plane:` | `x y z nx ny nz r g b [alpha]` |
| `cylinder:` / `limited_cylinder:` | `x y z rayon hauteur ax ay az r g b [alpha]` : la hauteur est ignorée pour le cylindre infini ; le limité part de (x, y, z) le long de l'axe |
| `cone:` / `limited_cone:` | `x y z hauteur rayon_base ax ay az r g b [alpha]` : (x, y, z) est le sommet, l'axe pointe vers la base |
| `disk:` | `x y z rayon nx ny nz r g b [alpha]` |
| `triangle:` | `x1 y1 z1 x2 y2 z2 x3 y3 z3 r g b [alpha]` |
| `torus:` | `x y z grand_rayon petit_rayon r g b [alpha]` : dans le plan XY |
| `tanglecube:` | `x y z échelle r g b [alpha]` |
| `mobius:` | `x y z rayon demi_largeur r g b [alpha]` : dans le plan XY |
| `mandelbulb:` | `x y z échelle puissance itérations r g b [alpha]` : fractale (puissance 1 à 16, itérations 1 à 64) |
| `obj:` | `FICHIER.obj x y z échelle r g b [alpha]` : lignes `v` et `f` (`v`, `v/vt`, `v//vn`, `v/vt/vn`, indices négatifs, polygones) |

## Lumières

| Commande | Paramètres |
|---|---|
| `ambient:` | `intensité r g b` |
| `directional:` | `dx dy dz intensité r g b` : direction dans laquelle la lumière voyage |
| `point:` | `x y z intensité r g b` |
| `ambientocclusion:` | `intensité r g b nb_samples distance` |

## Transformations et matériaux

| Commande | Paramètres |
|---|---|
| `transform: rotate/translate/scale` | `x y z` : rotation en degrés |
| `transform: shear` | `xy xz yx yz zx zy` : x' = x + xy·y + xz·z, y' = yx·x + y + yz·z, z' = zx·x + zy·y + z |
| `transform: matrix` | `m00 m01 m02 m10 m11 m12 m20 m21 m22 [tx ty tz]` : partie linéaire ligne par ligne, puis translation |
| `material: reflection` | `R` : de 0 (mat) à 1 (miroir) |
| `material: refraction` | `IOR` : indice de réfraction (verre ≈ 1.5), avec un `alpha` < 1 |
| `material: phong` | `KS BRILLANCE` : reflet spéculaire |
| `material: chessboard` / `perlin` | `r g b r g b TAILLE` : texture procédurale (damier 3D / marbre) |
| `material: texture` | `FICHIER.ppm planar\|spherical\|cylindrical ÉCHELLE` |
| `material: normalmap` | `FICHIER.ppm planar\|spherical\|cylindrical ÉCHELLE FORCE` |
| `material: emissive` | (sans paramètre) : auto-éclairé, la couleur s'affiche telle quelle, sans tenir compte des lumières |
| `material: planet` | `NOM` : carte procédurale d'un astre du système solaire, enroulée en projection sphérique (pôles sur l'axe Y) : `sun`, `mercury`, `venus`, `earth`, `moon`, `mars`, `jupiter`, `saturn`, `uranus`, `neptune`. Sur une `sphere:`, Saturne, Uranus, Neptune et Jupiter reçoivent leurs anneaux (transparents, dans le plan de l’équateur : `transform: rotate` incline la planète et ses anneaux ensemble). Pour le Soleil, ajouter `material: emissive`. Voir `scenes/solar_system.cfg` |
| `material: wireframe` | `RAYON [PAS]` : `obj:`, `torus:` et `mobius:`. L'objet devient une cage de fils (cylindres et sphères aux sommets) de ce rayon, en unités du fichier pour un `obj:`. Un tube (tore, ruban de Möbius, ou `.obj` rangé anneau par anneau comme `assets/torus_knot.obj`) garde un anneau sur PAS |
| `material: asteroids` | `NOMBRE TAILLE [GRAINE]` : `torus:` seulement. Le tore devient une ceinture de NOMBRE rochers bosselés (1 à 5000, jusqu'à TAILLE de rayon) répartis dans son volume ; la même GRAINE donne toujours la même ceinture. Avec `animate: flow`, la ceinture tourne en orbite et chaque rocher roule sur lui-même (boucle parfaite après un tour complet, 360°) ; avec `wave`, les rochers sont colorés selon leur place |
| `material: wave` | `r g b NOMBRE NETTETÉ` : tore, ruban de Möbius, ou `obj:` en forme de tube (plein, ou avec `wireframe`). La couleur passe de celle de l'objet à `r g b` en NOMBRE vagues le long du tube ; les crêtes sont plus fines quand NETTETÉ grandit |

## Animation

| Commande | Paramètres |
|---|---|
| `animate: rotate` | `RX RY RZ` : degrés par seconde autour du pivot de l'objet |
| `animate: translate` | `X Y Z` : unités par seconde |
| `animate: oscillate` | `X Y Z PÉRIODE` : va-et-vient, décalage (X Y Z) · sin(2π t / PÉRIODE) |
| `animate: swing` | `RX RY RZ PÉRIODE` : balancier, rotation (RX RY RZ) · sin(2π t / PÉRIODE) |
| `animate: pulse` | `AMPLITUDE PÉRIODE` : échelle 1 + AMPLITUDE · sin(2π t / PÉRIODE), \|AMPLITUDE\| < 1 |
| `animate: morph` | `PARAMÈTRE VALEUR PÉRIODE` : un paramètre de la primitive (nom de sa syntaxe : `power`, `radius`, `r`…) va jusqu'à VALEUR et revient, une fois par PÉRIODE (primitives seulement) |
| `animate: flow` | `VITESSE` : tore, ruban de Möbius, ou `obj:` en forme de tube, avec `wave` ou `wireframe` pour le voir. Le tube et ses vagues glissent le long de sa courbe, en degrés par seconde (360 = tout le tube). La boucle est parfaite quand la distance parcourue est un nombre entier de vagues |

Exemples : [scenes/animation.cfg](../scenes/animation.cfg) (toutes les animations), [scenes/mandelbulb_zoom.cfg](../scenes/mandelbulb_zoom.cfg) (`morph` de la puissance de la Mandelbulb) et [scenes/torus_knot_wire.cfg](../scenes/torus_knot_wire.cfg) (`wireframe`, `wave` et `flow`).

## Graphe de scène

| Commande | Paramètres |
|---|---|
| `group:` … `end:` | `[x y z]` : groupe (imbricable) ; le point optionnel est le pivot des rotations et des mises à l'échelle |
| `include:` | `FICHIER.cfg` : importe les primitives et les lumières d'une autre scène (sa caméra est ignorée) |

## Règles

- Les lignes `transform:`, `animate:` et `material:` s'accumulent et s'appliquent à la **prochaine** primitive, au prochain `group:` ou au prochain `include:`, dans l'ordre d'écriture.
- Une ligne `animate:` est une transformation qui dépend du temps, au repos à t = 0. Un `group:` avec un pivot et `animate: rotate` fait tourner son contenu autour du pivot (orbite).
- Un matériau défini sur un groupe sert de matériau par défaut à ses enfants.
- Les chemins de fichiers sont relatifs au fichier de scène.
- Les lumières ne sont affectées ni par les groupes ni par les transformations.

## Clustering (rendu sur plusieurs machines)

Sur chaque machine qui aide, depuis la racine du dépôt :

```bash
./raytracer --worker 4242
```

Dans la scène rendue par la machine principale, une ligne par worker : `cluster: 192.168.1.20 4242`.

- La machine principale envoie la scène aux workers, puis distribue des blocs de 8 lignes depuis une file commune. Elle rend aussi des blocs elle-même.
- Un worker injoignable est ignoré (avertissement). Le bloc d'un worker qui tombe en cours de route est remis dans la file : l'image est toujours complète.
- Les fichiers utilisés par la scène (`include:`, `obj:`, textures) doivent exister aux mêmes chemins relatifs sur les workers.
- Exemple : [scenes/cluster_demo.cfg](../scenes/cluster_demo.cfg).

Le clustering sert aux images fixes (`--output`) ; les animations (`--animate`, `--video`) sont rendues sur la machine locale. Il n'est pas disponible sous Windows.
