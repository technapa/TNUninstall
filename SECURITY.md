# Security / Sécurité

## Reporting a problem / Signaler un problème

TNUninstall is a personal tool, kept in a private repository. To report a security problem,
open a private issue in the repository or contact the owner directly. Do not publish the
details before a fix is available.

TNUninstall est un outil personnel, dans un dépôt privé. Pour signaler un problème de
sécurité, ouvrez un ticket privé dans le dépôt ou contactez directement le propriétaire.
Ne publiez pas les détails avant qu'un correctif soit disponible.

## Supported version / Version suivie

Only the latest build published in `C:\App\TNUninstall\` is maintained.
Seule la dernière version publiée dans `C:\App\TNUninstall\` est maintenue.

## Checking the executable / Vérifier l'exécutable

The executable is not signed. Each build writes its SHA-256 fingerprint next to it, in
`TNUninstall.exe.sha256`. To check it:

L'exécutable n'est pas signé. Chaque build écrit son empreinte SHA-256 à côté de lui, dans
`TNUninstall.exe.sha256`. Pour la vérifier :

```powershell
Get-FileHash -Algorithm SHA256 'C:\App\TNUninstall\TNUninstall.exe'
```

The publish folder `C:\App\TNUninstall` is writable by administrators only, and
`build.ps1` must run as administrator.

Le dossier de publication `C:\App\TNUninstall` n'est modifiable que par les administrateurs,
et `build.ps1` doit être lancé en administrateur.

## Safety rules of the app / Règles de sécurité de l'appli

- System and shared folders (Windows, Program Files, ProgramData\Microsoft, user profiles and
  their known folders, drive-level system folders) are never offered for deletion.
- Deletions open each item without following links and delete it through that handle.
- Registry keys are exported to `%APPDATA%\TNUninstaller\Backups\` before being deleted.
- If the Recycle Bin refuses an item, the app asks before deleting it permanently.
- Running programs are closed only after confirmation.

## Origin of the design / Origine du design

The behaviour of the leftover scanner was studied from the public behaviour of existing
uninstallers (notes in `docs/antigravity/`). The interface follows the TN v2 style and the icon
was made for this project. Before any distribution, check that no code, icon or text from those
products was reused, and choose a licence (none is set yet).

Le fonctionnement de l'analyse des résidus s'inspire du comportement public de
désinstalleurs existants (notes dans `docs/antigravity/`). L'interface suit la charte TN v2 et
l'icône a été créée pour ce projet. Avant toute distribution, vérifier qu'aucun code, icône ou
texte de ces produits n'a été repris, et choisir une licence (aucune n'est définie pour l'instant).
