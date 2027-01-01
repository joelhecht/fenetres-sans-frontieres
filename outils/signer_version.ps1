# Prépare et signe une version livrable : numéro, compilation neuve en Release, tests, copie à l'abri dans
# construction\version_<numéro>, signature, puis contrôle avec les clés inscrites dans le programme. Seul le mot de passe
# de la clé privée est demandé, à la fin ; il est tapé dans signer_paquet.exe, ce script ne le voit pas.
# N'installe rien et n'enregistre rien dans git : les commandes à lancer ensuite sont données à la fin.
#
# À lancer dans sa propre console PowerShell 7 :
#   .\outils\signer_version.ps1                       numéro choisi : celui de CMakeLists.txt s'il n'est pas déjà signé, sinon
#                                                     le suivant (0.11.0 si le protocole a changé depuis, 0.10.1 sinon)
#   .\outils\signer_version.ps1 -Version 0.11.0       numéro imposé
#   .\outils\signer_version.ps1 -Cle E:\service.cle   la première fois : l'emplacement de la clé est retenu ensuite, hors du
#                                                     dépôt
param([string]$Version = '', [string]$Cle = '',
      [string]$Reglages = (Join-Path $env:LOCALAPPDATA 'PartageFenetres\signature.txt'))
$ErrorActionPreference = 'Stop'
[Console]::OutputEncoding = [Text.Encoding]::UTF8
$racine = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
Set-Location $racine
$construction = Join-Path $racine 'construction'
$signer = Join-Path $construction 'Release\signer_paquet.exe'
$ESSAIS_MOT_DE_PASSE = 3
# Le même nom sur le site officiel et dans le dossier paquets des postes
$NOM_PAQUET = 'windows-x64.paquet'

# Paquet signé de ce dossier, ou rien. Jusqu'à la 0.12.0, il s'appelait paquet_echange.exe.
function Paquet-Signe([string]$dossier) {
    "$dossier\$NOM_PAQUET", "$dossier\paquet_echange.exe" | Where-Object { Test-Path "$_.descriptif" } | Select-Object -First 1
}

function Compiler([string[]]$options) {
    $sortie = & cmake --build $construction --config Release --parallel @options 2>&1
    if ($LASTEXITCODE) {
        $sortie | Select-String ' error ' | Sort-Object -Unique | Select-Object -First 10 | ForEach-Object { Write-Host $_ }
        throw 'Compilation en échec'
    }
}

# --- Tout ce qui peut manquer est vérifié avant la compilation

if ([Console]::IsInputRedirected) { throw 'À lancer dans une vraie console : le mot de passe s''y tape' }
if (-not $Cle -and (Test-Path $Reglages)) { $Cle = "$(@(Get-Content $Reglages -Encoding utf8) -match '^cle=')" -replace '^cle=' }
if (-not $Cle) { throw 'Emplacement de la clé privée inconnu : le donner une fois par -Cle <fichier>' }
if (-not (Test-Path $Cle -PathType Leaf)) { throw "Clé privée introuvable : $Cle (support à brancher, ou -Cle <fichier>)" }
$Cle = (Resolve-Path $Cle).ProviderPath
# La clé publique est en clair dans le fichier (cle_privee.h). Absente du programme, aucun poste n'accepterait la version.
$octets = [IO.File]::ReadAllBytes($Cle)
if ($octets.Length -ne 144) { throw "$Cle n'est pas une clé privée de signature" }
$inscrites = [regex]::Matches((Get-Content source\commun\cles_du_projet.c -Raw), '0x([0-9a-fA-F]{2})') | ForEach-Object { $_.Groups[1].Value }
if (-not ($inscrites -join '').ToLower().Contains([Convert]::ToHexString($octets[64..95]).ToLower())) {
    throw "Cette clé n'est pas dans source\commun\cles_du_projet.c : aucun poste n'accepterait la version"
}

# La version doit pouvoir être retrouvée dans git : les sources sont celles du dernier enregistrement, au numéro près
$modifies = @(git -c core.quotepath=off status --porcelain | Where-Object {
        $chemin = $_.Substring(3).Trim('"')
        if ($_.StartsWith('??')) { $chemin -match '^(source|programme|externe|pilotes)/' }
        else { $chemin -notmatch '\.md$' }
    })
