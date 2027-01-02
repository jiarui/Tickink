# 在 1 万篇的知识库上量性能指标：冷启动、重扫、列表、保存、看板首屏的后端成本、追溯。只用 PowerShell 自带的 cmdlet。
#
# 用法：
#   powershell -ExecutionPolicy Bypass -File tools/measure-bench.ps1 `
#       -Exe build/windows-release/src/host/tickink.exe `
#       -Library "C:\Users\admin\AppData\Local\Temp\tickink-10k" -Port 7589
#
# 生成库之后先把文件读一遍预热（Windows 杀毒首扫）：
#   python -c "import pathlib,sys; [p.read_bytes() for p in pathlib.Path(sys.argv[1]).rglob('*.md')]" "<Library>"
# 等 2.5 秒越过修改时间窗口，再用 Release 构建测。
# 量之前还要确认杀毒引擎（任务管理器里的 MsMpEng）是闲的：它忙的时候冷启动
# 会到一分钟以上，各项都偏高，那一轮不能作数。
#
# 结果默认写到仓库的 build/bench-results.json（不入库）。要更新入库的那一份，
# 显式写 -OutFile tools/bench-results.json，并把新数字抄进 docs。

param(
    [Parameter(Mandatory = $true)][string]$Exe,
    [Parameter(Mandatory = $true)][string]$Library,
    [int]$Port = 7589,
    [int]$Rounds = 3,
    [int]$Docs = 10000,
    [string]$OutFile = ''
)

$ErrorActionPreference = 'Stop'
$base = "http://127.0.0.1:$Port"
$exePath = (Resolve-Path $Exe).Path
$libPath = (Resolve-Path $Library).Path

# 构建树的缓存里 CMAKE_CXX_FLAGS* 为空时，CMake 每次重新配置都照用，不补回默认值，Release 等于没开优化，
# 各项慢一倍上下，构建时却没有任何提示（本地的 build/windows-release 有八天就是这样）。exe 所在的构建树里
# build.ninja 的 FLAGS 没有 /O2 就不量。
$tree = Split-Path $exePath -Parent
$ninja = ''
for ($i = 0; $i -lt 6 -and $tree; $i++) {
    $candidate = Join-Path $tree 'build.ninja'
    if (Test-Path -LiteralPath $candidate) { $ninja = $candidate; break }
    $tree = Split-Path $tree -Parent
}
if ($ninja -ne '' -and -not (Select-String -LiteralPath $ninja -Pattern '^\s*FLAGS = .*/O2' -Quiet)) {
    throw "$ninja compiles without /O2. Measure a Release build; if this is a Release tree, its cache lost the compiler flags: delete CMakeCache.txt and CMakeFiles there and configure it again with its preset"
}

function Invoke-Json {
    param([string]$Uri, [string]$Method = 'Get', [string]$Body = '', [string]$ContentType = 'application/json')
    if ($Body -ne '') {
        return Invoke-RestMethod -Uri $Uri -Method $Method -Body $Body -ContentType $ContentType -TimeoutSec 10
    }
    return Invoke-RestMethod -Uri $Uri -Method $Method -TimeoutSec 10
}

function Invoke-Query {
    param([string]$Body)
    return Invoke-Json -Uri "$base/api/query" -Method Post -Body $Body
}

function Measure-Ms {
    param([scriptblock]$Action)
    $watch = [System.Diagnostics.Stopwatch]::StartNew()
    & $Action | Out-Null
    $watch.Stop()
    return [math]::Round($watch.Elapsed.TotalMilliseconds, 1)
}

$results = [ordered]@{}

# 1. 冷启动到可用：进程启动到 /api/ping 第一次 200。
$occupied = Get-NetTCPConnection -LocalPort $Port -State Listen -ErrorAction SilentlyContinue
if ($occupied) { throw "port $Port is already in use; stop that server first" }

Write-Host "  starting server on port $Port..."
$process = Start-Process -FilePath $exePath -ArgumentList @('browser', $libPath, '--port', "$Port", '--no-open') -PassThru
$watch = [System.Diagnostics.Stopwatch]::StartNew()
$ready = $false
for ($i = 0; $i -lt 100; $i++) {
    if ($process.HasExited) { throw "server exited early with code $($process.ExitCode)" }
    try {
        $ping = Invoke-Json -Uri "$base/api/ping"
        # 只认应答里带着版本号。接口的主版本升过（1 到 2），写死数字的话升级之后脚本认不出就绪，
        # 等满一百次报“没就绪”，起好的服务也停不掉。
        if ($null -ne $ping.api) { $ready = $true; break }
    } catch { Start-Sleep -Milliseconds 100 }
}
$watch.Stop()
if (-not $ready) { throw "server did not become ready on port $Port" }
Write-Host "  server ready in $($watch.ElapsedMilliseconds)ms; measuring..."
$results['cold_start_ms'] = [math]::Round($watch.Elapsed.TotalMilliseconds, 1)
$process.Refresh()
$results['working_set_mb'] = [math]::Round($process.WorkingSet64 / 1MB, 1)

