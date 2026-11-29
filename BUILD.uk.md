# Збірка інсталятора XGallery

[English](BUILD.md) | **Українська** | [Français](BUILD.fr.md)

1. Зробити релізний білд засобами Qt Creator.
2. Створити папку `.\build\dist` (або видалити весь її вміст, якщо така папка вже існує).
3. Скопіювати `XGallery.exe` з тієї папки, куди його поклав Qt Creator, у папку `.\build\dist`.
4. Запустити термінал і зайти в папку `.\build\dist`.
5. Виконати команду:
   ```
   windeployqt --release --no-opengl-sw --no-system-d3d-compiler .\XGallery.exe
   ```
   Програмний OpenGL з Mesa і компілятор шейдерів D3D програмі не потрібні, а їхніх ліцензій немає в
   `licenses\THIRD-PARTY-NOTICES.txt`.
6. Якщо оновилися Qt, MinGW або набір файлів у `.\build\dist` — перегенерувати `licenses\THIRD-PARTY-NOTICES.txt`
   командою (з кореневої папки проєкту; потрібні Python 3.8+ та інтернет):
   ```
   python tools\gen_third_party_notices.py
   ```
   Вона також попередить про файли в `.\build\dist`, яких немає в notices.
7. Відкрити скрипт `xgallery.iss` у кореневій папці проєкту в [Inno Setup](https://jrsoftware.org/isinfo.php)
   і скомпілювати його (скрипт створено й перевірено в Inno Setup 7.1.1). Інсталятор з'явиться як
   `.\build\xgallery-setup.exe`.
