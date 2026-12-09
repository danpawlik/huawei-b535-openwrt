/* v45: generic, whitelisted request/reply transaction to modem C-core tasks
 * (MMA/MTA/APS/USIM/PB) over the same ICC channel, plus a bounded capture of
 * otherwise-unknown frames while a transaction window is open (so an
 * unexpected indication never blocks the telemetry path). /proc/b535_modemctl. */
#include <linux/proc_fs.h>
#include <linux/uaccess.h>
#include <linux/ctype.h>
#define RAW_MAX 16384U  /* v46: APS GET_PRIM_PDP reply is ~5KB */
#define RAW_LOG 12U
#define RAW_LOGB 512U
static DECLARE_COMPLETION(raw_done);
static bool raw_armed;
static unsigned long raw_window_until;
static u32 raw_from, raw_to, raw_msg;
static int raw_state; /* 0 idle 1 waiting 2 done 3 timeout 4 error */
static int raw_rc;
static u8 raw_buf[RAW_MAX], raw_reply[RAW_MAX];
static u32 raw_reply_len;
static u8 raw_log[RAW_LOG][RAW_LOGB];
static u32 raw_log_len[RAW_LOG], raw_log_full[RAW_LOG];
static unsigned long raw_log_at[RAW_LOG];
static unsigned raw_log_next;
static unsigned long long raw_log_total, raw_xacts;

static bool raw_window_active(void)
{
 return raw_armed || (raw_window_until && time_before(jiffies, raw_window_until));
}

static bool raw_reply_matches(const u32 *h, u32 length)
{
 static const struct lcacell_route ca_route = {
  .sender_cpu = H60_CPU, .sender_pid = H60_SENDER,
  .receiver_cpu = H60_CPU, .receiver_pid = H60_RECEIVER,
 };
 struct lcacell_confirm confirmation;

 if (!raw_armed || h[9] != raw_from || h[11] != raw_to ||
     (raw_msg && h[13] != raw_msg))
  return false;
 if (raw_from == H60_SENDER)
  return lcacell_confirm_decode(raw_buf, length, &ca_route,
           &confirmation) == H112_OK;
 return true;
}

/* owner_lock held; h from peek(). Consumes exactly one frame. */
static int raw_consume(const u32 *h)
{
 u32 n = h[1];
 if (n < 24 || n > RAW_MAX)
  return -EMSGSIZE;
 read_result = icc_ops->read(CHAN, raw_buf, n);
 if (read_result != (int)n)
  return -EIO;
 if (raw_reply_matches(h, n)) {
  memcpy(raw_reply, raw_buf, n);
  raw_reply_len = n;
  raw_armed = false;
  raw_state = 2;
  complete(&raw_done);
 } else {
  unsigned s = raw_log_next;
  raw_log_len[s] = min(n, RAW_LOGB);
  raw_log_full[s] = n;
  raw_log_at[s] = jiffies;
  memcpy(raw_log[s], raw_buf, raw_log_len[s]);
  raw_log_next = (s + 1) % RAW_LOG;
  raw_log_total++;
 }
 memzero_explicit(frame, sizeof(frame));
 return 1;
}

static bool raw_pid_ok(u32 to)
{
 /* MMA, MTA, TAF, APS(308), USIM, PB, MSCC */
 return to == 157 || to == 209 || to == 152 || to == 308 || to == 101 || to == 104 || to == 118;
}

static bool lcacell_query_allowed(const u8 *req, unsigned int length,
                                 u32 reply_to, u32 reply_msg)
{
 return length == 36 && reply_to == H60_RECEIVER &&
  reply_msg == 0x11033 && get_unaligned_le32(req + 4) == H60_RECEIVER &&
  get_unaligned_le32(req + 20) == 0x11032 &&
  get_unaligned_le32(req + 24) == H60_RECEIVER &&
  get_unaligned_le32(req + 28) == 0 && get_unaligned_le32(req + 32) == 0;
}

