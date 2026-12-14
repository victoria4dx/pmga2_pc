/* xb_imports.c, more of XAM's imports (one translation unit with it; a part of its own for the 400-line cap, as xb_imports_xam.h and
 * xb_imports_krnl2.h are). The answers first asked for by pmga2 */
static int xam2_call(const XbImp *imp, const TcArgs *a, u64 *r3)
{
    switch (imp->ord) {
    case 423:     /* XamLoaderGetLaunchDataSize(u32 *size): pmga2, first stop 822f0220 under 822f0930 in the CRT start-up, r3 a stack word. The port is
                   * started by no other title: no launch data, size 0 and ERROR_NOT_FOUND (0x490), as the console answers then */
        if (a->r[0]) wr32((u32)a->r[0], 0);
        *r3 = 0x490;
        return 1;
    case 1495:    /* XamGetLocaleEx(highest country, highest locale): pmga2, first stop 822f6bf0 (0x6f, 0x2b) under 8220b7c0 after the boot map loads. The
                   * console's locale index (XC_LOCALE_*, 43 of them as the 0x2b bound says): the United States (36), with the English language
                   * ExGetXConfigSetting answers */
        *r3 = 36;
        return 1;
    case 400: {   /* XamInputGetCapabilities(user, flags, XINPUT_CAPABILITIES *): pmga2, first stop 822f6080 under 820d4fb0 <- 82115b78, r3 0, r4 1, r5 8250f238.
                   * A pad where XamInputGetState (401) has one: a gamepad (type 1, subtype 1), every button, both triggers and sticks at full range and
                   * both motors; else ERROR_DEVICE_NOT_CONNECTED, as 401 answers. 20 bytes: type, subtype, flags, the XINPUT_GAMEPAD, the vibration */
        XbPadState p;
        u32 c = (u32)a->r[2];
        if (!xb_pad_state((u32)a->r[0], &p)) { *r3 = 0x48Fu; return 1; }
        wr8(c, 1), wr8(c + 1, 1), wr16(c + 2, 0);
        wr16(c + 4, 0xF3FFu), wr8(c + 6, 0xFF), wr8(c + 7, 0xFF);
        wr16(c + 8, 0xFFC0u), wr16(c + 10, 0xFFC0u), wr16(c + 12, 0xFFC0u), wr16(c + 14, 0xFFC0u);
        wr16(c + 16, 0xFFFFu), wr16(c + 18, 0xFFFFu);
        *r3 = 0;
        return 1;
    }
    }
    return 0;
}
