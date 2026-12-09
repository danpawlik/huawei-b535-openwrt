#ifndef B535_PROFILE72_H
#define B535_PROFILE72_H
/* Explicit reduced features at genuine call sites, never provider stubs. */
#define B535_OPTIONAL_HIFI_MAILBOX 0
#define B535_OPTIONAL_OM_TRACE 0
/* No persistent dump capture. Existing NULL/error/fault paths remain real. */
#define B535_OPTIONAL_DUMP_STORAGE ((void*)0)
#endif
