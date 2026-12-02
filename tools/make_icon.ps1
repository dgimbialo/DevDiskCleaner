# Draws the DevDiskCleaner icon and writes gui\res\DevDiskCleaner.ico
# (16 to 128 px as classic 32-bit frames, 256 px as PNG) and a 256 px PNG preview.
# Run it again after changing the drawing:  powershell -ExecutionPolicy Bypass -File tools\make_icon.ps1
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing

$root = Split-Path $PSScriptRoot -Parent
$out = Join-Path $root 'gui\res\DevDiskCleaner.ico'
$preview = Join-Path $root 'gui\res\DevDiskCleaner-256.png'
New-Item -ItemType Directory -Force (Split-Path $out) | Out-Null

function New-RoundRect([single]$x, [single]$y, [single]$w, [single]$h, [single]$r) {
    $p = New-Object System.Drawing.Drawing2D.GraphicsPath
    $d = 2 * $r
    $p.AddArc($x, $y, $d, $d, 180, 90)
    $p.AddArc($x + $w - $d, $y, $d, $d, 270, 90)
    $p.AddArc($x + $w - $d, $y + $h - $d, $d, $d, 0, 90)
    $p.AddArc($x, $y + $h - $d, $d, $d, 90, 90)
    $p.CloseFigure()
    return $p
}

# Four-point star (the "clean" sparkle) centred at cx, cy.
function New-Sparkle([single]$cx, [single]$cy, [single]$r) {
    $k = $r * 0.28
    $pts = @(
        (New-Object System.Drawing.PointF($cx, ($cy - $r))),
        (New-Object System.Drawing.PointF(($cx + $k), ($cy - $k))),
        (New-Object System.Drawing.PointF(($cx + $r), $cy)),
        (New-Object System.Drawing.PointF(($cx + $k), ($cy + $k))),
        (New-Object System.Drawing.PointF($cx, ($cy + $r))),
        (New-Object System.Drawing.PointF(($cx - $k), ($cy + $k))),
        (New-Object System.Drawing.PointF(($cx - $r), $cy)),
        (New-Object System.Drawing.PointF(($cx - $k), ($cy - $k))))
    $p = New-Object System.Drawing.Drawing2D.GraphicsPath
    $p.AddPolygon([System.Drawing.PointF[]]$pts)
    return $p
}

