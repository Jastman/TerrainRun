<#
  Terrain Run: draws the game's icon (no logos, no text) and packs it as a multi-size .ico.

  powershell -ExecutionPolicy Bypass -File windows\Make-TerrainRunIcon.ps1 [-Ico <path>] [-Ico2 <path>] [-Preview <png path>]

  Design: a night-sky rounded square, three layers of mountain ridge with a cyan contour edge, a glowing amber flight gate sitting on the horizon, and a small white
  aircraft with a cyan trail flying through the gate. Drawn with GDI+ at 1024 px and reduced to 256, 128, 64, 48, 32, 24 and 16 px (PNG entries inside the .ico).
  Colours follow the game's UI: night navy, amber, cyan.
#>
param(
  [string]$Ico = (Join-Path $PSScriptRoot "TerrainRun.ico"),
  [string]$Ico2 = (Join-Path (Split-Path -Parent $PSScriptRoot) "Unreal\GroundTruth\Build\Windows\Application.ico"),
  [string]$Preview = ""
)
$ErrorActionPreference = "Stop"
Add-Type -AssemblyName System.Drawing

function C([int]$a, [string]$hex) { $v = [Convert]::ToInt32($hex, 16); [System.Drawing.Color]::FromArgb($a, ($v -shr 16) -band 255, ($v -shr 8) -band 255, $v -band 255) }
function P([double]$x, [double]$y) { New-Object System.Drawing.PointF([single]$x, [single]$y) }
function RoundedRect([double]$x, [double]$y, [double]$w, [double]$h, [double]$r) {
  $p = New-Object System.Drawing.Drawing2D.GraphicsPath
  $d = [single](2 * $r)
  $p.AddArc([single]$x, [single]$y, $d, $d, 180, 90)
  $p.AddArc([single]($x + $w - $d), [single]$y, $d, $d, 270, 90)
  $p.AddArc([single]($x + $w - $d), [single]($y + $h - $d), $d, $d, 0, 90)
  $p.AddArc([single]$x, [single]($y + $h - $d), $d, $d, 90, 90)
  $p.CloseFigure()
  return $p
}

