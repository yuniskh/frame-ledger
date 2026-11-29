param(
    [Parameter(Mandatory)][string]$Path,
    [switch]$DisableMotionBlur,
    [ValidateSet('Keep','Baseline','Detailed')][string]$WaterReflectionSize = 'Keep'
)

$ErrorActionPreference = 'Stop'
$file = (Get-Item -LiteralPath $Path -ErrorAction Stop).FullName
$bytes = [IO.File]::ReadAllBytes($file)
$hasBom = $bytes.Length -ge 3 -and $bytes[0] -eq 239 -and $bytes[1] -eq 187 -and $bytes[2] -eq 191
$encoding = [Text.UTF8Encoding]::new($hasBom, $true)
$original = $encoding.GetString($bytes, $encoding.GetPreamble().Length, $bytes.Length - $encoding.GetPreamble().Length)
$settings = $original
$xml = [xml]$settings
$wanted = [ordered]@{rtDynamicShadows='false'; rtLODLightShadows='false'}
if ($DisableMotionBlur) { $wanted.motionBlur = 'false' }
if ($WaterReflectionSize -ne 'Keep') {
    $wanted.waterReflectionResX = if ($WaterReflectionSize -eq 'Detailed') { '1024' } else { '512' }
    $wanted.waterReflectionResY = if ($WaterReflectionSize -eq 'Detailed') { '512' } else { '256' }
}
foreach ($name in $wanted.Keys) {
    $nodes = $xml.SelectNodes("/rage__fwSystemSettingsCollection/advancedGraphics/$name")
    if ($nodes.Count -ne 1) {
        throw "Unexpected title graphics setting '$name' in $file"
    }
    $old = $nodes[0].GetAttribute('value')
    if ($wanted[$name] -eq 'false' -and $old -notin 'true','false') { throw "Invalid boolean for $name in $file" }
    if ($wanted[$name] -ne 'false' -and $old -notmatch '^\d+$') { throw "Invalid dimension for $name in $file" }
    if ($old -ceq $wanted[$name]) { continue }
    $field = [regex]::new("(<$name\s+value\s*=\s*`")" + [regex]::Escape($old) + "(`"\s*/>)")
    if ($field.Matches($settings).Count -ne 1) { throw "Could not unambiguously update '$name' in $file" }
    $settings = $field.Replace($settings, ('${1}' + $wanted[$name] + '${2}'))
}
if ($settings -ceq $original) { return }
$temp = Join-Path (Split-Path -Parent $file) ([IO.Path]::GetRandomFileName())
try {
    [IO.File]::WriteAllText($temp, $settings, $encoding)
    if ([IO.File]::ReadAllText($file, $encoding) -cne $original) { throw "Title settings changed during the update: $file" }
    [IO.File]::Replace($temp, $file, [System.Management.Automation.Language.NullString]::Value)
} finally {
    if ([IO.File]::Exists($temp)) { [IO.File]::Delete($temp) }
}
