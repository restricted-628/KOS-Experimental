/*  KallistiOS ##version##
    examples/dreamcast/pvr/yuv_converter/YUV420/yuv420.c
    Copyright (C) 2023 Andy Barajas
    Copyright (C) 2023 Ruslan Rostovtsev

    Input is planar Y, U, V. To prepare a 512x512 frame use
    ffmpeg -i input.png -vf scale=512:512 -pix_fmt yuv420p -frames:v 1 420.yuv
*/
#include "../planar.h"

int main(void) {
    return show_planar("/rd/420.yuv", PVR_TXR_YUV420, false);
}