$S = 1024
$bmp = New-Object System.Drawing.Bitmap($S, $S, [System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
$g = [System.Drawing.Graphics]::FromImage($bmp)
$g.SmoothingMode = [System.Drawing.Drawing2D.SmoothingMode]::AntiAlias
$g.PixelOffsetMode = [System.Drawing.Drawing2D.PixelOffsetMode]::HighQuality
$g.Clear([System.Drawing.Color]::Transparent)

# --- the tile ---
$tile = RoundedRect 28 28 968 968 215
$bg = New-Object System.Drawing.Drawing2D.LinearGradientBrush((P 0 28), (P 0 996), (C 255 "0F2440"), (C 255 "050B14"))
$g.FillPath($bg, $tile)
$g.SetClip($tile)

# horizon glow behind the gate
$glowPath = New-Object System.Drawing.Drawing2D.GraphicsPath
$glowPath.AddEllipse(130, 250, 760, 640)
$glow = New-Object System.Drawing.Drawing2D.PathGradientBrush($glowPath)
$glow.CenterColor = (C 120 "FFA726")
$glow.SurroundColors = @((C 0 "FFA726"))
$g.FillPath($glow, $glowPath)

# --- ridges: back, middle, front ---
function Ridge($pts, $fill, $edge) {
  # the first points are the skyline (smoothed into rolling peaks); the last two are the bottom corners
  $top = [System.Drawing.PointF[]]$pts[0..($pts.Length - 3)]
  $poly = New-Object System.Drawing.Drawing2D.GraphicsPath
  $poly.AddCurve($top, 0.16)
  $poly.AddLine($pts[$pts.Length - 2], $pts[$pts.Length - 1])
  $poly.CloseFigure()
  $g.FillPath((New-Object System.Drawing.SolidBrush($fill)), $poly)
  if ($edge) {
    $pen = New-Object System.Drawing.Pen($edge, 7)
    $pen.LineJoin = [System.Drawing.Drawing2D.LineJoin]::Round
    $g.DrawCurve($pen, $top, 0.16)
  }
}
$back = @((P -10 690), (P 110 625), (P 240 690), (P 372 520), (P 500 640), (P 625 545), (P 750 635), (P 885 560), (P 1040 655), (P 1040 1040), (P -10 1040))
$mid  = @((P -10 805), (P 130 745), (P 275 805), (P 415 712), (P 555 800), (P 700 735), (P 835 805), (P 950 765), (P 1040 795), (P 1040 1040), (P -10 1040))
$front = @((P -10 915), (P 190 865), (P 345 925), (P 530 875), (P 710 935), (P 870 893), (P 1040 925), (P 1040 1040), (P -10 1040))
Ridge $back  (C 255 "23496F") (C 150 "5FE3FF")
Ridge $mid   (C 255 "142F4C") (C 190 "5FE3FF")
Ridge $front (C 255 "08141F") $null

# --- the gate: a tilted amber ring with a soft glow ---
$gx = 612; $gy = 405; $rx = 212; $ry = 250
$state = $g.Save()
$g.TranslateTransform([single]$gx, [single]$gy)
$g.RotateTransform(-14)
foreach ($k in @(@(120, 14), @(92, 22), @(66, 38), @(46, 70))) {
  $pen = New-Object System.Drawing.Pen((C $k[1] "FFA726"), [single]$k[0])
  $g.DrawEllipse($pen, [single](-$rx), [single](-$ry), [single](2 * $rx), [single](2 * $ry))
}
$ringBrush = New-Object System.Drawing.Drawing2D.LinearGradientBrush((P 0 (-$ry - 40)), (P 0 ($ry + 40)), (C 255 "FFD36B"), (C 255 "FF8F1F"))   # the gradient runs 40 px past the ring on each side; a shorter one tiles into flat cut-off edges where the pen reaches past it
$ringPen = New-Object System.Drawing.Pen($ringBrush, 46)
$g.DrawEllipse($ringPen, [single](-$rx), [single](-$ry), [single](2 * $rx), [single](2 * $ry))
$hiPen = New-Object System.Drawing.Pen((C 200 "FFF1C2"), 10)
$g.DrawArc($hiPen, [single](-$rx + 3), [single](-$ry + 3), [single](2 * $rx - 6), [single](2 * $ry - 6), 200, 110)
$g.Restore($state)

# --- the trail: a cyan swoop that thickens toward the aircraft ---
$p0 = @(120.0, 855.0); $p1 = @(360.0, 860.0); $p2 = @(330.0, 520.0); $p3 = @(596.0, 438.0)
$n = 90
$prev = $null
for ($i = 0; $i -le $n; $i++) {
  $t = $i / $n; $u = 1 - $t
  $x = $u*$u*$u*$p0[0] + 3*$u*$u*$t*$p1[0] + 3*$u*$t*$t*$p2[0] + $t*$t*$t*$p3[0]
  $y = $u*$u*$u*$p0[1] + 3*$u*$u*$t*$p1[1] + 3*$u*$t*$t*$p2[1] + $t*$t*$t*$p3[1]
  if ($prev) {
    $a = [int](255 * [Math]::Pow($t, 1.6))
    $w = 3 + 21 * $t
    $pen = New-Object System.Drawing.Pen((C $a "5FE3FF"), [single]$w)
    $pen.StartCap = [System.Drawing.Drawing2D.LineCap]::Round
    $pen.EndCap = [System.Drawing.Drawing2D.LineCap]::Round
    $g.DrawLine($pen, [single]$prev[0], [single]$prev[1], [single]$x, [single]$y)
  }
  $prev = @($x, $y)
}

# --- the aircraft: a white delta heading up and right, through the gate ---
$state = $g.Save()
$g.TranslateTransform(598, 436)
$g.RotateTransform(-24)
$g.ScaleTransform(1.55, 1.55)
$haloPath = New-Object System.Drawing.Drawing2D.GraphicsPath
$haloPath.AddEllipse(-95, -95, 190, 190)
$halo = New-Object System.Drawing.Drawing2D.PathGradientBrush($haloPath)
$halo.CenterColor = (C 170 "5FE3FF")
$halo.SurroundColors = @((C 0 "5FE3FF"))
$g.FillPath($halo, $haloPath)
$plane = @((P 74 0), (P -46 -56), (P -20 0), (P -46 56))
$g.FillPolygon((New-Object System.Drawing.SolidBrush((C 255 "FFFFFF"))), [System.Drawing.PointF[]]$plane)
$g.FillPolygon((New-Object System.Drawing.SolidBrush((C 255 "BFEFFF"))), [System.Drawing.PointF[]]@((P 74 0), (P -20 0), (P -46 56)))
$edgePen = New-Object System.Drawing.Pen((C 255 "5FE3FF"), 3)
$edgePen.LineJoin = [System.Drawing.Drawing2D.LineJoin]::Round
$g.DrawPolygon($edgePen, [System.Drawing.PointF[]]$plane)
$g.Restore($state)

# a thin light edge around the tile
$g.ResetClip()
$g.DrawPath((New-Object System.Drawing.Pen((C 70 "9FD8FF"), 6)), $tile)
$g.Dispose()

if ($Preview) { $bmp.Save($Preview, [System.Drawing.Imaging.ImageFormat]::Png) }

# --- pack the .ico (PNG entries) ---
$sizes = 256, 128, 64, 48, 32, 24, 16
$pngs = @()
foreach ($sz in $sizes) {
  $small = New-Object System.Drawing.Bitmap($sz, $sz, [System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
  $sg = [System.Drawing.Graphics]::FromImage($small)
  $sg.InterpolationMode = [System.Drawing.Drawing2D.InterpolationMode]::HighQualityBicubic
  $sg.SmoothingMode = [System.Drawing.Drawing2D.SmoothingMode]::HighQuality
  $sg.PixelOffsetMode = [System.Drawing.Drawing2D.PixelOffsetMode]::HighQuality
  $sg.Clear([System.Drawing.Color]::Transparent)
  $sg.DrawImage($bmp, 0, 0, $sz, $sz)
  $sg.Dispose()
  $ms = New-Object System.IO.MemoryStream
  $small.Save($ms, [System.Drawing.Imaging.ImageFormat]::Png)
  $pngs += , @($sz, $ms.ToArray())
  $small.Dispose(); $ms.Dispose()
}
$bmp.Dispose()

function Write-Ico([string]$Path) {
  New-Item -ItemType Directory -Force (Split-Path -Parent $Path) | Out-Null
  $fs = [System.IO.File]::Create($Path)
  $bw = New-Object System.IO.BinaryWriter($fs)
  $bw.Write([uint16]0); $bw.Write([uint16]1); $bw.Write([uint16]$pngs.Count)
  $offset = 6 + 16 * $pngs.Count
  foreach ($e in $pngs) {
    $sz = $e[0]; $data = $e[1]
    $bw.Write([byte]$(if ($sz -ge 256) { 0 } else { $sz })); $bw.Write([byte]$(if ($sz -ge 256) { 0 } else { $sz }))
    $bw.Write([byte]0); $bw.Write([byte]0); $bw.Write([uint16]1); $bw.Write([uint16]32)
    $bw.Write([uint32]$data.Length); $bw.Write([uint32]$offset)
    $offset += $data.Length
  }
  foreach ($e in $pngs) { $bw.Write([byte[]]$e[1]) }
  $bw.Flush(); $bw.Close(); $fs.Close()
  Write-Host ("wrote {0} ({1:N0} bytes, sizes: {2})" -f $Path, (Get-Item $Path).Length, ($sizes -join ", "))
}
Write-Ico $Ico
if ($Ico2) { Write-Ico $Ico2 }
