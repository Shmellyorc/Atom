#include "atom.h"
#include <stdio.h>

static bool console(void *context, const char *bytes, size_t length)
{
    return fwrite(bytes, 1, length, context) == length;
}

int main(void)
{
    AtomConfig config = { .write = console, .write_context = stdout, .core_only = true };
    AtomVM *vm = atom_vm_new(&config);
    if (!vm)
    {
        return 1;
    }
    static const char script[] = "export func square(x):\n"
                                 "    return x * x\n";
    AtomSource source = { "embedded.atom", script, sizeof(script) - 1 };
    AtomValue module, square, result;
    AtomStatus status = atom_eval(vm, &source, &module);
    if (status == ATOM_OK)
    {
        status = atom_module_get(vm, module, "square", &square);
    }
    AtomValue input = atom_int(12);
    if (status == ATOM_OK)
    {
        status = atom_call(vm, square, 1, &input, &result);
    }
    if (status == ATOM_OK)
    {
        printf("12 squared is %lld\n", (long long)result.as.integer);
    }
    else
    {
        const AtomDiagnostic *diagnostic = atom_diagnostic(vm);
        fprintf(stderr, "%s\n", diagnostic->message ? diagnostic->message : "Atom execution failed");
    }
    atom_vm_free(vm);
    return status == ATOM_OK ? 0 : 1;
}
