param(
    [string]$RepositoryRoot = (Split-Path -Parent (Split-Path -Parent $PSScriptRoot)),
    [string]$InventoryExecutable = 'Project-Dillen/build-render/tests/Debug/native_corpus_inventory.exe',
    [string]$OutputDirectory = 'Project-Dillen/build-render/event_localisation_audit',
    [string]$LoadOrderFile = 'Dillen-Game/localisation/load_order.tsv'
)

$ErrorActionPreference = 'Stop'
$root = (Resolve-Path -LiteralPath $RepositoryRoot).Path
$output = [IO.Path]::GetFullPath((Join-Path $root $OutputDirectory))
if (-not $output.StartsWith($root + [IO.Path]::DirectorySeparatorChar, [StringComparison]::OrdinalIgnoreCase)) {
    throw 'Audit output must remain within the repository'
}
$null = [IO.Directory]::CreateDirectory($output)
$executable = Join-Path $root $InventoryExecutable
$utf8 = New-Object Text.UTF8Encoding($false, $true)
$gbk = [Text.Encoding]::GetEncoding(936, [Text.EncoderFallback]::ExceptionFallback, [Text.DecoderFallback]::ExceptionFallback)
$latin = [Text.Encoding]::GetEncoding(28591)
$localisationDirectory = Join-Path $root 'Dillen-Game/localisation'
$orderedFiles = New-Object 'Collections.Generic.List[IO.FileInfo]'
$declaredEncodings = New-Object 'Collections.Generic.Dictionary[string,string]' ([StringComparer]::Ordinal)
$declaredFiles = New-Object 'Collections.Generic.HashSet[string]' ([StringComparer]::Ordinal)
$unlistedFiles = New-Object 'Collections.Generic.HashSet[string]' ([StringComparer]::Ordinal)
foreach ($file in Get-ChildItem -LiteralPath $localisationDirectory -Filter '*.csv' -File) { $null = $unlistedFiles.Add($file.Name) }
foreach ($entry in Import-Csv -Encoding UTF8 -Delimiter "`t" -LiteralPath (Join-Path $root $LoadOrderFile)) {
    if ([string]::IsNullOrWhiteSpace($entry.File) -or [IO.Path]::GetFileName($entry.File) -cne $entry.File) {
        throw 'Invalid localisation load-order declaration'
    }
    if (-not $declaredFiles.Add($entry.File)) { throw "CSV file is declared more than once in load order: $($entry.File)" }
    if ($entry.Encoding -cnotin @('UTF-8', 'GBK')) { throw "CSV source requires an explicit supported encoding: $($entry.File)" }
    $declaredEncodings.Add($entry.File, $entry.Encoding)
    $file = Get-Item -LiteralPath (Join-Path $localisationDirectory $entry.File)
    if ($file -isnot [IO.FileInfo] -or $file.Extension -ine '.csv') { throw "Declared localisation source is not a CSV file: $($entry.File)" }
    $orderedFiles.Add($file)
    $null = $unlistedFiles.Remove($file.Name)
}
if ($unlistedFiles.Count -gt 0) { throw "CSV sources require explicit load-order entries: $([string[]]$unlistedFiles -join ', ')" }
$csv = New-Object 'Collections.Generic.Dictionary[string,object]' ([StringComparer]::Ordinal)
$allRows = New-Object 'Collections.Generic.Dictionary[string,object]' ([StringComparer]::Ordinal)
$files = New-Object 'Collections.Generic.List[object]'
$encodingErrors = New-Object 'Collections.Generic.List[object]'
$references = New-Object 'Collections.Generic.List[object]'
$sources = New-Object 'Collections.Generic.List[object]'
$disabled = New-Object 'Collections.Generic.List[object]'
$exclusions = New-Object 'Collections.Generic.HashSet[string]' ([StringComparer]::Ordinal)
$unmatchedExclusions = New-Object 'Collections.Generic.HashSet[string]' ([StringComparer]::Ordinal)
$exclusionPath = Join-Path $root 'Dillen-Game/localisation/excluded_entries.tsv'
if (Test-Path -LiteralPath $exclusionPath) {
    foreach ($entry in Import-Csv -Encoding UTF8 -Delimiter "`t" -LiteralPath $exclusionPath) {
        if ([string]::IsNullOrWhiteSpace($entry.File) -or [string]::IsNullOrWhiteSpace($entry.Key) -or
            [IO.Path]::GetFileName($entry.File) -cne $entry.File) { throw 'Invalid localisation exclusion declaration' }
        $identifier = "$($entry.File):$($entry.Key)"
        $null = $exclusions.Add($identifier)
        $null = $unmatchedExclusions.Add($identifier)
    }
}