if ($LASTEXITCODE) { throw 'État du dépôt git illisible' }
if ($modifies) { throw "Sources pas enregistrées dans git :`n$($modifies -join "`n")" }
$enregistrement = "$(git rev-parse --short HEAD)"

# --- Numéro

if (-not (Test-Path "$construction\CMakeCache.txt")) {
    $null = & cmake -S $racine -B $construction 2>&1
    if ($LASTEXITCODE) { throw 'Préparation de la compilation en échec (cmake)' }
}
$fichierNumero = Join-Path $racine 'CMakeLists.txt'
$texteNumero = [IO.File]::ReadAllText($fichierNumero)
$motif = [regex]'(?m)^(project\(\w+ VERSION )(\d+\.\d+\.\d+)'
$actuelle = [version]$motif.Match($texteNumero).Groups[2].Value
$protocole = [int](Select-String source\commun\protocole.h -Pattern '^#define VERSION_PROTOCOLE (\d+)').Matches[0].Groups[1].Value
$signees = @(Get-ChildItem $construction -Directory -Filter 'version_*' |
        Where-Object { $_.Name -match '^version_\d+\.\d+\.\d+$' -and (Paquet-Signe $_.FullName) } |
        ForEach-Object { [version]($_.Name -replace '^version_') } | Sort-Object)
$derniere = $signees | Select-Object -Last 1
if ($Version) {
    if ($Version -notmatch '^\d+\.\d+\.\d+$') { throw "Numéro de version mal formé : $Version" }
    $nouvelle = [version]$Version
} elseif (-not $derniere -or $actuelle -gt $derniere) {
    $nouvelle = $actuelle
} else {
    Compiler @('--target', 'signer_paquet')
    $ancien = "$(& $signer verifier (Paquet-Signe "$construction\version_$derniere"))" -match 'protocole (\d+)' ? [int]$Matches[1] : 0
    $nouvelle = $ancien -eq $protocole ? [version]::new($derniere.Major, $derniere.Minor, $derniere.Build + 1)
                                       : [version]::new($derniere.Major, $derniere.Minor + 1, 0)
}
if ($derniere -and $nouvelle -le $derniere) {
    throw "$nouvelle n'est pas plus récente que $derniere, déjà signée : les postes la refuseraient"
}
$dossier = Join-Path $construction "version_$nouvelle"
"Version $nouvelle, protocole $protocole, sources $enregistrement$($derniere ? " ; dernière signée : $derniere" : '')"

# --- Compilation, tests et signature. Sans signature, le numéro d'avant est remis.

$signee = $false
try {
    if ($nouvelle -ne $actuelle) {
        [IO.File]::WriteAllText($fichierNumero, $motif.Replace($texteNumero, "`${1}$nouvelle", 1))
    }
    'Compilation neuve en Release…'
    Compiler @('--clean-first')
    'Tests…'
    $tests = & ctest --test-dir $construction -C Release -j 8 2>&1
    if ($LASTEXITCODE) { $tests | Select-String '\*\*\*' | ForEach-Object { Write-Host $_ }; throw 'Tests en échec : rien n''est signé' }
    "  $("$($tests | Select-String 'tests passed')".Trim())"
    # Contrôle gardé dans le dépôt privé, joué s'il est là
    $controleNumeros = "$racine\prive\outils\essai_version.ps1"
    if (Test-Path $controleNumeros) {
        $numeros = & $controleNumeros
        if ($LASTEXITCODE -or $numeros -match 'ÉCHEC') { $numeros | Write-Host; throw 'Numéro de version incohérent : rien n''est signé' }
    }

    # Reste d'une signature abandonnée : sans descriptif, il n'a jamais pu être livré
    if (Paquet-Signe $dossier) { throw "$dossier est déjà signé" }
    $null = New-Item -ItemType Directory -Force $dossier
    $livres = 'partage.exe', 'icone_partage.exe', $NOM_PAQUET
    'partage.exe', 'icone_partage.exe' | ForEach-Object { Copy-Item "$construction\Release\$_" $dossier -Force }
    $paquet = "$dossier\$NOM_PAQUET"
    Copy-Item "$construction\Release\paquet_echange.exe" $paquet -Force

    ''
    for ($essai = 1; -not (Test-Path "$paquet.descriptif"); $essai++) {
        if ($essai -gt $ESSAIS_MOT_DE_PASSE) { throw 'Version pas signée' }
        if ($essai -gt 1) { "Mot de passe, essai $essai sur $ESSAIS_MOT_DE_PASSE" }
        # Le nom va avec le numéro : c'est lui que lira l'utilisateur d'un Windows trop ancien
        # Ni capture ni redirection : signer_paquet lit le mot de passe dans cette console
        & $signer signer $paquet --cle $Cle --version "$nouvelle" --protocole $protocole --systeme windows --processeur x64 `
            --systeme-minimal 10.0.19041 --nom-systeme 'Windows 10 2004' --arguments '--installer'
    }
    # Compilé avec le même numéro, l'outil juge le paquet « pas plus récent » : seules comptent ces deux lignes
    $controle = @(& $signer verifier $paquet)
    if ($controle -cnotcontains 'Signature : accepté' -or $controle -cnotcontains 'Contenu : accepté') {
        Remove-Item "$paquet.descriptif"
        $controle | Write-Host
        throw 'Le paquet signé est refusé par les clés du programme : signature retirée'
    }
    $signee = $true
} finally {
    if (-not $signee -and $nouvelle -ne $actuelle) { [IO.File]::WriteAllText($fichierNumero, $texteNumero) }
}

$null = New-Item -ItemType Directory -Force (Split-Path $Reglages)
Set-Content $Reglages "cle=$Cle" -Encoding utf8
@("version=$nouvelle", "protocole=$protocole", "sources=$enregistrement", "date=$(Get-Date -Format 'yyyy-MM-dd HH:mm')") +
    @($livres | ForEach-Object { "$_=$((Get-FileHash "$dossier\$_").Hash)" }) | Set-Content "$dossier\version.txt" -Encoding utf8

''
"Version $nouvelle signée et contrôlée : $dossier"
if ($nouvelle -ne $actuelle) {
    'À enregistrer dans git, le numéro a changé :'
    "  git commit CMakeLists.txt -m `"Version $nouvelle`""
}
if (Test-Path "$racine\prive") { 'Pour la livrer : prive\recapitulatif\mise_a_jour_entre_postes.md, § 9.' }