static int raw_ensure_owned(void)
{
 int reg;
 if (owned)
  return 0;
 if (!try_module_get(THIS_MODULE))
  return -EAGAIN;
 reg = icc_ops->event_register(CHAN, receive, NULL, NULL, NULL);
 if (reg) {
  module_put(THIS_MODULE);
  return -EBUSY;
 }
 owned = true;
 return 0;
}

static int raw_xact(u32 from, u32 to, u32 msg, unsigned timeout_ms, const u8 *req, unsigned n)
{
 unsigned long flags;
 int p, i, wait_error = -ETIMEDOUT;
 u32 rx = get_unaligned_le32(req + 12), len = get_unaligned_le32(req + 16);

 if (n < 24 || n > 512 || get_unaligned_le32(req) || get_unaligned_le32(req + 8) || len != n - 20)
  return -EINVAL;
 if (from != rx ||
     (!raw_pid_ok(rx) &&
      !(rx == H60_SENDER && lcacell_query_allowed(req, n, to, msg))))
  return -EPERM;
 if (timeout_ms < 100 || timeout_ms > 30000)
  return -EINVAL;
 if (!icc_ops || !icc_ops->providers_ready || !icc_ops->send || !icc_ops->read || !icc_ops->event_register ||
     !icc_ops->mem || !icc_ops->providers_ready() || !icc_ops->mem->dv ||
     icc_ops->mem->dp != (void *)0xa6180000 || icc_ops->mem->ds != 0x380000)
  return -ENODEV;
 if (!mutex_trylock(&query_mutex))
  return -EBUSY;
 fifo = (void __iomem *)icc_ops->mem->dv + RXOFF;
 p = raw_ensure_owned();
 if (p)
  goto out;
 spin_lock_irqsave(&owner_lock, flags);
 if (armed || pending || blocked || ownership_fault) {
  spin_unlock_irqrestore(&owner_lock, flags);
  p = -EBUSY;
  goto out;
 }
 raw_window_until = jiffies + msecs_to_jiffies(60000);
 for (i = 0; i < 512; i++) {
  p = consume();
  if (p != 1)
   break;
 }
 if (p < 0 && p != -EAGAIN) {
  spin_unlock_irqrestore(&owner_lock, flags);
  goto out;
 }
 reinit_completion(&raw_done);
 raw_from = from; raw_to = to; raw_msg = msg;
 raw_reply_len = 0; raw_state = 1; raw_armed = true; raw_xacts++;
 send_result = icc_ops->send(1, CHAN, (u8 *)req, n);
 if (send_result != (int)n) {
  raw_armed = false; raw_state = 4;
  spin_unlock_irqrestore(&owner_lock, flags);
  p = -EIO;
  goto out;
 }
 spin_unlock_irqrestore(&owner_lock, flags);
 /* v47: wait in slices and pull stranded frames ourselves */
 for (i = 0; ; i += 50) {
  if (wait_for_completion_timeout(&raw_done, msecs_to_jiffies(50)))
   break;
  spin_lock_irqsave(&owner_lock, flags);
  if (raw_armed && !blocked && !ownership_fault) {
   int k, q = 0;
   for (k = 0; k < 64; k++) { q = consume(); if (q != 1) break; }
   if (q < 0 && q != -EAGAIN) { blocked = true; transport_error = q; }
  }
  /* Irrecoverable transport error (from receive() or the poll above): fail
   * the still-armed transaction. A reply already accepted (raw_armed
   * cleared, state 2) keeps priority. */
  if (raw_armed && blocked && transport_error < 0) {
   wait_error = transport_error;
   raw_armed = false; raw_state = 4;
  }
  if (!raw_armed || i + 50 >= timeout_ms) {
   if (raw_armed) { raw_armed = false; raw_state = 3; }
   spin_unlock_irqrestore(&owner_lock, flags);
   break;
  }
  spin_unlock_irqrestore(&owner_lock, flags);
 }
 p = raw_state == 2 ? 0 : wait_error;
 raw_window_until = jiffies + msecs_to_jiffies(60000);
out:
 raw_rc = p;
 mutex_unlock(&query_mutex);
 return p;
}

