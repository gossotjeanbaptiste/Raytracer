# Choix Techniques Importants du Projet Raytracer

## 1. Architecture générale : Pattern Polymorphe avec Interfaces Abstraites

### Choix : `IPrimitive` et `ILight` comme classes abstraites
**Implémentation:**
- Toutes les primitives (Sphère, Cylindre, Cône, etc.) héritent de `IPrimitive`
- Tous les éclairages (Ambient, Directional, Point, AmbientOcclusion) héritent de `ILight`
- Utilisation de méthodes virtuelles pures : `IPrimitive::hit(ray)` et `ILight::illuminate(hit, scene)`
- Chaque lumière calcule elle-même sa contribution (diffus, ombre portée, occlusion) : la `Scene` se contente de sommer `illuminate()` sur toutes les lumières, sans jamais tester le type concret (pas de `dynamic_cast`)

**Pourquoi ce choix ?**
- **Extensibilité** : Ajouter une nouvelle primitive = créer une classe qui hérite de `IPrimitive` sans modifier le code existant (principe Open/Closed)
- **Flexibilité** : La scène stocke des `shared_ptr<IPrimitive>` et `shared_ptr<ILight>`, pas des objets concrets. Permet de traiter tous les objets uniformément
- **Maintenance** : Changer l'implémentation d'une sphère ne casse pas le reste du code
- **Alternative rejetée** : Utiliser une seule classe `Primitive` avec un switch/case sur le type → code rigide et non scalable

---

## 2. Gestion Mémoire : `std::shared_ptr` + `std::make_shared`

### Choix : Pointeurs intelligents au lieu de `new`/`delete`
**Implémentation:**
```cpp
std::shared_ptr<IPrimitive> sphere = std::make_shared<Sphere>(pos, radius, color);
scene.addPrimitive(sphere);
```

**Pourquoi ce choix ?**
- **Pas de fuite mémoire** : Destruction automatique quand refcount = 0
- **Une seule allocation** : `std::make_shared` alloue primitive ET compteur en une seule opération (vs `new Sphere + shared_ptr()` = 2 allocations)
- **Sécurité exception** : Même si une exception est levée, la mémoire est correctement libérée
- **Gestion d'héritage** : `shared_ptr<IPrimitive>` peut pointer vers une Sphere, Cone, etc. sans problème
- **Alternative rejetée** : Utiliser `delete` manuel → erreurs humaines, code fragile, maintenabilité cauchemardesque

---

## 3. Types Mathématiques Spécialisés : `Vector3D` vs `std::vector`

### Choix : Classe `Math::Vector3D` personnalisée au lieu de `std::vector<double>`
**Implémentation:**
```cpp
class Vector3D {
    double x, y, z;  // Toujours 3 coordonnées
    double length();
    double dot(const Vector3D& other);
    // ... opérateurs +, -, *, etc.
};
```

**Pourquoi ce choix ?**
- **Sémantique correcte** : Un vecteur mathématique ≠ conteneur dynamique
  - `std::vector<double>` a taille variable (0, 1, 4, N éléments possibles)
  - `Vector3D` a **toujours** exactement 3 coordonnées
- **Performance** : 
  - `Vector3D` est petit (24 bytes) → stack allocation → pas de pointeur indirection
  - `std::vector` ajoute surcharge de pointeur/capacité/taille
- **Opérations mathématiques** : `dot()`, `cross()` sont explicites et optimisées
- **Lisibilité** : Code plus compréhensible : `camera.position` retourne `Point3D` (pas `std::vector`)
- **Alternative rejetée** : Utiliser `Eigen::Vector3d` → ajout dépendance externe inutile pour du simple 3D + pas autorisé par le sujet

---

## 4. Distinction `Point3D` vs `Vector3D`

### Choix : Deux types séparés pour position et direction
**Implémentation:**
- `Point3D` : position absolue (x, y, z)
- `Vector3D` : direction/déplacement (dx, dy, dz)
- `Ray` utilise `Point3D origin` et `Vector3D direction`

**Pourquoi ce choix ?**
- **Prévention d'erreurs** : Empêche de faire `camera_position + light_position` (incohérent mathématiquement)
- **Clarté sémantique** : Quand on demande "position de la caméra", on s'attend à `Point3D`, pas `Vector3D`
- **Opérations valides** : 
  - `Point3D + Vector3D = Point3D` ✓ (translation)
  - `Point3D - Point3D = Vector3D` ✓ (direction entre deux points)
  - `Vector3D + Vector3D = Vector3D` ✓ (composition de déplacements)
