/*  KallistiOS ##version##

    examples/dreamcast/pvr/yuv_converter/YUV422/yuv422.c
    Copyright (C) 2023 Andy Barajas

    Input is planar Y, U, V. To prepare a 512x512 frame use
    ffmpeg -i input.png -vf scale=512:512 -pix_fmt yuv422p -frames:v 1 422.yuv
*/
#include "../planar.h"

#ifndef CPU_422
#define CPU_422 0
#endif

int main(void) {
    return show_planar("/rd/422.yuv", PVR_TXR_YUV422, CPU_422);
}