static int hexval(int c)
{
 if (c >= '0' && c <= '9') return c - '0';
 c = tolower(c);
 if (c >= 'a' && c <= 'f') return c - 'a' + 10;
 return -1;
}

static ssize_t mctl_write(struct file *f, const char __user *ubuf, size_t len, loff_t *off)
{
 static char cmd[1400];
 static u8 req[512];
 unsigned from, to, msg, tmo, n = 0;
 int consumed = 0, p;
 const char *s;

 if (len >= sizeof(cmd))
  return -E2BIG;
 if (copy_from_user(cmd, ubuf, len))
  return -EFAULT;
 cmd[len] = 0;
 if (!strncmp(cmd, "drain", 5)) {
  unsigned sec = 60;
  if (sscanf(cmd + 5, "%u", &sec) != 1) sec = 60;
  raw_window_until = jiffies + msecs_to_jiffies(min(sec, 3600U) * 1000);
  return len;
 }
 if (sscanf(cmd, "xact %u %u %x %u %n", &from, &to, &msg, &tmo, &consumed) != 4 || !consumed)
  return -EINVAL;
 for (s = cmd + consumed; *s && n < sizeof(req); ) {
  int a, b;
  if (isspace(*s)) { s++; continue; }
  a = hexval(s[0]); b = s[1] ? hexval(s[1]) : -1;
  if (a < 0 || b < 0)
   return -EINVAL;
  req[n++] = a << 4 | b;
  s += 2;
 }
 p = raw_xact(from, to, msg, tmo, req, n);
 return p ? p : len;
}

static void hexline(struct seq_file *m, const u8 *b, unsigned n)
{
 unsigned i;
 for (i = 0; i < n; i++)
  seq_printf(m, "%02x", b[i]);
 seq_putc(m, '\n');
}

static int mctl_show(struct seq_file *m, void *v)
{
 unsigned long flags;
 unsigned i, k;
 static u8 copy[RAW_MAX];
 u32 n;
 int st, rc;

 spin_lock_irqsave(&owner_lock, flags);
 st = raw_state; rc = raw_rc; n = raw_reply_len; memcpy(copy, raw_reply, n);
 spin_unlock_irqrestore(&owner_lock, flags);
 seq_printf(m, "state=%s rc=%d xacts=%llu window=%d logged=%llu blocked=%d fault=%d\n",
  st == 0 ? "idle" : st == 1 ? "waiting" : st == 2 ? "done" : st == 3 ? "timeout" : "error",
  rc, raw_xacts, raw_window_active(), raw_log_total, blocked, ownership_fault);
 seq_printf(m, "reply len=%u ", n);
 hexline(m, copy, n);
 for (k = 0; k < RAW_LOG; k++) {
  i = (raw_log_next + k) % RAW_LOG;
  if (!raw_log_len[i])
   continue;
  spin_lock_irqsave(&owner_lock, flags);
  n = raw_log_len[i]; memcpy(copy, raw_log[i], n);
  spin_unlock_irqrestore(&owner_lock, flags);
  seq_printf(m, "log age=%ums full=%u ", jiffies_to_msecs(jiffies - raw_log_at[i]), raw_log_full[i]);
  hexline(m, copy, n);
 }
 return 0;
}

static int mctl_open(struct inode *i, struct file *f)
{
 return single_open_size(f, mctl_show, NULL, 32768);
}

static const struct file_operations mctl_fops = {
 .owner = THIS_MODULE,
 .open = mctl_open,
 .read = seq_read,
 .llseek = seq_lseek,
 .release = single_release,
 .write = mctl_write,
};
