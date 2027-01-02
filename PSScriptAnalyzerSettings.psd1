@{
    Severity     = @('Error', 'Warning')
    ExcludeRules = @(
        # Build, test, and lint scripts intentionally write status logs to the console host.
        'PSAvoidUsingWriteHost'
    )
}
