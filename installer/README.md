# Installers

`.github/workflows/release.yml` builds both. By hand, after building the plugins:

| Platform | Command | Output |
|---|---|---|
| Windows, Inno Setup 6.3 or later | `iscc /DAppVersion=0.1.0 installer\windows\Loudnalyzer.iss` | `Loudnalyzer-0.1.0-windows-setup.exe` |
| macOS | `sh installer/macos/build-pkg.sh 0.1.0` | `Loudnalyzer-0.1.0-macos.pkg` |

Output goes to `build/installer`. Both let the user choose formats and folders. AAX is experimental
and off by default: never run in Pro Tools, not PACE-signed.

Neither is signed. Windows shows SmartScreen first: More info, Run anyway. macOS blocks the pkg:
open it once, then System Settings > Privacy & Security > Open Anyway.

The Windows installer can install for all users or only for me, and uninstalls from Apps. The pkg has
no uninstaller: delete the bundles from `/Library/Audio/Plug-Ins`.

No installer has been run on a real machine yet, only built.