function Draw-Icon([int]$n) {
    $bmp = New-Object System.Drawing.Bitmap($n, $n, [System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $g.SmoothingMode = 'AntiAlias'
    $g.PixelOffsetMode = 'HighQuality'
    $g.Clear([System.Drawing.Color]::Transparent)
    $s = $n / 256.0

    # Background: blue rounded square with a vertical gradient.
    $m = [Math]::Max(0.5, 8 * $s)
    $bg = New-RoundRect $m $m ($n - 2 * $m) ($n - 2 * $m) (44 * $s)
    $rect = New-Object System.Drawing.RectangleF(0, 0, $n, $n)
    $grad = New-Object System.Drawing.Drawing2D.LinearGradientBrush($rect,
        [System.Drawing.Color]::FromArgb(255, 52, 132, 228), [System.Drawing.Color]::FromArgb(255, 20, 72, 160), 90.0)
    $g.FillPath($grad, $bg)

    # Hard drive: light body, dark slot, green activity light.
    $body = New-RoundRect (40 * $s) (128 * $s) (176 * $s) (82 * $s) (16 * $s)
    $g.FillPath((New-Object System.Drawing.SolidBrush([System.Drawing.Color]::FromArgb(255, 240, 244, 250))), $body)
    if ($n -ge 24) {
        $slot = New-RoundRect (62 * $s) (162 * $s) (100 * $s) (14 * $s) (7 * $s)
        $g.FillPath((New-Object System.Drawing.SolidBrush([System.Drawing.Color]::FromArgb(255, 120, 136, 160))), $slot)
    }
    $led = 22 * $s
    $g.FillEllipse((New-Object System.Drawing.SolidBrush([System.Drawing.Color]::FromArgb(255, 60, 200, 90))),
        (176 * $s), (169 * $s - $led / 2), $led, $led)

    # Sparkles above the drive: a big yellow one and, when there is room, a small one.
    $g.FillPath((New-Object System.Drawing.SolidBrush([System.Drawing.Color]::FromArgb(255, 255, 214, 64))),
        (New-Sparkle (158 * $s) (72 * $s) (50 * $s)))
    if ($n -ge 32) {
        $g.FillPath((New-Object System.Drawing.SolidBrush([System.Drawing.Color]::FromArgb(255, 255, 255, 255))),
            (New-Sparkle (84 * $s) (84 * $s) (24 * $s)))
    }
    $g.Dispose()
    return $bmp
}

# Classic icon frame: BITMAPINFOHEADER, 32-bit BGRA rows bottom-up, then the 1-bit AND mask.
function ConvertTo-DibFrame([System.Drawing.Bitmap]$bmp) {
    $n = $bmp.Width
    $ms = New-Object System.IO.MemoryStream
    $w = New-Object System.IO.BinaryWriter($ms)
    $maskStride = [int]([Math]::Ceiling($n / 32.0) * 4)
    $w.Write([UInt32]40); $w.Write([Int32]$n); $w.Write([Int32]($n * 2))
    $w.Write([UInt16]1); $w.Write([UInt16]32); $w.Write([UInt32]0)
    $w.Write([UInt32]($n * $n * 4 + $maskStride * $n))
    $w.Write([Int32]0); $w.Write([Int32]0); $w.Write([UInt32]0); $w.Write([UInt32]0)
    for ($y = $n - 1; $y -ge 0; --$y) {
        for ($x = 0; $x -lt $n; ++$x) {
            $c = $bmp.GetPixel($x, $y)
            $w.Write([byte]$c.B); $w.Write([byte]$c.G); $w.Write([byte]$c.R); $w.Write([byte]$c.A)
        }
    }
    for ($y = $n - 1; $y -ge 0; --$y) {
        $row = New-Object byte[] $maskStride
        for ($x = 0; $x -lt $n; ++$x) {
            if ($bmp.GetPixel($x, $y).A -eq 0) { $row[[int][Math]::Floor($x / 8)] = $row[[int][Math]::Floor($x / 8)] -bor (0x80 -shr ($x % 8)) }
        }
        $w.Write($row)
    }
    $w.Flush()
    return $ms.ToArray()
}

$sizes = 16, 20, 24, 32, 40, 48, 64, 128, 256
$frames = foreach ($n in $sizes) {
    $bmp = Draw-Icon $n
    if ($n -eq 256) {
        $bmp.Save($preview, [System.Drawing.Imaging.ImageFormat]::Png)
        $ms = New-Object System.IO.MemoryStream
        $bmp.Save($ms, [System.Drawing.Imaging.ImageFormat]::Png)
        $data = $ms.ToArray()
    } else {
        $data = ConvertTo-DibFrame $bmp
    }
    $bmp.Dispose()
    , @($n, $data)
}

# ICO file: header, one 16-byte entry per frame, then the PNG data.
$fs = [System.IO.File]::Create($out)
$w = New-Object System.IO.BinaryWriter($fs)
$w.Write([UInt16]0); $w.Write([UInt16]1); $w.Write([UInt16]$frames.Count)
$offset = 6 + 16 * $frames.Count
foreach ($f in $frames) {
    $n = $f[0]; $data = $f[1]
    $dim = if ($n -ge 256) { 0 } else { $n }
    $w.Write([byte]$dim); $w.Write([byte]$dim); $w.Write([byte]0); $w.Write([byte]0)
    $w.Write([UInt16]1); $w.Write([UInt16]32)
    $w.Write([UInt32]$data.Length); $w.Write([UInt32]$offset)
    $offset += $data.Length
}
foreach ($f in $frames) { $w.Write([byte[]]$f[1]) }
$w.Close()
Write-Host "Written $out ($((Get-Item $out).Length) bytes, sizes $($sizes -join ', '))"
