<#!
.SYNOPSIS
    Muestra la configuracion recomendada de llama-server y permite elegirla
    o modificarla antes de arrancar el servidor.

.DESCRIPTION
    El script escribe exclusivamente lineas NOMBRE=VALOR por su salida
    estandar. build_and_run.bat las convierte en variables de entorno y las
    utiliza al invocar llama-server.
#>
[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)]
    [string]$ModelPath,
    [Parameter(Mandatory = $true)]
    [string]$CurrentCtx,
    [Parameter(Mandatory = $true)]
    [string]$CurrentFlashAttention,
    [Parameter(Mandatory = $true)]
    [string]$CurrentCacheTypeK,
    [Parameter(Mandatory = $true)]
    [string]$CurrentCacheTypeV,
    [Parameter(Mandatory = $true)]
    [string]$CurrentBatch,
    [Parameter(Mandatory = $true)]
    [string]$CurrentUBatch,
    [Parameter(Mandatory = $true)]
    [string]$CurrentParallel,
    [Parameter(Mandatory = $true)]
    [string]$CurrentFit,
    [Parameter(Mandatory = $true)]
    [string]$CurrentTemperature,
    [Parameter(Mandatory = $true)]
    [string]$CurrentTopK,
    [Parameter(Mandatory = $true)]
    [string]$CurrentTopP,
    [Parameter(Mandatory = $true)]
    [string]$CurrentN,
    [switch]$ValidateOnly
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

function Get-FreeVramMiB {
    $nvidiaSmi = Get-Command -Name nvidia-smi -CommandType Application -ErrorAction SilentlyContinue |
        Select-Object -First 1
    if ($null -eq $nvidiaSmi) {
        return 0
    }

    $output = @(& $nvidiaSmi.Source --query-gpu=memory.free --format=csv,noheader,nounits 2>$null)
    $exitCode = $LASTEXITCODE
    if ($exitCode -ne 0) {
        throw "nvidia-smi fallo con el codigo de salida $exitCode."
    }

    $value = $output | Select-Object -First 1
    $number = 0
    if (-not [int]::TryParse(([string]$value).Trim(), [ref]$number)) {
        throw "nvidia-smi devolvio una cantidad de VRAM libre invalida: '$value'."
    }
    return $number
}

function Get-ModelInfo {
    param([string]$Path)

    $item = Get-Item -LiteralPath $Path
    if ($item.PSIsContainer) {
        $models = @(Get-ChildItem -LiteralPath $item.FullName -Filter '*.gguf' -File | Sort-Object Length -Descending)
        if ($models.Count -eq 0) {
            throw "No se encontraron modelos GGUF en '$Path'."
        }
        return [pscustomobject]@{
            Name = "Todos los modelos (referencia: $($models[0].Name))"
            SizeMiB = [math]::Ceiling($models[0].Length / 1MB)
        }
    }
    return [pscustomobject]@{
        Name = $item.Name
        SizeMiB = [math]::Ceiling($item.Length / 1MB)
    }
}

function Get-Recommendation {
    param([int]$FreeVramMiB, [int]$FreeRamMiB, [int]$ModelSizeMiB)

    # El perfil parte de memoria libre, y se reduce para modelos especialmente
    # grandes. --fit sigue habilitado para que llama.cpp limite la carga a la
    # memoria que realmente quede disponible en el momento de iniciarse.
    if ($FreeVramMiB -ge 24576 -and $FreeRamMiB -ge 32768) {
        $level = 3
    } elseif ($FreeVramMiB -ge 12288 -and $FreeRamMiB -ge 16384) {
        $level = 2
    } elseif ($FreeVramMiB -ge 8192 -and $FreeRamMiB -ge 8192) {
        $level = 1
    } elseif ($FreeVramMiB -eq 0 -and $FreeRamMiB -ge 32768) {
        $level = 1
    } else {
        $level = 0
    }

    if ($ModelSizeMiB -gt 16384) {
        $level = [math]::Max(0, $level - 2)
    } elseif ($ModelSizeMiB -gt 8192) {
        $level = [math]::Max(0, $level - 1)
    }

    $profiles = @(
        @{ CTX = '4096';  N = '768';  BATCH = '64';  UBATCH = '32'  },
        @{ CTX = '8192';  N = '1536'; BATCH = '128'; UBATCH = '64'  },
        @{ CTX = '16384'; N = '2048'; BATCH = '256'; UBATCH = '128' },
        @{ CTX = '32768'; N = '4096'; BATCH = '512'; UBATCH = '256' }
    )
    $selectedProfile = $profiles[$level]
    return [ordered]@{
        LLAMA_CTX = $selectedProfile.CTX
        LLAMA_FLASH_ATTN = 'on'
        LLAMA_CACHE_TYPE_K = 'q8_0'
        LLAMA_CACHE_TYPE_V = 'q8_0'
        LLAMA_BATCH = $selectedProfile.BATCH
        LLAMA_UBATCH = $selectedProfile.UBATCH
        LLAMA_PARALLEL = '1'
        LLAMA_FIT = 'on'
        LLAMA_TEMP = '0.6'
        LLAMA_TOP_K = '40'
        LLAMA_TOP_P = '0.90'
        LLAMA_N = $selectedProfile.N
    }
}

