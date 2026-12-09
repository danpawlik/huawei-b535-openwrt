#include "b535_nv_core.h"

static void nv_copy(void *dst, const void *src, uint32_t n)
{
    uint8_t *d = dst;
    const uint8_t *s = src;
    uint32_t i;

    for (i = 0; i < n; i++)
        d[i] = s[i];
}

static void nv_wipe(void *dst, uint32_t n)
{
    volatile uint8_t *d = dst;
    uint32_t i;

    for (i = 0; i < n; i++)
        d[i] = 0;
}

struct b535_nv_file_handle {
    uint32_t file_id;
    uint32_t offset;
    uint32_t size;
};

struct b535_nv_ddr {
    uint32_t ddr_read;
    uint32_t xml_dec_state;
    uint32_t acore_init_state;
    uint32_t ccore_init_state;
    uint32_t mcore_init_state;
    uint32_t mem_file_type;
    uint32_t priority;
    uint32_t cur_time;
    uint32_t file_num;
    uint32_t file_len;
    uint32_t mem_file_len;
    uint32_t debug_ctrl;
    struct b535_nv_file_handle file_info[B535_NV_FILE_MAX];
};

struct b535_nv_ctrl {
    uint32_t magicnum;
    uint32_t ctrl_size;
    uint8_t version[2];
    uint8_t modem_num;
    uint8_t crc_mark;
    uint32_t file_offset;
    uint32_t file_num;
    uint32_t file_size;
    uint32_t ref_offset;
    uint32_t ref_count;
    uint32_t ref_size;
    uint8_t reserve2[12];
    uint32_t timetag[4];
    uint32_t product_version[8];
};

struct b535_nv_ref {
    uint16_t itemid;
    uint16_t nv_len;
    uint32_t nv_off;
    uint16_t file_id;
    uint16_t priority;
    uint8_t modem_num;
    uint8_t reserved[3];
};

#define B535_NV_CTRL_ITEM_CRC   (1u << 2)
#define B535_NV_CTRL_MODEM_CRC  (1u << 3)

static const void *g_image;
static uint32_t g_span;
static int g_bound;
static int g_readers;

static void reader_enter(void)
{
    __atomic_add_fetch(&g_readers, 1, __ATOMIC_ACQ_REL);
}

static void reader_leave(void)
{
    __atomic_sub_fetch(&g_readers, 1, __ATOMIC_ACQ_REL);
}

int b535_nv_readers(void)
{
    return __atomic_load_n(&g_readers, __ATOMIC_ACQUIRE);
}

int b535_nv_is_bound(void)
{
    return g_bound;
}

uint32_t b535_nv_bound_span(void)
{
    return g_span;
}

const void *b535_nv_bound_base(void)
{
    return g_image;
}

int b535_nv_bind_once(const void *virt, unsigned long phys, uint32_t shared_size)
{
    if (g_bound)
        return 1;
    if (virt == NULL)
        return -1;
    if (phys != B535_NV_SHARED_PHYS)
        return -1;
    if (shared_size != B535_NV_SHARED_SIZE)
        return -1;
    if (B535_NV_SLOT_SIZE > shared_size)
        return -1;
    /* Publish the NV row only. shared_size stays the map check. */
    g_image = (const uint8_t *)virt + B535_NV_SLOT_OFFSET;
    g_span = B535_NV_SLOT_SIZE;
    __atomic_store_n(&g_bound, 1, __ATOMIC_RELEASE);
    return 0;
}

int b535_nv_drop(void)
{
    if (b535_nv_readers() != 0)
        return -1;
    if (g_bound)
        return -1;
    return 0;
}

static const struct b535_nv_ddr *ddr_of(void)
{
    if (!g_bound || g_image == NULL)
        return NULL;
    return (const struct b535_nv_ddr *)g_image;
}

static const uint8_t *ctrl_bytes(void)
{
    if (!g_bound || g_span < B535_NV_INFO_SIZE + B535_NV_CTRL_HDR)
        return NULL;
    return (const uint8_t *)g_image + B535_NV_INFO_SIZE;
}

static int read_right(const struct b535_nv_ddr *ddr)
{
    return ddr->acore_init_state > B535_NV_INIT_FAIL;
}

