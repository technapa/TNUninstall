<p align="center">
  <img src="assets/icon.png" alt="TNUninstall" width="96" height="96">
</p>

<h1 align="center">TNUninstall</h1>

<p align="center">
  <b>Native Windows uninstaller and system cleaner — C++20, Win32, no dependencies.</b><br>
  <b>Désinstalleur et nettoyeur système natif pour Windows — C++20, Win32, sans dépendance.</b>
</p>

<p align="center">
  <img alt="Platform" src="https://img.shields.io/badge/platform-Windows%2010%20%7C%2011%20x64-0f62fe">
  <img alt="Language" src="https://img.shields.io/badge/C%2B%2B-20-0f62fe">
  <img alt="UI" src="https://img.shields.io/badge/UI-Win32%20%2B%20GDI%2B-0f62fe">
  <img alt="Languages" src="https://img.shields.io/badge/UI%20language-FR%20%7C%20EN-0f62fe">
</p>

<p align="center">
  <a href="#english">English</a> · <a href="#français">Français</a>
</p>

---

## English

### Overview

TNUninstall is a lightweight uninstaller for Windows, written in native C++20 against the Win32 API.
It lists every installed program (desktop apps and Microsoft Store apps), runs the program's own
uninstaller, then scans for leftover files, folders, shortcuts and registry keys so you can remove
them. It also has a **System Cleanup** mode for temporary files, caches, duplicates and large files.

The executable is a single statically linked `.exe` (`/MT`): no runtime, no installer, no .NET.
The interface follows the TechNapa "TN Bibliothèque" design (TN v2): white top bar with a segmented
control, contrast banner, side navigation, grey canvas with white rounded cards, light theme by
default and an optional dark theme.

### Features

#### Uninstaller

- **Complete inventory** of installed programs read from the Windows uninstall registry keys
  (HKLM 64-bit, HKLM 32-bit/WOW6432Node, HKCU) and from Microsoft Store (UWP/MSIX) packages.
- **Rich list view**: name, publisher, version, install date, size, 32/64-bit architecture,
  MSI/Store tags; sortable columns, instant search (`Ctrl+F`), zoom (`Ctrl +` / `Ctrl -` / `Ctrl 0`).
- **Details panel** with quick actions: open the install folder, inspect the key in RegEdit,
  modify/repair, copy the program details, search for the program name on Google (the name is sent to Google).
- **Standard uninstall**: runs the program's `UninstallString` (or `QuietUninstallString` for an
  optional automatic silent uninstall), tracks the uninstaller process, and detects a cancelled
  uninstall so a still-installed app is never pre-checked for cleanup.
- **Running-process check**: warns when processes from the program's folder are still running and
  offers to close them before uninstalling.
- **Leftover scan after uninstall** (can run automatically): install folders, `AppData\Local`,
  `AppData\Roaming`, `LocalLow`, `ProgramData`, Publisher\Product folders, Start menu and desktop
  shortcuts, Publisher\Product registry keys (HKLM 32/64, HKCU), Run startup entries, App Paths,
  MuiCache, AppCompatFlags, Windows Installer traces (Products, Features, UserData), UWP data
  containers (`LocalAppData\Packages`).
- **Deep Scan & Force Remove** (`Ctrl+Del`): for broken programs whose uninstaller is missing or
  fails, scans and removes all traces directly.
- **Remove entry only**: deletes the uninstall registry entry without touching files on disk
  (blocked for Store apps, which have no such entry).
- **HTML report** (`Ctrl+E`) of the selected programs.
- **List position kept** after an uninstall or a refresh (same program selected, scroll restored).

#### System Cleanup

- Temporary files: user `%TEMP%`, `C:\Windows\Temp`, Windows Update download cache, CBS logs.
- Browser caches: Google Chrome, Microsoft Edge, Brave (web cache and code cache).
- GPU shader caches: DirectX (D3DSCache), NVIDIA (DXCache), AMD (DxCache).
- Diagnostics: application crash mini-dumps.
- Windows Recycle Bin (all drives).
- Broken shortcuts and empty folders (Program Files, Program Files (x86), AppData).
- **Duplicate files** (content hash, configurable minimum size) and **large files** in a folder you
  choose.
