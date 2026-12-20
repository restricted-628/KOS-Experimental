/* Very simple test for bfont (and its various encodings) */

#include <dc/biosfont.h>
#include <dc/video.h>
#include <dc/maple.h>
#include <dc/maple/controller.h>

/* Explicit byte escapes preserve the three BIOS font encodings in UTF-8 source. */
static const char french[] = "Parlez-vous fran\347ais?";
static const char euc[] = "\244\263\244\363\244\313\244\301\244\317 EUC!";
static const char sjis[] = "\203A\203h\203\214\203X\225\317\212\267 SJIS";

int main(int argc, char **argv) {
    vid_framebuffer_info_t fb;
    if(vid_set_mode_checked(DM_640x480, PM_RGB565) < 0 ||
       vid_get_framebuffer_info(VID_FRAMEBUFFER_DRAW, &fb) < 0)
        return 1;

    uint16_t *pixels = fb.address;
    unsigned pitch = fb.stride_bytes / sizeof(*pixels);
    unsigned x, y, o;

    for(y = 0; y < fb.height; y++)
        for(x = 0; x < fb.width; x++) {
            int c = (x ^ y) & 255;
            pixels[y * pitch + x] = ((c >> 3) << 11)
                                  | ((c >> 2) << 5)
                                  | ((c >> 3) << 0);
        }

    /* Set our starting offset to one letter height away from the 
       top of the screen and two widths from the left */
    o = (pitch * BFONT_HEIGHT) + (BFONT_THIN_WIDTH * 2);

    /* Test with ISO8859-1 encoding */
    bfont_set_encoding(BFONT_CODE_ISO8859_1);
    bfont_draw_str(pixels + o, pitch, 1, "Test of basic ASCII");
    /* After each string, we'll increment the offset down by one row */
    o += pitch * BFONT_HEIGHT;
    bfont_draw_str(pixels + o, pitch, 1, french);
    o += pitch * BFONT_HEIGHT;

    /* Do a second set drawn transparently */
    bfont_draw_str(pixels + o, pitch, 0, "Test of basic ASCII");
    o += pitch * BFONT_HEIGHT;
    bfont_draw_str(pixels + o, pitch, 0, french);
    o += pitch * BFONT_HEIGHT;

    /* Test with EUC encoding */
    bfont_set_encoding(BFONT_CODE_EUC);
    bfont_draw_str(pixels + o, pitch, 1, euc);
    o += pitch * BFONT_HEIGHT;
    bfont_draw_str(pixels + o, pitch, 0, euc);
    o += pitch * BFONT_HEIGHT;

    /* Test with Shift-JIS encoding */
    bfont_set_encoding(BFONT_CODE_SJIS);
    bfont_draw_str(pixels + o, pitch, 1, sjis);
    o += pitch * BFONT_HEIGHT;
    bfont_draw_str(pixels + o, pitch, 0, sjis);
    o += pitch * BFONT_HEIGHT;

    /* Drawing the special symbols is a bit convoluted. First we'll draw some
       standard text as above. */
    bfont_set_encoding(BFONT_CODE_ISO8859_1);
    bfont_draw_str(pixels + o, pitch, 1, "To exit, press ");

    /* Then we set the mode to raw to draw the special character. */
    bfont_set_encoding(BFONT_CODE_RAW);
    /* Adjust the writing to start after "To exit, press " and draw the one char */
    bfont_draw_wide(pixels + o + (BFONT_THIN_WIDTH * 15), pitch, 1, BFONT_STARTBUTTON);

    for(;;) {
        cont_snapshot_t pad;
        vid_waitvbl();
        maple_device_t *dev = maple_enum_type(0, MAPLE_FUNC_CONTROLLER);
        if(dev && cont_get_snapshot(dev, &pad) == 0 && (pad.state.buttons & CONT_START))
            return 0;
    }
}
