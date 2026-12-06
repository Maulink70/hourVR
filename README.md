# hourVR

<img src="docs/icone.png" width="96" align="right" alt="Icône hourVR">

L'heure, la date et une alarme dans tes jeux VR.

hourVR est une couche OpenXR : elle se charge toute seule avec chaque jeu OpenXR
(Automobilista 2, Assetto Corsa EVO, MSFS 2024…), sans SteamVR, à côté des autres
couches (NextLevelXR, RaceLab…). Elle fonctionne avec les jeux Direct3D 11 et Direct3D 12.

## Installer

1. Télécharge **hourVR.exe** : [dernière version](https://github.com/Maulink70/hourVR/releases/latest/download/hourVR.exe).
2. Double-clique sur le fichier. Si Windows affiche « Windows a protégé votre ordinateur »,
   clique sur **Informations complémentaires**, puis **Exécuter quand même**
   (le programme n'est pas signé).
3. Réponds **Oui** à « Installer hourVR sur ce PC ? », puis **Oui** à la demande
   d'autorisation de Windows (une seule fois, pour déclarer l'overlay à OpenXR).
4. La fenêtre de réglages s'ouvre. Un raccourci **hourVR** est créé sur le bureau.

Le fichier téléchargé peut ensuite être supprimé : le programme est installé dans
`C:\ProgramData\hourVR`.

## Dans le jeu

| Touche | Effet |
| --- | --- |
| **Ctrl + Page suivante** (PageDown) | Masque ou réaffiche l'heure, jusqu'à la fin de la partie. Pendant une alarme : arrête l'alarme. |
| **Ctrl + +** (pavé numérique, « Add ») | Déplace l'heure à l'endroit que tu regardes, pour ce jeu (gauche / droite et hauteur ; la distance ne change pas). |

| **Ctrl + −** (pavé numérique, « Subtract ») | Ouvre ou ferme le menu de réglage dans le casque. |
| **Ctrl + ← / →** | Menu ouvert : change d'onglet, ou change la valeur de l'option choisie. |
| **Ctrl + ↑ / ↓** | Menu ouvert : monte ou descend d'une ligne. |

Les touches se changent dans le programme (sauf les flèches). Chacune peut être une touche
du clavier **ou un bouton de volant, de joystick, de manette des gaz, de boîte à boutons** :
clique dans la case, puis appuie sur la touche ou sur le bouton (Retour arrière ou Suppr :
aucune).

### Mode coup d'œil

Onglet **Affichage**, case **Mode coup d'œil** : l'heure reste cachée et la touche
« afficher / masquer » la montre pendant la durée choisie (2 à 30 secondes), puis elle
disparaît toute seule. Une alarme qui sonne s'affiche toujours.

### Mode regard

Onglet **Affichage**, case **Mode regard** : l'heure reste cachée et apparaît toute seule
quand tu tournes la tête vers son emplacement ; elle disparaît quand tu regardes ailleurs.
La liste à côté règle la zone : **étroite** (il faut bien viser l'heure), **moyenne** ou
**large** (elle apparaît dès que la tête s'en approche). La touche « afficher / masquer »
continue de la montrer quelques secondes, comme en mode coup d'œil.

Ces modes se choisissent aussi dans le jeu : menu, onglet **Affichage**, ligne **Affichage
de l'heure** (toujours, coup d'œil, regard) et, en mode regard, **Zone du regard**.

Un bouton de volant ou de manette ne compte que pendant que le jeu affiche son image : un
appui pendant un écran de chargement est ignoré (sauf les boutons d'alarme).

### Heure UTC et images par seconde

Onglet **Affichage** :

- **Afficher l'heure UTC** ajoute une ligne « 14:32 UTC » sous l'heure. Le bouton
  **Jeux…** choisit dans quels jeux (par exemple seulement le simulateur de vol) ; la liste
  montre les jeux déjà lancés une fois avec hourVR.
- **Images/s (FPS)** ajoute une petite ligne « 90 FPS » : le nombre d'images que le jeu
  produit réellement chaque seconde. Si le casque en invente une sur deux pour lisser le
  mouvement, tu vois donc 45 et non 90.

### Régler sans enlever le casque

**Ctrl + −** (pavé numérique) affiche un petit menu en haut de la vue. Il s'ouvre sur ses quatre onglets :

- **Position** : centrer devant moi, gauche / droite, hauteur, distance, rotation, inclinaison ;
- **Affichage** : affichage de l'heure (toujours, coup d'œil, regard), zone du regard, taille,
  luminosité, fond sombre ;
- **Commandes** : bouton de centrage (volant, manette…), délai de fermeture du menu ;
- **Alarme** : régler ou créer une alarme sans enlever le casque. Première ligne : laquelle
  des trois alarmes ; puis active ou non, heure, minutes, tous les jours. Dernière ligne,
  **Sonner dans** : chaque appui sur **Ctrl + →** ajoute 5 minutes (l'alarme sonne alors une
  seule fois), **Ctrl + ←** en retire. Le message de l'alarme s'écrit dans le programme.

**Ctrl + ← / →** passe d'un onglet à l'autre. **Ctrl + ↓** descend dans les options de
l'onglet ; sur une option, **Ctrl + ← / →** change sa valeur (garder la touche enfoncée va
plus vite). **Ctrl + ↑** remonte jusqu'aux onglets.

**Ctrl + −** referme le menu. Sans touche, il se ferme tout seul après le délai choisi
(15 secondes au départ, 99 au maximum) : un petit décompte en bas du menu montre le temps
restant et repart à chaque touche. Le délai se règle dans le menu lui-même ou dans le
programme, onglet Position.

**Centrer devant moi** (première ligne de l'onglet Position) : regarde droit devant toi et
appuie sur **Ctrl + ←** ou **→**. L'heure se place pile en face, bien de face ; la hauteur,
la distance et l'inclinaison ne changent pas. Tu peux ensuite la décaler à gauche ou à droite.

Le résultat se voit tout de suite. La position est enregistrée pour ce jeu et retrouvée à
son prochain lancement ; la taille, la luminosité et le fond valent pour tous les jeux.

### Remettre l'heure devant soi (touche « centrer »)

Une touche du clavier **ou un bouton du volant**, d'une manette des gaz ou de tout autre
contrôleur de jeu (par exemple le même bouton que le recentrage de la vue du jeu) remet
l'heure devant toi. Elle se choisit à deux endroits, au choix ; le réglage est le même et
se retrouve de l'un à l'autre :

- **dans le programme**, onglet **Position**, ligne **Touche « centrer »** (sous « Gauche /
  droite ») : clique dans la case, puis appuie sur la touche ou sur le bouton. Retour
  arrière ou Suppr dans la case : aucune touche ;
- **dans le jeu**, menu, onglet **Commandes**, ligne **Bouton de centrage** : **Ctrl + →**,
  puis appuie sur le bouton voulu (**Ctrl + ←** : aucun). Seul un bouton de contrôleur se
  choisit ici ; une touche du clavier se choisit dans le programme.

Dans le jeu, installe-toi, regarde droit devant et appuie sur cette touche : l'heure se
replace par rapport à ta tête, avec tous tes réglages (décalage, hauteur, distance,
inclinaison) conservés. Le menu n'a pas besoin d'être ouvert. Avec « Gauche / droite » à 0,
elle est pile en face.

## Le programme de réglages

- **Affichage** : afficher ou non l'heure au lancement, touche, mode coup d'œil, mode regard, date,
  format 24 h, heure UTC, images par seconde, taille, couleur et luminosité des caractères,
  police, fond sombre.
- **Alarme** : trois alarmes, chacune avec son heure, son message et « tous les jours » ;
  « sonner dans 30 min » règle la première alarme libre. Sous l'heure s'affichent la
  prochaine alarme et son décompte. Quand une alarme sonne, un message rouge passe devant
  tes yeux. Deux commandes à mettre sur une touche ou un bouton : **Arrêter l'alarme** et
  **Répéter l'alarme** (elle se tait et sonne à nouveau après le délai choisi, 1 à
  60 minutes). « Arrêter » pendant ce délai annule la répétition. Les alarmes sonnent
  pendant qu'un jeu tourne, et se règlent aussi dans le jeu (menu, onglet Alarme).
- **Position** : réglage fin au centimètre, pour tous les jeux ou jeu par jeu ; **Copier
  vers…** recopie la position affichée vers d'autres jeux ; touche « centrer », touches du
  menu en jeu et de « poser ici ».
- **Programme** : mises à jour, réparation, désactivation complète, désinstallation,
  sauvegarde et restauration des profils.

### Sauvegarder ses profils

Pour retrouver ses réglages après une réinstallation de Windows, par exemple : onglet
**Programme**, **Sauvegarder les profils…**. Une liste montre tous les profils (chaque jeu
réglé, la position « Tous les jeux », les réglages généraux), tous cochés au départ ; décoche
ceux à laisser de côté, puis choisis où enregistrer le fichier (`hourVR-profils.ini`). Garde
ce fichier ailleurs que sur le disque qui sera effacé.

**Restaurer des profils…** fait l'inverse : choisis le fichier, coche ce qu'il faut
reprendre. Chaque profil repris remplace celui du même nom ; le reste ne change pas.

Les réglages s'appliquent tout de suite, même pendant que le jeu tourne.
Le programme n'a pas besoin de rester ouvert.

## Mises à jour

Le programme vérifie à chaque ouverture s'il existe une version plus récente et
propose de l'installer : il n'y a rien à télécharger à la main. Onglet **Programme**,
bouton **Vérifier les mises à jour** pour le faire sur demande.

Pour essayer les nouveautés avant leur sortie, coche **Recevoir aussi les versions de test**
dans le même onglet : les versions de test portent le nom de la version suivi de « -test »
(« 1.1-test »). Décoche la case pour ne recevoir que les versions normales.

## En cas de souci

- L'heure n'apparaît pas : ouvre hourVR, onglet **Programme**, **Réparer l'installation**.
  Vérifie aussi que « Afficher l'heure dans le casque » est coché.
- Le journal `C:\ProgramData\hourVR\hourVR.log` dit, pour chaque jeu, si l'overlay
  s'est chargé.
- Pour masquer l'heure sans rien désinstaller : décoche « Afficher l'heure dans le casque »
  (ou appuie sur la touche afficher / masquer dans le jeu).
- Pour que les jeux ne chargent plus du tout hourVR, sans le désinstaller : onglet **Programme**,
  coche **Désactiver complètement hourVR**. Décoche la case pour le réactiver. Le changement
  prend effet au prochain lancement du jeu, et Windows demande une autorisation à chaque fois.

## Pour les développeurs

```
layer/        la couche OpenXR (C++) : logique, dessin du panneau, Direct3D 11/12
app/          le programme de réglages, d'installation et de mise à jour (C#, .NET Framework 4.8)
tests/        tests de la logique + test complet contre un faux runtime OpenXR
third_party/  en-têtes OpenXR (Khronos, licence Apache 2.0)
```

GitHub Actions compile tout à chaque push (`.github/workflows/build.yml`), lance les
tests et publie le résultat : une version normale depuis `main` (« 1.1 »), la version de
test depuis les autres branches (« 1.1-test »). Le numéro de version se change dans le
fichier `VERSION`.