- **Type Safety** : Le compilateur empêche les opérations invalides

---

## 5. Rendering : Multithreading avec Work-Stealing

### Choix : Architecture travail/queue atomique plutôt que thread pool classique
**Implémentation:**
```cpp
std::atomic<std::size_t> nextTask(0);
// Chaque thread prend le prochain pixel indépendamment
std::size_t currentTask = nextTask.fetch_add(1, std::memory_order_relaxed);
```

**Pourquoi ce choix ?**
- **Load balancing automatique** : Les pixels complexes ne ralentissent pas les autres threads
  - Exemple : Pixel avec beaucoup de géométrie vs pixel vide
- **Pas de synchronisation** : Utilisation de `fetch_add` atomique (non-blocking)
- **Cache friendly** : Accès séquentiel à `renderedPixels` vector (contiguous memory)
- **Scalabilité** : Nombre de threads = `hardware_concurrency() - 1` (un cœur reste libre pour garder la machine réactive ; 1 thread minimum si la valeur est inconnue)
- **Alternative rejetée** : Diviser l'image en tiles → workload imbalancé, synchronisation supplémentaire

---

## 6. Stockage des Couleurs : `std::vector<Vector3D>` pour Pixels

### Choix : Vector3D comme conteneur pour (R, G, B)
**Implémentation:**
```cpp
std::vector<Math::Vector3D> renderedPixels;  // Chaque pixel = (R, G, B)
```

**Pourquoi ce choix ?**
- **Perfection sémantique** : Couleur RGB = 3 valeurs, exactement comme `Vector3D`
- **Cache efficiency** : Accès séquentiel à un vector continu en mémoire
- **Thread-safe indexing** : Chaque thread écrit dans un index différent de `renderedPixels`
- **Réutilisabilité** : Opérations vectorielles (multiplication, addition) fonctionnent naturellement
- **Alternative rejetée** : Utiliser `struct Color { uint8_t r, g, b; }` → casting nécessaire, moins flexible

---

## 7. Stockage Primitives/Lumières : `shared_ptr` dans `std::vector`

### Choix : Conteneur de pointeurs intelligents plutôt que d'objets directs
**Implémentation:**
```cpp
class Scene {
    std::vector<std::shared_ptr<IPrimitive>> primitives;
    std::vector<std::shared_ptr<ILight>> lights;
};
```

**Pourquoi ce choix ?**
- **Taille variable** : Scene peut avoir 1 ou 1000 objets
- **Polymorphisme** : Un vector d'interfaces pointant vers différents types concrets
- **Performance accès** : Pointeur = 8 bytes = indirection unique O(1)
- **Pas de slicing** : `shared_ptr<IPrimitive>` ne "slice" pas une Sphere au lieu d'un vector d'objets
- **Flexibilité ajout/suppression** : Facile d'ajouter/retirer des primitives sans invalidation d'adresses

---

## 8. Transformations : Pattern Décorateur (`TransformedPrimitive`)

### Choix : Envelopper la primitive plutôt que la modifier
**Implémentation:**
```cpp
class TransformedPrimitive : public IPrimitive {
    std::shared_ptr<IPrimitive> primitive;
    Transform transform;
    HitRecord hit(const Ray &ray) const override;  // Transform ray, appelle primitive, untransform
};
```

**Pourquoi ce choix ?**
- **Immutabilité** : Primitives de base restent inchangées
- **Composabilité** : On peut transformer une sphère, un cône, etc. avec le même code
- **Mathématique correct** : 
  1. Transformer le rayon dans l'espace local
  2. Calculer intersection avec primitive untransformed
  3. Transformer les résultats back
- **Pas de duplication** : Pas besoin de `TransformedSphere`, `TransformedCone`, etc.
- **Alternative rejetée** : Ajouter transformation à chaque classe primitive → code dupliqué, maintenance difficile

---

## 9. Fichiers Configuration : Format Texte Parsé

### Choix : Format `.cfg` texte au lieu de format binaire ou XML
**Implémentation:**
```
sphere: -2 0 -3 0.4 255 0 0
cone: 0 0 -2.5 0.4 0.15 0 1 0 255 100 200
plane: 0 2 -5 0 -1 0 200 200 200
```

