; Inno Setup script for the OBS Projection Mapping plugin.
;
; Build (CI does this; see .github/workflows/build.yml):
;   iscc /DAppVersion=0.1.0 /DPluginDir=<release\obs-projection-mapping> ^
;        [/DShaderFilterDir=<folder with bin\64bit and data>] installer\windows\obs-projection-mapping.iss
;
; PluginDir is what `cmake --install --prefix` produces with
; -DPM_PACKAGE_LAYOUT=ON: bin\64bit and data. The plugin goes where OBS
; scans for plugins: %ProgramData%\obs-studio\plugins\obs-projection-mapping
; for a normal OBS install, or inside the folder of a portable OBS (which
; ignores %ProgramData%).

#ifndef AppVersion
  #define AppVersion "0.0.0"
#endif
#ifndef PluginDir
  #define PluginDir "..\..\release\obs-projection-mapping"
#endif
#ifndef OutputDir
  #define OutputDir "..\..\release"
#endif

[Setup]
AppId={{6C1F0E9B-52B6-4C5E-9B0E-4C8B8E3E1A71}
AppName=OBS Projection Mapping
AppVersion={#AppVersion}
AppPublisher=pkmnct
AppPublisherURL=https://github.com/pkmnct/obs-projection-mapping
AppSupportURL=https://github.com/pkmnct/obs-projection-mapping/issues
AppUpdatesURL=https://github.com/pkmnct/obs-projection-mapping/releases
; Only holds the uninstaller and the licence; the plugin itself goes where
; OBS looks for it (see [Files]).
DefaultDirName={autopf}\OBS Projection Mapping
DisableDirPage=yes
DisableProgramGroupPage=yes
DisableReadyPage=no
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
PrivilegesRequired=admin
MinVersion=10.0
OutputDir={#OutputDir}
OutputBaseFilename=obs-projection-mapping-{#AppVersion}-windows-x64-setup
Compression=lzma2/max
SolidCompression=yes
WizardStyle=modern
LicenseFile=..\..\LICENSE
InfoAfterFile=after-install.txt
UninstallDisplayName=OBS Projection Mapping
; If OBS is open, Windows' Restart Manager offers to close it so the DLL can
; be replaced.
CloseApplications=yes
RestartApplications=no

[Types]
Name: "full"; Description: "Plugin and optional effects (recommended)"
Name: "compact"; Description: "Plugin only"
Name: "custom"; Description: "Custom"; Flags: iscustom

[Components]
Name: "main"; Description: "Projection Mapping, VJ Mixer, beat clock and clips"; Types: full compact custom; Flags: fixed
#ifdef ShaderFilterDir
Name: "shaderfilter"; Description: "obs-shaderfilter by Exeldro (adds the mixer's Grid and Distort effects)"; Types: full
#endif

[Files]
Source: "{#PluginDir}\bin\64bit\*"; DestDir: "{code:PluginBinDir}"; Components: main; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#PluginDir}\data\*"; DestDir: "{code:PluginDataDir}"; Components: main; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "..\..\LICENSE"; DestDir: "{app}"; Components: main; Flags: ignoreversion
#ifdef ShaderFilterDir
Source: "{#ShaderFilterDir}\bin\64bit\*"; DestDir: "{code:ShaderBinDir}"; Components: shaderfilter; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#ShaderFilterDir}\data\*"; DestDir: "{code:ShaderDataDir}"; Components: shaderfilter; Flags: ignoreversion recursesubdirs createallsubdirs
#endif

[Icons]
Name: "{autoprograms}\OBS Projection Mapping\Quick-start guide"; Filename: "https://github.com/pkmnct/obs-projection-mapping/blob/main/docs/first-show.md"
Name: "{autoprograms}\OBS Projection Mapping\Uninstall"; Filename: "{uninstallexe}"

[Run]
Filename: "https://github.com/pkmnct/obs-projection-mapping/blob/main/docs/first-show.md"; Description: "Open the quick-start guide"; Flags: postinstall shellexec skipifsilent unchecked

[Code]
var
  ObsPage: TInputOptionWizardPage;
  PortablePage: TInputDirWizardPage;

function ObsInstallDir(): String;
begin
  Result := '';
  if not RegQueryStringValue(HKLM64, 'SOFTWARE\OBS Studio', '', Result) then
    if not RegQueryStringValue(HKLM32, 'SOFTWARE\OBS Studio', '', Result) then
      Result := '';
end;

function IsPortable(): Boolean;
begin
  Result := (ObsPage <> nil) and ObsPage.Values[1];
end;

function PortableRoot(): String;
begin
  Result := RemoveBackslash(PortablePage.Values[0]);
end;

function PluginRoot(): String;
begin
  Result := ExpandConstant('{commonappdata}') + '\obs-studio\plugins\obs-projection-mapping';
end;

{ Where each part goes. A normal OBS reads ProgramData\obs-studio\plugins\<name>\{bin\64bit,data};
  a portable OBS reads only its own obs-plugins\64bit and data\obs-plugins\<name>. }
function PluginBinDir(Param: String): String;
begin
  if IsPortable() then Result := PortableRoot() + '\obs-plugins\64bit'
  else Result := PluginRoot() + '\bin\64bit';
end;

function PluginDataDir(Param: String): String;
begin
  if IsPortable() then Result := PortableRoot() + '\data\obs-plugins\obs-projection-mapping'
  else Result := PluginRoot() + '\data';
end;

function ShaderBinDir(Param: String): String;
begin
  if IsPortable() then Result := PortableRoot() + '\obs-plugins\64bit'
  else Result := ExpandConstant('{commonappdata}') + '\obs-studio\plugins\obs-shaderfilter\bin\64bit';
end;

function ShaderDataDir(Param: String): String;
begin
  if IsPortable() then Result := PortableRoot() + '\data\obs-plugins\obs-shaderfilter'
  else Result := ExpandConstant('{commonappdata}') + '\obs-studio\plugins\obs-shaderfilter\data';
end;

procedure InitializeWizard();
var
  Found: String;
begin
  Found := ObsInstallDir();
  ObsPage := CreateInputOptionPage(wpLicense, 'Which OBS Studio?',
    'Tell the installer how OBS Studio is installed on this computer.', '', True, False);
  if Found <> '' then
    ObsPage.Add('My normal OBS Studio install (found in ' + Found + ')')
  else
    ObsPage.Add('My normal OBS Studio install (OBS was not found; install OBS 32.2 or newer from obsproject.com)');
  ObsPage.Add('A portable OBS Studio in a folder I choose');
  ObsPage.Values[0] := True;

  PortablePage := CreateInputDirPage(ObsPage.ID, 'Portable OBS Studio',
    'Where is your portable OBS Studio?',
    'Choose the folder that contains OBS''s bin, data and obs-plugins folders (the one that holds the "portable_mode" file).',
    False, '');
  PortablePage.Add('');
  PortablePage.Values[0] := Found;
end;

function ShouldSkipPage(PageID: Integer): Boolean;
begin
  Result := False;
  if (PortablePage <> nil) and (PageID = PortablePage.ID) then
    Result := not IsPortable();
end;

function NextButtonClick(CurPageID: Integer): Boolean;
begin
  Result := True;
  if (PortablePage <> nil) and (CurPageID = PortablePage.ID) then begin
    if not FileExists(PortableRoot() + '\bin\64bit\obs64.exe') then begin
      Result := MsgBox('obs64.exe was not found in "' + PortableRoot() + '\bin\64bit". Install there anyway?',
        mbConfirmation, MB_YESNO) = IDYES;
    end;
  end else if (ObsPage <> nil) and (CurPageID = ObsPage.ID) and (not IsPortable()) and (ObsInstallDir() = '') then begin
    Result := MsgBox('OBS Studio was not found on this computer. The plugin can still be installed now and will be ' +
      'found when you install OBS 32.2 or newer. Continue?', mbConfirmation, MB_YESNO) = IDYES;
  end;
end;