- Confirmation dialog with the total space to free, then a cleanup summary.

#### Safety first

- System and shared folders (Program Files, the user profile, AppData roots, Windows…) are **never**
  offered for deletion.
- Path comparisons respect folder boundaries (`Foo` never matches `FooBar`).
- Generic name tokens without a version number are unchecked by default (so "Python 3.11" does not
  match every "Python" folder).
- Empty Program Files folders are unchecked by default; you review every selection before removal.
- Optional **deletion to the Recycle Bin**, so deleted files can be restored.
- Optional confirmation before each uninstall.

#### Interface and settings

- French / English interface, switched instantly.
- Light Pro or dark theme; contrast colors (accent and banner) adjustable in Options, with presets
  (TN Blue, Midnight Blue, TechNapa Orange, Dark Teal, Purple, Graphite…) or any `#RRGGBB` value.
- Optional display of Windows system components, gridlines, adjustable text and icon size.
- The window reopens at its last size and position.
- Settings are stored in `%APPDATA%\TNUninstaller\Settings.ini`.

### Keyboard shortcuts

| Shortcut | Action |
|---|---|
| `F5` | Refresh the program list / rescan (Cleanup mode) |
| `Ctrl+F` | Search |
| `Enter` / `Del` | Uninstall the selected program |
| `Ctrl+Del` | Deep scan & force remove |
| `Ctrl+D` | Open the install folder |
| `Ctrl+R` | Inspect in Registry Editor |
| `Ctrl+E` | Export an HTML report |
| `Ctrl +` / `Ctrl -` / `Ctrl 0` | Zoom in / out / reset |
| `Ctrl+,` | Options & preferences |

### Requirements

- Windows 10 or 11, x64.
- Administrator rights are recommended to uninstall machine-wide programs and clean system folders
  (the app runs `asInvoker` and shows its privilege level in Options).

### Build from source

Requirements: Visual Studio 2026 (v18) Build Tools or Community with the **Desktop development with
C++** workload (MSVC x64 and the Windows SDK).

```powershell
git clone https://github.com/technapa/TNUninstall.git
```

```powershell
cd TNUninstall; .\build.ps1
```

`build.ps1` stops any running instance, compiles the resources (`rc.exe`) and sources (`cl.exe`,
C++20, `/O2 /MT`), writes `build\TNUninstall.exe`, and publishes it to
`C:\App\TNUninstall\TNUninstall.exe`.

### Project structure

```
TNUninstall/
├── assets/                 Application icon (.ico / .png)
├── build.ps1               MSVC build and publish script
├── docs/                   Design notes and conversation history
└── src/
    ├── main.cpp            Entry point
    ├── TNUninstaller.rc    Resources (icon, version info)
    ├── app.manifest        DPI awareness, visual styles, execution level
    ├── Core/Types.h        Shared types, settings (Settings.ini)
    ├── Engine/
    │   ├── UninstallerEngine   Program inventory (registry, Store), HTML export
    │   ├── UninstallProcess    Runs and tracks uninstallers, process checks
    │   ├── WizardScanner       Leftover scan (files, shortcuts, registry, MSI, UWP)
    │   └── SystemCleaner       Temp files, caches, duplicates, large files
    └── UI/
        ├── MainWindow          Main window, list, details panel, menus
        ├── WizardDialog        Leftover / force-removal wizard
        └── Theme.h             TN v2 palette, fonts, logo drawing
```

### Disclaimer

Removing files and registry keys is irreversible unless the Recycle Bin option is on. Always review
the selection before cleaning. The software is provided as is, without warranty.

---

## Français

### Présentation

TNUninstall est un désinstalleur léger pour Windows, écrit en C++20 natif sur l'API Win32.
Il liste tous les programmes installés (applications de bureau et applications du Microsoft Store),
lance le désinstalleur du programme, puis recherche les fichiers, dossiers, raccourcis et clés de
registre restants pour que vous puissiez les supprimer. Il propose aussi un mode **Nettoyage
système** pour les fichiers temporaires, les caches, les doublons et les fichiers volumineux.

