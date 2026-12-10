# Compares two PNG dumps pixel by pixel and reports how much they differ.
# Use with debug.dumptarget to A/B intermediate render targets (shadow cascades, GBuffer),
# which the final composite cannot show: a shadow LOD change that moves 0.18% of the
# cascade texels is invisible in the back buffer.
#   .\imgdiff.ps1 -A shot-a.png -B shot-b.png
# nonzeroA = fraction of the first image that is not black (sanity check that the dump has content).
# Every comparison covers all three colour channels: a difference confined to one channel
# must not read as "identical". Alpha is ignored, the dumps are opaque.
# Optional gates turn the report into a pass/fail check (used by golden.ps1). Negative = no gate.
# Exit codes: 0 = pass / no gate, 1 = a gate was exceeded, 2 = size mismatch.
# -RowFrom / -RowTo limit the comparison to rows [RowFrom, RowTo) (default: every row), e.g. the sky band
# of a shot. -ColFrom / -ColTo do the same for columns [ColFrom, ColTo). changedPx= / pixels= at the end of the line
# are absolute counts within that rectangle.
param([string]$A,[string]$B,[double]$MaxChangedOver8Pct=-1,[int]$MaxAbs=-1,[int]$RowFrom=0,[int]$RowTo=-1,[int]$ColFrom=0,[int]$ColTo=-1)
Add-Type -AssemblyName System.Drawing
$ba=[System.Drawing.Bitmap]::FromFile($A); $bb=[System.Drawing.Bitmap]::FromFile($B)
if ($ba.Width -ne $bb.Width -or $ba.Height -ne $bb.Height) { "SIZE MISMATCH"; $ba.Dispose(); $bb.Dispose(); exit 2 }
$r=New-Object System.Drawing.Rectangle 0,0,$ba.Width,$ba.Height
$da=$ba.LockBits($r,'ReadOnly','Format32bppArgb'); $db=$bb.LockBits($r,'ReadOnly','Format32bppArgb')
$n=$da.Stride*$ba.Height
$pa=New-Object byte[] $n; $pb=New-Object byte[] $n
[System.Runtime.InteropServices.Marshal]::Copy($da.Scan0,$pa,0,$n)
[System.Runtime.InteropServices.Marshal]::Copy($db.Scan0,$pb,0,$n)
$ba.UnlockBits($da); $bb.UnlockBits($db)
$diff=0; $big=0; $max=0; $px=0; $nonzeroA=0
$y0=[Math]::Max(0,$RowFrom); $y1=if ($RowTo -lt 0) { $ba.Height } else { [Math]::Min($ba.Height,$RowTo) }
$x0=[Math]::Max(0,$ColFrom); $x1=if ($ColTo -lt 0) { $ba.Width } else { [Math]::Min($ba.Width,$ColTo) }
$stride=$da.Stride
for ($y=$y0; $y -lt $y1; $y++) {
 $rowEnd=$y*$stride+4*$x1
 for ($i=$y*$stride+4*$x0; $i -lt $rowEnd; $i+=4) {
  $px++
  if (($pa[$i] -ne 0) -or ($pa[$i+1] -ne 0) -or ($pa[$i+2] -ne 0)) { $nonzeroA++ }
  # BGRA layout: worst channel of B, G, R decides whether this pixel counts as changed.
  $d=[Math]::Abs([int]$pa[$i]-[int]$pb[$i])
  $dg=[Math]::Abs([int]$pa[$i+1]-[int]$pb[$i+1])
  if ($dg -gt $d) { $d=$dg }
  $dr=[Math]::Abs([int]$pa[$i+2]-[int]$pb[$i+2])
  if ($dr -gt $d) { $d=$dr }
  if ($d -gt 0) { $diff++ }
  if ($d -gt 8) { $big++ }
  if ($d -gt $max) { $max=$d }
 }
}
if ($px -eq 0) { "EMPTY RANGE"; $ba.Dispose(); $bb.Dispose(); exit 2 }
"{0}x{1}  nonzeroA={2:P1}  changed={3:P3}  changed>8={4:P3}  maxAbs={5}  changedPx={6}  pixels={7}" -f $ba.Width,$ba.Height,($nonzeroA/$px),($diff/$px),($big/$px),$max,$diff,$px
$ba.Dispose(); $bb.Dispose()
$bigPct=100.0*$big/$px
$failures=@()
if ($MaxChangedOver8Pct -ge 0 -and $bigPct -gt $MaxChangedOver8Pct) { $failures += ("changed>8 {0:F3}% > {1}%" -f $bigPct,$MaxChangedOver8Pct) }
if ($MaxAbs -ge 0 -and $max -gt $MaxAbs) { $failures += ("maxAbs {0} > {1}" -f $max,$MaxAbs) }
if ($failures.Count -gt 0) { "FAIL " + ($failures -join "; "); exit 1 }
exit 0