**Pourquoi ce choix ?**
- **Humanement lisible** : Facile de déboguer, modifier, comprendre
- **Pas dépendance binaire** : Pas besoin de parseur spécialisé
- **Git-friendly** : Diffs visibles et compréhensibles
- **Flexible** : Ajouter nouvelles primitives/paramètres facile
- **Alternative rejetée** : 
  - Format binaire → pas editable à la main, moins flexible
  - XML → verbeux, overhead parsing
  - JSON → overkill pour cette utilisation

---

## 10. Intersection Rayons : Approche Naive (O(n)) vs Acceleration Structures

> **Mis à jour :** ce choix initial a été remplacé par un BVH (voir section 27). La boucle O(n) existe toujours pour les primitives infinies et peut être réactivée pour comparer (`RAYTRACER_NO_BVH=1`).

### Choix initial : Boucle O(n) sur toutes les primitives (pas de BVH/KD-tree)
**Implémentation:**
```cpp
HitRecord Scene::raycast(const Ray &ray) const {
    HitRecord closest; closest.t = INFINITY;
    for (auto &prim : primitives) {
        HitRecord h = prim->hit(ray);
        if (h.hit && h.t < closest.t) closest = h;
    }
    return closest;
}
```

**Pourquoi ce choix ?**
- **Simplicité** : Implémentation triviale, facile à debuguer
- **Suffisant pour la démo** : 150-200 objets max, pas millions
- **Overhead de BVH** : Pour petit nombre d'objets, structures complexes ralentissent plus qu'elles n'aident
- **Maintenance** : Moins de code = moins de bugs
- **Amélioration future** : Si nécessaire, BVH/KD-tree plug-in behind interface
- **Alternative rejetée** : BVH prématurément → complex, overhead pas justifié pour cette taille

---

## 11. Éclairage : Lambert + Ombres Portées (Ambient + Directional + Point + AO)

### Choix : Diffus de Lambert avec ombres portées, pas de Specular, pas de Global Illumination
**Implémentation:**
- Lumière ambiante : illumination globale simplifiée
- Lumière directionnelle : diffus `max(0, N·L)` + **ombre portée** (rayon d'ombre vers la lumière, à l'infini)
- Lumière ponctuelle : diffus + ombre portée limitée à la distance de la lumière
- Ambient Occlusion : approximation de l'occlusion locale
- Les rayons d'ombre traversent les objets semi-transparents en perdant `alpha` à chaque traversée (`Scene::transmittance`)
- Les rayons secondaires partent de `point + normal * 1e-4` pour éviter l'auto-intersection (« shadow acne »)
- La normale est toujours orientée vers l'observateur (« face-forward ») avant l'éclairage

**Pourquoi ce choix ?**
- **Perf/Qualité tradeoff** : Phong = bon résultat rapide
- **Pas besoin specular** : Matériaux non-brillants suffisent pour démo
- **AO comme approximation** : Remplace Global Illumination complexe de manière acceptable
- **Raytracing global** : Trop complex, besoin Monte Carlo sampling → exponential temps
- **Alternative rejetée** : Path tracing → temps rendu 1000x plus long, hors scope

---

## 12. Parser : Approche Stateful avec Transform Pending

### Choix : État "transformation en attente" plutôt que parsing post-hoc
**Implémentation:**
```cpp
Transform pendingTransform;
// Si on voit "transform: rotate 45 45 45", on l'accumule
if (line == "transform: rotate...") parseTransform(..., pendingTransform);
// Au prochain primitive, on l'applique
if (line == "sphere...") {
    parseSphere(..., pendingTransform);
    pendingTransform.reset();  // Clear
}
```

**Pourquoi ce choix ?**
- **Ordre d'application préservé** : Transform appliqué au primitive suivant
- **Simple** : Une passe de parsing, pas de graph AST complexe
- **Format naturel** : Format `.cfg` a cet ordre séquentiellement
- **Alternative rejetée** : 
  - Parser à deux passes → complexe
  - Graph AST → overkill pour format simple
  - Regex matching → fragile

---

## 13. Transparency : Recursive Raytracing avec Max Depth

