#ifndef B535_NV_CORE_H
#define B535_NV_CORE_H

#include <stddef.h>
#ifdef __KERNEL__
#include <linux/types.h>
#ifndef UINT32_MAX
#define UINT32_MAX 0xffffffffu
#endif
#else
#include <stdint.h>
#endif

/* Native installed image, VA 0xc0008000.
 * g_mem_ctrl is 24 bytes. Shared DDR is +12 virt, +16 phys, +20 size.
 * bsp_shared_mem_init stores phys 0xa6180000 and size 0x380000.
 * shared_ddr_infos names the NV row offset 0 size 0x200000.
 * The next row, HIFI_MBX, starts at 0x200000. ICC starts at 0x22a000.
 * The NV provider span is the NV row, not the whole shared window.
 *
 * mdrv_nv_readex 0xc04ab5b8: modem 0/1/2 -> card 1/2/3.
 * nv_read_right 0xc0498768: acore_init_state at shared+8, readable if > 1.
 * This code does not write that word.
 */

#define B535_NV_OK                    0u
#define B535_NV_ERR_MEM_INIT          0x10100001u
#define B535_NV_ERR_INVALID_PARAM     0x10100002u
#define B535_NV_ERR_NO_THIS_ID        0x10100016u
#define B535_NV_ERR_ITEM_LEN          0x10100018u
#define B535_NV_ERR_INVALID_MDMID     0x10100039u
#define B535_NV_ERR_CRC_CTRL          0x10100041u

#define B535_NV_ITEM_RNIC_NETIF_RX_TYPE     2337u
#define B535_NV_RNIC_NETIF_RX_TYPE_LEN      4u

#define B535_NV_INIT_FAIL             1u

#define B535_NV_INFO_SIZE             0x400u
#define B535_NV_CTRL_MAGIC            0x224e4944u
#define B535_NV_FILE_MAX              20u
#define B535_NV_CTRL_HDR              96u
#define B535_NV_FILE_ELEMENT          36u
#define B535_NV_REF_ITEM              16u

#define B535_NV_SHARED_PHYS           0xa6180000ul
#define B535_NV_SHARED_SIZE           0x380000u
#define B535_NV_SLOT_OFFSET           0u
#define B535_NV_SLOT_SIZE             0x00200000u

#define B535_NV_CTRL_UNREAD           0
#define B535_NV_CTRL_UNMARKED         1
#define B535_NV_CTRL_OK               2
#define B535_NV_CTRL_MISMATCH         3
#define B535_NV_CTRL_BAD_MAGIC        4
#define B535_NV_CTRL_SHORT            5

struct b535_nv_status {
    int bound;
    unsigned long phys;
    uint32_t shared_size;
    uint32_t nv_size;
    uint32_t acore_state;
    int acore_valid;
    uint32_t read_rc;
    int ctrl_class;
    int rx_type; /* -1 unless the four-byte NV2337 read succeeded */
    int rx_type_valid; /* first byte is 0 (netif_rx) or 1 (netif_rx_ni) */
};

/* 0 newly bound, 1 already bound, -1 rejected. A reject leaves the pin. */
int b535_nv_bind_once(const void *virt, unsigned long phys, uint32_t shared_size);

int b535_nv_is_bound(void);
uint32_t b535_nv_bound_span(void);
const void *b535_nv_bound_base(void);
int b535_nv_readers(void);

/* Bound lifetime is pinned. Returns -1 if readers are inside a copy or the
 * window is already bound. Never clears the pointer. */
int b535_nv_drop(void);

unsigned int mdrv_nv_readex(unsigned int modemid, unsigned int itemid,
                            void *pdata, unsigned int ulLength);

/* Root trigger. Reads RNIC receive-function item 2337 (four bytes). Publishes only its
 * first byte and whether it is supported; wipes the complete raw payload. */
void b535_nv_trigger_2337(struct b535_nv_status *st);

#endif
