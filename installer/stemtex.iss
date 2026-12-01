#ifndef SourceDir
  #error SourceDir must be passed with /DSourceDir=...
#endif

#ifndef OutputDir
  #define OutputDir "..\dist\installer"
#endif

#ifndef AppVersion
  #error AppVersion must be passed with /DAppVersion=...
#endif

#ifndef RequiredVCRedistVersion
  #error RequiredVCRedistVersion must be passed by scripts/build-installer.ps1
#endif

[Setup]
AppId={{7B625C5A-3D8E-48D8-B65A-5357444E8C62}
AppName=StemTeX
AppVersion={#AppVersion}
AppPublisher=StemTeX
DefaultDirName=C:\StemTeX
DisableDirPage=no
SetupIconFile={#SourceDir}\runtime\StemTeX.ico
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
PrivilegesRequired=admin
OutputDir={#OutputDir}
OutputBaseFilename=StemTeX-{#AppVersion}-Setup
Compression=lzma2/ultra64
SolidCompression=yes
WizardStyle=modern
UninstallDisplayName=StemTeX
UninstallDisplayIcon={app}\runtime\StemTeX.ico

[Types]
; Keep the historical full/compact IDs so upgrades retain the original XeTeX choices.
Name: "full"; Description: "XeTeX with GUI and bundled TeX tree"
Name: "lua"; Description: "LuaTeX with GUI and bundled TeX tree"
Name: "both"; Description: "XeTeX and LuaTeX with GUI"
Name: "compact"; Description: "XeTeX runtime only"
Name: "custom"; Description: "Custom installation"; Flags: iscustom

#define BundledTreeDescription "Bundled macros and fonts for the selected engines"
[Components]
Name: "runtime"; Description: "Shared converters and Profile Creator SDK"; Types: full lua both compact custom; Flags: fixed
Name: "xetex"; Description: "XeTeX engine and renderer SDK"; Types: full both compact custom; Flags: disablenouninstallwarning
Name: "luatex"; Description: "LuaTeX engine (LuaHBTeX)"; Types: lua both; Flags: disablenouninstallwarning
Name: "gui"; Description: "Renderer GUI and Profile Creator"; Types: full lua both custom
Name: "texmf"; Description: "{#BundledTreeDescription}"; Types: full lua both custom

[Files]
#if DirExists(SourceDir + "\licenses")
Source: "{#SourceDir}\licenses\*"; DestDir: "{app}\licenses"; Components: runtime; Flags: ignoreversion recursesubdirs createallsubdirs
#endif
Source: "{#SourceDir}\runtime\bin\windows\dvipdfmxdaemon.dll"; DestDir: "{app}\runtime\bin\windows"; Components: runtime; Flags: ignoreversion
Source: "{#SourceDir}\runtime\bin\windows\xdvipdfmxdaemon.exe"; DestDir: "{app}\runtime\bin\windows"; Components: runtime; Flags: ignoreversion
Source: "{#SourceDir}\runtime\bin\windows\dvisvgmdaemon.dll"; DestDir: "{app}\runtime\bin\windows"; Components: runtime; Flags: ignoreversion
Source: "{#SourceDir}\runtime\bin\windows\dvisvgmdaemon.exe"; DestDir: "{app}\runtime\bin\windows"; Components: runtime; Flags: ignoreversion
Source: "{#SourceDir}\runtime\bin\sdk\stemtex-profile.dll"; DestDir: "{app}\runtime\bin\sdk"; Components: runtime; Flags: ignoreversion
Source: "{#SourceDir}\runtime\bin\sdk\stemtex-renderer.dll"; DestDir: "{app}\runtime\bin\sdk"; Components: xetex or gui; Flags: ignoreversion
Source: "{#SourceDir}\runtime\sdk\*"; DestDir: "{app}\runtime\sdk"; Components: runtime; Flags: ignoreversion recursesubdirs createallsubdirs; Excludes: "stemtex_renderer.h,stemtex-renderer.lib"
Source: "{#SourceDir}\runtime\sdk\include\stemtex_renderer.h"; DestDir: "{app}\runtime\sdk\include"; Components: xetex; Flags: ignoreversion
Source: "{#SourceDir}\runtime\sdk\lib\stemtex-renderer.lib"; DestDir: "{app}\runtime\sdk\lib"; Components: xetex; Flags: ignoreversion
Source: "{#SourceDir}\runtime\VERSION"; DestDir: "{app}\runtime"; Components: runtime; Flags: ignoreversion
Source: "{#SourceDir}\runtime\StemTeX-GPL-3.0.txt"; DestDir: "{app}\runtime"; Components: runtime; Flags: ignoreversion
Source: "{#SourceDir}\runtime\StemTeX.ico"; DestDir: "{app}\runtime"; Components: runtime; Flags: ignoreversion
Source: "{#SourceDir}\runtime\bin\windows\xetexdaemon.exe"; DestDir: "{app}\runtime\bin\windows"; Components: xetex; Flags: ignoreversion
Source: "{#SourceDir}\runtime\bin\windows\xetexdaemon.dll"; DestDir: "{app}\runtime\bin\windows"; Components: xetex; Flags: ignoreversion
Source: "{#SourceDir}\runtime\bin\windows\stemtex-worker-host.exe"; DestDir: "{app}\runtime\bin\windows"; Components: xetex; Flags: ignoreversion
Source: "{#SourceDir}\runtime\bin\windows\icu-data\icudt78l.dat"; DestDir: "{app}\runtime\bin\windows\icu-data"; Components: xetex; Flags: ignoreversion
Source: "{#SourceDir}\runtime\run-xelatexdaemon.bat"; DestDir: "{app}\runtime"; Components: xetex; Flags: ignoreversion
Source: "{#SourceDir}\runtime\refresh-profile-cache.bat"; DestDir: "{app}\runtime"; Components: xetex; Flags: ignoreversion
#define XeFormat SourceDir + "\runtime\texmf-var\web2c\xetex\xelatexdaemon.fmt"
Source: "{#XeFormat}"; DestDir: "{app}\runtime\texmf-var\web2c\xetex"; Components: xetex and texmf; Flags: ignoreversion skipifsourcedoesntexist
Source: "{#SourceDir}\runtime\texmf-var\fonts\conf\*"; DestDir: "{app}\runtime\texmf-var\fonts\conf"; Components: xetex; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#SourceDir}\runtime\bin\luatex\luahbtex.exe"; DestDir: "{app}\runtime\bin\luatex"; Components: luatex; Flags: ignoreversion
Source: "{#SourceDir}\runtime\bin\luatex\luahbtex.exe.stemtex-checkpoint"; DestDir: "{app}\runtime\bin\luatex"; Components: luatex; Flags: ignoreversion
Source: "{#SourceDir}\runtime\bin\luatex\build-manifest.json"; DestDir: "{app}\runtime\bin\luatex"; Components: luatex; Flags: ignoreversion
#define LuaBin SourceDir + "\runtime\bin\luatex"
#define LuaDllHandle FindFirst(LuaBin + "\*.dll", faAnyFile & ~faDirectory)
#define LuaDllResult LuaDllHandle
#if !LuaDllResult
  #error Missing LuaHBTeX runtime DLLs in the package stage
#endif
#sub LuaDllFile
  #define private DllName FindGetFileName(LuaDllHandle)
[Files]
Source: "{#LuaBin}\{#DllName}"; DestDir: "{app}\runtime\bin\luatex"; Components: luatex; Flags: ignoreversion
[InstallDelete]
Type: files; Name: "{app}\runtime\bin\luatex\{#DllName}"; Components: not luatex; Check: IsUpgradeInThisDirectory
#endsub
#for {LuaDllResult = LuaDllHandle; LuaDllResult; LuaDllResult = FindNext(LuaDllHandle)} LuaDllFile
#expr FindClose(LuaDllHandle)

[Files]
#define public LuaDataRoot "runtime\luatex"
#define public SharedFontsRoot "runtime\texmf-shared"
#if !FileExists(SourceDir + "\" + LuaDataRoot + "\tree-id.txt") || !FileExists(SourceDir + "\" + LuaDataRoot + "\texmf-dist\tex\luatex\luaotfload\luaotfload-main.lua")
  #error Missing bundled LuaTeX default profile data in the package stage
#endif
#if !FileExists(SourceDir + "\" + SharedFontsRoot + "\fonts\opentype\public\lm\lmroman10-regular.otf")
  #error Missing shared fonts in the package stage
#endif
Source: "{#SourceDir}\{#LuaDataRoot}\*"; DestDir: "{app}\{#LuaDataRoot}"; Components: luatex and texmf; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "{#SourceDir}\runtime\texmf-dist\*"; DestDir: "{app}\runtime\texmf-dist"; Flags: ignoreversion recursesubdirs createallsubdirs; Components: xetex and texmf
Source: "{#SourceDir}\{#SharedFontsRoot}\*"; DestDir: "{app}\{#SharedFontsRoot}"; Flags: ignoreversion recursesubdirs createallsubdirs; Components: (xetex or luatex) and texmf
#define DefaultProfile SourceDir + "\gui\profiles\unicodemath"
Source: "{#DefaultProfile}\preamble.tex"; DestDir: "{app}\gui\profiles\unicodemath"; Components: texmf or gui; Flags: ignoreversion
Source: "{#DefaultProfile}\warmup.tex"; DestDir: "{app}\gui\profiles\unicodemath"; Components: texmf or gui; Flags: ignoreversion
Source: "{#SourceDir}\gui\stemtex-renderer-gui.exe"; DestDir: "{app}\gui"; Components: gui; Flags: ignoreversion
Source: "{#SourceDir}\gui\stemtex-profile-creator.exe"; DestDir: "{app}\gui"; Components: gui; Flags: ignoreversion
Source: "{#SourceDir}\gui\Qt6Core.dll"; DestDir: "{app}\gui"; Components: gui; Flags: ignoreversion
Source: "{#SourceDir}\gui\Qt6Gui.dll"; DestDir: "{app}\gui"; Components: gui; Flags: ignoreversion
Source: "{#SourceDir}\gui\Qt6Widgets.dll"; DestDir: "{app}\gui"; Components: gui; Flags: ignoreversion
Source: "{#SourceDir}\gui\Qt6Svg.dll"; DestDir: "{app}\gui"; Components: gui; Flags: ignoreversion
Source: "{#SourceDir}\gui\platforms\qwindows.dll"; DestDir: "{app}\gui\platforms"; Components: gui; Flags: ignoreversion
Source: "{#SourceDir}\gui\qt.conf"; DestDir: "{app}\gui"; Components: gui; Flags: ignoreversion skipifsourcedoesntexist
Source: "{#SourceDir}\gui\profiles\*"; DestDir: "{app}\gui\profiles"; Flags: ignoreversion recursesubdirs createallsubdirs; Components: gui; Excludes: "unicodemath\preamble.tex,unicodemath\warmup.tex,build\*,*.aux,*.log,*.pdf,*.xdv,*.synctex.gz"

[Icons]
Name: "{autoprograms}\StemTeX Renderer GUI"; Filename: "{app}\gui\stemtex-renderer-gui.exe"; WorkingDir: "{app}\gui"; Components: gui
Name: "{autoprograms}\StemTeX Profile Creator"; Filename: "{app}\gui\stemtex-profile-creator.exe"; WorkingDir: "{app}\gui"; Components: gui

[Run]
Filename: "{app}\runtime\refresh-profile-cache.bat"; Parameters: """{app}\gui\profiles\unicodemath"""; WorkingDir: "{app}\runtime"; Flags: runhidden waituntilterminated; StatusMsg: "Preparing StemTeX font and profile cache..."; Components: xetex and gui and texmf

[InstallDelete]
; Inno retains files from deselected components on upgrade. Remove the engine's
; packaged files individually and preserve other files in these directories.
Type: files; Name: "{app}\gui\qscintilla2_qt6.dll"; Check: IsUpgradeInThisDirectory
Type: files; Name: "{app}\gui\Qt6Pdf.dll"; Check: IsUpgradeInThisDirectory
Type: files; Name: "{app}\gui\Qt6Network.dll"; Check: IsUpgradeInThisDirectory
Type: files; Name: "{app}\gui\imageformats\qjpeg.dll"; Check: IsUpgradeInThisDirectory
Type: dirifempty; Name: "{app}\gui\imageformats"; Check: IsUpgradeInThisDirectory
Type: files; Name: "{app}\runtime\bin\windows\msvcp140.dll"; Check: IsLegacyVcRuntimeFile('runtime\bin\windows\msvcp140.dll')
Type: files; Name: "{app}\runtime\bin\sdk\msvcp140.dll"; Check: IsLegacyVcRuntimeFile('runtime\bin\sdk\msvcp140.dll')
Type: files; Name: "{app}\gui\msvcp140.dll"; Check: IsLegacyVcRuntimeFile('gui\msvcp140.dll')
Type: files; Name: "{app}\runtime\bin\windows\vcruntime140.dll"; Check: IsLegacyVcRuntimeFile('runtime\bin\windows\vcruntime140.dll')
Type: files; Name: "{app}\runtime\bin\sdk\vcruntime140.dll"; Check: IsLegacyVcRuntimeFile('runtime\bin\sdk\vcruntime140.dll')
Type: files; Name: "{app}\gui\vcruntime140.dll"; Check: IsLegacyVcRuntimeFile('gui\vcruntime140.dll')
Type: files; Name: "{app}\runtime\bin\windows\vcruntime140_1.dll"; Check: IsLegacyVcRuntimeFile('runtime\bin\windows\vcruntime140_1.dll')
Type: files; Name: "{app}\runtime\bin\sdk\vcruntime140_1.dll"; Check: IsLegacyVcRuntimeFile('runtime\bin\sdk\vcruntime140_1.dll')
Type: files; Name: "{app}\gui\vcruntime140_1.dll"; Check: IsLegacyVcRuntimeFile('gui\vcruntime140_1.dll')
Type: files; Name: "{app}\gui\msvcp140_1.dll"; Check: IsLegacyVcRuntimeFile('gui\msvcp140_1.dll')
Type: files; Name: "{app}\gui\msvcp140_2.dll"; Check: IsLegacyVcRuntimeFile('gui\msvcp140_2.dll')
Type: files; Name: "{app}\runtime\bin\windows\concrt140.dll"; Check: IsUpgradeInThisDirectory
Type: files; Name: "{app}\runtime\bin\sdk\concrt140.dll"; Check: IsUpgradeInThisDirectory
Type: files; Name: "{app}\gui\concrt140.dll"; Check: IsUpgradeInThisDirectory
Type: files; Name: "{app}\runtime\bin\windows\vccorlib140.dll"; Check: IsUpgradeInThisDirectory
Type: files; Name: "{app}\runtime\bin\sdk\vccorlib140.dll"; Check: IsUpgradeInThisDirectory
Type: files; Name: "{app}\gui\vccorlib140.dll"; Check: IsUpgradeInThisDirectory
Type: files; Name: "{app}\runtime\bin\windows\msvcp140_atomic_wait.dll"; Check: IsUpgradeInThisDirectory
Type: files; Name: "{app}\runtime\bin\sdk\msvcp140_atomic_wait.dll"; Check: IsUpgradeInThisDirectory
Type: files; Name: "{app}\gui\msvcp140_atomic_wait.dll"; Check: IsUpgradeInThisDirectory
Type: files; Name: "{app}\runtime\bin\windows\msvcp140_codecvt_ids.dll"; Check: IsUpgradeInThisDirectory
Type: files; Name: "{app}\runtime\bin\sdk\msvcp140_codecvt_ids.dll"; Check: IsUpgradeInThisDirectory
Type: files; Name: "{app}\gui\msvcp140_codecvt_ids.dll"; Check: IsUpgradeInThisDirectory
Type: files; Name: "{app}\runtime\bin\windows\vcruntime140_threads.dll"; Check: IsUpgradeInThisDirectory
Type: files; Name: "{app}\runtime\bin\sdk\vcruntime140_threads.dll"; Check: IsUpgradeInThisDirectory
Type: files; Name: "{app}\gui\vcruntime140_threads.dll"; Check: IsUpgradeInThisDirectory
Type: files; Name: "{app}\runtime\bin\windows\msvcp140_1.dll"; Check: IsUpgradeInThisDirectory
Type: files; Name: "{app}\runtime\bin\windows\msvcp140_2.dll"; Check: IsUpgradeInThisDirectory
Type: files; Name: "{app}\runtime\bin\sdk\msvcp140_1.dll"; Check: IsUpgradeInThisDirectory
Type: files; Name: "{app}\runtime\bin\sdk\msvcp140_2.dll"; Check: IsUpgradeInThisDirectory
Type: files; Name: "{app}\gui\stemtex-renderer-gui.exe"; Components: not gui; Check: IsUpgradeInThisDirectory
Type: files; Name: "{app}\gui\stemtex-profile-creator.exe"; Components: not gui; Check: IsUpgradeInThisDirectory
Type: files; Name: "{autoprograms}\StemTeX Renderer GUI.lnk"; Components: not gui; Check: IsUpgradeInThisDirectory
Type: files; Name: "{autoprograms}\StemTeX Profile Creator.lnk"; Components: not gui; Check: IsUpgradeInThisDirectory
Type: files; Name: "{app}\runtime\bin\sdk\stemtex-renderer.dll"; Components: not (xetex or gui); Check: IsUpgradeInThisDirectory
Type: files; Name: "{app}\runtime\sdk\include\stemtex_renderer.h"; Components: not xetex; Check: IsUpgradeInThisDirectory
Type: files; Name: "{app}\runtime\sdk\lib\stemtex-renderer.lib"; Components: not xetex; Check: IsUpgradeInThisDirectory
Type: files; Name: "{app}\runtime\bin\windows\xetexdaemon.exe"; Components: not xetex; Check: IsUpgradeInThisDirectory
Type: files; Name: "{app}\runtime\bin\windows\xetexdaemon.dll"; Components: not xetex; Check: IsUpgradeInThisDirectory
Type: files; Name: "{app}\runtime\bin\windows\stemtex-worker-host.exe"; Components: not xetex; Check: IsUpgradeInThisDirectory
Type: files; Name: "{app}\runtime\bin\windows\icu-data\icudt78l.dat"; Components: not xetex; Check: IsUpgradeInThisDirectory
Type: files; Name: "{app}\runtime\run-xelatexdaemon.bat"; Components: not xetex; Check: IsUpgradeInThisDirectory
Type: files; Name: "{app}\runtime\refresh-profile-cache.bat"; Components: not xetex; Check: IsUpgradeInThisDirectory
Type: files; Name: "{app}\runtime\texmf-var\web2c\xetex\xelatexdaemon.fmt"; Components: not (xetex and texmf); Check: IsUpgradeInThisDirectory
Type: files; Name: "{app}\runtime\texmf-var\fonts\conf\fonts.conf"; Components: not xetex; Check: IsUpgradeInThisDirectory
Type: files; Name: "{app}\runtime\texmf-var\fonts\conf\conf.d\51-local.conf"; Components: not xetex; Check: IsUpgradeInThisDirectory
Type: files; Name: "{app}\runtime\bin\luatex\luahbtex.exe"; Components: not luatex; Check: IsUpgradeInThisDirectory
Type: files; Name: "{app}\runtime\bin\luatex\luahbtex.exe.stemtex-checkpoint"; Components: not luatex; Check: IsUpgradeInThisDirectory
Type: files; Name: "{app}\runtime\bin\luatex\build-manifest.json"; Components: not luatex; Check: IsUpgradeInThisDirectory
; At build time, list the individual files shipped in each bundled TeX tree. An
; in-place upgrade can then drop that component without deleting local additions.
#define public TreeRoot LuaDataRoot
#define public TreeSelection "luatex and texmf"
#define public TreePath TreeRoot
#define public TreeName ""
#define public TreeBytes 0
#define public EmitFontMigration 0
#sub RemoveTreeEntry
  #if TreeName != "." && TreeName != ".."
    #define private RelativePath TreePath
    #define private InstallPath StringChange(RelativePath, "{", "{{")
    #if DirExists(SourceDir + "\" + RelativePath)
      #expr ListTreeDirectory
      #if !EmitFontMigration
        Type: dirifempty; Name: "{app}\{#InstallPath}"; Components: not ({#TreeSelection}); Check: IsUpgradeInThisDirectory
      #endif
    #else
      #if EmitFontMigration
        #define private FontPath StringChange(Copy(RelativePath, Len(SharedFontsRoot) + 2, Len(RelativePath)), "'", "''")
        RemoveLegacyBundledFont('{#FontPath}', '{#GetSHA256OfFile(SourceDir + "\" + RelativePath)}');
      #else
        #expr TreeBytes = TreeBytes + FileSize(SourceDir + "\" + RelativePath)
        Type: files; Name: "{app}\{#InstallPath}"; Components: not ({#TreeSelection}); Check: IsUpgradeInThisDirectory
      #endif
    #endif
  #endif
#endsub
#sub ListTreeDirectory
  #define private ParentPath TreePath
  #define private SearchHandle FindFirst(SourceDir + "\" + ParentPath + "\*", faAnyFile)
  #define private SearchResult
  #for {SearchResult = SearchHandle; SearchResult; SearchResult = FindNext(SearchHandle)} \
    TreeName = FindGetFileName(SearchHandle), TreePath = ParentPath + "\" + TreeName, RemoveTreeEntry
  #if SearchHandle
    #expr FindClose(SearchHandle)
  #endif
#endsub
#expr ListTreeDirectory
#define LuaTreeBytes TreeBytes
Type: dirifempty; Name: "{app}\{#TreeRoot}"; Components: not ({#TreeSelection}); Check: IsUpgradeInThisDirectory
#expr TreeRoot = "runtime\texmf-dist", TreePath = TreeRoot, TreeSelection = "xetex and texmf"
#expr TreeBytes = FileExists(XeFormat) ? FileSize(XeFormat) : 0
#expr ListTreeDirectory
#define XeTreeBytes TreeBytes
Type: dirifempty; Name: "{app}\{#TreeRoot}"; Components: not ({#TreeSelection}); Check: IsUpgradeInThisDirectory
#expr TreeRoot = SharedFontsRoot, TreePath = TreeRoot, TreeSelection = "(xetex or luatex) and texmf"
#expr TreeBytes = 0
#expr ListTreeDirectory
#define SharedFontBytes TreeBytes
Type: dirifempty; Name: "{app}\{#TreeRoot}"; Components: not ({#TreeSelection}); Check: IsUpgradeInThisDirectory
Type: files; Name: "{app}\gui\profiles\*\warmup.xdv"
Type: files; Name: "{app}\gui\profiles\*\warmup.aux"
Type: files; Name: "{app}\gui\profiles\*\warmup.log"
Type: files; Name: "{app}\gui\profiles\*\warmup.pdf"
Type: files; Name: "{app}\gui\profiles\*\warmup.synctex.gz"

[UninstallDelete]
Type: filesandordirs; Name: "{app}\runtime\texmf-var\fonts\cache"
Type: files; Name: "{app}\gui\profiles\*\warmup.xdv"
Type: files; Name: "{app}\gui\profiles\*\warmup.aux"
Type: files; Name: "{app}\gui\profiles\*\warmup.log"

[Code]
function IsUpgradeInThisDirectory: Boolean;
var
  PreviousDir: String;
begin
  Result := RegQueryStringValue(HKA,
    'Software\Microsoft\Windows\CurrentVersion\Uninstall\' +
    ExpandConstant('{#SetupSetting("AppId")}') + '_is1', 'InstallLocation', PreviousDir)
    and (CompareText(RemoveBackslashUnlessRoot(PreviousDir),
                     RemoveBackslashUnlessRoot(ExpandConstant('{app}'))) = 0);
end;

const
  SelectEngineMessage = 'Select at least one engine (XeTeX or LuaTeX) to install.';
  RequiredVCRedist = '{#RequiredVCRedistVersion}';
  VCRedistRegistryKey = 'Software\Microsoft\VisualStudio\14.0\VC\Runtimes\x64';
  VCRedistDownload = 'https://aka.ms/vc14/vc_redist.x64.exe';

var
  TypeChanged, ComponentChecked: TNotifyEvent;
  UpgradingInPlace: Boolean;

function IsOrdinaryInstallFile(const FileName: String): Boolean;
var
  Path, AppDir: String;
  Entry: TFindRec;
begin
  Result := False;
  if not FileExists(FileName) then
    Exit;
  Path := FileName;
  AppDir := RemoveBackslashUnlessRoot(ExpandConstant('{app}'));
  repeat
    if not FindFirst(Path, Entry) then
      Exit;
    try
      if Entry.Attributes and FILE_ATTRIBUTE_REPARSE_POINT <> 0 then
        Exit;
    finally
      FindClose(Entry);
    end;
    if CompareText(Path, AppDir) = 0 then begin
      Result := True;
      Exit;
    end;
    Path := ExtractFileDir(Path);
  until Length(Path) < Length(AppDir);
end;

function IsLegacyVcRuntimeFile(const RelativeName: String): Boolean;
begin
  Result := IsUpgradeInThisDirectory and
    IsOrdinaryInstallFile(ExpandConstant('{app}\') + RelativeName);
end;

procedure RemoveMatchingFont(const FileName, ExpectedHash: String);
begin
  if IsOrdinaryInstallFile(FileName) then
    if CompareText(GetSHA256OfFile(FileName), ExpectedHash) = 0 then
      if not DeleteFile(FileName) then
        Log('Could not remove old bundled font: ' + FileName);
end;

procedure RemoveLegacyBundledFont(const RelativeName, ExpectedHash: String);
var
  SharedFile: String;
begin
  try
    if WizardIsComponentSelected('texmf') then begin
      SharedFile := ExpandConstant('{app}\{#SharedFontsRoot}\') + RelativeName;
      if not IsOrdinaryInstallFile(SharedFile) then
        Exit;
      if CompareText(GetSHA256OfFile(SharedFile), ExpectedHash) <> 0 then
        Exit;
    end;
    RemoveMatchingFont(ExpandConstant('{app}\runtime\texmf-dist\') + RelativeName, ExpectedHash);
    RemoveMatchingFont(ExpandConstant('{app}\{#LuaDataRoot}\texmf-dist\') + RelativeName, ExpectedHash);
  except
    Log('Could not check a previous bundled font: ' + RelativeName + ' ' + GetExceptionMessage);
  end;
end;

procedure CurStepChanged(CurStep: TSetupStep);
begin
  if CurStep = ssInstall then
    UpgradingInPlace := IsUpgradeInThisDirectory
  else if (CurStep = ssPostInstall) and UpgradingInPlace then begin
    { Retire only unchanged copies after the new shared copy is installed. }
    #expr TreeRoot = SharedFontsRoot, TreePath = TreeRoot, EmitFontMigration = 1
    #expr ListTreeDirectory
  end;
end;

procedure UpdateBundledTreeSize;
var
  Bytes: Int64;
  Row: Integer;
  SizeText: String;
begin
  Bytes := {#SharedFontBytes};
  if WizardIsComponentSelected('xetex') then
    Bytes := Bytes + {#XeTreeBytes};
  if WizardIsComponentSelected('luatex') then
    Bytes := Bytes + {#LuaTreeBytes};
  { The GUI row already includes the two shared profile files. }
  if not WizardIsComponentSelected('gui') then
    Bytes := Bytes + {#FileSize(DefaultProfile + "\preamble.tex") + FileSize(DefaultProfile + "\warmup.tex")};
  Row := WizardForm.ComponentsList.Items.IndexOf('{#BundledTreeDescription}');
  SizeText := Format('%.1f', [((Bytes * 10 + 1048575) div 1048576) / 10.0]);
  WizardForm.ComponentsList.ItemSubItem[Row] := FmtMessage(SetupMessage(msgComponentSize2), [SizeText]);
end;

procedure SelectionChanged(Sender: TObject);
begin
  if Sender = WizardForm.TypesCombo then
    TypeChanged(Sender)
  else
    ComponentChecked(Sender);
  UpdateBundledTreeSize;
end;

procedure InitializeWizard;
begin
  TypeChanged := WizardForm.TypesCombo.OnChange;
  ComponentChecked := WizardForm.ComponentsList.OnClickCheck;
  WizardForm.TypesCombo.OnChange := @SelectionChanged;
  WizardForm.ComponentsList.OnClickCheck := @SelectionChanged;
end;

procedure CurPageChanged(CurPageID: Integer);
begin
  if CurPageID = wpSelectComponents then
    UpdateBundledTreeSize;
end;

function NextButtonClick(CurPageID: Integer): Boolean;
begin
  Result := True;
  if (CurPageID = wpSelectComponents) and not WizardSilent then begin
    Result := WizardIsComponentSelected('xetex or luatex');
    if not Result then
      MsgBox(SelectEngineMessage, mbInformation, MB_OK);
  end;
end;

function HasRequiredVCRedist: Boolean;
var
  Installed, Major, Minor, Build, Revision: Cardinal;
  RequiredVersion, InstalledVersion: Int64;
begin
  Result := False;
  if not (RegQueryDWordValue(HKLM64, VCRedistRegistryKey, 'Installed', Installed) and
          (Installed = 1) and
          RegQueryDWordValue(HKLM64, VCRedistRegistryKey, 'Major', Major) and
          RegQueryDWordValue(HKLM64, VCRedistRegistryKey, 'Minor', Minor) and
          RegQueryDWordValue(HKLM64, VCRedistRegistryKey, 'Bld', Build) and
          RegQueryDWordValue(HKLM64, VCRedistRegistryKey, 'Rbld', Revision) and
          StrToVersion(RequiredVCRedist, RequiredVersion)) then
    Exit;
  InstalledVersion := PackVersionComponents(Major, Minor, Build, Revision);
  Log('Microsoft Visual C++ Redistributable (x64) installed: ' + VersionToStr(InstalledVersion));
  Result := ComparePackedVersion(InstalledVersion, RequiredVersion) >= 0;
end;

function PrepareToInstall(var NeedsRestart: Boolean): String;
begin
  if not WizardIsComponentSelected('xetex or luatex') then
    Result := SelectEngineMessage
  else if not HasRequiredVCRedist then
    Result := 'Install Microsoft Visual C++ Redistributable (x64) version ' +
      RequiredVCRedist + ' or later, then run StemTeX Setup again.' + #13#10 + VCRedistDownload;
end;