### Choix : Récursion avec profondeur max (10) plutôt que probabiliste
**Implémentation:**
```cpp
Math::Vector3D Scene::traceRay(const Ray &ray, int depth = MAX_DEPTH) const {
    if (depth <= 0) return backgroundColor;
    // ... intersection + éclairage
    // Si transparent (alpha < 1.0), on continue le rayon derrière l'objet
    return behind * (1 - alpha) + color * alpha;
}
```

**Pourquoi ce choix ?**
- **Déterministe** : Même résultat à chaque run
- **Contrôle** : Depth limit = control qualité/perf tradeoff
- **Implémentation simple** : 10 lignes, pas Monte Carlo sampling complexe
- **Alternative rejetée** : 
  - Probabilistic russian roulette → denoise nécessaire
  - Pas de transparency → limitation majeure

---

## 14. Parser Erreurs : Line Numbers + Messages Clairs

### Choix : Logging détaillé avec numéro de ligne plutôt que silent failures
**Implémentation:**
```cpp
reportError(state.lineNum, "wrong number of parameters for 'sphere:' (expected: ...)");
// -> "Error: line 12: wrong number of parameters for 'sphere:' (...)" sur stderr, puis exit 84
```

**Pourquoi ce choix ?**
- **Debuggable** : Utilisateur sait exactement où est le problème
- **User experience** : Pas de silence radio "parsing failed"
- **Alternative rejetée** : Silent fail → impossible debugger fichiers `.cfg` cassés

---

## 15. Output : Format PPM au lieu de PNG/JPG

### Choix : PPM (Portable PixMap) simple vs format compressé
**Implémentation:**
```cpp
file << "P6\n" << width << " " << height << "\n255\n";
// tous les pixels sont convertis en octets puis écrits en un seul write()
file.write(bytes.data(), bytes.size());
```

**Pourquoi ce choix ?**
- **Implémentation triviale** : Zéro dépendance, ~10 lignes
- **Non-compressed** : Pas de artefacts de compression
- **Universalité** : Tous les viewers supportent PPM
- **Debug friendly** : Texture brute = inspection facile
- **Alternative rejetée** : PNG/JPG → dépendances libpng/libjpeg, overhead injection

---

## 16. Hit Record : Structure Centralisée au lieu de Retours Multiples

### Choix : `HitRecord` contient `(t, point, normal, color, hit)` au lieu de retourner tuple/array
**Implémentation:**
```cpp
struct HitRecord {
    double t;
    Math::Point3D point;
    Math::Vector3D normal;
    Math::Vector4D color;  // RGBA
    bool hit;
};
```

**Pourquoi ce choix ?**
- **Nommage** : Champs nommés vs indices magiques (tuple[0], tuple[1])
- **Extensibilité** : Ajouter `uv coordinates`, `material ID` facile
- **Lisibilité** : `record.normal` vs `std::get<2>(ray_hit)`
- **Type safety** : Compilateur vérifie tous les champs
- **Alternative rejetée** : `tuple<bool, double, Point3D, ...>` → code illisible

---

## 17. Normalisation Vecteurs : Lazy vs Eager

### Choix : Normaliser à la demande (lazy) plutôt que systématiquement (eager)
**Implémentation:**
```cpp
Vector3D direction = ...;  // Pas normalisé
double invLen = 1.0 / direction.length();
Vector3D normalized = direction * invLen;  // Normalisé when needed
```

**Pourquoi ce choix ?**
- **Performance** : Pas de sqrt inutile si vecteur pas utilisé
- **Flexibilité** : Magnitudes significatives préservées temporairement
- **Cache** : Moins de calculs = mieux
- **Alternative rejetée** : Normaliser toujours → calculs inutiles 30% du temps

---

## 18. Primeur sur Cones/Cylinders Limités : Séparation Classes

### Choix : `LimitedCone` et `LimitedCylinder` comme classes séparées vs booléen
**Implémentation:**
```cpp
class Cone : public IPrimitive { ... };
class LimitedCone : public IPrimitive { ... };  // Pas Cone(limited=true)
```

**Pourquoi ce choix ?**
- **Simplicité math** : Intersection cone infini vs fini = code différent
- **Performance** : Pas de conditions "if limited" inside hot path
- **Clarté** : Code explicite au parsing
- **Maintenance** : Chaque classe focus sur son cas
- **Alternative rejetée** : Flag `limited` → mélange concerns, plus complex

---

