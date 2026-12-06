# Combines PNG frames into one labelled contact sheet.
# Usage: tools\contact-sheet.ps1 -Files a.png,b.png -Out sheet.png [-Columns 4] [-Width 320]
param(
    [Parameter(Mandatory)] [string[]]$Files,
    [Parameter(Mandatory)] [string]$Out,
    [int]$Columns = 4,
    [int]$Width = 320
)
Add-Type -AssemblyName System.Drawing
$imgs = $Files | ForEach-Object { [System.Drawing.Image]::FromFile($_) }
$h = [int]($Width * $imgs[0].Height / $imgs[0].Width)
$rows = [Math]::Ceiling($imgs.Count / $Columns)
$sheet = New-Object System.Drawing.Bitmap ($Columns * $Width), ($rows * ($h + 18))
$g = [System.Drawing.Graphics]::FromImage($sheet)
$g.Clear([System.Drawing.Color]::FromArgb(40, 40, 40))
$font = New-Object System.Drawing.Font 'Segoe UI', 9
for ($i = 0; $i -lt $imgs.Count; $i++) {
    $x = ($i % $Columns) * $Width; $y = [Math]::Floor($i / $Columns) * ($h + 18)
    $g.DrawImage($imgs[$i], $x, $y + 18, $Width, $h)
    $g.DrawString([System.IO.Path]::GetFileNameWithoutExtension($Files[$i]), $font, [System.Drawing.Brushes]::White, $x + 4, $y + 2)
}
$g.Dispose(); $sheet.Save($Out, [System.Drawing.Imaging.ImageFormat]::Png); $sheet.Dispose()
$imgs | ForEach-Object { $_.Dispose() }
"sheet: $Out"
