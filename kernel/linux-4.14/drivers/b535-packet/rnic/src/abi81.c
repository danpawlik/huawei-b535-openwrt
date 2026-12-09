#include <linux/skbuff.h>
#include <linux/netdevice.h>
#include <linux/stddef.h>
#define CHECK(n,e) typedef char n[(e)?1:-1]
CHECK(skb_size,sizeof(struct sk_buff)==216);
CHECK(netdev_size,sizeof(struct net_device)==1232);
CHECK(skb_cb,offsetof(struct sk_buff,cb)==32);
CHECK(skb_dma,offsetof(struct sk_buff,dma)==128);
CHECK(skb_tail,offsetof(struct sk_buff,tail)==192);
CHECK(opaque,offsetof(struct sk_buff,b535_opaque_at_120)==120);
CHECK(opaque_size,sizeof(((struct sk_buff*)0)->b535_opaque_at_120)==16);
CHECK(netdev_ops,offsetof(struct net_device,netdev_ops)==308);

#include "product_config_drv.h"
#include "mdrv_ipf_comm.h"
CHECK(native_ulad0_64,IPF_ULAD0_DESC_SIZE==64);
CHECK(native_ulad1_64,IPF_ULAD1_DESC_SIZE==64);
CHECK(native_dlad0_128,IPF_DLAD0_DESC_SIZE==128);
CHECK(native_dlad1_128,IPF_DLAD1_DESC_SIZE==128);