function Get-RequestTokenLimit {
    param([int]$FreeVramMiB, [int]$FreeRamMiB)

    # Mantiene el limite dinamico que usaba el lanzador antes del asistente
    # cuando el usuario elige N (conservar la configuracion actual).
    if ($FreeRamMiB -ge 32768 -and $FreeVramMiB -ge 20000) { return '4096' }
    if ($FreeRamMiB -ge 16384 -and $FreeVramMiB -ge 12000) { return '2048' }
    if ($FreeRamMiB -ge 8192 -and $FreeVramMiB -ge 8000) { return '1536' }
    return '768'
}

function Find-ValueIndex {
    param([string[]]$Values, [string]$Value)

    for ($index = 0; $index -lt $Values.Count; $index++) {
        if ($Values[$index] -eq $Value) {
            return $index
        }
    }
    return 0
}

function Write-SelectedConfiguration {
    param(
        [System.Collections.IDictionary]$Selected,
        [string]$Mode,
        [string]$RequestMaxTokens
    )

    foreach ($key in $Selected.Keys) {
        Write-Output ("{0}={1}" -f $key, $Selected[$key])
    }
    Write-Output ("LLAMA_MAX_TOKENS={0}" -f $RequestMaxTokens)
    Write-Output ("LLAMA_CONFIG_MODE={0}" -f $Mode)
}

$model = Get-ModelInfo -Path $ModelPath
$freeVramMiB = Get-FreeVramMiB
$freeRamMiB = [math]::Floor((Get-CimInstance Win32_OperatingSystem).FreePhysicalMemory / 1024)
$recommended = Get-Recommendation -FreeVramMiB $freeVramMiB -FreeRamMiB $freeRamMiB -ModelSizeMiB $model.SizeMiB
$currentRequestMaxTokens = Get-RequestTokenLimit -FreeVramMiB $freeVramMiB -FreeRamMiB $freeRamMiB
$current = [ordered]@{
    LLAMA_CTX = $CurrentCtx
    LLAMA_FLASH_ATTN = $CurrentFlashAttention
    LLAMA_CACHE_TYPE_K = $CurrentCacheTypeK
    LLAMA_CACHE_TYPE_V = $CurrentCacheTypeV
    LLAMA_BATCH = $CurrentBatch
    LLAMA_UBATCH = $CurrentUBatch
    LLAMA_PARALLEL = $CurrentParallel
    LLAMA_FIT = $CurrentFit
    LLAMA_TEMP = $CurrentTemperature
    LLAMA_TOP_K = $CurrentTopK
    LLAMA_TOP_P = $CurrentTopP
    LLAMA_N = $CurrentN
}

if ($ValidateOnly) {
    Write-SelectedConfiguration -Selected $recommended -Mode 'Validacion' -RequestMaxTokens $recommended['LLAMA_N']
    exit 0
}

Add-Type -AssemblyName System.Windows.Forms
Add-Type -AssemblyName System.Drawing
[System.Windows.Forms.Application]::EnableVisualStyles()

