#include "diagnostic.h"
#include <inttypes.h>

bool cli_diagnostic_summary(Buffer *buffer, const AtomDiagnostic *diagnostic)
{
    const char *file = diagnostic->filename;
    const char *message = diagnostic->message ? diagnostic->message : "operation failed";
    if (!file || !*file)
    {
        return buf_format(buffer, "error: %s", message);
    }
    if (!diagnostic->line)
    {
        return buf_format(buffer, "%s: error: %s", file, message);
    }
    if (!diagnostic->column)
    {
        return buf_format(buffer, "%s:%" PRIu32 ": error: %s", file, diagnostic->line, message);
    }
    return buf_format(
        buffer, "%s:%" PRIu32 ":%" PRIu32 ": error: %s", file, diagnostic->line, diagnostic->column, message);
}
