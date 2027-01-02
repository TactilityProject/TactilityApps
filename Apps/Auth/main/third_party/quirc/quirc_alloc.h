/* Allocation functions of quirc, provided by the app so that the image buffers prefer external RAM. */
#ifndef QUIRC_ALLOC_H_
#define QUIRC_ALLOC_H_

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

void* quirc_malloc(size_t size);
void* quirc_calloc(size_t count, size_t size);
void quirc_free(void* pointer);

#ifdef __cplusplus
}
#endif

#endif
