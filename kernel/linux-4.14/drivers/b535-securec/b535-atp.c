/* Shadow own ATP provider, built-in only. Native exported function signatures
 * and event encoder preserved. Own-client establishment is NOT native mic ABI.
 * See RESULT.txt for registration lifetime and delivery acceptance limits.
 */
#include <linux/module.h>
#include <linux/netlink.h>
#include <linux/skbuff.h>
#include <linux/slab.h>
#include <linux/mutex.h>
#include <linux/list.h>
#include <linux/atomic.h>
#include <linux/sched.h>
#include <linux/preempt.h>
#include <linux/workqueue.h>
#include <linux/wait.h>
#include <linux/capability.h>
#include <net/sock.h>
#include <net/net_namespace.h>
#include "atp-wire.h"
#define ATP_PROTOCOL 25
#define ATP_QUEUE_LIMIT 16
struct atp_handler {
 struct list_head node;
 u16 id;
 int (*receive)(u16, void *, u32);
 struct module *owner;
 atomic_t inflight;
 bool closing;
 wait_queue_head_t drained;
};
static LIST_HEAD(handlers);
static DEFINE_MUTEX(handler_lock);
/* Stack records remain linked only while the synchronous callback runs. */
struct atp_call { struct list_head node; struct task_struct *task; };
static LIST_HEAD(calls);
static bool in_callback(void)
{
 struct atp_call *call;
 list_for_each_entry(call, &calls, node)
  if (call->task == current) return true;
 return false;
}
static struct sock *atp_socket;
static struct sk_buff_head pending;
static struct sock *peer_socket; /* held reference, never a portid lookup */
static unsigned retry_count;
static void drain_work(struct work_struct *work);
static DECLARE_DELAYED_WORK(sender_work, drain_work);
static atomic_t sequence = ATOMIC_INIT(0);
int ATP_Netlink_Register(u16 id, int (*receive)(u16, void *, u32))
{
 struct atp_handler *entry, *item;
 struct module *owner;
 if (!receive || !READ_ONCE(atp_socket))
  return -EINVAL;
 preempt_disable();
 owner = __module_address((unsigned long)receive);
 preempt_enable();
 if (!owner)
  return -EINVAL;
 entry = kzalloc(sizeof(*entry), GFP_KERNEL);
 if (!entry)
  return -ENOMEM;
 atomic_set(&entry->inflight, 0);
 init_waitqueue_head(&entry->drained);
 entry->id = id; entry->receive = receive; entry->owner = owner;
 mutex_lock(&handler_lock);
 list_for_each_entry(item, &handlers, node) {
  if (item->id == id) {
   mutex_unlock(&handler_lock); kfree(entry); return -EEXIST;
  }
 }
 list_add(&entry->node, &handlers);
 mutex_unlock(&handler_lock);
 return 0;
}
EXPORT_SYMBOL(ATP_Netlink_Register);
int atp_netlink_register(u16 id, int (*receive)(u16, void *, u32))
{ return ATP_Netlink_Register(id, receive); }
EXPORT_SYMBOL(atp_netlink_register);
int ATP_Netlink_Unregister(u16 id)
{
 struct atp_handler *entry;
 mutex_lock(&handler_lock);
 /* Reject ALL callback-context unregister, including another ID: cycles can
  * otherwise arise between callbacks. External worker dependency cycles still
  * require caller coordination; callbacks must not wait for a draining worker. */
 if (in_callback()) { mutex_unlock(&handler_lock); return -EDEADLK; }
 list_for_each_entry(entry, &handlers, node) {
  if (entry->id != id) continue;
  if (entry->closing) { mutex_unlock(&handler_lock); return -EBUSY; }
  entry->closing = true; /* reserves ID until drain and removal */
  mutex_unlock(&handler_lock);
  wait_event(entry->drained, atomic_read(&entry->inflight) == 0);
  mutex_lock(&handler_lock);
  list_del(&entry->node);
  mutex_unlock(&handler_lock);
  kfree(entry);
  return 0;
 }
 mutex_unlock(&handler_lock);
 return 0;
}
EXPORT_SYMBOL(ATP_Netlink_Unregister);
int atp_netlink_unregister(u16 id) { return ATP_Netlink_Unregister(id); }
EXPORT_SYMBOL(atp_netlink_unregister);
/* All events enter one FIFO. An original skb stays queued until success or
 * 100 transient failures (~10s); only clones are handed to consuming APIs.
 * Queue contents survive peer sessions (startup/event-stream policy).
 * Built-in provider only: no unload path is supplied. */