L'exécutable est un `.exe` unique lié statiquement (`/MT`) : ni runtime, ni installeur, ni .NET.
L'interface suit la charte TechNapa « TN Bibliothèque » (TN v2) : barre supérieure blanche avec
contrôle segmenté, bandeau de contraste, barre latérale de navigation, canevas gris à cartes
blanches arrondies, thème clair par défaut et thème sombre en option.

### Fonctionnalités

#### Désinstalleur

- **Inventaire complet** des programmes installés, lu dans les clés de désinstallation du registre
  (HKLM 64 bits, HKLM 32 bits/WOW6432Node, HKCU) et dans les paquets Microsoft Store (UWP/MSIX).
- **Liste détaillée** : nom, éditeur, version, date d'installation, taille, architecture 32/64 bits,
  étiquettes MSI/Store ; colonnes triables, recherche instantanée (`Ctrl+F`), zoom
  (`Ctrl +` / `Ctrl -` / `Ctrl 0`).
- **Panneau de détails** avec actions rapides : ouvrir le dossier d'installation, inspecter la clé
  dans RegEdit, modifier/réparer, copier la fiche technique, rechercher le programme sur Google (le nom du programme est envoyé à Google).
- **Désinstallation standard** : lance la commande `UninstallString` du programme (ou
  `QuietUninstallString` pour la désinstallation silencieuse automatique en option), suit le
  processus du désinstalleur et détecte une désinstallation annulée : une appli encore installée
  n'est jamais pré-cochée pour le nettoyage.
- **Contrôle des processus** : avertit quand des processus du dossier du programme tournent encore
  et propose de les fermer avant de désinstaller.
- **Recherche des résidus après désinstallation** (automatique en option) : dossiers
  d'installation, `AppData\Local`, `AppData\Roaming`, `LocalLow`, `ProgramData`, dossiers
  Éditeur\Produit, raccourcis du menu Démarrer et du Bureau, clés Éditeur\Produit (HKLM 32/64,
  HKCU), entrées de démarrage `Run`, App Paths, MuiCache, AppCompatFlags, traces Windows Installer
  (Products, Features, UserData), conteneurs de données UWP (`LocalAppData\Packages`).
- **Analyse & suppression forcée** (`Ctrl+Suppr`) : pour les programmes cassés dont le
  désinstalleur manque ou échoue, recherche et supprime directement toutes les traces.
- **Retirer l'entrée seulement** : supprime l'entrée de désinstallation du registre sans toucher
  aux fichiers du disque (bloqué pour les applis Store, qui n'ont pas d'entrée de ce type).
- **Rapport HTML** (`Ctrl+E`) des programmes sélectionnés.
- **Position de la liste conservée** après une désinstallation ou une actualisation (même
  programme sélectionné, défilement restauré).

#### Nettoyage système

- Fichiers temporaires : `%TEMP%` utilisateur, `C:\Windows\Temp`, cache de téléchargement Windows
  Update, journaux CBS.
- Caches des navigateurs : Google Chrome, Microsoft Edge, Brave (cache Web et cache de code).
- Caches de shaders GPU : DirectX (D3DSCache), NVIDIA (DXCache), AMD (DxCache).
- Diagnostic : mini-dumps de plantage des applications.
- Corbeille Windows (tous les lecteurs).
- Raccourcis cassés et dossiers vides (Program Files, Program Files (x86), AppData).
- **Doublons** (empreinte du contenu, taille minimale réglable) et **fichiers volumineux** dans le
  dossier de votre choix.
- Confirmation avec l'espace total à libérer, puis bilan du nettoyage.

#### Sécurité avant tout

- Les dossiers système et partagés (Program Files, profil utilisateur, racines AppData, Windows…)
  ne sont **jamais** proposés à la suppression.
- Les comparaisons de chemins respectent les limites de dossier (`Foo` ne correspond jamais à
  `FooBar`).