$rows = @(
    [pscustomobject]@{ Key = 'LLAMA_CTX';          Label = 'Contexto';                  Values = @('2048', '4096', '8192', '16384', '32768', '65536', '131072') },
    [pscustomobject]@{ Key = 'LLAMA_N';            Label = 'Tokens max. por respuesta'; Values = @('256', '512', '768', '1024', '1536', '2048', '4096', '8192') },
    [pscustomobject]@{ Key = 'LLAMA_BATCH';        Label = 'Batch';                     Values = @('32', '64', '128', '256', '512', '1024') },
    [pscustomobject]@{ Key = 'LLAMA_UBATCH';       Label = 'Micro-batch';               Values = @('16', '32', '64', '128', '256', '512') },
    [pscustomobject]@{ Key = 'LLAMA_PARALLEL';     Label = 'Solicitudes paralelas';     Values = @('1', '2', '3', '4') },
    [pscustomobject]@{ Key = 'LLAMA_FLASH_ATTN';   Label = 'Flash Attention';           Values = @('off', 'on') },
    [pscustomobject]@{ Key = 'LLAMA_CACHE_TYPE_K'; Label = 'Cache K';                   Values = @('f16', 'q8_0', 'q4_0') },
    [pscustomobject]@{ Key = 'LLAMA_CACHE_TYPE_V'; Label = 'Cache V';                   Values = @('f16', 'q8_0', 'q4_0') },
    [pscustomobject]@{ Key = 'LLAMA_FIT';          Label = 'Ajustar a memoria (--fit)'; Values = @('off', 'on') },
    [pscustomobject]@{ Key = 'LLAMA_TEMP';         Label = 'Temperatura';               Values = @('0.0', '0.1', '0.2', '0.3', '0.4', '0.5', '0.6', '0.7', '0.8', '0.9', '1.0', '1.1', '1.2', '1.3', '1.4', '1.5') },
    [pscustomobject]@{ Key = 'LLAMA_TOP_K';        Label = 'Top K';                     Values = @('0', '10', '20', '40', '60', '80', '100') },
    [pscustomobject]@{ Key = 'LLAMA_TOP_P';        Label = 'Top P';                     Values = @('0.50', '0.60', '0.70', '0.80', '0.85', '0.90', '0.95', '1.00') }
)

$form = New-Object System.Windows.Forms.Form
$form.Text = 'Configuracion de llama-server'
$form.StartPosition = 'CenterScreen'
$form.ClientSize = New-Object System.Drawing.Size(1020, 690)
$form.MinimumSize = New-Object System.Drawing.Size(900, 620)
$form.KeyPreview = $true
$form.Font = New-Object System.Drawing.Font('Segoe UI', 9)

$title = New-Object System.Windows.Forms.Label
$title.AutoSize = $true
$title.Location = New-Object System.Drawing.Point(20, 16)
$title.Font = New-Object System.Drawing.Font('Segoe UI Semibold', 13)
$title.Text = 'Configuracion recomendada antes de iniciar llama-server'
[void]$form.Controls.Add($title)

$vramText = if ($freeVramMiB -gt 0) { "$freeVramMiB MiB libres" } else { 'No detectada / no disponible' }
$details = New-Object System.Windows.Forms.Label
$details.AutoSize = $true
$details.Location = New-Object System.Drawing.Point(22, 48)
$details.Text = "Modelo: $($model.Name)  |  Tamano: $($model.SizeMiB) MiB  |  VRAM: $vramText  |  RAM libre: $freeRamMiB MiB"
[void]$form.Controls.Add($details)

$help = New-Object System.Windows.Forms.Label
$help.AutoSize = $true
$help.Location = New-Object System.Drawing.Point(22, 73)
$help.ForeColor = [System.Drawing.Color]::FromArgb(70, 70, 70)
$help.Text = 'Pulsa S para aplicar la recomendacion, N para conservar los valores actuales o C para desbloquear y ajustar los controles.'
[void]$form.Controls.Add($help)

$table = New-Object System.Windows.Forms.TableLayoutPanel
$table.Location = New-Object System.Drawing.Point(20, 106)
$table.Size = New-Object System.Drawing.Size(980, 430)
$table.Anchor = [System.Windows.Forms.AnchorStyles]'Top,Left,Right,Bottom'
$table.ColumnCount = 4
$table.RowCount = $rows.Count + 1
$table.CellBorderStyle = [System.Windows.Forms.TableLayoutPanelCellBorderStyle]::Single
[void]$table.ColumnStyles.Add((New-Object System.Windows.Forms.ColumnStyle([System.Windows.Forms.SizeType]::Absolute, 255)))
[void]$table.ColumnStyles.Add((New-Object System.Windows.Forms.ColumnStyle([System.Windows.Forms.SizeType]::Absolute, 145)))
[void]$table.ColumnStyles.Add((New-Object System.Windows.Forms.ColumnStyle([System.Windows.Forms.SizeType]::Percent, 100)))
[void]$table.ColumnStyles.Add((New-Object System.Windows.Forms.ColumnStyle([System.Windows.Forms.SizeType]::Absolute, 95)))
[void]$table.RowStyles.Add((New-Object System.Windows.Forms.RowStyle([System.Windows.Forms.SizeType]::Absolute, 30)))

