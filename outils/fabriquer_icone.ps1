# Fabrique programme\partage.ico, l'icône portée par les programmes : l'icône verte du partage en marche, dessinée par
# icone_dessinee.c (outil dessiner_icone, à compiler d'abord), à toutes les tailles que Windows demande.
# À relancer seulement si le dessin change : le fichier obtenu est enregistré dans git.
#
# Utilisation : .\outils\fabriquer_icone.ps1 [-Configuration Release] [-Apercu <image.png>]
param([string]$Apercu, [ValidateSet('Debug', 'Release')][string]$Configuration = 'Release')
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
$TAILLES = 16, 20, 24, 32, 40, 48, 64, 96, 128, 256
$outil = Join-Path (Split-Path $PSScriptRoot) "construction\$Configuration\dessiner_icone.exe"

function Dessiner([int]$cote, [int[]]$couleur = @(30, 140, 60), [int]$avertie = 0) {
    $brut = New-TemporaryFile
    try {
        & $outil $brut.FullName @couleur $avertie $cote
        if ($LASTEXITCODE) { throw "Dessin impossible, côté $cote" }
        $points = [IO.File]::ReadAllBytes($brut.FullName)
    } finally { Remove-Item $brut }
    $image = [Drawing.Bitmap]::new($cote, $cote, [Drawing.Imaging.PixelFormat]::Format32bppPArgb)
    $zone = $image.LockBits([Drawing.Rectangle]::new(0, 0, $cote, $cote), 'WriteOnly', $image.PixelFormat)
    [Runtime.InteropServices.Marshal]::Copy($points, 0, $zone.Scan0, $points.Length)
    $image.UnlockBits($zone)
    $image
}

$images = foreach ($cote in $TAILLES) {
    $flux = [IO.MemoryStream]::new()
    $image = Dessiner $cote
    $image.Save($flux, [Drawing.Imaging.ImageFormat]::Png)
    , $flux.ToArray()
}
$sortie = [IO.MemoryStream]::new()
$e = [IO.BinaryWriter]::new($sortie)
$e.Write([uint16]0); $e.Write([uint16]1); $e.Write([uint16]$TAILLES.Count)
$place = 6 + 16 * $TAILLES.Count
for ($i = 0; $i -lt $TAILLES.Count; $i++) {
    # 256 s'écrit 0
    $cote = [byte]($TAILLES[$i] % 256)
    $e.Write($cote); $e.Write($cote); $e.Write([uint16]0); $e.Write([uint16]1); $e.Write([uint16]32)
    $e.Write([uint32]$images[$i].Length); $e.Write([uint32]$place)
    $place += $images[$i].Length
}
foreach ($image in $images) { $e.Write([byte[]]$image) }
$fichier = Join-Path (Split-Path $PSScriptRoot) 'programme\partage.ico'
[IO.File]::WriteAllBytes($fichier, $sortie.ToArray())
"$fichier : $($TAILLES.Count) tailles, $($sortie.Length) octets"

# Toutes les tailles courantes, une taille 16 agrandie, puis les couleurs des états avec et sans avertissement
if ($Apercu) {
    $planche = [Drawing.Bitmap]::new(760, 330)
    $g = [Drawing.Graphics]::FromImage($planche)
    $g.Clear([Drawing.Color]::White)
    $g.FillRectangle([Drawing.SolidBrush]::new([Drawing.Color]::FromArgb(32, 32, 32)), 0, 165, 760, 165)
    foreach ($y in 5, 170) {
        $x = 5
        foreach ($cote in 16, 20, 24, 32, 48, 128) { $g.DrawImage((Dessiner $cote), $x, $y, $cote, $cote); $x += $cote + 12 }
        $g.InterpolationMode = 'NearestNeighbor'; $g.PixelOffsetMode = 'Half'
        $g.DrawImage((Dessiner 16), $x, $y, 128, 128); $x += 145
        $g.DrawImage((Dessiner 20), $x, $y, 120, 120)
        $g.InterpolationMode = 'Default'; $g.PixelOffsetMode = 'Default'
        $x = 5
        foreach ($couleur in @(200, 30, 30), @(30, 140, 60), @(120, 120, 120), @(220, 140, 20)) {
            foreach ($cote in 16, 24) { foreach ($a in 0, 1) { $g.DrawImage((Dessiner $cote $couleur $a), $x, $y + 130, $cote, $cote); $x += $cote + 8 } }
        }
    }
    $planche.Save($Apercu)
}
