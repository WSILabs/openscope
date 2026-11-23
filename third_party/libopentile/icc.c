// ICC colour management for libopentile: slide profile -> sRGB with lcms2.
// Transforms are created with cmsFLAGS_NOCACHE so one transform can be used
// from several decode threads at once.
#include <lcms2.h>
#include "icc.h"

void* ot_icc_create(const void* profile, unsigned int size) {
    cmsHPROFILE in = cmsOpenProfileFromMem(profile, size);
    if (!in) return 0;
    cmsHPROFILE out = cmsCreate_sRGBProfile();
    cmsHTRANSFORM t = cmsCreateTransform(in, TYPE_RGBA_8, out, TYPE_RGBA_8, INTENT_PERCEPTUAL, cmsFLAGS_NOCACHE);
    cmsCloseProfile(in);
    cmsCloseProfile(out);
    return t;
}

void ot_icc_apply(void* t, unsigned char* rgba, int width, int height, int stride) {
    for (int y = 0; y < height; y++) {
        unsigned char* row = rgba + (long long)y * stride;
        cmsDoTransform((cmsHTRANSFORM)t, row, row, (cmsUInt32Number)width);
    }
}

void ot_icc_free(void* t) {
    if (t) cmsDeleteTransform((cmsHTRANSFORM)t);
}