foreach ($header in @('Parametro', 'Recomendado', 'Ajuste manual', 'Valor')) {
    $label = New-Object System.Windows.Forms.Label
    $label.Text = $header
    $label.Dock = 'Fill'
    $label.TextAlign = 'MiddleCenter'
    $label.Font = New-Object System.Drawing.Font('Segoe UI Semibold', 9)
    $label.BackColor = [System.Drawing.Color]::FromArgb(235, 241, 250)
    [void]$table.Controls.Add($label, $table.Controls.Count, 0)
}

$sliders = @{}
for ($rowIndex = 0; $rowIndex -lt $rows.Count; $rowIndex++) {
    $definition = $rows[$rowIndex]
    [void]$table.RowStyles.Add((New-Object System.Windows.Forms.RowStyle([System.Windows.Forms.SizeType]::Absolute, 32)))

    $nameLabel = New-Object System.Windows.Forms.Label
    $nameLabel.Text = $definition.Label
    $nameLabel.Dock = 'Fill'
    $nameLabel.Padding = New-Object System.Windows.Forms.Padding(8, 0, 4, 0)
    $nameLabel.TextAlign = 'MiddleLeft'
    [void]$table.Controls.Add($nameLabel, 0, $rowIndex + 1)

    $recommendedLabel = New-Object System.Windows.Forms.Label
    $recommendedLabel.Text = [string]$recommended[$definition.Key]
    $recommendedLabel.Dock = 'Fill'
    $recommendedLabel.TextAlign = 'MiddleCenter'
    $recommendedLabel.ForeColor = [System.Drawing.Color]::FromArgb(0, 90, 160)
    [void]$table.Controls.Add($recommendedLabel, 1, $rowIndex + 1)

    $selectedLabel = New-Object System.Windows.Forms.Label
    $selectedLabel.Dock = 'Fill'
    $selectedLabel.TextAlign = 'MiddleCenter'
    $selectedLabel.Font = New-Object System.Drawing.Font('Consolas', 9)

    $slider = New-Object System.Windows.Forms.TrackBar
    $slider.Dock = 'Fill'
    $slider.Minimum = 0
    $slider.Maximum = $definition.Values.Count - 1
    $slider.TickStyle = [System.Windows.Forms.TickStyle]::None
    $slider.SmallChange = 1
    $slider.LargeChange = 1
    $slider.Value = Find-ValueIndex -Values $definition.Values -Value ([string]$recommended[$definition.Key])
    $slider.Enabled = $false
    $slider.Tag = [pscustomobject]@{ Values = $definition.Values; Label = $selectedLabel }
    $slider.Add_ValueChanged({
        $trackBar = $args[0]
        $trackBar.Tag.Label.Text = [string]$trackBar.Tag.Values[$trackBar.Value]
    })
    $selectedLabel.Text = [string]$definition.Values[$slider.Value]
    $sliders[$definition.Key] = $slider

    [void]$table.Controls.Add($slider, 2, $rowIndex + 1)
    [void]$table.Controls.Add($selectedLabel, 3, $rowIndex + 1)
}
[void]$form.Controls.Add($table)

$status = New-Object System.Windows.Forms.Label
$status.AutoSize = $true
$status.Location = New-Object System.Drawing.Point(22, 556)
$status.Anchor = [System.Windows.Forms.AnchorStyles]'Left,Bottom'
$status.ForeColor = [System.Drawing.Color]::FromArgb(80, 80, 80)
$status.Text = 'La tabla muestra el perfil recomendado. Los controles se activan al pulsar C.'
[void]$form.Controls.Add($status)

$buttonRecommended = New-Object System.Windows.Forms.Button
$buttonRecommended.Text = 'S  Aplicar recomendacion'
$buttonRecommended.Location = New-Object System.Drawing.Point(20, 590)
$buttonRecommended.Size = New-Object System.Drawing.Size(210, 40)
$buttonRecommended.Anchor = [System.Windows.Forms.AnchorStyles]'Left,Bottom'
[void]$form.Controls.Add($buttonRecommended)