static void drain_work(struct work_struct *work)
{
 struct sk_buff *original, *copy;
 struct sock *peer;
 unsigned long flags;
 long timeo = 0;
 int error;
 spin_lock_irqsave(&pending.lock, flags);
 peer = peer_socket;
 if (peer && sock_flag(peer, SOCK_DEAD)) {
  peer_socket = NULL;
  sock_put(peer);
  peer = NULL;
 }
 original = peer ? skb_peek(&pending) : NULL;
 if (original) sock_hold(peer); /* per-attempt reference */
 spin_unlock_irqrestore(&pending.lock, flags);
 if (!original) return;
 copy = skb_clone(original, GFP_KERNEL);
 if (!copy) { sock_put(peer); error = -ENOMEM; }
 else {
  /* No lookup by portid. attach consumes clone + attempt ref on error;
   * sendskb consumes both on success. timeo=0 cannot return retry-lookup=1.
   * A concurrent close may purge delivery to this OLD socket, never a new one. */
  error = netlink_attachskb(peer, copy, &timeo, atp_socket);
  if (!error) error = netlink_sendskb(peer, copy);
 }
 if (error >= 0 || ++retry_count >= 100) {
  spin_lock_irqsave(&pending.lock, flags);
  __skb_unlink(original, &pending);
  spin_unlock_irqrestore(&pending.lock, flags);
  kfree_skb(original);
  retry_count = 0;
 }
 if (!skb_queue_empty_lockless(&pending))
  schedule_delayed_work(&sender_work, msecs_to_jiffies(100));
}
int ATP_Netlink_SendToUserspace(u32 command, const void *data, u32 length)
{
 struct sk_buff *packet;
 struct nlmsghdr *header;
 unsigned payload = b535_atp_size(data, length);
 unsigned long flags;
 if (!READ_ONCE(atp_socket)) return -ENODEV;
 packet = nlmsg_new(payload, GFP_ATOMIC);
 if (!packet) return -ENOMEM;
 header = nlmsg_put(packet, 0, (u32)atomic_inc_return(&sequence) - 1,
                    NLMSG_DONE, payload, 0);
 if (!header) { kfree_skb(packet); return -EMSGSIZE; }
 b535_atp_encode(nlmsg_data(header), payload, command, data, length);
 NETLINK_CB(packet).dst_group = 0;
 spin_lock_irqsave(&pending.lock, flags);
 if (pending.qlen >= ATP_QUEUE_LIMIT) {
  spin_unlock_irqrestore(&pending.lock, flags);
  kfree_skb(packet); return -ENOBUFS;
 }
 __skb_queue_tail(&pending, packet);
 spin_unlock_irqrestore(&pending.lock, flags);
 schedule_delayed_work(&sender_work, 0);
 return 0;
}
EXPORT_SYMBOL(ATP_Netlink_SendToUserspace);
int atp_netlink_send_to_userspace(u32 command, const void *data, u32 length)
{ return ATP_Netlink_SendToUserspace(command, data, length); }
EXPORT_SYMBOL(atp_netlink_send_to_userspace);
/* OWN protocol extension only. Exact NOOP + 17-byte marker; no native
 * handshake is inferred. No callback is invoked for establishment. */
static void atp_input(struct sk_buff *packet)
{
 struct nlmsghdr *header;
 struct atp_handler *entry, *selected = NULL;
 struct atp_call call;
 struct sock *sender = NETLINK_CB(packet).sk, *old = NULL;
 unsigned long flags;
 bool bound;
 if (!sender || sock_net(sender) != &init_net ||
     !netlink_capable(packet, CAP_NET_ADMIN) || packet->len < NLMSG_HDRLEN)
  return;
 header = nlmsg_hdr(packet);
 /* Single message contract: reject trailing/multiple frames. */
 if (!NETLINK_CB(packet).portid || !nlmsg_ok(header, packet->len) ||
     packet->len != NLMSG_ALIGN(header->nlmsg_len)) return;
 spin_lock_irqsave(&pending.lock, flags);
 if (header->nlmsg_type == NLMSG_NOOP &&
     nlmsg_len(header) == B535_ATP_HELLO_LEN &&
     !memcmp(nlmsg_data(header), B535_ATP_HELLO, B535_ATP_HELLO_LEN) &&
     !sock_flag(sender, SOCK_DEAD) &&
     (!peer_socket || peer_socket == sender || sock_flag(peer_socket, SOCK_DEAD))) {
  if (peer_socket != sender) {
   old = peer_socket;
   sock_hold(sender); /* CB.sk is borrowed during synchronous input only */
   peer_socket = sender;
  }
 }
 bound = peer_socket == sender && !sock_flag(sender, SOCK_DEAD);
 spin_unlock_irqrestore(&pending.lock, flags);
 if (old) sock_put(old);
 if (!bound) return;
 schedule_delayed_work(&sender_work, 0);
 if (header->nlmsg_type == NLMSG_NOOP) return;
 mutex_lock(&handler_lock);
 list_for_each_entry(entry, &handlers, node) {
  if (entry->id != header->nlmsg_type || entry->closing) continue;
  if (entry->owner->state == MODULE_STATE_LIVE && try_module_get(entry->owner)) {
   atomic_inc(&entry->inflight);
   call.task = current;
   list_add(&call.node, &calls);
   selected = entry;
  }
  break;
 }
 mutex_unlock(&handler_lock);
 if (!selected) return;
 selected->receive(selected->id, nlmsg_data(header), nlmsg_len(header));
 mutex_lock(&handler_lock);
 list_del(&call.node);
 module_put(selected->owner);
 /* Wake while holding admission lock: unregister cannot free until unlock. */
 if (atomic_dec_and_test(&selected->inflight)) wake_up_all(&selected->drained);
 mutex_unlock(&handler_lock);
}
/* Release wakes the worker even if the disconnected peer had no pending
 * packets. The worker checks the socket itself, so port ID reuse is harmless. */
static int atp_peer_release(struct notifier_block *nb, unsigned long event,
                            void *data)
{
 const struct netlink_notify *notice = data;

 if (event == NETLINK_URELEASE && notice->protocol == ATP_PROTOCOL &&
     notice->net == &init_net)
  schedule_delayed_work(&sender_work, 0);
 return NOTIFY_DONE;
}

static struct notifier_block atp_notifier = {
 .notifier_call = atp_peer_release,
};

static int __init b535_atp_init(void)
{
 struct netlink_kernel_cfg config = { .groups = 32, .input = atp_input };
 struct sock *socket;
 int ret;
 skb_queue_head_init(&pending);
 ret = netlink_register_notifier(&atp_notifier);
 if (ret) return ret;
 socket = netlink_kernel_create(&init_net, ATP_PROTOCOL, &config);
 if (!socket) {
  netlink_unregister_notifier(&atp_notifier);
  return -EADDRINUSE;
 }
 WRITE_ONCE(atp_socket, socket);
 return 0;
}
subsys_initcall(b535_atp_init);
