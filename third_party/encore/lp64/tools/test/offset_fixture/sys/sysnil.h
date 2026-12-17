/* A stand-in system header for the offset model's tools (no game's code): a macro the rewriter never edits, as
 * NULL from <stddef.h> is (-ffreestanding: the test uses no system headers). */
#ifndef SYSNIL_H
#define SYSNIL_H
#define NIL ((void *)0)
#endif