# 文件刚写完时重扫要逐个比对哈希，先越过 2 秒窗口。
Start-Sleep -Milliseconds 2500

# 2. 一次全量重扫（文件都没变）：两次 refresh=1 之间取第二次的耗时。
Write-Host "  measuring rescan..."
Invoke-Json -Uri "$base/api/library?refresh=1" | Out-Null
Start-Sleep -Milliseconds 2500
$results['rescan_ms'] = Measure-Ms { Invoke-Json -Uri "$base/api/library?refresh=1" }

# 3. 列表请求。
Write-Host "  measuring list..."
$list = @()
for ($i = 0; $i -lt $Rounds; $i++) { $list += Measure-Ms { Invoke-Query '{"scope":{"collection":"tasks"},"pageSize":50}' } }
$results['list_ms'] = [math]::Round(($list | Measure-Object -Average).Average, 1)

# 4. 一次 PATCH：改一个字段，从发出到 200。每次用响应里最新的 rev。
Write-Host "  finding a document to patch..."
$found = Invoke-Query '{"scope":{"collection":"tasks"},"pageSize":1}' 
if ($found.items.Count -eq 0) { throw "library has no documents" }
$docId = $found.items[0].id
$rev = $found.items[0].rev
$patchTimes = @()
for ($i = 0; $i -lt $Rounds; $i++) {
    $payload = @{ rev = $rev; fields = @{ priority = @('low','medium','high','urgent')[$i % 4] } } | ConvertTo-Json -Compress
    $before = [System.Diagnostics.Stopwatch]::StartNew()
    $saved = Invoke-Json -Uri "$base/api/doc?id=$docId" -Method Patch -Body $payload
    $before.Stop()
    $patchTimes += [math]::Round($before.Elapsed.TotalMilliseconds, 1)
    $rev = $saved.rev
}
$results['patch_ms'] = [math]::Round(($patchTimes | Measure-Object -Average).Average, 1)

# 5. 看板首屏的后端成本：3 个列查询 + 1 次聚合。浏览器首屏在无桌面环境的 CI 里量不了，
#    这里量它的后端部分，前端渲染另记。
Write-Host "  measuring board backend..."
$boardTimes = @()
for ($i = 0; $i -lt $Rounds; $i++) {
    $total = 0.0
    foreach ($state in @('todo','doing','done')) {
        $total += Measure-Ms { Invoke-Query ('{"scope":{"collection":"tasks"},"conditions":[{"op":"in","field":"state","values":["' + $state + '"]}],"pageSize":50}') }
    }
    $total += Measure-Ms { Invoke-Query '{"scope":{"collection":"tasks"},"groupBy":[]}' }
    $boardTimes += [math]::Round($total, 1)
}
$results['board_backend_ms'] = [math]::Round(($boardTimes | Measure-Object -Average).Average, 1)

# 6. 追溯的几项，都是读的时候现算、不建索引。单篇追溯量上面改过的那一篇；整条关系是任务的依赖，
#    响应里带每个被依赖方的持有方编号；带分布是再加 by=state；正文链接是 @links 关系，只要断链是 missingOnly=1；
#    反向链接是 @links 上的反向展开当筛选的列表。引擎不出没被指向的清单、不找环，这两项没有可量的了。
#    和其他项一样经过 Invoke-RestMethod，所以含 PowerShell 解析 JSON 的时间：整条关系的响应有 100 到 300 KB，
#    这部分比引擎算的还多。要看引擎自己的耗时，用 curl 取十几次的最小值。
Write-Host "  measuring trace..."
$traceTimes = @()
$traceBody = '{"scope":{"all":true},"expand":[{"relation":"*","direction":"both","target":["' + $docId + '"]}],"groupBy":["relation","collection"],"fields":"compact","pageSize":50}'
for ($i = 0; $i -lt $Rounds; $i++) { $traceTimes += Measure-Ms { Invoke-Query $traceBody } }
$results['trace_doc_ms'] = [math]::Round(($traceTimes | Measure-Object -Average).Average, 1)