static uint32_t nv_crc32(const uint8_t *packet, uint32_t length)
{
    static const uint32_t table[256] = {
        0x00000000u, 0x04c11db7u, 0x09823b6eu, 0x0d4326d9u, 0x130476dcu, 0x17c56b6bu, 0x1a864db2u, 0x1e475005u,
        0x2608edb8u, 0x22c9f00fu, 0x2f8ad6d6u, 0x2b4bcb61u, 0x350c9b64u, 0x31cd86d3u, 0x3c8ea00au, 0x384fbdbdu,
        0x4c11db70u, 0x48d0c6c7u, 0x4593e01eu, 0x4152fda9u, 0x5f15adacu, 0x5bd4b01bu, 0x569796c2u, 0x52568b75u,
        0x6a1936c8u, 0x6ed82b7fu, 0x639b0da6u, 0x675a1011u, 0x791d4014u, 0x7ddc5da3u, 0x709f7b7au, 0x745e66cdu,
        0x9823b6e0u, 0x9ce2ab57u, 0x91a18d8eu, 0x95609039u, 0x8b27c03cu, 0x8fe6dd8bu, 0x82a5fb52u, 0x8664e6e5u,
        0xbe2b5b58u, 0xbaea46efu, 0xb7a96036u, 0xb3687d81u, 0xad2f2d84u, 0xa9ee3033u, 0xa4ad16eau, 0xa06c0b5du,
        0xd4326d90u, 0xd0f37027u, 0xddb056feu, 0xd9714b49u, 0xc7361b4cu, 0xc3f706fbu, 0xceb42022u, 0xca753d95u,
        0xf23a8028u, 0xf6fb9d9fu, 0xfbb8bb46u, 0xff79a6f1u, 0xe13ef6f4u, 0xe5ffeb43u, 0xe8bccd9au, 0xec7dd02du,
        0x34867077u, 0x30476dc0u, 0x3d044b19u, 0x39c556aeu, 0x278206abu, 0x23431b1cu, 0x2e003dc5u, 0x2ac12072u,
        0x128e9dcfu, 0x164f8078u, 0x1b0ca6a1u, 0x1fcdbb16u, 0x018aeb13u, 0x054bf6a4u, 0x0808d07du, 0x0cc9cdcau,
        0x7897ab07u, 0x7c56b6b0u, 0x71159069u, 0x75d48ddeu, 0x6b93dddbu, 0x6f52c06cu, 0x6211e6b5u, 0x66d0fb02u,
        0x5e9f46bfu, 0x5a5e5b08u, 0x571d7dd1u, 0x53dc6066u, 0x4d9b3063u, 0x495a2dd4u, 0x44190b0du, 0x40d816bau,
        0xaca5c697u, 0xa864db20u, 0xa527fdf9u, 0xa1e6e04eu, 0xbfa1b04bu, 0xbb60adfcu, 0xb6238b25u, 0xb2e29692u,
        0x8aad2b2fu, 0x8e6c3698u, 0x832f1041u, 0x87ee0df6u, 0x99a95df3u, 0x9d684044u, 0x902b669du, 0x94ea7b2au,
        0xe0b41de7u, 0xe4750050u, 0xe9362689u, 0xedf73b3eu, 0xf3b06b3bu, 0xf771768cu, 0xfa325055u, 0xfef34de2u,
        0xc6bcf05fu, 0xc27dede8u, 0xcf3ecb31u, 0xcbffd686u, 0xd5b88683u, 0xd1799b34u, 0xdc3abdedu, 0xd8fba05au,
        0x690ce0eeu, 0x6dcdfd59u, 0x608edb80u, 0x644fc637u, 0x7a089632u, 0x7ec98b85u, 0x738aad5cu, 0x774bb0ebu,
        0x4f040d56u, 0x4bc510e1u, 0x46863638u, 0x42472b8fu, 0x5c007b8au, 0x58c1663du, 0x558240e4u, 0x51435d53u,
        0x251d3b9eu, 0x21dc2629u, 0x2c9f00f0u, 0x285e1d47u, 0x36194d42u, 0x32d850f5u, 0x3f9b762cu, 0x3b5a6b9bu,
        0x0315d626u, 0x07d4cb91u, 0x0a97ed48u, 0x0e56f0ffu, 0x1011a0fau, 0x14d0bd4du, 0x19939b94u, 0x1d528623u,
        0xf12f560eu, 0xf5ee4bb9u, 0xf8ad6d60u, 0xfc6c70d7u, 0xe22b20d2u, 0xe6ea3d65u, 0xeba91bbcu, 0xef68060bu,
        0xd727bbb6u, 0xd3e6a601u, 0xdea580d8u, 0xda649d6fu, 0xc423cd6au, 0xc0e2d0ddu, 0xcda1f604u, 0xc960ebb3u,
        0xbd3e8d7eu, 0xb9ff90c9u, 0xb4bcb610u, 0xb07daba7u, 0xae3afba2u, 0xaafbe615u, 0xa7b8c0ccu, 0xa379dd7bu,
        0x9b3660c6u, 0x9ff77d71u, 0x92b45ba8u, 0x9675461fu, 0x8832161au, 0x8cf30badu, 0x81b02d74u, 0x857130c3u,
        0x5d8a9099u, 0x594b8d2eu, 0x5408abf7u, 0x50c9b640u, 0x4e8ee645u, 0x4a4ffbf2u, 0x470cdd2bu, 0x43cdc09cu,
        0x7b827d21u, 0x7f436096u, 0x7200464fu, 0x76c15bf8u, 0x68860bfdu, 0x6c47164au, 0x61043093u, 0x65c52d24u,
        0x119b4be9u, 0x155a565eu, 0x18197087u, 0x1cd86d30u, 0x029f3d35u, 0x065e2082u, 0x0b1d065bu, 0x0fdc1becu,
        0x3793a651u, 0x3352bbe6u, 0x3e119d3fu, 0x3ad08088u, 0x2497d08du, 0x2056cd3au, 0x2d15ebe3u, 0x29d4f654u,
        0xc5a92679u, 0xc1683bceu, 0xcc2b1d17u, 0xc8ea00a0u, 0xd6ad50a5u, 0xd26c4d12u, 0xdf2f6bcbu, 0xdbee767cu,
        0xe3a1cbc1u, 0xe760d676u, 0xea23f0afu, 0xeee2ed18u, 0xf0a5bd1du, 0xf464a0aau, 0xf9278673u, 0xfde69bc4u,
        0x89b8fd09u, 0x8d79e0beu, 0x803ac667u, 0x84fbdbd0u, 0x9abc8bd5u, 0x9e7d9662u, 0x933eb0bbu, 0x97ffad0cu,
        0xafb010b1u, 0xab710d06u, 0xa6322bdfu, 0xa2f33668u, 0xbcb4666du, 0xb8757bdau, 0xb5365d03u, 0xb1f740b4u
    };
    uint32_t crc = 0;
    uint32_t i;

    for (i = 0; i < length; i++)
        crc = ((crc << 8) | packet[i]) ^ table[(crc >> 24) & 0xffu];
    for (i = 0; i < 4; i++)
        crc = (crc << 8) ^ table[(crc >> 24) & 0xffu];
    if (crc == 0)
        crc = 0x5B637EB3u;
    return crc;
}

