#ifndef LIBOPENTILE_ICC_H
#define LIBOPENTILE_ICC_H
// Internal: lcms2 helpers used by libopentile.go (see icc.c).
void* ot_icc_create(const void* profile, unsigned int size);
void ot_icc_apply(void* t, unsigned char* rgba, int width, int height, int stride);
void ot_icc_free(void* t);
#endif
