; The desktop app's Windows installer (MAGPIE_GUI_PLAN.md D31, D45, D46, D54),
; built by release-gui.yml, one per architecture:
;
;   ISCC /DMagpieVersion=0.1.5 /DArch=x86_64 /DAppDir=<dx's windows/app, with
;        WebView2Loader.dll added> /DDataDir=<package_desktop.py stage-data>
;        /DWebView2Setup=<MicrosoftEdgeWebview2Setup.exe> windows\magpie-dioxus.iss
;
; It installs for the current user alone, so it needs no administrator, in
; %LOCALAPPDATA%\Programs\MAGPIE Dioxus, apart from the command line's
; installer (magpie.iss): its own AppId, and "MAGPIE Dioxus" for the shortcuts
; and the Apps & features entry, since the CLI's are "MAGPIE" (D54). The data
; it ships (CSW24, NWL23, the share links' files) is read-only beside the exe;
; everything the app writes goes to %LOCALAPPDATA%\MAGPIE Dioxus (D45). The
; WebView2 runtime, which Windows 11 has, is installed by Microsoft's
; bootstrapper when it is missing.

#ifndef MagpieVersion
  #error Define MagpieVersion, the MAGPIE_VERSION the app was built from
#endif
#ifndef Arch
  #error Define Arch, x86_64 or aarch64
#endif
#ifndef AppDir
  #error Define AppDir, the folder with magpie-dioxus.exe, assets\ and WebView2Loader.dll
#endif
#ifndef DataDir
  #error Define DataDir, the folder package_desktop.py stage-data made
#endif
#ifndef WebView2Setup
  #error Define WebView2Setup, the path of MicrosoftEdgeWebview2Setup.exe
#endif

#define AppTitle "MAGPIE Dioxus"
; The WebView2 runtime's client id, under EdgeUpdate's Clients key.
#define WebView2Client "{F3017226-FE2A-4295-8BDF-00C3A9A7E4C5}"

[Setup]
; Identifies the installation across versions, so a newer setup upgrades it
; in place. Never change it, and never reuse the CLI's (magpie.iss).
AppId={{156BE67D-1EA3-474B-B337-75FA8C37036E}
AppName={#AppTitle}
AppVersion={#MagpieVersion}
AppPublisher=MAGPIE
AppPublisherURL=https://github.com/jvc56/MAGPIE
AppSupportURL=https://github.com/jvc56/MAGPIE/issues
VersionInfoVersion={#MagpieVersion}
PrivilegesRequired=lowest
DefaultDirName={autopf}\{#AppTitle}
DisableDirPage=yes
DisableProgramGroupPage=yes
; Windows 10 1903, as the command line needs (README.md, "Windows").
MinVersion=10.0.18362
#if Arch == "aarch64"
ArchitecturesAllowed=arm64
ArchitecturesInstallIn64BitMode=arm64
#else
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
#endif
SetupIconFile=magpie-dioxus.ico
UninstallDisplayIcon={app}\magpie-dioxus.exe
UninstallDisplayName={#AppTitle}
WizardStyle=modern
Compression=lzma2/max
SolidCompression=yes
OutputBaseFilename=magpie-dioxus-{#MagpieVersion}-windows-{#Arch}-setup

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; Flags: unchecked

[InstallDelete]
; An upgrade replaces these whole: dx names assets by their hashes, and the
; data a release ships may drop a file.
Type: filesandordirs; Name: "{app}\assets"
Type: filesandordirs; Name: "{app}\data"

[Files]
Source: "{#AppDir}\magpie-dioxus.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#AppDir}\WebView2Loader.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#AppDir}\assets\*"; DestDir: "{app}\assets"; Flags: ignoreversion recursesubdirs
Source: "{#DataDir}\*"; DestDir: "{app}\data"; Flags: ignoreversion recursesubdirs
Source: "..\LICENSE.md"; DestDir: "{app}"; DestName: "LICENSE.txt"; Flags: ignoreversion
Source: "{#WebView2Setup}"; DestDir: "{tmp}"; DestName: "MicrosoftEdgeWebview2Setup.exe"; Check: NeedsWebView2; Flags: deleteafterinstall

[Icons]
Name: "{autoprograms}\{#AppTitle}"; Filename: "{app}\magpie-dioxus.exe"
Name: "{autodesktop}\{#AppTitle}"; Filename: "{app}\magpie-dioxus.exe"; Tasks: desktopicon

[Run]
Filename: "{tmp}\MicrosoftEdgeWebview2Setup.exe"; Parameters: "/silent /install"; StatusMsg: "Installing the Microsoft Edge WebView2 runtime..."; Check: NeedsWebView2; Flags: waituntilterminated
Filename: "{app}\magpie-dioxus.exe"; Description: "{cm:LaunchProgram,{#AppTitle}}"; Flags: nowait postinstall skipifsilent

[Code]
// The runtime is installed when EdgeUpdate records a version for it, for the
// machine (in the 32-bit registry view) or for this user. See Microsoft's
// "Distribute your app and the WebView2 Runtime".
function HasWebView2Version(const RootKey: Integer; const SubKey: String): Boolean;
var
  Version: String;
begin
  Result := RegQueryStringValue(RootKey, SubKey + '\{#WebView2Client}', 'pv', Version)
    and (Version <> '') and (Version <> '0.0.0.0');
end;

function NeedsWebView2: Boolean;
begin
  Result := not (HasWebView2Version(HKLM32, 'SOFTWARE\Microsoft\EdgeUpdate\Clients')
    or HasWebView2Version(HKCU, 'Software\Microsoft\EdgeUpdate\Clients'));
end;

// Saved games, analysis, settings, downloaded lexica and built word maps all
// live in one folder (D45), so uninstalling offers to delete it. It stays by
// default, and always in a silent uninstall with /SUPPRESSMSGBOXES.
procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
var
  Root: String;
begin
  if CurUninstallStep = usPostUninstall then
  begin
    Root := ExpandConstant('{localappdata}\{#AppTitle}');
    if DirExists(Root) and
       (SuppressibleMsgBox('Delete MAGPIE''s saved games and data as well? ' + Root +
          ' holds your saved games and analysis, your settings, and the lexica ' +
          'and word maps MAGPIE downloaded or built. Keep it to find them again ' +
          'after reinstalling.',
          mbConfirmation, MB_YESNO or MB_DEFBUTTON2, IDNO) = IDYES) then
    begin
      DelTree(Root, True, True, True);
    end;
  end;
end;