$buttonCurrent = New-Object System.Windows.Forms.Button
$buttonCurrent.Text = 'N  Conservar actual'
$buttonCurrent.Location = New-Object System.Drawing.Point(240, 590)
$buttonCurrent.Size = New-Object System.Drawing.Size(180, 40)
$buttonCurrent.Anchor = [System.Windows.Forms.AnchorStyles]'Left,Bottom'
[void]$form.Controls.Add($buttonCurrent)

$buttonCustom = New-Object System.Windows.Forms.Button
$buttonCustom.Text = 'C  Configurar manualmente'
$buttonCustom.Location = New-Object System.Drawing.Point(430, 590)
$buttonCustom.Size = New-Object System.Drawing.Size(220, 40)
$buttonCustom.Anchor = [System.Windows.Forms.AnchorStyles]'Left,Bottom'
[void]$form.Controls.Add($buttonCustom)

$buttonApplyManual = New-Object System.Windows.Forms.Button
$buttonApplyManual.Text = 'S  Aplicar ajustes manuales'
$buttonApplyManual.Location = New-Object System.Drawing.Point(660, 590)
$buttonApplyManual.Size = New-Object System.Drawing.Size(220, 40)
$buttonApplyManual.Anchor = [System.Windows.Forms.AnchorStyles]'Left,Bottom'
$buttonApplyManual.Enabled = $false
[void]$form.Controls.Add($buttonApplyManual)

$selection = $null
$manualMode = $false

$selectRecommended = {
    $script:selection = [ordered]@{}
    foreach ($key in $recommended.Keys) { $script:selection[$key] = [string]$recommended[$key] }
    $form.Tag = 'Recomendada (S)'
    $form.Close()
}
$selectCurrent = {
    $script:selection = [ordered]@{}
    foreach ($key in $current.Keys) { $script:selection[$key] = [string]$current[$key] }
    $form.Tag = 'Actual (N)'
    $form.Close()
}
$enableManual = {
    $script:manualMode = $true
    foreach ($slider in $sliders.Values) { $slider.Enabled = $true }
    $buttonApplyManual.Enabled = $true
    $buttonRecommended.Enabled = $false
    $buttonCurrent.Enabled = $false
    $buttonCustom.Enabled = $false
    $status.ForeColor = [System.Drawing.Color]::FromArgb(0, 90, 160)
    $status.Text = 'Modo manual: ajusta las barras deslizantes y pulsa S o "Aplicar ajustes manuales".'
    $sliders['LLAMA_CTX'].Focus()
}
$applyManual = {
    $script:selection = [ordered]@{}
    foreach ($definition in $rows) {
        $slider = $sliders[$definition.Key]
        $script:selection[$definition.Key] = [string]$definition.Values[$slider.Value]
    }
    $form.Tag = 'Manual (C)'
    $form.Close()
}

$buttonRecommended.Add_Click($selectRecommended)
$buttonCurrent.Add_Click($selectCurrent)
$buttonCustom.Add_Click($enableManual)
$buttonApplyManual.Add_Click($applyManual)
$form.Add_KeyDown({
    $keyEvent = $args[1]
    switch ($keyEvent.KeyCode) {
        'S' {
            if ($script:manualMode) { & $applyManual } else { & $selectRecommended }
            $keyEvent.SuppressKeyPress = $true
        }
        'N' {
            if (-not $script:manualMode) { & $selectCurrent; $keyEvent.SuppressKeyPress = $true }
        }
        'C' {
            if (-not $script:manualMode) { & $enableManual; $keyEvent.SuppressKeyPress = $true }
        }
    }
})
$form.Add_FormClosing({
    param($closingForm)
    if ($null -eq $script:selection) {
        $script:selection = [ordered]@{}
        foreach ($key in $current.Keys) { $script:selection[$key] = [string]$current[$key] }
        $closingForm.Tag = 'Actual (N)'
    }
})

[void]$form.ShowDialog()
$selectedMode = [string]$form.Tag
$requestMaxTokens = if ($selectedMode -eq 'Actual (N)') { $currentRequestMaxTokens } else { [string]$selection['LLAMA_N'] }
Write-SelectedConfiguration -Selected $selection -Mode $selectedMode -RequestMaxTokens $requestMaxTokens
