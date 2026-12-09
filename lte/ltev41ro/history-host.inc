static int h60_history_get(char *buf, const struct kernel_param *kp)
{
 struct h60_sample history[H112_SLOTS];
 unsigned int count, next, i;
 unsigned long flags;
 u64 now_ns, total;
 int n;

 spin_lock_irqsave(&owner_lock, flags);
 memcpy(history, h60_journal, sizeof(history));
 count = h60_cache.records;
 next = h60_cache.next;
 total = h60_cache.total;
 now_ns = ktime_get_ns();
 spin_unlock_irqrestore(&owner_lock, flags);

 n = scnprintf(buf, PAGE_SIZE, "records=%u total=%llu\n", count, total);
 for (i = 0; i < count; i++) {
  unsigned int slot = (next + H112_SLOTS - count + i) % H112_SLOTS;
  const struct h60_sample *sample = &history[slot];
  h112_u64 age_ms;

  if (h112_age_ms(true, sample->time_ns, now_ns, &age_ms))
   continue;
  n += scnprintf(buf + n, PAGE_SIZE - n,
   "age_ms=%llu values_binary=%u active_flags=%u\n",
   (unsigned long long)age_ms, sample->values_binary, sample->active_flags);
 }
 return n;
}
