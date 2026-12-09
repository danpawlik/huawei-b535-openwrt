/* Own 4.14 port of Huawei wlan_security.c's ARP bridge identity check.
 * Keep Ethernet/VLAN framing and return convention; add bounded skb reads,
 * Ethernet/IPv4 ARP validation and public RCU bridge-master lookup.
 */
#include <linux/module.h>
#include <linux/skbuff.h>
#include <linux/if_ether.h>
#include <linux/if_arp.h>
#include <linux/inetdevice.h>
#include <linux/netdevice.h>
#include <linux/rcupdate.h>
#include <linux/string.h>
int wlan_check_arp_spoofing(struct net_device *port, struct sk_buff *skb)
{
 u8 eth[ETH_HLEN], vlan[4], arp[28];
 __be16 protocol;
 __be32 source_ip;
 struct net_device *bridge;
 int offset = ETH_HLEN;
 int spoof = 0;
 if (!port || !skb)
  return 0;
 if (skb_copy_bits(skb, 0, eth, sizeof(eth)))
  return 0;
 memcpy(&protocol, eth + 12, sizeof(protocol));
 if (protocol == htons(ETH_P_8021Q)) {
  if (skb_copy_bits(skb, ETH_HLEN, vlan, sizeof(vlan)))
   return 0;
  memcpy(&protocol, vlan + 2, sizeof(protocol));
  offset += sizeof(vlan);
 }
 if (protocol != htons(ETH_P_ARP) ||
     skb_copy_bits(skb, offset, arp, sizeof(arp)))
  return 0;
 /* ARPHRD_ETHER, ETH_P_IP, hardware len6, IPv4 len4. */
 if (arp[0] != 0 || arp[1] != ARPHRD_ETHER ||
     arp[2] != (ETH_P_IP >> 8) || arp[3] != (ETH_P_IP & 0xff) ||
     arp[4] != ETH_ALEN || arp[5] != 4)
  return 0;
 memcpy(&source_ip, arp + 8 + ETH_ALEN, sizeof(source_ip));
 if (!source_ip)
  return 0;
 rcu_read_lock();
 bridge = netdev_master_upper_dev_get_rcu(port);
 if (bridge && netif_is_bridge_master(bridge) && bridge->dev_addr &&
     source_ip == inet_select_addr(bridge, source_ip, RT_SCOPE_LINK) &&
     memcmp(arp + 8, bridge->dev_addr, ETH_ALEN))
  spoof = 1;
 rcu_read_unlock();
 return spoof;
}
EXPORT_SYMBOL(wlan_check_arp_spoofing);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("B535 bounded ARP bridge identity check");
