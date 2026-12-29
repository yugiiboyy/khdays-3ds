/* Wird vor die Dateien aus khdays-port gesetzt (devkitARM). */
#ifndef KH_HAL_COMPAT_H
#define KH_HAL_COMPAT_H
#define __declspec(x) __attribute__((x))
#define KH_DS_DELTA 0x08000000u
#define KH_DS(address) ((address) + KH_DS_DELTA)
/* Zeiger in den DS-Speicher -> DS-Adresse; alles andere bleibt. */
static inline unsigned int kh_to_ds(unsigned int a)
{
    return a >= 0x09ff8000u && a < 0x0f100000u ? a - KH_DS_DELTA : a;
}
#define KH_TO_DS(a) kh_to_ds((unsigned int)(a))
#define sscanf_s sscanf
#endif
