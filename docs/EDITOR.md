# Éditeur de scènes

`./raytracer` sans option ouvre l'éditeur graphique (GLFW, Dear ImGui et OpenGL 3.3), dont les sources sont dans [src/editor/](../src/editor/). La vue est **dessinée par le GPU**, ce qui coûte très peu même sur un GPU intégré. Le raytracer, lui, tourne sur le CPU et seulement à la demande.

```bash
./raytracer scenes/epic.cfg   # ou glisser un .cfg sur la fenêtre
./raytracer --new             # une nouvelle scène
```

## Vue

- **Fidèle au raytracer** : mêmes positions, transformations, couleurs et éclairage, avec les textures (damier, Perlin, images, normal maps), un maillage du tanglecube et de la Mandelbulb, et les cages filaires (`material: wireframe`) avec leurs vagues.
- **Économe ou Qualité** (barre d'état) :
  - *Économe* : pas d'ombres ni de reflets.
  - *Qualité* : anticrénelage MSAA 4x, ombres de toutes les lumières (jusqu'à 8 par type) atténuées par les objets transparents comme dans le raytracer, ombres exactes des plans, reflets miroir des plans, et reflets des autres objets via une carte d'environnement capturée depuis leur centre.
  - *Auto* choisit Qualité sur un GPU dédié et Économe sinon ; les deux modes peuvent être forcés.
  - Les ombres et les cartes de reflets ne sont recalculées que quand la scène change, et les objets hors du champ de la caméra ne sont pas dessinés.
- **Économie d'énergie** : la fenêtre ne redessine que lorsque quelque chose change, avec la synchronisation verticale ; au repos, elle ne consomme quasiment rien.

## Édition

- **Sélection** : clic dans la vue ou dans la liste de gauche.
- **Gizmo** : `W` déplacer, `E` tourner, `R` mettre à l'échelle. `Ctrl` pendant le glissement donne des pas fixes (0,1 ou 15°). La rotation et l'échelle sont réécrites en lignes `transform: scale` puis `transform: rotate`.
- **Inspecteur** : tous les paramètres de l'objet sélectionné (position, rayon, couleur…), ses lignes `transform:`, `animate:` et `material:` (ajout, suppression avec la croix, type, valeurs, fichier de texture), et la caméra (« Prendre la vue actuelle »).
- **Scène** : ajouter (toutes les primitives, lumières, groupe), dupliquer (`Ctrl+D`), supprimer (`Suppr`), annuler / rétablir (`Ctrl+Z` / `Ctrl+Y`). Chaque modification est vérifiée par le parser du raytracer ; une erreur s'affiche en rouge.

## Fichiers

- « Nouveau » (`Ctrl+N`, ou `./raytracer --new`) crée une scène avec une caméra, deux lumières et un sol. Elle est enregistrée dans le fichier choisi au premier « Enregistrer ».
- « Enregistrer sous… » (`Ctrl+Maj+S`) écrit dans un autre fichier.
- « Ouvrir… » affiche la fenêtre de choix de fichier du système (zenity ou kdialog sous Linux). On peut aussi taper le chemin puis Entrée, ou glisser un `.cfg` sur la fenêtre. « Recharger » relit le fichier depuis le disque.
- Le `.cfg` est relu et réécrit à l'identique : seules les lignes modifiées changent, et les commentaires sont conservés. Une confirmation est demandée avant de perdre des modifications.

## Animation

- **Lecture** : une barre apparaît en bas de la vue dès que la scène contient des lignes `animate:` : lecture / pause avec `Espace`, Stop pour revenir à t = 0, curseur de temps, vitesse, boucle.
- **Durée et FPS** : réglables dans la barre ; ils écrivent la ligne `animation: DURÉE FPS` (ajoutée après la caméra si elle manque) et servent à la lecture et à l'export vidéo.
- **Fluide** : pendant la lecture, seules des matrices de mouvement sont envoyées au GPU (environ 2 ms par image sur un GPU intégré). Les objets qui se déforment (`morph`, `flow`) sont remaillés en arrière-plan, en résolution réduite.
- **Gizmo** : il modifie la position de repos, donc il n'est affiché qu'à t = 0 pour un objet animé.
- **Exporter la vidéo…** : toute l'animation rendue par le raytracer, en vidéo MP4 ou en GIF animé, avec ffmpeg. La scène exportée est celle de l'éditeur, modifications non enregistrées comprises. Le bouton affiche la progression et permet d'annuler.

## Rendu

L'onglet Rendu fait du raytracing progressif (aperçu en basse résolution puis image finale) :

- avec le **Calcul** choisi : *Processeur*, *Carte graphique* (par défaut, sur le CPU si elle n'en est pas capable) ou *Les deux en même temps* (la carte graphique et les threads du CPU se partagent l'image) ; la ligne « Rendu sur » indique qui a calculé l'image, et pourquoi le GPU n'a pas servi le cas échéant ;
- avec l'antialiasing de la scène, ou un autre (**Remplacer l'antialiasing de la scène** : N x N ou adaptatif), sans modifier le fichier ;
- avec la caméra du fichier ou la vue actuelle, à l'instant affiché de l'animation ;
- avec un nombre de threads réglable pour le CPU (4 par défaut, aussi en aide du GPU), et une pause quand la fenêtre n'est pas active ;
- avec un affichage dans la vue et un export en PPM.

Le calcul et l'antialiasing choisis valent aussi pour **Exporter la vidéo…** ; le calcul est mémorisé dans `editor_settings.ini`. Sur le CPU, avec la caméra du fichier à 100 % de résolution, l'image finale est identique, octet par octet, à celle de `./raytracer SCENE --output --cpu` ; sur le GPU, elle l'est à l'arrondi près.

## Contrôles

| Touche | Action |
|--------|--------|
| Glisser | tourner autour de la scène |
| Clic droit, molette enfoncée ou `Maj` + glisser | déplacer la vue |
| Molette | zoomer |
| `F` | cadrer la sélection |
| `C` | revenir à la caméra du fichier |
| `W` / `E` / `R` | gizmo : déplacer / tourner / mettre à l'échelle |
| `Espace` | lecture / pause de l'animation |
| `F5` | lancer le rendu |
| `Ctrl+S` / `Ctrl+Maj+S` | enregistrer / enregistrer sous |
| `Ctrl+N` | nouvelle scène |
| `F1` | masquer toute l'interface |
| `Ctrl +` / `Ctrl -` / `Ctrl 0` | taille de l'interface (aussi dans la barre d'état), mémorisée dans `editor_settings.ini` |
