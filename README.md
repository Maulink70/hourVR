# hourVR

<img src="docs/icone.png" width="96" align="right" alt="Icône hourVR">

L'heure, la date et une alarme dans tes jeux VR.

hourVR est une couche OpenXR : elle se charge toute seule avec chaque jeu OpenXR
(Automobilista 2, Assetto Corsa EVO, MSFS 2024…), sans SteamVR, à côté des autres
couches (NextLevelXR, RaceLab…). Elle fonctionne avec les jeux Direct3D 11 et Direct3D 12.

## Installer

1. Télécharge **hourVR.exe** : [dernière version](https://github.com/Maulink70/hourVR/releases/latest/download/hourVR.exe)
   (ou, tant qu'il n'y a pas de version stable, la [version de test](https://github.com/Maulink70/hourVR/releases/download/dev/hourVR.exe)).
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
| **Ctrl + F11** | Déplace l'heure à l'endroit que tu regardes, pour ce jeu (gauche / droite et hauteur ; la distance ne change pas). |

| **Ctrl + P** | Ouvre le menu de réglage dans le casque, passe à la page suivante, puis le ferme. |
| **Ctrl + flèches** | Menu ouvert : change les deux valeurs de la page affichée. |

Les touches se changent dans le programme (sauf les flèches).

### Régler sans enlever le casque

**Ctrl + P** affiche un petit menu en haut de la vue. Chaque page règle deux valeurs avec
**Ctrl + flèches** (garder la touche enfoncée va plus vite) :

| Page | ← → | ↑ ↓ |
| --- | --- | --- |
| 1 Position | gauche / droite | hauteur |
| 2 Distance et taille | taille des caractères | distance |
| 3 Rotation et inclinaison | rotation | inclinaison |
| 4 Luminosité et fond | luminosité | fond sombre |

**Ctrl + P** passe à la page suivante ; après la page 4 le menu se ferme. Il se ferme aussi
tout seul après 15 secondes sans touche. Le résultat se voit tout de suite, et la position
est enregistrée pour ce jeu : elle est retrouvée au prochain lancement.

L'heure s'affiche dès le lancement du jeu, sans appuyer sur rien, et elle est fixe dans
le cockpit, comme une montre posée sur le tableau de bord. Sa position se compte depuis
ta tête : hourVR retient ta place assise pour chaque jeu, afin que l'heure revienne au
même endroit à la partie suivante.

Pour la déplacer : regarde l'endroit voulu et appuie sur **Ctrl + F11**. La position
est gardée séparément pour chaque jeu : un jeu placé ainsi ne suit plus le réglage
« Tous les jeux » de l'onglet Position, il a sa propre ligne dans la liste « Réglage pour ».
Un jeu jamais réglé reprend la position de « Tous les jeux ».

## Le programme de réglages

- **Affichage** : afficher ou non l'heure au lancement, touche, date, format 24 h, taille,
  couleur et luminosité des caractères, police, fond sombre.
- **Alarme** : heure de l'alarme (ou « sonner dans 30 min »), message, son, répétition.
  Tant que l'alarme est active, son heure et le décompte s'affichent sous l'heure.
  Quand elle sonne, un message rouge passe devant tes yeux.
- **Position** : réglage fin au centimètre, pour tous les jeux ou jeu par jeu ; touches du
  menu en jeu et de « poser ici ».
- **Programme** : mises à jour, réparation, désactivation complète, désinstallation.

Les réglages s'appliquent tout de suite, même pendant que le jeu tourne.
Le programme n'a pas besoin de rester ouvert.

## Mises à jour

Le programme vérifie à chaque ouverture s'il existe une version plus récente et
propose de l'installer : il n'y a rien à télécharger à la main. Onglet **Programme**,
bouton **Vérifier les mises à jour** pour le faire sur demande.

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
tests et publie le résultat : une version normale depuis `main`, la version de test
`dev` depuis les autres branches. Le numéro de version se change dans le fichier `VERSION`.