static uint32_t ctrl_crc_ok(const struct b535_nv_ctrl *ctrl, const uint8_t *base)
{
    uint32_t stored;
    uint32_t calc;
    const uint8_t *pcrc;

    if ((ctrl->crc_mark & (B535_NV_CTRL_ITEM_CRC | B535_NV_CTRL_MODEM_CRC)) == 0)
        return B535_NV_OK;
    if (ctrl->ctrl_size < 8 || ctrl->ctrl_size > g_span - B535_NV_INFO_SIZE)
        return B535_NV_ERR_CRC_CTRL;
    pcrc = base + ctrl->ctrl_size - 4;
    nv_copy(&stored, pcrc, 4);
    calc = nv_crc32(base, ctrl->ctrl_size - 4);
    if (stored != calc)
        return B535_NV_ERR_CRC_CTRL;
    return B535_NV_OK;
}

static uint32_t search_byid(const uint8_t *ctrl, uint32_t itemid, struct b535_nv_ref *out)
{
    const struct b535_nv_ctrl *hdr = (const struct b535_nv_ctrl *)ctrl;
    uint32_t low;
    uint32_t high;
    uint32_t mid;
    uint32_t offset;
    struct b535_nv_ref item;

    if (hdr->magicnum != B535_NV_CTRL_MAGIC)
        return B535_NV_ERR_CRC_CTRL;
    if (hdr->file_num == 0 || hdr->file_num > B535_NV_FILE_MAX || hdr->ref_count == 0)
        return B535_NV_ERR_NO_THIS_ID;

    /* Bound the entire table before binary-search arithmetic. */
    offset = B535_NV_CTRL_HDR + B535_NV_FILE_ELEMENT * hdr->file_num;
    if (hdr->ref_count > (g_span - B535_NV_INFO_SIZE - offset) / B535_NV_REF_ITEM)
        return B535_NV_ERR_NO_THIS_ID;
    high = hdr->ref_count;
    low = 1;
    while (low <= high) {
        mid = (low + high) >> 1;
        if (mid == 0)
            return B535_NV_ERR_NO_THIS_ID;
        offset = B535_NV_CTRL_HDR + B535_NV_FILE_ELEMENT * hdr->file_num
            + (mid - 1) * B535_NV_REF_ITEM;
        if (offset > g_span - B535_NV_INFO_SIZE ||
            B535_NV_REF_ITEM > g_span - B535_NV_INFO_SIZE - offset)
            return B535_NV_ERR_NO_THIS_ID;
        nv_copy(&item, ctrl + offset, sizeof item);
        if (itemid < item.itemid) {
            high = mid - 1;
        } else if (itemid > item.itemid) {
            low = mid + 1;
        } else {
            if (item.file_id == 0 || item.file_id > hdr->file_num)
                return B535_NV_ERR_NO_THIS_ID;
            *out = item;
            return B535_NV_OK;
        }
        if (high == 0)
            break;
    }
    return B535_NV_ERR_NO_THIS_ID;
}

