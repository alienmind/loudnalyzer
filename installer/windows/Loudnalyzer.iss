; Loudnalyzer installer for Windows (Inno Setup 6.3 or later).
;
; Build from the repo root after building the plugins:
;   iscc /DAppVersion=0.1.0 installer\windows\Loudnalyzer.iss
; Optional: /DArtDir=<folder with VST3\ and AAX\>  /DOutDir=<output folder>
;
; Each component is compiled in only if its artefact exists, so a build with only the VST3
; gives an installer with only the VST3. The VST3 is required.
;
; AAX is EXPERIMENTAL: never run in Pro Tools and not PACE-signed. Release Pro Tools will not
; load it; only Pro Tools Developer can.

#ifndef AppVersion
  #define AppVersion "dev"
#endif
#ifndef ArtDir
  #define ArtDir AddBackslash(SourcePath) + "..\..\build\Loudnalyzer_artefacts\Release"
#endif
#ifndef OutDir
  #define OutDir AddBackslash(SourcePath) + "..\..\build\installer"
#endif

#define Vst3Bundle ArtDir + "\VST3\Loudnalyzer.vst3"
#define AaxBundle  ArtDir + "\AAX\Loudnalyzer.aaxplugin"

#if !FileExists(Vst3Bundle + "\Contents\x86_64-win\Loudnalyzer.vst3")
  #error VST3 not found. Build Loudnalyzer_VST3 first, or pass /DArtDir=...
#endif
; An AAX folder that holds only desktop.ini is a failed or partial build: leave AAX out.
#if FileExists(AaxBundle + "\Contents\x64\Loudnalyzer.aaxplugin")
  #define HaveAax
#endif

[Setup]
; Never change AppId: upgrades and the uninstaller find the earlier install by it.
AppId={{BD8FF8C4-C15D-45B6-B405-D2EEC8F4CD87}
AppName=Loudnalyzer
AppVersion={#AppVersion}
AppVerName=Loudnalyzer {#AppVersion}
AppPublisher=AlienMind
AppPublisherURL=https://github.com/alienmind/loudnalyzer
DefaultDirName={autopf}\Loudnalyzer
DefaultGroupName=Loudnalyzer
DisableProgramGroupPage=yes
; Install for all users (admin, the default) or only for me (no admin). Only for me puts the
; VST3 in %LOCALAPPDATA%\Programs\Common\VST3, the per-user folder of the VST3 spec.
; AAX needs the system Avid folder, so it is all users only.
PrivilegesRequired=admin
PrivilegesRequiredOverridesAllowed=dialog commandline
UsePreviousPrivileges=yes
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
LicenseFile=..\..\LICENSE
OutputDir={#OutDir}
OutputBaseFilename=Loudnalyzer-{#AppVersion}-windows-setup
Compression=lzma2
SolidCompression=yes
WizardStyle=modern
UninstallDisplayName=Loudnalyzer {#AppVersion}
; Not code signed yet: SmartScreen shows "Windows protected your PC" on first run.

[Messages]
SelectDirLabel3=Setup keeps its uninstaller here. Plugin folders are chosen on a later page.

[Types]
Name: "custom"; Description: "Custom"; Flags: iscustom

[Components]
Name: "vst3"; Description: "VST3 plugin"; Types: custom
#ifdef HaveAax
Name: "aax"; Description: "AAX plugin (EXPERIMENTAL: never tested in Pro Tools, unsigned, loads only in Pro Tools Developer)"; Check: IsAdminInstallMode
#endif

[Files]
; The whole bundle folder, not only the inner .vst3 file: hosts need Contents\Resources too.
Source: "{#Vst3Bundle}\*"; DestDir: "{code:GetVst3Dir}\Loudnalyzer.vst3"; Components: vst3; Flags: ignoreversion recursesubdirs createallsubdirs
#ifdef HaveAax
Source: "{#AaxBundle}\*"; DestDir: "{code:GetAaxDir}\Loudnalyzer.aaxplugin"; Components: aax; Flags: ignoreversion recursesubdirs createallsubdirs
#endif

[Code]
var
  PluginDirPage: TInputDirWizardPage;

// Some DAWs scan only the all-users folder: the page text says to add this one by hand.
function DefaultVst3Dir(): String;
begin
  if IsAdminInstallMode then
    Result := ExpandConstant('{commoncf64}\VST3')
  else
    Result := ExpandConstant('{usercf}\VST3');
end;

procedure InitializeWizard;
begin
  PluginDirPage := CreateInputDirPage(wpSelectComponents,
    'Plugin folders', 'Where should the plugins go?',
    'The standard folders are filled in. Change them only if your DAW scans another folder. '
    + 'For a per-user install, add the VST3 folder to your DAW''s plugin folders if it does not find Loudnalyzer.',
    False, '');
  PluginDirPage.Add('VST3 folder:');
  PluginDirPage.Values[0] := GetPreviousData('Vst3Dir', DefaultVst3Dir());
#ifdef HaveAax
  PluginDirPage.Add('AAX folder (experimental):');
  PluginDirPage.Values[1] := GetPreviousData('AaxDir', ExpandConstant('{commoncf64}\Avid\Audio\Plug-Ins'));
#endif
end;

function ShouldSkipPage(PageID: Integer): Boolean;
begin
  Result := False;
  if PageID = PluginDirPage.ID then
  begin
#ifdef HaveAax
    Result := not (WizardIsComponentSelected('vst3') or WizardIsComponentSelected('aax'));
#else
    Result := not WizardIsComponentSelected('vst3');
#endif
  end;
end;

procedure CurPageChanged(CurPageID: Integer);
begin
  if CurPageID = PluginDirPage.ID then
  begin
    PluginDirPage.Edits[0].Enabled := WizardIsComponentSelected('vst3');
    PluginDirPage.Buttons[0].Enabled := WizardIsComponentSelected('vst3');
#ifdef HaveAax
    PluginDirPage.Edits[1].Enabled := WizardIsComponentSelected('aax');
    PluginDirPage.Buttons[1].Enabled := WizardIsComponentSelected('aax');
#endif
  end;
end;

function GetVst3Dir(Param: String): String;
begin
  Result := PluginDirPage.Values[0];
end;

#ifdef HaveAax
function GetAaxDir(Param: String): String;
begin
  Result := PluginDirPage.Values[1];
end;
#endif

// Remembered so an upgrade proposes the folders used last time.
procedure RegisterPreviousData(PreviousDataKey: Integer);
begin
  SetPreviousData(PreviousDataKey, 'Vst3Dir', PluginDirPage.Values[0]);
#ifdef HaveAax
  SetPreviousData(PreviousDataKey, 'AaxDir', PluginDirPage.Values[1]);
#endif
end;