- Les mots génériques sans numéro de version sont décochés par défaut (« Python 3.11 » ne vise pas
  tous les dossiers « Python »).
- Les dossiers vides de Program Files sont décochés par défaut ; vous vérifiez toute sélection
  avant suppression.
- **Suppression vers la Corbeille** en option, pour pouvoir restaurer les fichiers.
- Confirmation avant chaque désinstallation en option.

#### Interface et réglages

- Interface en français ou en anglais, bascule instantanée.
- Thème Clair Pro ou sombre ; couleurs de contraste (accent et bandeau) réglables dans les Options,
  avec des préréglages (Bleu TN, Bleu nuit, Orange TechNapa, Sarcelle foncé, Violet, Graphite…) ou
  n'importe quelle valeur `#RRGGBB`.
- Affichage optionnel des composants système Windows, du quadrillage, taille des textes et icônes
  réglable.
- La fenêtre rouvre à sa dernière taille et à son dernier emplacement.
- Réglages enregistrés dans `%APPDATA%\TNUninstaller\Settings.ini`.

### Raccourcis clavier

| Raccourci | Action |
|---|---|
| `F5` | Actualiser la liste / relancer l'analyse (mode Nettoyage) |
| `Ctrl+F` | Rechercher |
| `Entrée` / `Suppr` | Désinstaller le programme sélectionné |
| `Ctrl+Suppr` | Analyse & suppression forcée |
| `Ctrl+D` | Ouvrir le dossier d'installation |
| `Ctrl+R` | Inspecter dans l'Éditeur du Registre |
| `Ctrl+E` | Exporter un rapport HTML |
| `Ctrl +` / `Ctrl -` / `Ctrl 0` | Zoom avant / arrière / par défaut |
| `Ctrl+,` | Options & préférences |

### Configuration requise

- Windows 10 ou 11, x64.
- Les droits Administrateur sont recommandés pour désinstaller les programmes installés pour tous
  les utilisateurs et nettoyer les dossiers système (l'appli démarre en `asInvoker` et indique son
  niveau de privilèges dans les Options).

### Compiler depuis les sources

Prérequis : Visual Studio 2026 (v18) Build Tools ou Community avec la charge de travail
**Développement Desktop en C++** (MSVC x64 et SDK Windows).

```powershell
git clone https://github.com/technapa/TNUninstall.git
```

```powershell
cd TNUninstall; .\build.ps1
```

`build.ps1` arrête toute instance en cours, compile les ressources (`rc.exe`) et les sources
(`cl.exe`, C++20, `/O2 /MT`), produit `build\TNUninstall.exe` et le publie dans
`C:\App\TNUninstall\TNUninstall.exe`.

### Structure du projet

```
TNUninstall/
├── assets/                 Icône de l'application (.ico / .png)
├── build.ps1               Script de compilation MSVC et de publication
├── docs/                   Notes de conception et historique des conversations
└── src/
    ├── main.cpp            Point d'entrée
    ├── TNUninstaller.rc    Ressources (icône, informations de version)
    ├── app.manifest        Prise en charge DPI, styles visuels, niveau d'exécution
    ├── Core/Types.h        Types communs, réglages (Settings.ini)
    ├── Engine/
    │   ├── UninstallerEngine   Inventaire des programmes (registre, Store), export HTML
    │   ├── UninstallProcess    Lancement et suivi des désinstalleurs, contrôle des processus
    │   ├── WizardScanner       Recherche des résidus (fichiers, raccourcis, registre, MSI, UWP)
    │   └── SystemCleaner       Fichiers temporaires, caches, doublons, fichiers volumineux
    └── UI/
        ├── MainWindow          Fenêtre principale, liste, panneau de détails, menus
        ├── WizardDialog        Assistant résidus / suppression forcée
        └── Theme.h             Palette TN v2, polices, dessin du logo
```

### Avertissement

La suppression de fichiers et de clés de registre est irréversible si l'option Corbeille est
désactivée. Vérifiez toujours la sélection avant de nettoyer. Le logiciel est fourni en l'état,
sans garantie.

---

<p align="center">© 2026 TechNapa</p>