## 19. Ambient Occlusion : Sampling Aléatoire au lieu de Systématique

### Choix : Random ray sampling vs grid sampling
**Implémentation:**
```cpp
for (int i = 0; i < sampleCount; ++i) {
    // Random directions on hemisphere around normal
    Vector3D randomDir = getRandomHemisphereDirection(normal);
    if (scene.raycast(Ray(point, randomDir)).hit)
        occlusionCount++;
}
```

**Pourquoi ce choix ?**
- **Anti-aliasing gratuit** : Random sampling = less banding
- **Flexibilité** : Augmenter sampleCount = qualité progressive
- **Implémentation simple** : Random > grid pattern complex
- **Alternative rejetée** : Grid pattern → artefacts réguliers visibles

---

## 20. Factory : Création des Primitives et Lumières

### Choix : Registre « mot-clé → fonction de création » (2e design pattern, avec le Décorateur)
**Implémentation:** (`include/utility/factory.hpp`, `src/factory.cpp`)
```cpp
f.registerCreator("sphere", 7, 8, "x y z radius r g b [alpha]", [](const V &v) {
    if (v[3] <= 0.0 || !validColor(v, 4)) return INVALID;
    Math::Point3D c(v[0], v[1], v[2]);
    return make(std::make_shared<Sphere>(c, v[3], colorAt(v, 4)), c);
});
// Parser : defaultPrimitiveFactory().find(name)->create(values)
```

**Pourquoi ce choix ?**
- **Open/Closed** : ajouter une primitive = une classe + un `registerCreator`, le parser ne change pas
- **Fin du if/else géant** : le parser ne connaît aucune classe concrète
- **Validation centralisée** : nombre de paramètres (min/max, alpha optionnel) et message d'usage déclarés au même endroit
- **Template** : le même `Factory<Product>` sert pour `IPrimitive` et `ILight`
- **Alternative rejetée** : une fonction `parseXxx` par primitive → code dupliqué et oublis (certaines primitives ignoraient l'alpha ou les transformations)

---

## 21. Transformations : Matrice 4×4, Pivot, Shear

### Choix : une matrice homogène affine (`Math::Matrix4`) au lieu d'angles d'Euler stockés
**Implémentation:**
- Chaque ligne `transform:` (rotate, scale, shear, matrix) est une matrice, composée **dans l'ordre d'écriture** : `L = Op * L`. Les translations s'additionnent.
- Matrice finale objet → monde : `M = T(pivot + translation) * L * T(-pivot)`. Le **pivot** est la position de la primitive (fourni par la Factory) ou celui donné à `group:`.
- `TransformedPrimitive` (Décorateur) envoie le rayon en espace local avec `M⁻¹`, appelle la primitive, puis renvoie le point avec `M` et la normale avec l'inverse-transposée `(M⁻¹)ᵀ` (correct avec scale non uniforme et shear).
- **Convention** : toutes les primitives renvoient `t` tel que `point = origine + direction * t` pour le rayon *tel qu'il est donné*. Une transformation affine conserve ce paramètre, donc `t` est directement comparable entre objets (avant, certaines primitives renvoyaient une distance, d'autres un paramètre : mauvais objet le plus proche dans les objets transformés).
- Une matrice non inversible (scale 0, shear « plat ») est refusée avec un message d'erreur.

**Pourquoi ce choix ?**
- Une seule représentation pour rotation, scale, shear et matrice utilisateur ; composer = multiplier
- Sans pivot, `scale 2` sur une sphère en (2, 0, -3) la déplaçait en (4, 0, -6) : l'objet « orbitait » autour de l'origine
- Une transformation s'applique à la primitive suivante **quel que soit son type**, et aussi à un groupe ou à une scène importée

---

## 22. Tore : Recherche de Racine Robuste au lieu de la Formule de Ferrari

### Choix : Marche le long du rayon + bissection, dans la sphère englobante
**Implémentation:**
- `f(p) = (|p|² + R² − r²)² − 4R²(x² + y²)` (tore dans le plan XY)
- Intersection avec la sphère englobante de rayon `R + r` → intervalle `[t0, t1]` (rejet immédiat de la majorité des rayons)
- Pas de marche = `r / 4` pour ne pas rater le tube, puis 40 itérations de bissection sur le changement de signe
- Normale = gradient de `f`