static int stride_ok(uint32_t stride, uint32_t cards_before, uint32_t *acc_out)
{
    uint32_t acc = 0;
    uint32_t k;

    for (k = 0; k < cards_before; k++) {
        if (acc > UINT32_MAX - stride)
            return 0;
        acc += stride;
    }
    *acc_out = acc;
    return 1;
}

static uint32_t copy_item(const struct b535_nv_ddr *ddr, const struct b535_nv_ctrl *ctrl,
                          const struct b535_nv_ref *item, uint32_t modem_id,
                          uint32_t offset, uint8_t *pdata, uint32_t len)
{
    uint32_t stride;
    uint32_t base_off;
    uint32_t abs_off;
    uint32_t end;
    uint32_t card_add;
    const struct b535_nv_file_handle *fh;

    if (offset > item->nv_len || len > item->nv_len - offset)
        return B535_NV_ERR_ITEM_LEN;
    if (modem_id == 0 || modem_id > ctrl->modem_num || modem_id > item->modem_num)
        return B535_NV_ERR_INVALID_MDMID;
    if (item->file_id == 0 || item->file_id > B535_NV_FILE_MAX)
        return B535_NV_ERR_NO_THIS_ID;

    fh = &ddr->file_info[item->file_id - 1];
    stride = item->nv_len;
    if (ctrl->crc_mark & B535_NV_CTRL_MODEM_CRC)
        stride = item->nv_len + 4u;

    if (fh->offset > UINT32_MAX - item->nv_off)
        return B535_NV_ERR_ITEM_LEN;
    base_off = fh->offset + item->nv_off;
    if (!stride_ok(stride, modem_id - 1, &card_add))
        return B535_NV_ERR_ITEM_LEN;
    if (base_off > UINT32_MAX - card_add)
        return B535_NV_ERR_ITEM_LEN;
    base_off += card_add;
    if (base_off > UINT32_MAX - offset)
        return B535_NV_ERR_ITEM_LEN;
    if (base_off + offset > g_span - B535_NV_INFO_SIZE)
        return B535_NV_ERR_ITEM_LEN;
    if (len > g_span - B535_NV_INFO_SIZE - base_off - offset)
        return B535_NV_ERR_ITEM_LEN;
    abs_off = B535_NV_INFO_SIZE + base_off + offset;
    if (abs_off > g_span || len > g_span - abs_off)
        return B535_NV_ERR_ITEM_LEN;
    end = base_off + offset + len;
    if (end > ddr->file_len || ddr->file_len > g_span - B535_NV_INFO_SIZE)
        return B535_NV_ERR_ITEM_LEN;

    nv_copy(pdata, (const uint8_t *)g_image + abs_off, len);
    return B535_NV_OK;
}

