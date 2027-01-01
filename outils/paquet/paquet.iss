; Paquet d'installation : installe le partage et le pilote d'écran, met à jour une version en place, et retire le tout.
; Construire : outils\paquet\construire.ps1
#define Racine "..\.."
#ifndef Programmes
  #define Programmes Racine + "\construction\Release"
#endif
#ifndef Nom
  #define Nom "installer_fenetres_sans_frontieres"
#endif
; Construction du premier Windows 11, qui porte lui aussi le numéro 10.0
#ifndef PremierWindows11
  #define PremierWindows11 "22000"
#endif
#define Majeure
#define Mineure
#define Correctif
#define Quatrieme
#define VersionComplete GetVersionComponents(Programmes + "\partage.exe", Majeure, Mineure, Correctif, Quatrieme)
; Paquet de mise à jour signé, que ce poste pourra fournir aux autres. Une compilation d'essai n'en a pas.
#define PaquetSigne Programmes + "\windows-x64.paquet"
#define AvecPaquet FileExists(PaquetSigne) && FileExists(PaquetSigne + ".descriptif")
#define Version Str(Majeure) + "." + Str(Mineure) + "." + Str(Correctif)

[Setup]
; Le service tient à jour la version inscrite sous cet identifiant (programme/service.c)
AppId=PartageFenetres
AppName=Fenêtres sans frontières
AppVersion={#Version}
AppPublisher=Joël HECHT
VersionInfoVersion={#Version}
; Le partage se copie lui-même dans PartageFenetres : le paquet garde à part de quoi le retirer
DefaultDirName={commonpf64}\PartageFenetres Installation
DisableDirPage=yes
DisableProgramGroupPage=yes
PrivilegesRequired=admin
ArchitecturesAllowed=x64os
ArchitecturesInstallIn64BitMode=x64os
MinVersion=10.0.19041
UninstallDisplayName=Fenêtres sans frontières
UninstallDisplayIcon={app}\icone_partage.exe
OutputDir={#Racine}\construction\paquet
OutputBaseFilename={#Nom}
Compression=lzma2
SolidCompression=yes
WizardStyle=modern dynamic
SetupIconFile={#Racine}\programme\partage.ico
; Le dessin original de Gribby, et l'icône du logiciel
WizardImageFile=assistant_grande.png
WizardSmallImageFile=assistant_petite.png
; Sans elles, Inno Setup montre les siennes quand Windows est en thème sombre
WizardImageFileDynamicDark=assistant_grande.png
WizardSmallImageFileDynamicDark=assistant_petite.png
; Sans question si la langue de Windows est connue
ShowLanguageDialog=auto
SetupLogging=yes

; [Languages], et les textes setup.… d'i18n/, écrits par construire.ps1
#include "..\..\construction\paquet\langues.iss"

[Files]
Source: "{#Programmes}\partage.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#Programmes}\icone_partage.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "{#Racine}\pilotes\sudovda\*"; DestDir: "{app}\pilote"; Excludes: "*.cdf"; Flags: ignoreversion
Source: "{#Racine}\LICENSE"; DestDir: "{app}"
Source: "{#Racine}\THIRD-PARTY-NOTICES.txt"; DestDir: "{app}"
#if AvecPaquet
Source: "{#PaquetSigne}"; Flags: dontcopy
Source: "{#PaquetSigne}.descriptif"; Flags: dontcopy
#endif

[UninstallDelete]
Type: files; Name: "{app}\pilote.log"
Type: files; Name: "{app}\partage.log"
Type: files; Name: "{app}\retrait.log"
Type: files; Name: "{app}\partage_retrait.exe"

[Run]
; Pas en administrateur : le panneau est celui de l'utilisateur
Filename: "{commonpf64}\PartageFenetres\icone_partage.exe"; Parameters: "--panneau 0"; Description: "{cm:open_computers}"; Flags: postinstall nowait skipifsilent runasoriginaluser

[Code]
const
  PERIPHERIQUES = 'SYSTEM\CurrentControlSet\Enum\ROOT\DISPLAY';
  CLASSES = 'SYSTEM\CurrentControlSet\Control\Class\';
  CATALOGUES = '{sys}\CatRoot\{{F750E6C3-38EE-11D1-85E5-00C04FC295EE}\';

function Lancer(Programme, Parametres: String): Integer;
begin
  if not Exec(Programme, Parametres, '', SW_HIDE, ewWaitUntilTerminated, Result) then
    Result := -1;
  Log(Format('%s %s : code %d', [Programme, Parametres, Result]));
end;

function LancerAvecJournal(Programme, Parametres, Journal: String): Integer;
begin
  Result := Lancer(ExpandConstant('{cmd}'),
    ExpandConstant('/c ""{app}\' + Programme + '" ' + Parametres + ' > "{app}\' + Journal + '" 2>&1"'));
end;

{ Le pilote SudoVDA en service, posé par ce paquet ou par un autre logiciel. Publie : son nom dans Windows (oemNN.inf). }
function PiloteEnService(var Publie: String): Boolean;
var
  Noms: TArrayOfString;
  Materiel, Pilote: String;
  I: Integer;
begin
  Result := False;
  Publie := '';
  if RegGetSubkeyNames(HKLM, PERIPHERIQUES, Noms) then
    for I := 0 to GetArrayLength(Noms) - 1 do
      if RegQueryMultiStringValue(HKLM, PERIPHERIQUES + '\' + Noms[I], 'HardwareID', Materiel)
        and (Pos('root\sudomaker\sudovda', Lowercase(Materiel)) > 0) then
      begin
        Result := True;
        if RegQueryStringValue(HKLM, PERIPHERIQUES + '\' + Noms[I], 'Driver', Pilote) then
          RegQueryStringValue(HKLM, CLASSES + Pilote, 'InfPath', Publie);
        Log(Format('Pilote SudoVDA en service : %s', [Publie]));
      end;
end;

{ Le nôtre porte notre catalogue, dont Windows garde une copie }
function EstLeNotre(Publie: String): Boolean;
var
  Catalogue: String;
begin
  Catalogue := ExpandConstant(CATALOGUES) + ChangeFileExt(Publie, '.cat');
  Result := (Publie <> '') and FileExists(Catalogue)
    and (GetSHA256OfFile(Catalogue) = GetSHA256OfFile(ExpandConstant('{app}\pilote\sudovda.cat')));
  if Result then
    Log('Pilote posé par ce paquet')
  else
    Log('Pilote d''un autre logiciel');
end;

function InitializeSetup: Boolean;
var
  EnPlace, Paquet: Int64;
  Majeur, Mineur, Revision, Construction: Word;
  Windows: TWindowsVersion;
begin
  Result := True;
  if GetPackedVersion(ExpandConstant('{commonpf64}\PartageFenetres\partage.exe'), EnPlace)
    and StrToVersion('{#Version}', Paquet) then
  begin
    Log(Format('Version en place : %s, version du paquet : %s', [VersionToStr(EnPlace), VersionToStr(Paquet)]));
    Result := ComparePackedVersion(EnPlace, Paquet) <= 0;
    if not Result then
    begin
      UnpackVersionComponents(EnPlace, Majeur, Mineur, Revision, Construction);
      SuppressibleMsgBox(FmtMessage(CustomMessage('newer'), [Format('%d.%d.%d', [Majeur, Mineur, Revision]), '{#Version}']),
        mbError, MB_OK, IDOK);
    end;
  end
  else
  begin
    { Première installation seulement : la question ne revient pas à chaque mise à jour }
    GetWindowsVersionEx(Windows);
    if Windows.Build < {#PremierWindows11} then
      Result := SuppressibleMsgBox(CustomMessage('windows_10'), mbInformation, MB_YESNO, IDYES) = IDYES;
  end;
end;

#if AvecPaquet
{ Après l'installation du partage, qui crée son dossier avec des droits réservés : les fichiers en héritent }
procedure DeposerPaquet;
var
  Dossier: String;
  Noms: array[0..1] of String;
  I: Integer;
begin
  Dossier := ExpandConstant('{commonappdata}\PartageFenetres\paquets');
  Noms[0] := 'windows-x64.paquet';
  Noms[1] := Noms[0] + '.descriptif';
  if not ForceDirectories(Dossier) then
    Log('Dossier des paquets impossible à créer');
  for I := 0 to 1 do
  begin
    ExtractTemporaryFile(Noms[I]);
    if CopyFile(ExpandConstant('{tmp}\') + Noms[I], Dossier + '\' + Noms[I], False) then
      Log(Format('%s déposé', [Noms[I]]))
    else
      Log(Format('%s impossible à déposer : ce poste ne pourra pas mettre les autres à jour', [Noms[I]]));
  end;
end;
#endif

procedure CurStepChanged(Etape: TSetupStep);
var
  Pilote, Partage: Integer;
  Publie: String;
begin
  if Etape = ssPostInstall then
  begin
    { Le remplacer couperait les écrans du logiciel qui s'en sert }
    Pilote := 0;
    if not PiloteEnService(Publie) then
      Pilote := LancerAvecJournal('pilote\installer.bat', '', 'pilote.log');
    Partage := LancerAvecJournal('partage.exe', '--installer', 'partage.log');
#if AvecPaquet
    if Partage = 0 then
      DeposerPaquet;
#endif
    if (Pilote <> 0) or (Partage <> 0) then
      SuppressibleMsgBox(FmtMessage(CustomMessage('incomplete'), [ExpandConstant('{app}')]), mbError, MB_OK, IDOK);
  end;
end;

function Demande(Option: String): Boolean;
var
  I: Integer;
begin
  Result := False;
  for I := 1 to ParamCount do
    if CompareText(ParamStr(I), Option) = 0 then
      Result := True;
end;

procedure CurUninstallStepChanged(Etape: TUninstallStep);
var
  Programme, Options, Publie, Dossier: String;
begin
  if Etape <> usUninstall then
    Exit;
  Options := '--desinstaller';
  if Demande('/TOUTEFFACER') or (SuppressibleMsgBox(CustomMessage('keep'), mbConfirmation, MB_YESNO, IDYES) = IDNO) then
    Options := Options + ' --tout-effacer';
  { Une copie du programme en place, peut-être plus récent que le paquet : il ne pourrait pas s'effacer lui-même }
  Dossier := ExpandConstant('{commonpf64}\PartageFenetres');
  Programme := 'partage_retrait.exe';
  if not CopyFile(Dossier + '\partage.exe', ExpandConstant('{app}\') + Programme, False) then
    Programme := 'partage.exe';
  if LancerAvecJournal(Programme, Options, 'retrait.log') <> 0 then
    SuppressibleMsgBox(FmtMessage(CustomMessage('leftovers'), [Dossier]), mbError, MB_OK, IDOK);
  if PiloteEnService(Publie) and EstLeNotre(Publie) then
  begin
    Lancer(ExpandConstant('{cmd}'), ExpandConstant('/c ""{app}\pilote\desinstaller.bat""'));
    { Aussi hors du magasin de pilotes de Windows }
    Lancer(ExpandConstant('{sys}\pnputil.exe'), '/delete-driver ' + Publie + ' /uninstall /force');
  end;
end;