$relationTimes = @()
for ($i = 0; $i -lt $Rounds; $i++) { $relationTimes += Measure-Ms { Invoke-Query '{"scope":{"all":true},"expand":[{"relation":"task.depends"}],"groupBy":["target"],"fields":"ids"}' } }
$results['trace_relation_ms'] = [math]::Round(($relationTimes | Measure-Object -Average).Average, 1)

$byTimes = @()
for ($i = 0; $i -lt $Rounds; $i++) { $byTimes += Measure-Ms { Invoke-Query '{"scope":{"all":true},"expand":[{"relation":"task.depends","by":"state"}],"groupBy":["target"],"fields":"ids"}' } }
$results['trace_relation_by_ms'] = [math]::Round(($byTimes | Measure-Object -Average).Average, 1)

$linkTimes = @()
for ($i = 0; $i -lt $Rounds; $i++) { $linkTimes += Measure-Ms { Invoke-Query '{"scope":{"all":true},"expand":[{"relation":"task.@links"}],"groupBy":["target"],"fields":"ids"}' } }
$results['trace_links_ms'] = [math]::Round(($linkTimes | Measure-Object -Average).Average, 1)

$missingTimes = @()
for ($i = 0; $i -lt $Rounds; $i++) { $missingTimes += Measure-Ms { Invoke-Query '{"scope":{"all":true},"expand":[{"relation":"task.@links","missingOnly":true}],"groupBy":["target"],"fields":"ids"}' } }
$results['trace_missing_ms'] = [math]::Round(($missingTimes | Measure-Object -Average).Average, 1)

$backlinkTimes = @()
$backlinkBody = '{"scope":{"all":true},"expand":[{"relation":"@links","direction":"reverse","target":["' + $docId + '"]}],"sort":["id"]}'
for ($i = 0; $i -lt $Rounds; $i++) { $backlinkTimes += Measure-Ms { Invoke-Query $backlinkBody } }
$results['backlinks_ms'] = [math]::Round(($backlinkTimes | Measure-Object -Average).Average, 1)

# 7. 投影和编号集查询：语义层每轮取一次投影（这里是 PowerShell 口径，几 MB 的 JSON 解析比引擎生成还慢）；
#    列表上的语义条件由界面算成 ids 走 POST 查询，这里拿第一页的编号当集合。
#    完整的链路（拉取、解析、切片比对、保存循环、页行徽章）以 Node 的 tools/measure-semantic-bench.mjs 为准。
Write-Host "  measuring projection and id-set queries..."
$projectionBody = '{"scope":{"types":["task","criterion"]},"fields":{"task":["state","priority","milestone","depends","project"],"criterion":["milestone","condition"]},"expand":[{"relation":"task.milestone"},{"relation":"task.depends"},{"relation":"task.project"},{"relation":"criterion.milestone"}]}'
$projectionTimes = @()
for ($i = 0; $i -lt $Rounds; $i++) { $projectionTimes += Measure-Ms { Invoke-Query $projectionBody } }
$results['projection_ms'] = [math]::Round(($projectionTimes | Measure-Object -Average).Average, 1)

$firstPage = Invoke-Query '{"scope":{"collection":"tasks"},"pageSize":50}'
$idSet = @($firstPage.items | ForEach-Object { $_.id })
$idBody = @{ scope = @{ collection = 'tasks' }; ids = $idSet; page = 1; pageSize = 50 } | ConvertTo-Json -Compress -Depth 5
$idTimes = @()
for ($i = 0; $i -lt $Rounds; $i++) { $idTimes += Measure-Ms { Invoke-Query $idBody } }
$results['query_ids_ms'] = [math]::Round(($idTimes | Measure-Object -Average).Average, 1)

# 收尾：停掉服务。browser 命令可能把监听交给子进程，所以按端口再清一次。
try {
    Stop-Process -Id $process.Id -Force -ErrorAction SilentlyContinue
    $listeners = @(Get-NetTCPConnection -LocalPort $Port -State Listen -ErrorAction SilentlyContinue)
    foreach ($listener in $listeners) { Stop-Process -Id $listener.OwningProcess -Force -ErrorAction SilentlyContinue }
} catch {}

Write-Host "--- performance ($Docs docs) ---"
foreach ($key in $results.Keys) { Write-Host ("{0,-20} {1}" -f $key, $results[$key]) }
if ($OutFile -eq '') { $OutFile = Join-Path (Split-Path $PSScriptRoot -Parent) 'build/bench-results.json' }
New-Item -ItemType Directory -Force -Path (Split-Path $OutFile -Parent) | Out-Null
$results | ConvertTo-Json | Out-File -FilePath $OutFile -Encoding utf8
Write-Host "saved: $OutFile"