Push-Location $root
try {
    foreach ($field in @('title', 'desc', 'name')) {
        $arguments = @('--binding-prefix', 'game.events', '--all', '--hex-data')
        if ($field -eq 'name') { $arguments += @('--choice-data-field', 'name') }
        else { $arguments += @('--data-field', $field) }
        $lines = @(& $executable @arguments)
        if ($LASTEXITCODE -ne 0) { throw "Native inventory failed for $field" }
        [IO.File]::WriteAllLines((Join-Path $output "$field.tsv"), [string[]]$lines, $utf8)
        if ($field -eq 'title') {
            foreach ($line in $lines) {
                $cells = $line.Split([char]9)
                if ($cells[0] -in @('documents', 'interactions', 'recovered_files', 'recovery')) {
                    $sources.Add([pscustomobject]@{Kind=$cells[0]; Value=($cells[1..($cells.Length-1)] -join "`t")})
                }
            }
        }
        foreach ($line in $lines) {
            if (-not $line.StartsWith("data_value`t", [StringComparison]::Ordinal)) { continue }
            $cells = $line.Split([char]9)
            if ($cells.Length -ne 5) { throw 'Inventory scalar cannot be represented by the audit TSV' }
            $hex = $cells[2]
            if ($hex.Length % 2 -ne 0 -or $hex -match '[^0-9a-f]') { throw 'Malformed inventory byte encoding' }
            $rawValue = New-Object byte[] ($hex.Length / 2)
            for ($index = 0; $index -lt $rawValue.Length; ++$index) {
                $rawValue[$index] = [Convert]::ToByte($hex.Substring($index*2, 2), 16)
            }
            $value = $null
            $valueEncoding = 'UTF8-valid'
            try { $value = $utf8.GetString($rawValue) }
            catch {
                $valueEncoding = 'GBK-valid-audit-candidate'
                try { $value = $gbk.GetString($rawValue) }
                catch { $valueEncoding = 'undecodable'; $value = 'raw-bytes:' + $hex }
            }
            $references.Add([pscustomobject]@{Role=$cells[1]; Key=$value; Count=[int]$cells[3]; Source=$cells[4]; Encoding=$valueEncoding})
        }
    }

    foreach ($file in $orderedFiles) {
        $bytes = [IO.File]::ReadAllBytes($file.FullName)
        $validUtf8 = $true
        $validGbk = $true
        try { $null = $utf8.GetString($bytes) } catch { $validUtf8 = $false }
        try { $null = $gbk.GetString($bytes) } catch { $validGbk = $false }
        $candidate = if ($declaredEncodings[$file.Name] -ceq 'UTF-8') { $utf8 } else { $gbk }
        $rawLines = [regex]::Split($latin.GetString($bytes), '\r\n|\n|\r')
        $rowCount = 0
        $otherColumns = 0
        $widths = @{}
        for ($index = 0; $index -lt $rawLines.Length; ++$index) {
            $cells = $rawLines[$index].Split([char]';')
            $key = $cells[0]
            if ($cells.Length -lt 2 -or [string]::IsNullOrWhiteSpace($key) -or $key.TrimStart().StartsWith('#') -or
                $key -in @('xxxx', 'CODE', 'Tag')) { continue }
            if ($key -match '[^\x00-\x7F]') {
                $encodingErrors.Add([pscustomobject]@{File=$file.Name; Line=$index+1; Issue='non-ASCII key requires an explicit encoding declaration'})
                continue
            }
            $text = $null
            try { $text = $candidate.GetString($latin.GetBytes($cells[1])) }
            catch {
                $encodingErrors.Add([pscustomobject]@{File=$file.Name; Line=$index+1; Issue='second cell does not strictly decode under the audit candidate encoding'})
            }
            $row = [pscustomobject]@{File=$file.Name; Line=$index+1; Text=$text; Raw=$cells[1]; Columns=$cells.Length;
                AuditEncoding=$declaredEncodings[$file.Name]}
            if (-not $allRows.ContainsKey($key)) { $allRows.Add($key, (New-Object 'Collections.Generic.List[object]')) }
            $allRows[$key].Add($row)
            $identifier = "$($file.Name):$key"
            if ($exclusions.Contains($identifier)) {
                $disabled.Add([pscustomobject]@{Key=$key; CsvSource="Dillen-Game/localisation/$($row.File):$($row.Line)";
                    AuditEncoding=$row.AuditEncoding; Text=$row.Text})
                $null = $unmatchedExclusions.Remove($identifier)
            }
            else {
                if (-not $csv.ContainsKey($key)) { $csv.Add($key, (New-Object 'Collections.Generic.List[object]')) }
                $csv[$key].Add($row)
            }
            ++$rowCount
            $widths[$cells.Length] += 1
            for ($column = 2; $column -lt $cells.Length; ++$column) {
                if (-not [string]::IsNullOrWhiteSpace($cells[$column]) -and $cells[$column] -notin @('x', 'X')) {
                    ++$otherColumns
                    break
                }
            }
        }
        $files.Add([pscustomobject]@{File=$file.Name; Bytes=$bytes.Length; Utf8Valid=$validUtf8; GbkValid=$validGbk;
            Rows=$rowCount; OtherPopulatedColumns=$otherColumns; ColumnCounts=($widths.Keys | Sort-Object | ForEach-Object {"$($_):$($widths[$_])"}) -join ','})
    }

    if ($unmatchedExclusions.Count -gt 0) { throw "Localisation exclusions have no matching source rows: $([string[]]$unmatchedExclusions -join ', ')" }
    $resolutions = New-Object 'Collections.Generic.Dictionary[string,object]' ([StringComparer]::Ordinal)
    foreach ($pair in $csv.GetEnumerator()) {
        $selected = $pair.Value[$pair.Value.Count - 1]
        $status = if ($null -eq $selected.Text) { 'encoding_error' }
            elseif ([string]::IsNullOrWhiteSpace($selected.Text)) { 'empty_translation' }
            elseif ($pair.Value.Count -gt 1) { 'resolved_duplicate' } else { 'found' }
        $resolutions.Add($pair.Key, [pscustomobject]@{Selected=$selected; Status=$status})
    }
    $coverage = New-Object 'Collections.Generic.List[object]'
    $dynamic = New-Object 'Collections.Generic.List[object]'
    foreach ($reference in $references) {
        $status = 'missing'
        $locations = ''
        $selectedSource = ''
        $resolvedText = $null
        $tokens = New-Object 'Collections.Generic.HashSet[string]' ([StringComparer]::Ordinal)
        if ($reference.Key.Length -eq 0) { $status = 'empty_reference' }
        elseif ($csv.ContainsKey($reference.Key)) {
            $rows = $csv[$reference.Key]
            $locations = ($rows | ForEach-Object {"$($_.File):$($_.Line)"}) -join '|'
            $resolution = $resolutions[$reference.Key]
            $status = $resolution.Status
            if ($null -ne $resolution.Selected) {
                $selectedSource = "$($resolution.Selected.File):$($resolution.Selected.Line)"
                $resolvedText = $resolution.Selected.Text
            }
            foreach ($row in @($resolution.Selected)) {
                if ($null -eq $row -or $null -eq $row.Text) { continue }
                foreach ($match in [regex]::Matches($row.Text, '\$[^$\r\n]+\$|\[[^\]\r\n]+\]')) { $null = $tokens.Add($match.Value) }
                if ($row.Text.Contains('\n') -or $row.Text.Contains([char]0xA7)) {
                    $dynamic.Add([pscustomobject]@{Key=$reference.Key; Source="$($row.File):$($row.Line)";
                        EscapedNewline=$row.Text.Contains('\n'); ColourMarkup=$row.Text.Contains([char]0xA7)})
                }
            }
        }
        $coverage.Add([pscustomobject]@{Role=$reference.Role; Key=$reference.Key; Count=$reference.Count; Status=$status; ReferenceEncoding=$reference.Encoding;
            EventSource=$reference.Source; CsvSources=$locations; SelectedCsvSource=$selectedSource; Text=$resolvedText;
            Tokens=([string[]]$tokens | Sort-Object) -join '|'})
    }
    $duplicates = foreach ($pair in $csv.GetEnumerator()) {
        if ($pair.Value.Count -le 1) { continue }
        [pscustomobject]@{Key=$pair.Key; Rows=$pair.Value.Count;
            Variants=@($pair.Value | Where-Object {$null -ne $_.Text} | Select-Object -ExpandProperty Text -Unique).Count;
            RawVariants=@($pair.Value | Select-Object -ExpandProperty Raw -Unique).Count;
            EncodingErrors=@($pair.Value | Where-Object {$null -eq $_.Text}).Count;
            Sources=($pair.Value | ForEach-Object {"$($_.File):$($_.Line)"}) -join '|'}
    }
    $sourceDifferentTexts = @($allRows.GetEnumerator() | Where-Object {
        @($_.Value | Where-Object {$null -ne $_.Text} | Select-Object -ExpandProperty Text -Unique).Count -gt 1
    })
    $conflictTexts = foreach ($duplicate in @($sourceDifferentTexts | Sort-Object Key)) {
        $eventReferences = @($coverage | Where-Object {$_.Key -ceq $duplicate.Key})
        foreach ($row in $duplicate.Value) {
            $excluded = $exclusions.Contains("$($row.File):$($duplicate.Key)")
            $resolution = if ($resolutions.ContainsKey($duplicate.Key)) { $resolutions[$duplicate.Key] } else { $null }
            [pscustomobject]@{Key=$duplicate.Key; EventReferenced=$eventReferences.Count -gt 0;
                Roles=($eventReferences | Select-Object -ExpandProperty Role -Unique) -join '|';
                EventExampleSources=($eventReferences | Select-Object -ExpandProperty EventSource -Unique) -join '|';
                CsvSource="Dillen-Game/localisation/$($row.File):$($row.Line)";
                AuditEncoding=$row.AuditEncoding; Excluded=$excluded;
                ResolutionStatus=if ($excluded) {'excluded'} else {$resolution.Status};
                Selected=$null -ne $resolution -and $null -ne $resolution.Selected -and
                    $resolution.Selected.File -ceq $row.File -and $resolution.Selected.Line -eq $row.Line;
                Text=$row.Text}
        }
    }
    $files | Export-Csv -NoTypeInformation -Encoding UTF8 -Delimiter "`t" -LiteralPath (Join-Path $output 'files.tsv')
    $coverage | Export-Csv -NoTypeInformation -Encoding UTF8 -Delimiter "`t" -LiteralPath (Join-Path $output 'coverage.tsv')
    @($duplicates) | Sort-Object Key | Export-Csv -NoTypeInformation -Encoding UTF8 -Delimiter "`t" -LiteralPath (Join-Path $output 'duplicates.tsv')
    @($conflictTexts) | Sort-Object @{Expression='EventReferenced';Descending=$true},Key,CsvSource |
        Export-Csv -NoTypeInformation -Encoding UTF8 -Delimiter "`t" -LiteralPath (Join-Path $output 'conflict_texts.tsv')
    $encodingErrors | Export-Csv -NoTypeInformation -Encoding UTF8 -Delimiter "`t" -LiteralPath (Join-Path $output 'encoding_errors.tsv')
    $disabled | Export-Csv -NoTypeInformation -Encoding UTF8 -Delimiter "`t" -LiteralPath (Join-Path $output 'disabled_entries.tsv')
    $dynamic | Sort-Object Key,Source -Unique | Export-Csv -NoTypeInformation -Encoding UTF8 -Delimiter "`t" -LiteralPath (Join-Path $output 'markup.tsv')
    $summary = [pscustomobject]@{Sources=$sources.ToArray(); CsvFiles=$files.Count; CsvKeys=$csv.Count;
        CsvRows=($files | Measure-Object Rows -Sum).Sum;
        Utf8ValidFiles=@($files | Where-Object Utf8Valid).Count;
        GbkValidFiles=@($files | Where-Object GbkValid).Count;
        NeitherEncodingFiles=@($files | Where-Object {-not $_.Utf8Valid -and -not $_.GbkValid}).Count;
        EncodingIssues=$encodingErrors.Count; DisabledRows=$disabled.Count; DuplicatePolicy='last_row_then_last_declared_file';
        LoadOrderFile=$LoadOrderFile; DuplicateKeys=@($duplicates).Count;
        ConflictingSecondCellKeys=@($duplicates | Where-Object {$_.Variants -gt 1}).Count;
        SourceDifferentSecondCellKeys=$sourceDifferentTexts.Count;
        Coverage=@($coverage | Group-Object Role,Status | ForEach-Object {
            [pscustomobject]@{Group=$_.Name; Keys=$_.Count; References=($_.Group | Measure-Object Count -Sum).Sum}
        });
        Missing=@($coverage | Where-Object {$_.Status -in @('missing','empty_reference','empty_translation','encoding_error')});
        ResolvedDuplicates=@($coverage | Where-Object {$_.Status -eq 'resolved_duplicate'});
        DynamicKeys=@($coverage | Where-Object Tokens | Select-Object -ExpandProperty Key -Unique).Count;
        MarkupKeys=@($dynamic | Select-Object -ExpandProperty Key -Unique).Count}
    $json = $summary | ConvertTo-Json -Depth 8
    [IO.File]::WriteAllText((Join-Path $output 'summary.json'), $json, $utf8)
    Write-Output $json
}
finally { Pop-Location }
