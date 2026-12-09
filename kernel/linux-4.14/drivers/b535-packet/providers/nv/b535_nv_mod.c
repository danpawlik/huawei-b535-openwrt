#include <linux/module.h>
#include <linux/proc_fs.h>
#include <linux/fs.h>
#include <linux/capability.h>
#include <linux/mutex.h>

#include "b535_nv_core.h"

struct mem_ctrl {
    void *sram_virt_addr;
    void *sram_phy_addr;
    unsigned int sram_mem_size;
    void *sddr_virt_addr;
    void *sddr_phy_addr;
    unsigned int sddr_mem_size;
};

extern struct mem_ctrl g_mem_ctrl;

static DEFINE_MUTEX(nv_lock);
static int g_pinned;
static struct proc_dir_entry *g_proc;

static const char *ctrl_name(int cls)
{
    switch (cls) {
    case B535_NV_CTRL_UNREAD:
        return "unread";
    case B535_NV_CTRL_UNMARKED:
        return "unmarked";
    case B535_NV_CTRL_OK:
        return "ok";
    case B535_NV_CTRL_MISMATCH:
        return "mismatch";
    case B535_NV_CTRL_BAD_MAGIC:
        return "magic";
    case B535_NV_CTRL_SHORT:
        return "short";
    default:
        return "unread";
    }
}

static ssize_t nv_trigger_read(struct file *filp, char __user *ubuf,
                               size_t count, loff_t *ppos)
{
    struct b535_nv_status st;
    char buf[192];
    int n;
    int br;

    if (!capable(CAP_SYS_ADMIN))
        return -EPERM;

    if (*ppos || !count)
        return 0;
    mutex_lock(&nv_lock);
    /* One pin. A failed map check does not publish a window. */
    if (!b535_nv_is_bound()) {
        if (!try_module_get(THIS_MODULE))
            { mutex_unlock(&nv_lock); return -ENODEV; }
        br = b535_nv_bind_once(g_mem_ctrl.sddr_virt_addr,
                               (unsigned long)g_mem_ctrl.sddr_phy_addr,
                               g_mem_ctrl.sddr_mem_size);
        if (br == 0) {
            g_pinned = 1;
        } else {
            module_put(THIS_MODULE);
        }
    }

    b535_nv_trigger_2337(&st);
    mutex_unlock(&nv_lock);
    n = scnprintf(buf, sizeof(buf),
                  "bound=%d phys=0x%lx shared=0x%x nv_off=0x%x nv_size=0x%x "
                  "acore_valid=%d acore_init_state=%u read_rc=0x%x ctrl=%s "
                  "item=%u len=%u modem=0 rx_type=%d rx_type_valid=%d\n",
                  st.bound, st.phys, st.shared_size, B535_NV_SLOT_OFFSET,
                  st.nv_size, st.acore_valid, st.acore_state, st.read_rc,
                  ctrl_name(st.ctrl_class), B535_NV_ITEM_RNIC_NETIF_RX_TYPE,
                  B535_NV_RNIC_NETIF_RX_TYPE_LEN, st.rx_type, st.rx_type_valid);
    return simple_read_from_buffer(ubuf, count, ppos, buf, n);
}

static const struct file_operations nv_trigger_fops = {
    .owner = THIS_MODULE,
    .read = nv_trigger_read,
};

static int __init b535_nv_mod_init(void)
{
    g_proc = proc_create("b535_nv_2337", 0400, NULL, &nv_trigger_fops);
    if (!g_proc)
        return -ENOMEM;
    return 0;
}

static void __exit b535_nv_mod_exit(void)
{
    /* A taken pin holds THIS_MODULE, so this runs only when no bind
     * succeeded. It does not iounmap g_mem_ctrl and does not clear an image. */
    if (g_pinned)
        return;
    if (g_proc)
        proc_remove(g_proc);
    g_proc = NULL;
}

module_init(b535_nv_mod_init);
module_exit(b535_nv_mod_exit);

EXPORT_SYMBOL_GPL(mdrv_nv_readex);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("B535 read-only NV bind to g_mem_ctrl slot 0x200000");
MODULE_AUTHOR("owner");
