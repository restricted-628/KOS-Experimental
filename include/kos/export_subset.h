/* KallistiOS ##version##
   Copyright (C) 2026 Joseph Black
*/

/** \file kos/export_subset.h
    \brief Application-owned export tables for a closed set of loadable modules.

    Define all three tables in one resident translation unit; link that object
    before libkallisti. Keep INIT_EXPORT and include the declarations for every
    selected symbol. Use a separate KOS_EXPORT_ITEM for each entry. Unlisted
    symbols will not resolve, including compiler runtime helpers. Do not use
    this for arbitrary third-party modules.
*/
#ifndef __KOS_EXPORT_SUBSET_H
#define __KOS_EXPORT_SUBSET_H

#include <stddef.h>
#include <kos/exports.h>

/** One named function or object, ending with its own initializer comma. */
#define KOS_EXPORT_ITEM(symbol) { #symbol, (uintptr_t)&(symbol) },

/** Define the kernel, architecture and subarchitecture tables, respectively.
    Pass an empty argument for each unused table. */
#define KOS_EXPORT_SUBSET(kernel, arch, subarch) \
    export_sym_t kernel_symtab[] = { kernel { NULL, 0 } }; \
    export_sym_t arch_symtab[] = { arch { NULL, 0 } }; \
    export_sym_t subarch_symtab[] = { subarch { NULL, 0 } }

#endif
