/* Each mounted utility is its own separately linked ELF. */
.section .rodata.user_image, "a"

#define EMBED(name, file) \
    .balign 8; .global MiniOSImage##name; MiniOSImage##name:; .incbin file; \
    .global MiniOSImage##name##End; MiniOSImage##name##End:

EMBED(Check, MINIOS_USER_CHECK)
EMBED(Sh, MINIOS_USER_SH)
EMBED(Echo, MINIOS_USER_ECHO)
EMBED(Cat, MINIOS_USER_CAT)
EMBED(Wc, MINIOS_USER_WC)
EMBED(Ls, MINIOS_USER_LS)
EMBED(Env, MINIOS_USER_ENV)
EMBED(Pwd, MINIOS_USER_PWD)
EMBED(Mkdir, MINIOS_USER_MKDIR)
EMBED(Mv, MINIOS_USER_MV)
