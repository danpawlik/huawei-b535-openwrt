/* Native slice_init node choice at 0xc047c134.
 * bsp_get_version_info() pointer, little-endian record:
 *   byte 15 masked with 0xfd equals 1, or halfword 20 equals 0
 *     -> hisilicon,timer_stamp
 *   else halfword 20 equals 16 -> hisilicon,timer_stamp_hybrid
 *   else -> hisilicon,timer_slice
 * A NULL record is not a node. The 2021 reference layout puts magic at
 * byte 24 and is not used here; native magic is the halfword at byte 22.
 */
#ifndef B535_SLICE_SELECT_H
#define B535_SLICE_SELECT_H
static inline const char *b535_slice_compatible(const unsigned char *version)
{
	unsigned short selector;

	if (!version)
		return 0;
	if ((version[15] & 0xfd) == 1)
		return "hisilicon,timer_stamp";
	selector = (unsigned short)version[20] |
		((unsigned short)version[21] << 8);
	if (selector == 0)
		return "hisilicon,timer_stamp";
	if (selector == 16)
		return "hisilicon,timer_stamp_hybrid";
	return "hisilicon,timer_slice";
}
#endif