**Pourquoi ce choix ?**
- La résolution analytique de la quartique est numériquement instable (trous, faux positifs, filtre « 0.95 » nécessaire)
- La marche + bissection est simple à expliquer, robuste et reste rapide grâce au rejet par sphère englobante
- Le même code (`implicit.hpp`) sert au tanglecube et au ruban de Möbius

---

## 23. Caméra, Antialiasing et Formes Limitées Fermées

- **Caméra** : `camera: x y z fov largeur hauteur [rx ry rz]`. La rotation (en degrés) oriente le repère avant / droite / haut de la caméra ; sans rotation, elle regarde vers +Z avec +Y vers le haut.
- **Antialiasing** : `antialiasing: N` → suréchantillonnage régulier N×N par pixel, moyenne des couleurs. Simple et déterministe.
- **Antialiasing adaptatif** : `antialiasing: adaptive PROFONDEUR SEUIL` → on échantillonne les 4 coins et le centre du pixel ; si une couleur diffère du centre de plus de SEUIL, le carré est découpé en 4 et on recommence (jusqu'à PROFONDEUR fois). Les zones unies coûtent 5 rayons, les bords sont lissés finement. Déterministe.
- **Cylindre / cône limités** : les deux racines sont testées (la plus proche peut être hors de la hauteur, il faut alors prendre l'autre) et les extrémités sont fermées par des disques (« caps »).

---

## 24. Matériaux : un Décorateur de plus (`MaterialPrimitive`)

### Choix : lignes `material:` en attente, comme `transform:`, appliquées par un Décorateur
**Implémentation:**
- `Material` : réflexion, indice de réfraction, Phong (ks, brillance), texture, normal map, mapping UV.
- `MaterialPrimitive` enveloppe la primitive **à l'intérieur** du `TransformedPrimitive` : le point d'impact qu'il reçoit est en espace local, donc les textures « collent » à l'objet quand on le tourne ou le déplace.
- Le matériau le plus intérieur gagne : un matériau posé sur un groupe n'est qu'un matériau par défaut pour ses enfants.
- Textures (interface `ITexture`) : damier 3D et bruit de Perlin (« marbre » = sinus perturbé par la turbulence) sont **solides** (calculés sur le point 3D, pas besoin d'UV) ; la texture image utilise un mapping `planar`, `spherical` ou `cylindrical`.
- Images : **PPM uniquement** (P3/P6), lues par notre propre loader — le sujet n'autorise pas de bibliothèque d'images.
- Normal map : le pixel (r, g, b) donne une normale dans le repère tangent (tangente = direction où u augmente), perturbe la normale avant l'éclairage.

**Pourquoi ce choix ?**
- Aucune primitive n'a été modifiée pour gagner des matériaux (Open/Closed)
- Même syntaxe que `transform:`, facile à lire dans les scènes

---

## 25. Phong, Réflexion, Réfraction

- **Phong** : chaque lumière renvoie séparément un terme diffus (multiplié par la couleur de l'objet) et un terme spéculaire `ks * max(0, R·V)^n` (ajouté avec la couleur de la lumière : reflet blanc sous une lumière blanche). Le calcul est partagé (`phongShading`).
- **Réflexion** : `couleur = (1 - r) * locale + r * trace(rayon réfléchi)`.
- **Réfraction** : loi de Snell-Descartes avec l'indice du matériau, sur un objet transparent (`alpha` < 1). La Scene mémorise si le rayon **entre** ou **sort** de l'objet (`frontFace`, calculé avant de retourner la normale vers l'observateur) pour choisir `1/n` ou `n`. Réflexion totale interne gérée. Pas de Fresnel (choix de simplicité).
- Rayons secondaires décalés le long de ±normale (pas le long du rayon) et limités par `MAX_DEPTH = 10`.
- Les ombres restent calculées avec l'atténuation par `alpha` (pas de caustiques).

---

## 26. Graphe de Scène et Import : Composite (`Group`)

- `group: [x y z]` … `end:` : les primitives entre les deux forment un `Group`, qui est lui-même une `IPrimitive` (**design pattern Composite**). Groupes imbricables, transformation et matériau d'un groupe appliqués à tout son contenu.
- `include: fichier.cfg` : la scène importée devient un groupe implicite (donc transformable). Chemins relatifs au fichier qui inclut, détection des inclusions récursives, profondeur max 16. La caméra, l'antialiasing et le fond d'une scène importée sont ignorés (avertissement), ses lumières sont ajoutées.
- Erreurs au format `fichier:ligne` (y compris dans les fichiers importés), `group:` non fermé ou `end:` orphelin → exit 84.

---

## 27. Partitionnement de l'Espace : BVH

- Chaque primitive bornée fournit une boîte englobante (`boundingBox`) ; un objet transformé transforme les 8 coins de la boîte de sa primitive.
- Chaque `Group` (la scène entière, les groupes, les meshes `.obj`) range ses enfants bornés dans un **BVH** : découpe récursive sur l'axe le plus long, à la médiane, feuilles de 4 objets. Un rayon ne teste que les boîtes qu'il traverse, et seulement si elles sont plus proches que le meilleur impact trouvé.
- Les primitives infinies (plan, cylindre et cône infinis) restent dans une liste testée à part.
- Mesures (`RAYTRACER_NO_BVH=1` pour comparer) : scène massive 11,6 s → 1,3 s ; 7 meshes de ~4 600 triangles : 0,2 s avec BVH contre plus de 10 minutes sans. Images identiques au pixel près avec et sans BVH.

---

## 28. Nouvelles Primitives

- **Surfaces implicites** (tore, tanglecube, Möbius) : un helper commun (`implicit.hpp`) fait sphère englobante → marche à pas fixe → bissection sur le changement de signe → normale = gradient. Pour le Möbius, l'équation cubique décrit une surface infinie : on ne garde que les points à moins de la demi-largeur du cercle central, et on **continue** la marche après une racine rejetée (sinon trous).
- **Mandelbulb** (fractale) : *sphere tracing* avec l'estimateur de distance classique (puissance 8) ; la précision demandée grandit avec la distance (un détail plus petit qu'un pixel n'apporte que du bruit) ; normale par différences centrales.
- **.OBJ** : lignes `v` et `f` (formes `v`, `v/vt`, `v//vn`, `v/vt/vn`), indices négatifs, polygones triangulés en éventail, triangles dégénérés ignorés ; le mesh est un `Group` donc il profite du BVH.

---

## 29. Clustering

- `./raytracer --worker PORT` sur chaque machine qui aide ; `cluster: HÔTE PORT` dans la scène de la machine principale.
- Protocole TCP simple (entiers 32 bits, messages préfixés par leur longueur) : la scène (texte) est envoyée à chaque worker, qui la parse lui-même ; puis le maître distribue des blocs de 8 lignes depuis une file commune, qu'il consomme aussi avec ses propres threads.
- Robustesse : connexion avec timeout, envoi/réception en boucle, pas de `SIGPIPE`, un worker qui tombe rend son bloc à la file, et un filet de sécurité rend en local les blocs restants. Le résultat est identique octet par octet à un rendu local (scène sans occlusion ambiante, qui est aléatoire).
- Le socket POSIX est encapsulé dans une classe RAII `Socket` (libc uniquement, autorisée par le sujet).

---

## 30. Raytracing sur la Carte Graphique

### Choix : un compute shader OpenGL 4.3 qui refait le calcul du CPU, avec le CPU en secours

- **OpenGL 4.3 plutôt que CUDA, OpenCL ou Vulkan** : il marche sur les cartes NVIDIA, AMD et Intel, sous Windows et Linux, et il est fourni par les pilotes (rien à installer, aucune bibliothèque à télécharger). Le contexte est créé sans fenêtre visible ([glcompute.cpp](../src/gpu/glcompute.cpp)) : WGL sur une fenêtre cachée sous Windows, EGL chargé à l'exécution sous Linux (y compris sur un serveur sans écran). Les fonctions OpenGL sont chargées à la main, donc le build sans éditeur (`make cli`) en profite aussi. Les rendus logiciels (llvmpipe…) sont refusés : le raytracer CPU est plus rapide qu'un GPU émulé.
- **La scène aplatie** ([gpuscene.cpp](../src/gpu/gpuscene.cpp)) : chaque primitive, lumière et texture se décrit elle-même (`encodeGpu`, comme `hit` ou `boundingBox`), les décorateurs empilent leur transformation et leur matériau, et chaque feuille devient un enregistrement d'un tableau plat qui garde la transformation et le matériau en vigueur au-dessus d'elle. Les groupes disparaissent au profit d'un seul BVH (découpe SAH) sur tous les objets bornés. Les triangles sont passés en coordonnées monde : un `.obj` de milliers de triangles ne coûte pas une transformation de rayon par test.
- **Le même calcul** ([shader.cpp](../src/gpu/shader.cpp)) : le shader suit le code CPU fonction par fonction (intersections, normales, matériaux, textures, lumières, réfraction, antialiasing régulier et adaptatif), en simple précision. Quelques écritures plus stables numériquement (sphère et cylindres en distance au centre, marche des surfaces implicites depuis le point d'entrée, caméra relative à son origine) et un décalage des rayons secondaires qui grandit loin de l'origine compensent la précision perdue. Les images sont identiques à l'arrondi près ; seule l'occlusion ambiante, aléatoire, diffère comme d'un rendu CPU à l'autre.
- **Pas de récursion en GLSL** : la couleur d'un rayon est une somme pondérée des surfaces rencontrées (la transparence et la réflexion mélangent linéairement les rayons suivants), donc les rayons suivants sont empilés avec leur poids.
- **Un seul appel de chaque fonction lourde** : les compilateurs GLSL recopient chaque fonction à chaque appel. Le tracé, l'ombre, l'occlusion ambiante et les échantillons d'antialiasing sont donc des machines à états qui lancent un rayon par tour d'une seule boucle : le programme reste petit, et tous les threads d'un warp lancent leurs rayons ensemble (scène epic : 190 s → 30 s). Chaque thread prend le pixel suivant dès qu'il a fini le sien (compteur atomique), pour qu'un pixel coûteux (antialiasing adaptatif sur un bord) ne laisse pas les autres threads de son warp inactifs (28 s → 10 s).
- **Des dispatches courts** : une image est découpée en dispatches d'environ 100 ms, dont la taille est ajustée au temps mesuré. Les pixels de chaque dispatch sont répartis sur toute l'image (blocs mélangés), donc chaque dispatch coûte à peu près pareil. Le pilote ne réinitialise jamais le GPU pour cause de calcul trop long (watchdog TDR de Windows : 2 s), et l'éditeur, dessiné par le même GPU, reste fluide.
- **Le CPU en secours** : pas de carte graphique, pas d'OpenGL 4.3, une scène trop grande pour la mémoire du GPU, une réinitialisation du pilote, `--cpu` ou `RAYTRACER_GPU=0` : l'image est rendue sur le CPU, et le programme dit pourquoi. Le rendu sans BVH (`RAYTRACER_NO_BVH=1`), qui sert à mesurer le gain du BVH sur le CPU, reste sur le CPU.
- **Le CPU en renfort** (`--hybrid`, « Les deux » dans l'éditeur) : les blocs de 8x8 pixels de l'image, dans l'ordre mélangé du GPU, sont distribués par un seul compteur atomique. Chaque dispatch du GPU en prend un lot, chaque thread du CPU un bloc à la fois : chacun travaille tant qu'il reste des blocs, sans réglage de proportion, et l'image est assemblée à la fin (blocs du GPU relus, blocs du CPU écrits directement). Deux cœurs restent libres (système, thread du GPU). Scène epic : 10,6 s → 5,7 s.
- **Essayé puis abandonné** : compiler une variante du shader par scène, sans le code des primitives absentes ; le pilote NVIDIA en a tiré un code plus lent (jusqu'à 1,6 fois). Un seul programme sert donc pour toutes les scènes.
- **Mesures** (RTX 4060 contre 15 threads, rendu seul en 1080p) : mandelbulb 4,3 s → 0,75 s, torus_knot_wire 123 → 43 ms, solar_system 165 → 74 ms, scène massive 1,05 → 0,50 s, epic avec antialiasing adaptatif 11,4 → 9,8 s. L'export vidéo de torus_knot_wire (288 images) passe de 51 s à 20 s.

---

## Résumé : Principes Transversaux

1. **KISS** (Keep It Simple Stupid) : Pas de sur-engineering
2. **Polymorphisme** : Extensibilité via interfaces
3. **Mémoire sûre** : `shared_ptr` partout
4. **Type safety** : Distinctions Point3D/Vector3D
5. **Performance** : Multithreading, cache-friendly
6. **Maintenabilité** : Code lisible > optimisé prématurément
