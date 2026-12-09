/* Own read-only consumer for the recovered ARM32 native AT callback ABI.
 * Proven subset: command1 two-byte BE packet count; command2 signed BE RSSI.
 * This is not the old reference command enum or a general AT/RF ioctl bridge.
 */
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/kobject.h>
#include <linux/sysfs.h>
#include <linux/init.h>
#include <linux/sched.h>
#include <linux/preempt.h>
#include <linux/errno.h>
typedef u32 (*b535_at_callback)(const char *interface, u32 command, u8 *result);
static DEFINE_MUTEX(at_lock);
static b535_at_callback callback;
static struct module *callback_owner;
static struct task_struct *active_task;
static bool interface_ready;
static struct kobject *at_kobj;
int reg_at_hipriv_entry(b535_at_callback fn)
{
 struct module *owner;
 int error = 0;
 if (!fn)
  return -EINVAL;
 if (READ_ONCE(active_task) == current)
  return -EDEADLK;
 preempt_disable();
 owner = __module_address((unsigned long)fn);
 preempt_enable();
 if (!owner)
  return -EINVAL;
 mutex_lock(&at_lock);
 if (!interface_ready)
  error = -ENODEV;
 else if (callback)
  error = -EBUSY;
 else {
  callback_owner = owner;
  callback = fn;
 }
 mutex_unlock(&at_lock);
 return error;
}
EXPORT_SYMBOL(reg_at_hipriv_entry);
int unreg_at_hipriv_entry(b535_at_callback fn)
{
 int error = 0;
 if (READ_ONCE(active_task) == current)
  return -EDEADLK;
 /* Same lock is held until admitted callbacks finish: drain before return. */
 mutex_lock(&at_lock);
 if (!fn || callback != fn)
  error = -ENOENT;
 else {
  callback = NULL;
  callback_owner = NULL;
 }
 mutex_unlock(&at_lock);
 return error;
}
EXPORT_SYMBOL(unreg_at_hipriv_entry);
static ssize_t read_value(const char *name, u32 command, bool signed_result, char *buf)
{
 u8 result[2] = {0, 0};
 u32 status;
 ssize_t error;
 if (READ_ONCE(active_task) == current)
  return -EDEADLK;
 mutex_lock(&at_lock);
 if (!callback || !callback_owner ||
     callback_owner->state != MODULE_STATE_LIVE ||
     !try_module_get(callback_owner)) {
  error = -ENODEV;
  goto out;
 }
 WRITE_ONCE(active_task, current);
 status = callback(name, command, result);
 WRITE_ONCE(active_task, NULL);
 module_put(callback_owner);
 if (status)
  error = -EIO;
 else if (signed_result)
  error = scnprintf(buf, PAGE_SIZE, "%d\n", (s16)((result[0] << 8) | result[1]));
 else
  error = scnprintf(buf, PAGE_SIZE, "%u\n", (result[0] << 8) | result[1]);
out:
 mutex_unlock(&at_lock);
 return error;
}
#define READ_ATTRIBUTE(attr,interface,command,is_signed) \
static ssize_t attr##_show(struct kobject *k, struct kobj_attribute *a, char *buf) \
{ return read_value(interface, command, is_signed, buf); } \
static struct kobj_attribute attr##_attr = __ATTR_RO(attr)
READ_ATTRIBUTE(wlan0_rssi_raw,"wlan0",2,true);
READ_ATTRIBUTE(wlan1_rssi_raw,"wlan1",2,true);
READ_ATTRIBUTE(wlan0_rx_packets16,"wlan0",1,false);
READ_ATTRIBUTE(wlan1_rx_packets16,"wlan1",1,false);
static struct attribute *at_attrs[] = {
 &wlan0_rssi_raw_attr.attr, &wlan1_rssi_raw_attr.attr,
 &wlan0_rx_packets16_attr.attr, &wlan1_rx_packets16_attr.attr, NULL
};
static const struct attribute_group at_group = { .attrs = at_attrs };
static int __init b535_at_read_init(void)
{
 int error;
 at_kobj = kobject_create_and_add("b535_wifi_at", kernel_kobj);
 if (!at_kobj)
  return -ENOMEM;
 error = sysfs_create_group(at_kobj, &at_group);
 if (error) {
  kobject_put(at_kobj);
  return error;
 }
 mutex_lock(&at_lock);
 interface_ready = true;
 mutex_unlock(&at_lock);
 return 0;
}
subsys_initcall(b535_at_read_init);
