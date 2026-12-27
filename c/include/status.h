#ifndef COREPDF_STATUS_H
#define COREPDF_STATUS_H

#include <stddef.h>

/* Every fallible library function returns one of these. Library code never
 * calls exit/abort and never prints; the caller decides what to do. */
typedef enum corepdf_status {
    COREPDF_OK = 0,
    COREPDF_ERR_INVALID = 1,          /* bad argument (NULL, empty, duplicate id) */
    COREPDF_ERR_NOMEM = 2,            /* allocation failure (checked everywhere) */
    COREPDF_ERR_IO = 3,               /* file read/write failure */
    COREPDF_ERR_PARSE = 4,            /* malformed input bytes / JSON / font file */
    COREPDF_ERR_NOT_IMPLEMENTED = 5,  /* scaffold stub: module not ported yet */
    COREPDF_ERR_RANGE = 6             /* numeric overflow / out-of-range value */
} corepdf_status_t;

const char *corepdf_status_str(corepdf_status_t status);

#endif /* COREPDF_STATUS_H */