static uint32_t nv_read_ex(uint32_t modem_id, uint32_t itemid, uint32_t offset,
                           uint8_t *pdata, uint32_t len)
{
    const struct b535_nv_ddr *ddr;
    const uint8_t *ctrlb;
    const struct b535_nv_ctrl *ctrl;
    struct b535_nv_ref item;
    uint32_t ret;

    ddr = ddr_of();
    if (ddr == NULL || !read_right(ddr))
        return B535_NV_ERR_MEM_INIT;
    if (pdata == NULL || len == 0)
        return B535_NV_ERR_INVALID_PARAM;

    ctrlb = ctrl_bytes();
    if (ctrlb == NULL)
        return B535_NV_ERR_MEM_INIT;
    ctrl = (const struct b535_nv_ctrl *)ctrlb;
    ret = ctrl_crc_ok(ctrl, ctrlb);
    if (ret != B535_NV_OK)
        return ret;
    ret = search_byid(ctrlb, itemid, &item);
    if (ret != B535_NV_OK)
        return ret;
    return copy_item(ddr, ctrl, &item, modem_id, offset, pdata, len);
}

unsigned int mdrv_nv_readex(unsigned int modemid, unsigned int itemid,
                            void *pdata, unsigned int ulLength)
{
    unsigned int card;
    unsigned int rc;

    if (!g_bound || g_image == NULL)
        return B535_NV_ERR_MEM_INIT;
    if (modemid == 0)
        card = 1;
    else if (modemid == 1)
        card = 2;
    else if (modemid == 2)
        card = 3;
    else
        return B535_NV_ERR_INVALID_PARAM;

    reader_enter();
    rc = nv_read_ex(card, itemid, 0, (uint8_t *)pdata, ulLength);
    reader_leave();
    return rc;
}

static int classify_ctrl(void)
{
    const uint8_t *ctrlb;
    const struct b535_nv_ctrl *ctrl;
    uint32_t crc;

    if (!g_bound)
        return B535_NV_CTRL_UNREAD;
    ctrlb = ctrl_bytes();
    if (ctrlb == NULL)
        return B535_NV_CTRL_SHORT;
    ctrl = (const struct b535_nv_ctrl *)ctrlb;
    if (ctrl->magicnum != B535_NV_CTRL_MAGIC)
        return B535_NV_CTRL_BAD_MAGIC;
    if ((ctrl->crc_mark & (B535_NV_CTRL_ITEM_CRC | B535_NV_CTRL_MODEM_CRC)) == 0)
        return B535_NV_CTRL_UNMARKED;
    crc = ctrl_crc_ok(ctrl, ctrlb);
    if (crc != B535_NV_OK)
        return B535_NV_CTRL_MISMATCH;
    return B535_NV_CTRL_OK;
}

void b535_nv_trigger_2337(struct b535_nv_status *st)
{
    uint8_t scratch[B535_NV_RNIC_NETIF_RX_TYPE_LEN];
    const struct b535_nv_ddr *ddr;

    if (st == NULL)
        return;
    st->bound = g_bound;
    st->phys = g_bound ? B535_NV_SHARED_PHYS : 0;
    st->shared_size = g_bound ? B535_NV_SHARED_SIZE : 0;
    st->nv_size = g_span;
    st->acore_valid = 0;
    st->acore_state = 0;
    st->ctrl_class = B535_NV_CTRL_UNREAD;
    st->read_rc = B535_NV_ERR_MEM_INIT;
    st->rx_type = -1;
    st->rx_type_valid = 0;
    if (!g_bound || g_image == NULL || g_span < 12)
        return;
    ddr = ddr_of();
    if (ddr != NULL) {
        st->acore_state = ddr->acore_init_state;
        st->acore_valid = 1;
    }
    st->ctrl_class = classify_ctrl();
    nv_wipe(scratch, sizeof scratch);
    st->read_rc = mdrv_nv_readex(0, B535_NV_ITEM_RNIC_NETIF_RX_TYPE, scratch,
                                 B535_NV_RNIC_NETIF_RX_TYPE_LEN);
    if (st->read_rc == B535_NV_OK) {
        st->rx_type = scratch[0];
        st->rx_type_valid = scratch[0] <= 1;
    }
    nv_wipe(scratch, sizeof scratch);
}
