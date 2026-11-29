# Construire l'installateur de XGallery

[English](BUILD.md) | [Українська](BUILD.uk.md) | **Français**

1. Faire une compilation Release avec Qt Creator.
2. Créer le dossier `.\build\dist` (ou supprimer tout son contenu s'il existe déjà).
3. Copier `XGallery.exe` depuis le dossier où Qt Creator l'a placé vers `.\build\dist`.
4. Ouvrir un terminal et aller dans `.\build\dist`.
5. Exécuter :
   ```
   windeployqt --release --no-opengl-sw --no-system-d3d-compiler .\XGallery.exe
   ```
   Le programme n'a besoin ni de l'OpenGL logiciel de Mesa ni du compilateur de shaders D3D, et leurs licences ne
   figurent pas dans `licenses\THIRD-PARTY-NOTICES.txt`.
6. Si Qt, MinGW ou l'ensemble des fichiers de `.\build\dist` ont changé, régénérer `licenses\THIRD-PARTY-NOTICES.txt`
   (depuis le dossier racine du projet ; Python 3.8+ et une connexion Internet sont nécessaires) :
   ```
   python tools\gen_third_party_notices.py
   ```
   La commande signale aussi les fichiers de `.\build\dist` que les mentions ne couvrent pas.
7. Ouvrir le script `xgallery.iss` du dossier racine du projet dans [Inno Setup](https://jrsoftware.org/isinfo.php)
   et le compiler (le script a été créé et testé avec Inno Setup 7.1.1). L'installateur apparaît sous
   `.\build\xgallery-setup.exe`.
