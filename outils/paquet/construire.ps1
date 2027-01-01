# Construit le paquet d'installation dans construction\paquet, sans rien installer.
# Utilisation : pwsh -File outils\paquet\construire.ps1 [-Programmes construction\Release] [-Nom installer_fenetres_sans_frontieres]
#   -Programmes : dossier de partage.exe et icone_partage.exe, déjà compilés ; leur version devient celle du paquet.
#                 Le paquet de mise à jour signé (windows-x64.paquet et son descriptif) est pris avec eux s'il est là
#   -PremierWindows11 : pour les essais, un numéro très grand fait passer tout Windows pour un Windows 10
param([string]$Programmes = (Join-Path $PSScriptRoot '..\..\construction\Release'), [string]$Nom = 'installer_fenetres_sans_frontieres',
      [int]$PremierWindows11 = 22000)
$ErrorActionPreference = 'Stop'
[Console]::OutputEncoding = [Text.Encoding]::UTF8
$compilateur = 'C:\Program Files\Inno Setup 7\ISCC.exe'
if (-not (Test-Path $compilateur)) { throw 'Inno Setup 7 absent : https://jrsoftware.org/isdl.php' }
$racine = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path

# Une langue du logiciel est proposée si Inno Setup la connaît ; les autres (irlandais, maltais) ont l'assistant en anglais.
# La première sert quand la langue de Windows n'y est pas.
$connues = [ordered]@{
    en = 'compiler:Default.isl'; bg = 'Bulgarian'; cs = 'Czech'; da = 'Danish'; de = 'German'; el = 'langues\Greek.isl'; es = 'Spanish'
    et = 'langues\Estonian.isl'; fi = 'Finnish'; fr = 'French'; hr = 'langues\Croatian.isl'; hu = 'Hungarian'; it = 'Italian'
    lt = 'Lithuanian'; lv = 'langues\Latvian.isl'; nl = 'Dutch'; pl = 'Polish'; pt = 'Portuguese'; ro = 'langues\Romanian.isl'
    sk = 'Slovak'; sl = 'Slovenian'; sv = 'Swedish'
}
$nomLogiciel = 'Fenêtres sans frontières'
$langues = @('[Languages]'); $messages = @('[Messages]'); $textes = @('[CustomMessages]')
foreach ($code in $connues.Keys) {
    $fichier = $connues[$code]
    if ($fichier -like 'langues\*') { $fichier = Join-Path $PSScriptRoot $fichier }
    elseif ($fichier -notlike 'compiler:*') { $fichier = "compiler:Languages\$fichier.isl" }
    $langues += "Name: `"$code`"; MessagesFile: `"$fichier`""
    foreach ($texteVoulu in 'newer', 'windows_10', 'incomplete', 'finished', 'open_computers', 'keep', 'leftovers') {
        $ligne = @(Get-Content (Join-Path $racine "i18n\$code.txt") -Encoding utf8 | Where-Object { $_ -like "setup.$texteVoulu = *" })
        if ($ligne.Count -ne 1) { throw "i18n\$code.txt : setup.$texteVoulu absent ou répété" }
        $texte = ($ligne[0] -replace '^\S+ = ').Replace('{app}', $nomLogiciel).Replace('\n', '%n').
            Replace('{installed}', '%1').Replace('{package}', '%2').Replace('{folder}', '%1')
        if ($texteVoulu -eq 'finished') { $messages += "$code.FinishedLabelNoIcons=$texte", "$code.FinishedLabel=$texte" } else { $textes += "$code.$texteVoulu=$texte" }
    }
}
$dossier = Join-Path $racine 'construction\paquet'
New-Item -ItemType Directory -Force $dossier | Out-Null
[IO.File]::WriteAllLines("$dossier\langues.iss", $langues + $messages + $textes, [Text.UTF8Encoding]::new($true))

$sortie = & $compilateur /Qp "/DProgrammes=$((Resolve-Path $Programmes).Path)" "/DNom=$Nom" "/DPremierWindows11=$PremierWindows11" (Join-Path $PSScriptRoot 'paquet.iss') 2>&1
if ($LASTEXITCODE) { $sortie; throw 'Paquet impossible à construire' }
# Un message absent d'une traduction plus ancienne est montré en anglais
$sortie | Select-String 'warning' | Group-Object { $_ -replace '.*\\([A-Za-z]+\.isl).*', '$1' } | ForEach-Object { "avertissements : $($_.Count) x $($_.Group[0])" }
$paquet = Get-Item (Join-Path $PSScriptRoot "..\..\construction\paquet\$Nom.exe")
"$($paquet.FullName) : version $($paquet.VersionInfo.ProductVersion.Trim()), $('{0:N1}' -f ($paquet.Length / 1MB)) Mo, $((Get-FileHash $paquet).Hash.Substring(0, 16))"
