# Builds an mp4 from the PNG sequence of `patriarch_spike --flythrough` (E5-A14, docs/dev/capture-howto.md section 5).
# ffmpeg is NOT part of the project: install it yourself and put it on PATH (https://ffmpeg.org/download.html).
#
#   powershell -File tools\capture\make_video.ps1 -Frames capture\grand_tour_3840x2160_60fps -Output trailer_4k.mp4
#   powershell -File tools\capture\make_video.ps1 -Frames capture\grand_tour_3840x2160_60fps -Output trailer_1080p.mp4 -Width 1920 -Height 1080
#
# H.264 (libx264), yuv420p, constant quality; the frame rate is read from the folder name (..._60fps) unless -Fps is given.
param(
    [Parameter(Mandatory = $true)][string]$Frames,
    [Parameter(Mandatory = $true)][string]$Output,
    [int]$Fps = 0,
    [int]$Width = 0,
    [int]$Height = 0,
    [int]$Crf = 16
)

$ErrorActionPreference = 'Stop'
if (-not (Get-Command ffmpeg -ErrorAction SilentlyContinue)) {
    throw 'ffmpeg was not found on PATH. It is not part of the project; install it (see docs/dev/capture-howto.md section 5).'
}
$folder = Resolve-Path $Frames
if ($Fps -le 0) {
    if ((Split-Path $folder -Leaf) -match '_(\d+)fps$') { $Fps = [int]$Matches[1] } else { $Fps = 60 }
}
$filters = @()
if ($Width -gt 0 -and $Height -gt 0) { $filters += "scale=${Width}:${Height}:flags=lanczos" }
$filters += 'format=yuv420p'
& ffmpeg -y -framerate $Fps -start_number 1 -i (Join-Path $folder 'frame_%05d.png') `
    -c:v libx264 -preset slow -crf $Crf -pix_fmt yuv420p -vf ($filters -join ',') -movflags +faststart $Output
if ($LASTEXITCODE -ne 0) { throw "ffmpeg failed with code $LASTEXITCODE" }
Write-Host "wrote $Output"
