# One ZIP with the VST3, the VST2, the app, and what the licences ask for: their text, and the way to the source.
param([string] $Build, [string] $Zip, [string] $Commit, [switch] $Windows7)
$ErrorActionPreference = 'Stop'
$stage = Join-Path $Build 'package'
New-Item -ItemType Directory -Force $stage | Out-Null
$text = (Get-Content (Join-Path $PSScriptRoot 'windows-readme.txt') -Raw).Replace('@COMMIT@', $Commit)
if ($Windows7) {
    $text = $text.Replace('@SYSTEM@', 'Windows 7 and 8').Replace('@JUCE@', 'JUCE 7 (GPLv3)').Replace('@AGPL@', ' ')
} else {
    $text = $text.Replace('@SYSTEM@', 'Windows 10 or later').Replace('@JUCE@', 'JUCE 8 (AGPLv3)').Replace('@AGPL@', "`r`nJUCE 8 in it is under the GNU Affero General Public License, version 3:`r`nhttps://www.gnu.org/licenses/agpl-3.0.txt`r`n")
}
# Notepad on Windows 7 needs CRLF.
Set-Content (Join-Path $stage 'README.txt') ($text -replace "`r?`n", "`r`n") -Encoding ascii
Copy-Item (Join-Path $Build '_deps/fst-src/LICENSE') (Join-Path $stage 'LICENSE-GPLv3.txt')
$plugins = Join-Path $Build 'Loudnalyzer_artefacts/Release'
Compress-Archive -Force -DestinationPath $Zip -Path (Join-Path $plugins 'VST3/Loudnalyzer.vst3'), (Join-Path $plugins 'VST/Loudnalyzer.dll'), (Join-Path $plugins 'Standalone/Loudnalyzer.exe'),
    (Join-Path $PSScriptRoot 'loudnalyzer-diagnose.cmd'), (Join-Path $stage 'README.txt'), (Join-Path $stage 'LICENSE-GPLv3.txt')
