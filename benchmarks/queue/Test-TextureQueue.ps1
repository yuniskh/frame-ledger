param(
    [Parameter(Mandatory)][string]$El1xr,
    [string]$Dependencies,
    [string]$Rustc = 'rustc',
    [string]$OutputDirectory,
    [int]$Rounds = 4,
    [switch]$MeasureMemory
)
$ErrorActionPreference = 'Stop'
$El1xr = (Get-Item -LiteralPath $El1xr).FullName
if (!$Dependencies) { $Dependencies = Join-Path $El1xr 'third_party/victory/target/release/deps' }
if ($Rounds -lt 1) { throw 'Rounds must be positive' }
$source = Join-Path $El1xr 'third_party/victory/crates/victory-gpu/src'
$build = Join-Path ([IO.Path]::GetTempPath()) ('queue-workload-' + [guid]::NewGuid().ToString('N'))
[void][IO.Directory]::CreateDirectory($build)
function Slice([string]$text, [string]$start, [string]$end) {
    $i=$text.IndexOf($start,[StringComparison]::Ordinal)
    $j=$text.IndexOf($end,$i+1,[StringComparison]::Ordinal)
    if($i -lt 0 -or $j -lt 0) { throw "Renderer source anchor missing for $start" }
    return $text.Substring($i, $j-$i)
}
function Src([string]$file) { return [IO.File]::ReadAllText((Join-Path $source $file)).Replace("`r",'') }
function Mod([string]$name, [string]$file) { return '#[path=r"' + $file.Replace('\','/') + '"] mod ' + $name + ';' }
$hostText=Src 'descriptor/host.rs'
$stuckText=Src 'descriptor/host/stuck_slots.rs'
$test=[Collections.Generic.List[string]]::new()
$test.Add('#![allow(dead_code)]')
$rustFlags=@()
if($MeasureMemory){
    $rustFlags=@('--cfg','queue_memory','-A','unused_variables','-A','unused_assignments')
    $test.Add((Mod 'allocations' (Join-Path $PSScriptRoot 'QueueAllocations.rs')))
    $test.Add('#[global_allocator] static ALLOCATOR: allocations::Allocations = allocations::Allocations;')
}
$test.Add((Mod 'bind_hash' (Join-Path $source 'bind_hash.rs')))
$test.Add('mod queue {')
$test.Add((Mod 'due_index' (Join-Path $source 'descriptor/host/due_index.rs')))
$test.Add((Mod 'queue_marks' (Join-Path $source 'descriptor/host/queue_marks.rs')))
$test.Add((Mod 'recheck_tail' (Join-Path $source 'descriptor/host/recheck_tail.rs')))
$test.Add('mod stuck_slots {')
$test.Add((Slice $stuckText 'use std::collections' '/// What the pass finds of slot'))
$test.Add('}')
$test.Add((Slice $hostText '/// What the queue of textures picked by index knows' '/// Whether `view` is of a texture the title may fill'))
$test.Add([IO.File]::ReadAllText((Join-Path $PSScriptRoot 'QueueWorkload.rs')))
$test.Add('impl Probe {')
# The method has nested blocks. Select its last brace by indentation.
$start=$hostText.IndexOf('    pub(crate) fn texture_slots_due(')
$match=[regex]::Match($hostText.Substring($start),'(?ms)^    pub\(crate\) fn texture_slots_due\(.*?^    \}\s*?$')
if(!$match.Success -or !$match.Value.Contains('textures.census(frame)')){throw 'Could not extract complete slot-selection method'}
$test.Add($match.Value)
$test.Add('} } fn main(){ queue::run(); }')
$main=Join-Path $build 'queue.rs'
[IO.File]::WriteAllLines($main,$test)
$exe=Join-Path $build 'queue.exe'
$core=(Get-ChildItem -LiteralPath $Dependencies -Filter 'libvictory_core-*.rlib' | Sort-Object LastWriteTime -Descending | Select-Object -First 1).FullName
$tracing=(Get-ChildItem -LiteralPath $Dependencies -Filter 'libtracing-*.rlib' | Select-Object -First 1).FullName
& $rustc --edition 2024 -C opt-level=3 @rustFlags -L ('dependency='+$Dependencies) --extern ('victory_core='+$core) --extern ('tracing='+$tracing) $main -o $exe
if($LASTEXITCODE) {throw 'Offline workload build failed'}
$cases=@(
    @(589,1,215,9,30,200,1,4096),
    @(5002,4386,260,3,250,36,1,4096),
    @(13299,12891,264,4,665,24,1,4096),
    @(589,1,215,9,589,100,1,4096),
    @(5002,4386,260,3,5002,20,1,4096),
    @(13299,12891,264,4,13299,12,1,4096),
    @(589,1,215,9,30,200,32,4096),
    @(5002,4386,260,3,250,36,32,4096),
    @(13299,12891,264,4,665,24,32,4096),
    @(589,1,215,9,589,100,32,4096),
    @(5002,4386,260,3,5002,20,32,4096),
    @(13299,12891,264,4,13299,12,32,4096),
    @(589,1,215,9,30,200,32,0),
    @(13299,12891,264,4,665,24,32,0),
    @(13299,12891,264,4,665,24,32,[uint64]::MaxValue),
    @(0,0,0,0,0,2000,1,4096)
)
$lines=[Collections.Generic.List[string]]::new()
$metrics=if($MeasureMemory){'retained_bytes,peak_bytes'}else{'write_ns,query_ns'}
$lines.Add('slots,due,churn,iterations,spread,limit,indexed,updated,selected,checksum,'+$metrics)
$savedMode=$env:VICTORY_DUE_INDEX
try {
    for($round=0;$round -lt $Rounds;$round++) {
        foreach($case in $cases) {
            $modes=if($round%2 -eq 0) {@('0','1')} else {@('1','0')}
            $checks=@()
            foreach($mode in $modes) {
                $env:VICTORY_DUE_INDEX=$mode
                $line=& $exe @case
                if($LASTEXITCODE -ne 0 -or @($line).Count -ne 1){throw "Workload failed for case $case in mode $mode"}
                $fields=$line.Split(',')
                $checks+=($fields[7..9] -join ',')
                $lines.Add($line)
            }
            if($checks[0] -ne $checks[1]) {throw "Queue answers differed in $case"}
        }
    }
} finally {$env:VICTORY_DUE_INDEX=$savedMode}
$filename=if($MeasureMemory){'queue-memory.csv'}else{'queue-bench.csv'}
if (!$OutputDirectory) { $OutputDirectory = $build }
[void][IO.Directory]::CreateDirectory($OutputDirectory)
$result = Join-Path $OutputDirectory $filename
if (Test-Path -LiteralPath $result) { throw "Output already exists: $result" }
Write-Output "Results: $result"
$lines | Set-Content -LiteralPath $result -Encoding utf8
'Queue result counts, ordered slot generations, and sampled census values agreed across every benchmark pair.'
