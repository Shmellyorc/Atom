#ifndef ATOM_FORMAT_H
#define ATOM_FORMAT_H

#include "atom.h"

AtomStatus atom_format_source_options(AtomVM *vm, const AtomSource *source,
                                      AtomWrite write, void *context, unsigned indent_width);

#endif
