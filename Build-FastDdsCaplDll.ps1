param(
  [string]$VectorSample = 'C:\Users\Public\Documents\Vector\CANoe\Sample Configurations 19.6.18\Programming\CAPLdll',
  [string]$OutputDirectory = (Join-Path $PSScriptRoot 'artifacts\builds'),
  [string]$CMakePrefixPath = '',
  [string]$VcpkgRoot = '',
  [string]$VapiXml = (Join-Path $PSScriptRoot 'schema\VAPI-DDS_0.7.2.xml'),
  [switch]$CoreOnly
)
$ErrorActionPreference = 'Stop'
if (-not $CoreOnly -and -not (Test-Path (Join-Path $VectorSample 'Includes\cdll.h'))) {
  throw "Vector CAPL DLL sample headers not found at $VectorSample"
}
$cmake = Get-Command cmake -ErrorAction SilentlyContinue
if (-not $cmake) { throw 'CMake is required. Install CMake and Visual Studio C++ build tools.' }
$build = Join-Path $PSScriptRoot 'build'
$fallbackSchema = Join-Path $build 'fallback-schema'
if (-not (Test-Path -LiteralPath $VapiXml)) { throw "vAPI DDS XML not found: $VapiXml" }
& py (Join-Path $PSScriptRoot 'Generate-FallbackIdl.py') $VapiXml $fallbackSchema
if ($LASTEXITCODE -ne 0) { throw 'Fallback IDL generation failed.' }
$args = @('-S', $PSScriptRoot, '-B', $build, '-A', 'x64',
  "-DBUILD_CAPL_ADAPTER=$(-not $CoreOnly)")
if (-not $CoreOnly) { $args += "-DVECTOR_CAPLDLL_SDK_DIR=$VectorSample" }
if ($CMakePrefixPath) { $args += "-DCMAKE_PREFIX_PATH=$CMakePrefixPath" }
if ($VcpkgRoot) {
  $toolchain = Join-Path $VcpkgRoot 'scripts\buildsystems\vcpkg.cmake'
  if (-not (Test-Path $toolchain)) { throw "vcpkg toolchain not found: $toolchain" }
  $args += "-DCMAKE_TOOLCHAIN_FILE=$toolchain"
  $args += '-DVCPKG_TARGET_TRIPLET=x64-windows'
}
& $cmake.Source @args
if ($LASTEXITCODE -ne 0) { throw 'CMake configuration failed.' }
& $cmake.Source --build $build --config Release
if ($LASTEXITCODE -ne 0) { throw 'Fast DDS bridge build failed.' }
New-Item -ItemType Directory -Force $OutputDirectory | Out-Null
$products = @('FastDdsBridgeCore.lib', 'FastDdsBridge.lib', 'FastDdsBridge.dll', 'FastDdsBridgeCli.exe', 'FastDdsJsonMap.dll', 'FastDdsJsonMap.lib')
if (-not $CoreOnly) { $products += 'FastDdsCaplDll.dll' }
foreach ($product in $products) {
  $source = Join-Path $build "Release\$product"
  if (-not (Test-Path $source)) { throw "Built product not found: $source" }
  Copy-Item $source -Destination $OutputDirectory -Force
  Write-Host "Built: $(Join-Path $OutputDirectory $product)"
}
Get-ChildItem (Join-Path $build 'Release') -Filter '*.dll' -File |
  Where-Object { $_.Name -notin @('FastDdsBridge.dll', 'FastDdsCaplDll.dll', 'FastDdsJsonMap.dll') } |
  ForEach-Object {
    Copy-Item $_.FullName -Destination $OutputDirectory -Force
    Write-Host "Runtime: $(Join-Path $OutputDirectory $_.Name)"
  }
Copy-Item (Join-Path $PSScriptRoot 'DdsBridge.vcdl') -Destination $OutputDirectory -Force
Copy-Item $fallbackSchema -Destination $OutputDirectory -Recurse -Force
$schemaCheck = Join-Path $OutputDirectory 'FastDdsBridgeCli.exe'
& $schemaCheck --validate-schema SDV_ENERGY_POWER_SYSTEM_BASE_POWERSYSTEMBASE_ACTUAL_POWER_STATE
if ($LASTEXITCODE -ne 0) { throw 'ACTUAL_POWER_STATE fallback schema validation failed.' }
if (-not $CoreOnly) {
  Copy-Item (Join-Path $PSScriptRoot 'FastDdsBridgeNode.can') -Destination $OutputDirectory -Force
  Copy-Item (Join-Path $PSScriptRoot 'FastDdsCaplDll.vmodule') -Destination $OutputDirectory -Force
}
Write-Host 'All built and runtime DLLs are available in the output directory.'
