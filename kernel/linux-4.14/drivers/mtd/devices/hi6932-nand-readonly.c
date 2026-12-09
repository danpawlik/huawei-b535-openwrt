// SPDX-License-Identifier: GPL-2.0-only
/* Read-only metadata admission witness. Offline writer candidate, hardware gate OFF. */
#include <linux/io.h>
#include <linux/b535-compat-4.14.h>
#include <linux/bitmap.h>
#include "b535-append/native-record.h"
#include "b535-intent-ro/intent.h"
#include "b535-intent-ro/physical-role.h"
#include <linux/debugfs.h>
#include <linux/fs.h>
#include <linux/iopoll.h>
#include <linux/module.h>
#include <linux/mtd/mtd.h>
#include <linux/mtd/partitions.h>
#include <linux/mutex.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/slab.h>
#include <linux/vmalloc.h>
#include "b535-append/ledger.c"
#include "b535-append/journal.c"

#define MAX_RANGES 64
struct nand_range { u64 start, end; bool protected; };
static const char *write_ranges;
/* Process-lifetime (NOT devm) state: one request per named operation per boot, and the unknown-hardware latch,
 * must survive a sysfs unbind/rebind of the platform device (which frees and re-zeroes struct hi6932_nand_ro). */
static u32 b535_proof_claims;
static DECLARE_BITMAP(b535_settings_claims, 65);
static DECLARE_BITMAP(b535_pool_claims, 27*64);
static bool b535_rotation_claimed;
static unsigned b535_rotation_step, b535_rotation_cursor[2];
static bool b535_hw_unknown;

struct hi6932_nand_ro {
 void __iomem *regs, *buffer;
 struct mtd_info mtd;
 struct mutex lock;
 u8 page[2112];
 u8 pilot_scratch[2112], pilot_source[2080], pilot_expected[2112];
 u8 alias_scratch[2112],alias_expected[2112],alias_normal[2080];
 struct mtd_info alias_mtd;
 bool alias_registered;
 unsigned alias_issued,alias_programs,alias_erases;
 int alias_last_result,alias_registration_result;
 u8 witness_data[1040],witness_expect[2112],write_payload[2048];
 bool writer_active,writer_roles_valid;
 unsigned writer_issued,writer_completed;
 unsigned writer_index,writer_page,writer_mode;
 int writer_last_result,writer_last_ack;
 struct nand_range allowed[MAX_RANGES], partitions[MAX_RANGES];
 unsigned int nallowed, npartitions;
 bool map_valid, faulted, bbt_faulted;
 unsigned corrected_ecc_code;u32 corrected_error_counts;
 bool corrected_erased_pristine;
 struct dentry *debug_dir;
 u32 debug_page;
 struct b535_j_ctx *bbt;
 struct b535_private_bch_control *software_bch;
 u8 *bbt_logical;
 struct b535_intent_ctx *intent;
 bool intent_faulted; int intent_result;
 int bbt_result;
};
static const u32 saved_offsets[] = {0, 0xc, 0x10, 0x14, 0x18, 0x24};

static int hi6932_nand_ro_wait(struct hi6932_nand_ro *h)
{
 u32 status;
 int ret = readl_poll_timeout(h->regs + 0x28, status, status & 1, 10, 100000);
 if (!ret)
  ret = readl_poll_timeout(h->regs + 0x20, status, status & 1, 10, 100000);
 if (ret) { h->faulted = true; b535_hw_unknown = true; }
 return ret;
}
static void hi6932_nand_ro_save(struct hi6932_nand_ro *h, u32 *saved)
{
 int i;
 for (i = 0; i < ARRAY_SIZE(saved_offsets); i++)
  saved[i] = readl(h->regs + saved_offsets[i]);
}
static void hi6932_nand_ro_restore(struct hi6932_nand_ro *h, u32 *saved)
{
 int i;
 if(h->faulted)return;/* Controller lifetime unknown: no MMIO writes. */
 /* Never restore OP: replaying it could initiate a command. */
 for (i = 0; i < ARRAY_SIZE(saved_offsets); i++)
  writel(saved[i], h->regs + saved_offsets[i]);
}
static int hi6932_nand_ro_identify(struct hi6932_nand_ro *h)
{
 u32 saved[ARRAY_SIZE(saved_offsets)], id;
 int ret;
 hi6932_nand_ro_save(h, saved);
 writel(0, h->regs + 0x24);
 writel(0xff, h->regs + 0xc); /* Flash RESET, never program/erase */
 writel(0x7ff, h->regs + 0x2c);
 writel(0x44, h->regs + 0x1c);
 ret = hi6932_nand_ro_wait(h);
 if (ret) goto out;
 writel(0x90, h->regs + 0xc); /* READID */
 writel(0, h->regs + 0x10); writel(0, h->regs + 0x14);
 writel(saved[0] & ~0xf00, h->regs);
 writel(0x7ff, h->regs + 0x2c);
 writel(0x266, h->regs + 0x1c);
 ret = hi6932_nand_ro_wait(h);
 if (ret) goto out;
 id = readl(h->buffer);
 dev_info(h->mtd.dev.parent, "NAND ID=%08x, expecting ID1590aaf8 (manufacturer not established)\n", id);
 if (id != 0x1590aaf8) ret = -ENODEV;
out:
 hi6932_nand_ro_restore(h, saved);
 return ret;
}
/* The caller owns h->lock. Native 4SMB yields 2048 data +32 logical
 * spare bytes; a 64-byte logical OOB ABI pads the other32 with FF.
 * RAW mode preserves all2112 physical bytes including inline parity and
 * relocated BBM bytes. No firmware/data re-encoding is performed. */
static int hi6932_nand_ro_page(struct hi6932_nand_ro *h,u32 page,bool raw,bool stats)
{
 u32 saved[ARRAY_SIZE(saved_offsets)],status,errors;
 int ret,max_errors=0;
 if(!raw){h->corrected_ecc_code=3;h->corrected_error_counts=0;h->corrected_erased_pristine=false;}
 if (h->faulted) return -EIO;
 if (page>=131072) return -EINVAL;
 hi6932_nand_ro_save(h,saved);
 if (saved[0]!=0x483 || readl(h->regs+0xc4)!=0x222) return -EINVAL;
 writel(raw ? saved[0]&~0xf00 : saved[0],h->regs);
 writel(2112,h->regs+0x18);
 writel(0,h->regs+0x24);
 writel(0x3000,h->regs+0xc); /* READ0/READSTART only */
 writel(page<<16,h->regs+0x10);
 writel(page>>16,h->regs+0x14);
 writel(0x7ff,h->regs+0x2c);
 writel(0xa6e,h->regs+0x1c); /* READ_PAGE, never program/erase */
 ret=hi6932_nand_ro_wait(h);
 if (ret) goto out;
 status=readl(h->regs+0x28);
 if(!raw)h->corrected_ecc_code=(status>>5)&3;
 /* Unknown reserved ECC code must never validate data silently. */
 if (!raw && ((status>>5)&3)==3) {
  if (stats) h->mtd.ecc_stats.failed++;
  ret=-EBADMSG;goto out;
 }
 if (!raw && ((status>>5)&3)==2) {
  /* Erased physical pages have no programmed ECC. Accept only the exact
   * all-FF physical page; never mask genuine programmed-page ECC failures. */
  hi6932_nand_ro_restore(h,saved);
  ret=hi6932_nand_ro_page(h,page,true,false);
  if (ret>=0 && !memchr_inv(h->page,0xff,sizeof(h->page))){h->corrected_erased_pristine=true;return 0;}
  if (stats) h->mtd.ecc_stats.failed++;
  ret=ret<0 ? ret : -EBADMSG;
  goto out;
 }
 if (!raw && ((status>>5)&3)==1) {
  errors=readl(h->regs+0xa0);
  h->corrected_error_counts=errors;
  if (stats) h->mtd.ecc_stats.corrected+=(errors&0xff)+((errors>>8)&0xff);
  max_errors=max_t(int,errors&0xff,(errors>>8)&0xff);
 }
 memcpy_fromio(h->page,h->buffer,raw ? 2112 : 2080);
 if (!raw) memset(h->page+2080,0xff,32);
 ret=max_errors;
out:
 hi6932_nand_ro_restore(h,saved);
 return ret;
}
static int hi6932_nand_ro_read_oob(struct mtd_info *mtd,loff_t from,struct mtd_oob_ops *ops)
{
 struct hi6932_nand_ro *h=container_of(mtd,struct hi6932_nand_ro,mtd);
 size_t left=ops->len,oob_left=ops->ooblen,oob_offset=ops->ooboffs;
 unsigned int page,offset,capacity;
 int ret=0,max_errors=0;
 bool raw=ops->mode==MTD_OPS_RAW;
 ops->retlen=0; ops->oobretlen=0;
 if (ops->mode!=MTD_OPS_PLACE_OOB && ops->mode!=MTD_OPS_AUTO_OOB && !raw) return -EINVAL;
 if ((left&&!ops->datbuf)||(oob_left&&!ops->oobbuf)||from<0||(u64)from>mtd->size||left>mtd->size-(u64)from) return -EINVAL;
 capacity=ops->mode==MTD_OPS_AUTO_OOB ? 19 : 64;
 if (oob_left && (oob_offset>=capacity || (u64)from>=mtd->size)) return -EINVAL;
 page=from>>11; offset=from&2047;
 mutex_lock(&h->lock);
 while (left||oob_left) {
  size_t bytes=min_t(size_t,left,2048-offset);
  size_t spare=min_t(size_t,oob_left,capacity-oob_offset);
  unsigned int spare_base=2048+(ops->mode==MTD_OPS_AUTO_OOB ? 4 : 0);
  if (page>=131072) {ret=-EINVAL;break;}
  ret=hi6932_nand_ro_page(h,page,raw,true);
  if (ret<0) break;
  max_errors=max(max_errors,ret);
  if (bytes) memcpy(ops->datbuf+ops->retlen,h->page+offset,bytes);
  if (spare) memcpy(ops->oobbuf+ops->oobretlen,h->page+spare_base+oob_offset,spare);
  ops->retlen+=bytes; left-=bytes;
  ops->oobretlen+=spare; oob_left-=spare;
  page++; offset=0; oob_offset=0;
 }
 mutex_unlock(&h->lock);
 return ret<0 ? ret : max_errors;
}
static int b535_mtd_read_414(struct mtd_info *mtd, loff_t from,
                             size_t len, size_t *retlen, u_char *buf)
{
 struct mtd_oob_ops ops = { .mode = MTD_OPS_PLACE_OOB,
                            .len = len, .datbuf = buf };
 int ret = mtd->_read_oob(mtd, from, &ops);
 *retlen = ops.retlen;
 /* Keep the raw bitflip count: the 4.14 MTD core applies its threshold. */
 return ret;
}

/* Read-only diagnostic access uses exactly the same serialized transport.
 * RAW output is physical; corrected output has native-compatible FF padding. */
static ssize_t hi6932_nand_ro_debug_read_page(struct file *file,char __user *out,
                                           size_t count,loff_t *pos,bool raw)
{
 struct hi6932_nand_ro *h=file->private_data;
 u8 *data;
 ssize_t ret;
 if (!count||*pos>=2112) return 0;
 data=kmalloc(2112,GFP_KERNEL);
 if (!data) return -ENOMEM;
 mutex_lock(&h->lock);
 ret=hi6932_nand_ro_page(h,READ_ONCE(h->debug_page),raw,false);
 if (ret>=0) memcpy(data,h->page,2112);
 mutex_unlock(&h->lock);
 if (ret>=0) ret=simple_read_from_buffer(out,count,pos,data,2112);
 kfree(data);
 return ret;
}
static ssize_t hi6932_nand_ro_raw_debug_read(struct file *file,char __user *out,
                                          size_t count,loff_t *pos)
{return hi6932_nand_ro_debug_read_page(file,out,count,pos,true);}
static ssize_t hi6932_nand_ro_corrected_debug_read(struct file *file,char __user *out,
                                                size_t count,loff_t *pos)
{return hi6932_nand_ro_debug_read_page(file,out,count,pos,false);}
static const struct file_operations hi6932_nand_ro_raw_debug_ops={
 .owner=THIS_MODULE,.open=simple_open,
 .read=hi6932_nand_ro_raw_debug_read,.llseek=default_llseek,
};
static const struct file_operations hi6932_nand_ro_corrected_debug_ops={
 .owner=THIS_MODULE,.open=simple_open,
 .read=hi6932_nand_ro_corrected_debug_read,.llseek=default_llseek,
};
static void hi6932_nand_ro_debug_cleanup(void *data)
{
 struct hi6932_nand_ro *h=data;
 debugfs_remove_recursive(h->debug_dir);
}
/* Conservative factory-marker observation: first two and last two
 * pages. Read physical BBM at NAND column2048; never mark a block bad.
 * Flashing/BBT policy still requires comparison to a native block map. */
static int hi6932_nand_ro_bad_locked(struct mtd_info *mtd,loff_t ofs)
{
 struct hi6932_nand_ro *h=container_of(mtd,struct hi6932_nand_ro,mtd);
 static const u32 offsets[]={0,1,62,63};
 u32 first;
 int ret=0,i;
 if (ofs<0||(u64)ofs>=mtd->size) return -EINVAL;
 first=(ofs/0x20000)*64;
 for (i=0;i<ARRAY_SIZE(offsets);i++) {
  ret=hi6932_nand_ro_page(h,first+offsets[i],true,false);
  if (ret<0) break;
  if (h->page[2048]!=0xff||h->page[2049]!=0xff) {ret=1;break;}
 }
 return ret;
}
static int hi6932_nand_ro_block_isbad(struct mtd_info *mtd, loff_t ofs)
{
 struct hi6932_nand_ro *h=container_of(mtd,struct hi6932_nand_ro,mtd);
 int ret;
 mutex_lock(&h->lock);
 ret=hi6932_nand_ro_bad_locked(mtd,ofs);
 mutex_unlock(&h->lock);
 return ret;
}
static int hi6932_nand_ro_oob_free(struct mtd_info *mtd,int section,struct mtd_oob_region *region)
{
 if (section) return -ERANGE;
 region->offset=4; region->length=19;
 return 0;
}
static int hi6932_nand_ro_oob_ecc(struct mtd_info *mtd,int section,struct mtd_oob_region *region)
{return -ERANGE;} /* Native layout exposes no parity bytes in logical OOB. */
static const struct mtd_ooblayout_ops hi6932_nand_ro_ooblayout={
 .free=hi6932_nand_ro_oob_free,.ecc=hi6932_nand_ro_oob_ecc,
};
/* Snapshot the immutable module allowlist and DT partition map at probe.
 * Unknown space, overlapping partitions and malformed maps fail closed. */
static int hi6932_write_policy_init(struct hi6932_nand_ro *h)
{
 static const char * const forbidden[] = {
  "m3boot", "fastboot", "fastbootbk", "nvimg", "nvdefault", "nvbacklte",
  "nvdload", "nvsys", "oeminfo", "kernel", "kernelbk", "dts", "dtsbk",
  "m3image", "m3imagebk", "teeos", "teeosbk", "secdata", "secbkdata"
 };
 struct device_node *parts, *child;
 char *copy, *cursor, *item, *size;
 unsigned int i, j;
 int ret = 0;

 copy = kstrdup(write_ranges, GFP_KERNEL);
 if (!copy) return -ENOMEM;
 cursor = copy;
 while (*cursor && (item = strsep(&cursor, ","))) {
  struct nand_range *r;
  u64 len;
  if (h->nallowed == MAX_RANGES || !*item) { ret = -EINVAL; break; }
  size = strchr(item, ':');
  if (!size) { ret = -EINVAL; break; }
  *size++ = 0;
  r = &h->allowed[h->nallowed];
  if (kstrtoull(item, 16, &r->start) || kstrtoull(size, 16, &len) ||
      !len || r->start >= h->mtd.size || len > h->mtd.size-r->start ||
      !IS_ALIGNED(r->start, h->mtd.erasesize) ||
      !IS_ALIGNED(len, h->mtd.erasesize)) { ret = -EINVAL; break; }
  r->end = r->start + len;
  h->nallowed++;
  if (!cursor) break;
  if (!*cursor) { ret = -EINVAL; break; }
 }
 kfree(copy);
 if (ret) return ret;
 parts = of_get_child_by_name(h->mtd.dev.of_node, "partitions");
 if (!parts) return 0;
 if (!of_device_is_compatible(parts, "fixed-partitions")) goto out;
 for_each_child_of_node(parts, child) {
  struct nand_range *r;
  const __be32 *reg;
  const char *name;
  int bytes, na = of_n_addr_cells(child), ns = of_n_size_cells(child);
  u64 len;
  if (h->npartitions == MAX_RANGES || na < 1 || na > 2 || ns < 1 || ns > 2)
   goto invalid;
  reg = of_get_property(child, "reg", &bytes);
  if (!reg || bytes != (na+ns)*sizeof(*reg) ||
      of_property_read_string(child, "label", &name)) goto invalid;
  r = &h->partitions[h->npartitions];
  r->start = of_read_number(reg, na);
  len = of_read_number(reg+na, ns);
  if (!len || r->start >= h->mtd.size || len > h->mtd.size-r->start)
   goto invalid;
  r->end = r->start+len;
  for (i=0; i<ARRAY_SIZE(forbidden); i++)
   if (!strcmp(name, forbidden[i]) &&
       true) r->protected = true;
  /* families by prefix: a renamed/backup variant of a boot-critical partition stays protected */
  {
   static const char * const prefixes[] = {"m3", "fastboot", "nv", "oem", "kernel", "dts", "teeos", "sec", "ptable", "xloader"};
   for (i=0; i<ARRAY_SIZE(prefixes); i++)
    if (!strncmp(name, prefixes[i], strlen(prefixes[i])) &&
        true) r->protected = true;
  }
  if (of_property_read_bool(child, "read-only")) r->protected = true;
  for (j=0; j<h->npartitions; j++)
   if (r->start < h->partitions[j].end && r->end > h->partitions[j].start)
    goto invalid;
  h->npartitions++;
 }
 h->map_valid = h->npartitions != 0;
 goto out;
invalid:
 of_node_put(child);
out:
 of_node_put(parts);
 return 0;
}

/* All MTD and private callbacks reject mutation. No program/erase transport. */
static int hi6932_nand_erase(struct mtd_info *mtd,struct erase_info *i)
{(void)mtd;(void)i;return -EROFS;}
static int hi6932_nand_write_oob(struct mtd_info *mtd,loff_t to,struct mtd_oob_ops *ops)
{(void)mtd;(void)to;ops->retlen=0;ops->oobretlen=0;return -EROFS;}

/* READ-ONLY BBT scanner. No initialize/retire/erase entry point exists. */
static const u32 b535_bbt_banks[2]={0xee20000U,0xee60000U};
static const u8 b535_bbt_map_sha[32]={0xda,0xe0,0x30,0xfe,0x9f,0x82,0x5b,0x48,0x0f,0x1c,0xbb,0x54,0x4f,0x7e,0x62,0x5b,0x77,0x25,0x18,0xcf,0x30,0xae,0x00,0x0f,0xc3,0xe9,0x4a,0x5c,0x09,0x46,0xef,0x05};
static int b535_bbt_corrected(void *opaque,unsigned bank,unsigned slot,u8 out[2048],int *ecc,unsigned *nbits)
{
 struct hi6932_nand_ro *h=opaque;int ret;
 if(bank>=2 || slot>=64)return -EINVAL;
 if(h->bbt_faulted)return -EIO;
 ret=hi6932_nand_ro_page(h,(b535_bbt_banks[bank]>>11)+slot,false,false);
 if(ret || (h->corrected_ecc_code!=0 && !(h->corrected_ecc_code==2 && h->corrected_erased_pristine))){h->bbt_faulted=true;return -EBADMSG;}
 *ecc=h->corrected_ecc_code==2?B535_ECC_ERASED:B535_ECC_OK;*nbits=0;
 memcpy(out,h->page,2048);return 0;
}
static int b535_bbt_raw(void *opaque,unsigned bank,unsigned slot,u8 out[2112])
{
 struct hi6932_nand_ro *h=opaque;int ret;
 if(bank>=2 || slot>=64)return -EINVAL;
 if(h->bbt_faulted)return -EIO;
 ret=hi6932_nand_ro_page(h,(b535_bbt_banks[bank]>>11)+slot,true,false);
 if(ret){h->bbt_faulted=true;return ret;}
 if(memchr_inv(h->page,0xff,2112)){
  u8 *logical=h->bbt_logical;unsigned n=0,i;
  for(i=0;i<1040;i++)logical[n++]=h->page[i];
  for(i=1054;i<2048;i++)logical[n++]=h->page[i];
  for(i=2050;i<2064;i++)logical[n++]=h->page[i];
  ret=b535_native_record_verify_buf(h->software_bch,logical,h->page,h->witness_data,h->witness_expect);
  if(ret){h->bbt_faulted=true;return ret;}
 }
 memcpy(out,h->page,2112);return 0;
}
static int b535_bbt_program_RO(void *opaque,unsigned bank,unsigned slot,const u8 in[2048])
{(void)opaque;(void)bank;(void)slot;(void)in;return -EROFS;}
static void b535_bbt_free(void *p){kvfree(p);}
static void b535_bch_free(void *p){b535_private_bch_free(p);}
/* Caller holds the controller mutex. Same-read ECC snapshot plus an exact
 * software-BCH physical witness. Unknown/corrected content fails metadata
 * admission; timeout also latches the driver's global NAND lifetime fault. */
static int b535_data_gate(struct hi6932_nand_ro *h);
static int b535_intent_read_RO(void *opaque,unsigned region,unsigned slot,u8 out[2048])
{
 struct hi6932_nand_ro *h=opaque;u32 offset;int ret;
 lockdep_assert_held(&h->lock);
 if(b535_data_gate(h))return B535_FAULT;
 ret=b535_role_metadata_page(region,slot,0,&offset);if(ret)return ret;
 ret=hi6932_nand_ro_page(h,offset>>11,false,false);
 if(ret || (h->corrected_ecc_code!=0 && !(h->corrected_ecc_code==2 && h->corrected_erased_pristine)))goto fail;
 memcpy(out,h->page,2048);
 ret=hi6932_nand_ro_page(h,offset>>11,true,false);if(ret)goto fail;
 ret=b535_native_record_verify_buf(h->software_bch,out,h->page,h->witness_data,h->witness_expect);if(ret)goto fail;
 return 0;
fail:
 h->intent_faulted=true;return B535_FAULT;
}
/* SPDX-License-Identifier: GPL-2.0-only */
/* PATCH PROPOSAL against inputs/intent-data-ro-backend-v2/data-read-callbacks.inc
 * (sha256 4340fc90...). Read-only: still no program/erase command, no override.
 * Needs in struct hi6932_nand_ro: u8 witness_data[1040], witness_expect[2112]
 * (devm_kzalloc'd with the controller, never on a stack) and the native-record
 * _buf functions.  Changes, each pinned by a harness test (see REPORT.txt):
 *  F1 latched/transport failures never alias B535_MEDIA (-5 == -EIO)
 *  F2 explicit runtime lock-ownership gate (lockdep_assert_held is only a
 *     debug annotation and does not stop the I/O)
 *  F3 bbt_faulted joins the fail-stop gate
 *  F4 caller buffer must not alias controller workspace
 *  F5 no allocation inside the mutation transaction
 */
static int b535_data_xerr(int rc)
{
 /* Transport/BCH errnos share numeric values with ledger outcomes
  * (-EIO == B535_MEDIA, -EINTR == B535_CUT, -EPERM == B535_ERR).  Only
  * b535_data_* below may ever produce B535_MEDIA. */
 if(rc>=0||rc==B535_MEDIA||rc==B535_CUT||rc==B535_ERR)return B535_FAULT;
 return rc;
}
static int b535_data_gate(struct hi6932_nand_ro *h)
{
 if(!h)return B535_FAULT;
 lockdep_assert_held(&h->lock);
 /* No latch write here: flags are lock protected and we do not own the lock. */
 if(!mutex_is_locked(&h->lock))return B535_FAULT;
 if(h->faulted||h->intent_faulted||h->bbt_faulted)return B535_FAULT;
 if(h->writer_active&&(!h->intent||h->intent->faulted||h->intent->opaque!=h||
    memcmp(h->intent->map,b535_intent_legacy_identity(),32)||
    memcmp(h->intent->bound_role_sha,b535_intent_role_identity(),32))){
  h->intent_faulted=true;if(h->intent)h->intent->faulted=1;return B535_FAULT;
 }

 return 0;
}
static bool b535_data_overlap(const void *a,size_t an,const void *b,size_t bn)
{
 uintptr_t x=(uintptr_t)a,y=(uintptr_t)b;
 return x<y+bn && y<x+an;
}
static int b535_data_pristine_RO(void *opaque,unsigned index)
{
 struct hi6932_nand_ro *h=opaque;u32 offset;int ret;
 ret=b535_data_gate(h);if(ret)return ret;
 ret=b535_role_data_page(index,0,&offset);if(ret)return ret;
 for(unsigned page=0;page<64;page++){
  ret=hi6932_nand_ro_page(h,(offset>>11)+page,true,false);
  if(ret){h->intent_faulted=true;return b535_data_xerr(ret);}
  /* Nonpristine is a software precondition refusal, not a retirement proof. */
  if(memchr_inv(h->page,0xff,2112))return B535_MEDIA;
 }
 return 0;
}
static int b535_data_verify_RO(void *opaque,unsigned index,unsigned page,const u8 expected[2048])
{
 struct hi6932_nand_ro *h=opaque;u32 offset;int ret;
 ret=b535_data_gate(h);if(ret)return ret;
 if(h->writer_active&&h->writer_mode==1&&
    (index!=h->writer_index||
     (h->writer_page==B535_PAGE_ERASE?(expected!=NULL):(page!=h->writer_page||expected!=h->write_payload)))){
  h->intent_faulted=true;h->intent->faulted=1;return B535_FAULT;
 }
 ret=b535_role_data_page(index,page,&offset);if(ret)return ret;
 if(!expected){
  ret=hi6932_nand_ro_page(h,offset>>11,true,false);
  if(ret)goto fail;
  return memchr_inv(h->page,0xff,2112)?B535_MEDIA:0;
 }
 if(b535_data_overlap(expected,2048,h->bbt_logical,2048)||
    b535_data_overlap(expected,2048,h->page,sizeof(h->page))||
    b535_data_overlap(expected,2048,h->witness_data,sizeof(h->witness_data))||
    b535_data_overlap(expected,2048,h->witness_expect,sizeof(h->witness_expect))){
  h->intent_faulted=true;return -EINVAL;
 }
 ret=hi6932_nand_ro_page(h,offset>>11,false,false);
 if(ret || (h->corrected_ecc_code!=0 && !(h->corrected_ecc_code==2 && h->corrected_erased_pristine)))goto fail;
 memcpy(h->bbt_logical,h->page,2048);
 ret=hi6932_nand_ro_page(h,offset>>11,true,false);if(ret)goto fail;
 ret=b535_native_record_verify_buf(h->software_bch,h->bbt_logical,h->page,h->witness_data,h->witness_expect);if(ret)goto fail;
 return memcmp(expected,h->bbt_logical,2048)?B535_MEDIA:0;
fail:
 h->intent_faulted=true;return b535_data_xerr(ret<0?ret:-EBADMSG);
}

static int b535_writer_DT_binding(struct hi6932_nand_ro *h);
#include "writer-backend.inc"

static int b535_intent_DT_roles_RO(struct hi6932_nand_ro *h)
{
 static const char *const labels[]={"b535-bbt-bank0","b535-bbt-bank1","b535-intent-bank0","b535-intent-bank1"};
 struct device_node *parts,*child;unsigned found=0,r;int ret=0;
 parts=of_get_child_by_name(h->mtd.dev.of_node,"partitions");if(!parts)return -EINVAL;
 for_each_child_of_node(parts,child){
  const char *label;const __be32 *reg;int bytes;
  if(of_property_read_string(child,"label",&label))continue;
  for(r=0;r<4;r++)if(!strcmp(label,labels[r])){
   u32 offset;
   reg=of_get_property(child,"reg",&bytes);
   if(b535_role_metadata_page(r,0,0,&offset)||!reg||bytes!=8||be32_to_cpu(reg[0])!=offset||be32_to_cpu(reg[1])!=0x20000||!of_property_read_bool(child,"read-only")||(found&BIT(r))){ret=-EINVAL;of_node_put(child);goto out;}
   found|=BIT(r);
  }
 }
 if(found!=15)ret=-EINVAL;
out:
 of_node_put(parts);return ret;
}
#include "fixed-chip-map.inc"
static int b535_writer_DT_binding(struct hi6932_nand_ro *h)
{
 struct device_node *n=h->mtd.dev.of_node,*parts,*child;
 const u8 *sha;u32 fmt,offsets[27],addr_cells,size_cells;int bytes,rc=0;unsigned found=0;u64 partition_seen=0;
 if(!h->map_valid)return -EINVAL;
 if(of_property_read_u32(n,"huawei,intent-format",&fmt)||fmt!=3)return -EINVAL;
 sha=of_get_property(n,"huawei,intent-role-sha256",&bytes);
 if(!sha||bytes!=32||memcmp(sha,b535_intent_role_identity(),32))return -EINVAL;
 sha=of_get_property(n,"huawei,legacy-bbt-map-sha256",&bytes);
 if(!sha||bytes!=32||memcmp(sha,b535_intent_legacy_identity(),32))return -EINVAL;
 if(of_property_count_u32_elems(n,"huawei,data-block-offsets")!=27||
    of_property_read_u32_array(n,"huawei,data-block-offsets",offsets,27))return -EINVAL;
 for(unsigned i=0;i<27;i++){u32 off;if(b535_role_data_page(i,0,&off)||offsets[i]!=off)return -EINVAL;}
 if(b535_intent_DT_roles_RO(h))return -EINVAL;
 parts=of_get_child_by_name(n,"partitions");if(!parts)return -EINVAL;
 if(!of_device_is_compatible(parts,"fixed-partitions")||of_property_read_u32(parts,"#address-cells",&addr_cells)||addr_cells!=1||of_property_read_u32(parts,"#size-cells",&size_cells)||size_cells!=1){rc=-EINVAL;goto out;}
 for_each_child_of_node(parts,child){
  const __be32 *reg;u64 start,len;const char *label;
  reg=of_get_property(child,"reg",&bytes);
  if(!reg||bytes!=8||of_property_read_string(child,"label",&label)||!of_property_read_bool(child,"read-only")){rc=-EINVAL;of_node_put(child);goto out;}
  start=be32_to_cpu(reg[0]);len=be32_to_cpu(reg[1]);
  if(!len||start+len>0x10000000ULL){rc=-EINVAL;of_node_put(child);goto out;}
  {unsigned m;
   for(m=0;m<ARRAY_SIZE(b535_fixed_chip_map);m++)if(!strcmp(label,b535_fixed_chip_map[m].label))break;
   if(m==ARRAY_SIZE(b535_fixed_chip_map)||(partition_seen&BIT_ULL(m))||
      start!=b535_fixed_chip_map[m].start||len!=b535_fixed_chip_map[m].length){rc=-EINVAL;of_node_put(child);goto out;}
   partition_seen|=BIT_ULL(m);
  }

  for(unsigned i=0;i<27;i++)if(offsets[i]>=start&&(u64)offsets[i]+0x20000<=start+len){
   if(strncmp(label,"b535-free-",10)||(found&BIT(i))){rc=-EINVAL;of_node_put(child);goto out;}
   found|=BIT(i);
  }
 }
 if(found!=0x7ffffffU||partition_seen!=(BIT_ULL(41)-1))rc=-EINVAL;
out:
 of_node_put(parts);return rc;
}
#include "online-pilot-interface.inc"
#include "online-alias-mtd.inc"

static ssize_t writer_status_show(struct device *dev,struct device_attribute *attr,char *buf)
{
 struct hi6932_nand_ro *h=dev_get_drvdata(dev);ssize_t n;(void)attr;
 mutex_lock(&h->lock);
 n=b535_sysfs_emit(buf,"hard_gate=%u core_gate=%u armed=%u roles_valid=%u active=%u possible_commands=%u completed_commands=%u result=%d ack=%d driver_faulted=%u intent_faulted=%u context_faulted=%u\n",B535_WRITER_HW_ENABLE,b535_intent_hw_arm(),writer_arm,h->writer_roles_valid,h->writer_active,h->writer_issued,h->writer_completed,h->writer_last_result,h->writer_last_ack,h->faulted,h->intent_faulted,h->intent->faulted);
 mutex_unlock(&h->lock);return n;
}
static DEVICE_ATTR_RO(writer_status);
/* Initial proof interface: each named operation is accepted at most once per
 * boot, and only DATA index0 pages0..2/erase0 are exposed. RAM claim precedes
 * any session/command; a failed/ambiguous request cannot be replayed. */
static int b535_writer_request_once(struct hi6932_nand_ro *h,unsigned bit)
{
 int rc;
 mutex_lock(&h->lock);
 rc=b535_data_gate(h);
 if(!rc&&(!B535_WRITER_HW_ENABLE||!B535_INTENT_HW_ARM||!writer_arm))rc=B535_EROFS;
 if(!rc&&(b535_proof_claims&BIT(bit)))rc=B535_EROFS;
 if(!rc)b535_proof_claims|=BIT(bit);
 mutex_unlock(&h->lock);return rc;
}
/* Explicit experimental requests; all generic MTD/raw/OOB/debug writers
 * remain EROFS. Boot does not bind, migrate, recover, rotate or mutate. */
static ssize_t writer_migrate_store(struct device *dev,struct device_attribute *attr,const char *buf,size_t count)
{
 struct hi6932_nand_ro *h=dev_get_drvdata(dev);int rc;(void)attr;
 if(!sysfs_streq(buf,"migrate"))return -EINVAL;
 rc=b535_writer_request_once(h,0);if(rc)return b535_writer_errno(rc);
 mutex_lock(&h->lock);
 rc=b535_writer_session_begin(h,2);
 if(!rc)rc=b535_intent_migrate(h->intent);
 h->writer_last_result=rc;h->writer_last_ack=B535_ACK_NONE;
 h->writer_active=false;h->writer_mode=0;
 mutex_unlock(&h->lock);
 return rc?b535_writer_errno(rc):count;
}
static DEVICE_ATTR_WO(writer_migrate);
static ssize_t writer_erase_store(struct device *dev,struct device_attribute *attr,const char *buf,size_t count)
{
 struct hi6932_nand_ro *h=dev_get_drvdata(dev);unsigned index;int ack,rc;(void)attr;
 if(kstrtouint(buf,10,&index)||index!=0)return -EINVAL;
 rc=b535_writer_request_once(h,4);if(rc)return b535_writer_errno(rc);
 rc=b535_writer_transaction(h,index,B535_PAGE_ERASE,NULL,&ack);
 return rc?b535_writer_errno(rc):(ack==B535_ACK_COMMIT_DURABLE?(ssize_t)count:-EIO);
}
static DEVICE_ATTR_WO(writer_erase);
static ssize_t writer_page_write(struct file *file,struct kobject *kobj,struct bin_attribute *attr,char *buf,loff_t pos,size_t count)
{
 struct hi6932_nand_ro *h=dev_get_drvdata(kobj_to_dev(kobj));int ack,rc;(void)file;(void)attr;
 if(pos<0||pos>2*2048||(pos&2047)||count!=2048)return -EINVAL;
 rc=b535_writer_request_once(h,1+pos/2048);if(rc)return b535_writer_errno(rc);
 rc=b535_writer_transaction(h,pos/0x20000,(pos%0x20000)/2048,(u8*)buf,&ack);
 return rc?b535_writer_errno(rc):(ack==B535_ACK_COMMIT_DURABLE?(ssize_t)count:-EIO);
}
static struct bin_attribute bin_attr_writer_page={.attr={.name="writer_page",.mode=0200},.size=27*0x20000,.write=writer_page_write};
/* Append-only first-generation publish. DATA1 pages0..63 contain the
 * archive; DATA2 page0 publishes its root AFTER all extent acknowledgements.
 * No erase, migration, rotation or arbitrary physical address is exposed. */
static ssize_t settings_page_write(struct file *file,struct kobject *kobj,struct bin_attribute *attr,char *buf,loff_t pos,size_t count)
{
 struct hi6932_nand_ro *h=dev_get_drvdata(kobj_to_dev(kobj));
 unsigned ordinal,index,page;int rc,ack;(void)file;(void)attr;
 if(pos<0||(pos&2047)||pos>=65*2048||count!=2048)return -EINVAL;
 ordinal=pos/2048;index=ordinal<64?1:2;page=ordinal<64?ordinal:0;
 mutex_lock(&h->lock);
 rc=b535_data_gate(h);
 if(!rc&&(!B535_WRITER_HW_ENABLE||!B535_INTENT_HW_ARM||!writer_arm))rc=B535_EROFS;
 if(!rc&&test_and_set_bit(ordinal,b535_settings_claims))rc=B535_EROFS;
 mutex_unlock(&h->lock);
 if(rc)return b535_writer_errno(rc);
 rc=b535_writer_transaction(h,index,page,(u8*)buf,&ack);
 return rc?b535_writer_errno(rc):(ack==B535_ACK_COMMIT_DURABLE?(ssize_t)count:-EIO);
}
static struct bin_attribute bin_attr_settings_page={.attr={.name="settings_page",.mode=0200},.size=65*2048,.write=settings_page_write};
/* Role-relative fresh-page writes. Never accepts a raw NAND address. */
static ssize_t settings_pool_page_write(struct file *file,struct kobject *kobj,struct bin_attribute *attr,char *buf,loff_t pos,size_t count)
{
 struct hi6932_nand_ro *h=dev_get_drvdata(kobj_to_dev(kobj));
 unsigned ordinal,index,page;int rc,ack;(void)file;(void)attr;
 if(pos<64*2048||(pos&2047)||pos>=27*64*2048||count!=2048)return -EINVAL;
 ordinal=pos/2048;index=ordinal/64;page=ordinal%64;
 mutex_lock(&h->lock);rc=b535_data_gate(h);
 if(!rc&&(!B535_WRITER_HW_ENABLE||!B535_INTENT_HW_ARM||!writer_arm))rc=B535_EROFS;
 if(!rc&&test_and_set_bit(ordinal,b535_pool_claims))rc=B535_EROFS;
 mutex_unlock(&h->lock);if(rc)return b535_writer_errno(rc);
 rc=b535_writer_transaction(h,index,page,(u8*)buf,&ack);
 return rc?b535_writer_errno(rc):(ack==B535_ACK_COMMIT_DURABLE?(ssize_t)count:-EIO);
}
static struct bin_attribute bin_attr_settings_pool_page={.attr={.name="settings_pool_page",.mode=0200},.size=27*64*2048,.write=settings_pool_page_write};
static ssize_t settings_rotate_store(struct device *dev,struct device_attribute *attr,const char *buf,size_t count)
{
 struct hi6932_nand_ro *h=dev_get_drvdata(dev);int rc;(void)attr;
 if(!sysfs_streq(buf,"rotate"))return -EINVAL;
 mutex_lock(&h->lock);
 rc=b535_data_gate(h);if(rc)goto done;
 if(!B535_WRITER_HW_ENABLE||!B535_INTENT_HW_ARM||!writer_arm||b535_rotation_claimed){rc=B535_EROFS;goto done;}
 b535_rotation_claimed=true;
 rc=b535_writer_session_begin(h,3);if(rc)goto done;
 /* Only a clean, no-open-operation checkpoint is exposed by this endpoint. */
 if(h->intent->quarantine||h->intent->retired_either||!h->intent->mirrors_identical){rc=B535_EROFS;goto done;}
 b535_rotation_step=0;b535_rotation_cursor[0]=b535_rotation_cursor[1]=0;
 rc=b535_intent_rotate(h->intent);
 if(!rc&&(b535_rotation_step!=2||b535_rotation_cursor[0]!=2||b535_rotation_cursor[1]!=2))rc=b535_writer_fault(h);
 if(!rc)b535_rotation_claimed=false; /* only a fully verified completed rotation may release the claim */
 done:
 h->writer_last_result=rc;h->writer_last_ack=B535_ACK_NONE;h->writer_active=false;h->writer_mode=0;
 mutex_unlock(&h->lock);return rc?b535_writer_errno(rc):count;
}
static DEVICE_ATTR_WO(settings_rotate);
/* DATA role only; the userspace GC retains the newest root and predecessor.
 * NV, boot, BBT and intent-bank addresses cannot enter this endpoint. */
static ssize_t settings_pool_erase_store(struct device *dev,struct device_attribute *attr,const char *buf,size_t count)
{
 struct hi6932_nand_ro *h=dev_get_drvdata(dev);unsigned index;int ack,rc;(void)attr;
 if(kstrtouint(buf,10,&index)||index<1||index>=27)return -EINVAL;
 rc=b535_writer_transaction(h,index,B535_PAGE_ERASE,NULL,&ack);
 if(rc||ack!=B535_ACK_COMMIT_DURABLE)return rc?b535_writer_errno(rc):-EIO;
 mutex_lock(&h->lock);bitmap_clear(b535_pool_claims,index*64,64);mutex_unlock(&h->lock);
 return count;
}
static DEVICE_ATTR_WO(settings_pool_erase);
static ssize_t bbt_status_show(struct device *dev,struct device_attribute *attr,char *buf)
{
 struct hi6932_nand_ro *h=dev_get_drvdata(dev);struct b535_j_ctx *b=h->bbt;(void)attr;
 return b535_sysfs_emit(buf,"result=%d state=%d generation=%llu bad=%08x next=%u,%u armed=0 allow_init=0 driver_faulted=%d metadata_faulted=%d no_program_transport=1 no_erase_transport=1\n",h->bbt_result,b->state,(unsigned long long)b->auth.generation,b->auth.bad,b->bank[0].next,b->bank[1].next,h->faulted,h->bbt_faulted);
}
static DEVICE_ATTR_RO(bbt_status);
static ssize_t intent_status_show(struct device *dev,struct device_attribute *attr,char *buf)
{
 struct hi6932_nand_ro *h=dev_get_drvdata(dev);struct b535_intent_ctx *c=h->intent;(void)attr;
 return b535_sysfs_emit(buf,"result=%d wire=INT3 record_bytes=136 roles=27,2,2 hw_arm=%d migrated=%d identical=%d writable=%d journal_damaged=%d bbt_uncertain=%d faulted=%d metadata_faulted=%d generation=%llu bad=%08x intent_used=%u,%u quarantine=%08x programs=%u erases=%u data_callbacks=%u\n",h->intent_result,b535_intent_hw_arm(),c->migrated,c->mirrors_identical,c->pool_writable,c->journal_damaged,c->bbt_uncertain,c->faulted,h->intent_faulted,(unsigned long long)c->bbt_view.authoritative.generation,c->bbt_view.authoritative.bad,c->intent_used[0],c->intent_used[1],c->quarantine,c->meta_programs,c->erase_callbacks,c->data_callbacks);
}
static DEVICE_ATTR_RO(intent_status);
static ssize_t pool_pristine_show(struct device *dev,struct device_attribute *attr,char *buf)
{
 struct hi6932_nand_ro *h=dev_get_drvdata(dev);int ret=0;unsigned checked=0,verified=0;(void)attr;
 mutex_lock(&h->lock);
 for(unsigned i=0;i<27;i++){
  ret=b535_data_pristine_RO(h,i);if(ret)break;
  memset(h->intent->scratch,0xff,2048);
  for(unsigned p=0;p<64;p++){ret=b535_data_verify_RO(h,i,p,h->intent->scratch);if(ret)break;verified++;}
  if(ret)break;
  checked++;
 }
 mutex_unlock(&h->lock);
 return b535_sysfs_emit(buf,"result=%d fully_checked_blocks=%u verified_pages=%u pages_per_block=64 raw_bytes=2112 hw_arm=0 admission=0\n",ret,checked,verified);
}
static DEVICE_ATTR_RO(pool_pristine);


static struct attribute *b535_status_attrs[]={
 &dev_attr_online_alias_status.attr,&dev_attr_online_pilot_status.attr,&dev_attr_online_pilot_program.attr,&dev_attr_online_pilot_verify.attr,&dev_attr_online_pilot_erase.attr,
 &dev_attr_bbt_status.attr,&dev_attr_intent_status.attr,&dev_attr_pool_pristine.attr,
 &dev_attr_writer_status.attr,&dev_attr_writer_migrate.attr,&dev_attr_writer_erase.attr,&dev_attr_settings_rotate.attr,&dev_attr_settings_pool_erase.attr,NULL,
};
static struct bin_attribute *b535_writer_bin_attrs[]={&bin_attr_writer_page,&bin_attr_settings_page,&bin_attr_settings_pool_page,NULL};
static const struct attribute_group b535_attributes={.attrs=b535_status_attrs,.bin_attrs=b535_writer_bin_attrs};

static int hi6932_nand_ro_probe(struct platform_device *pdev)
{
 struct hi6932_nand_ro *h;
 void __iomem *crg;
 u32 gates, inherited_cfg, inherited_ecc;
 int ret;
 if (b535_hw_unknown) return b535_err_probe(&pdev->dev, -EIO, "NAND controller state unknown after a latched fault; reboot required\n");
 h = devm_kzalloc(&pdev->dev, sizeof(*h), GFP_KERNEL);
 if (!h) return -ENOMEM;
 /* Read shared clock status only. No unsolicited PLL/gate changes. */
 crg = ioremap(0x90000000, 0x1000);
 if (!crg) return -ENOMEM;
 gates = readl(crg + 0xc); iounmap(crg);
 dev_info(&pdev->dev,"Inherited NAND CRG gates=%08x clock17=%u (observation only)\n",gates,!!(gates & BIT(17)));
 if (!(gates & BIT(17))) return b535_err_probe(&pdev->dev, -EAGAIN, "NAND clock not enabled\n");
 h->regs = b535_devm_ioremap_resource(pdev, 0);
 if (IS_ERR(h->regs)) return PTR_ERR(h->regs);
 h->buffer = b535_devm_ioremap_resource(pdev, 1);
 if (IS_ERR(h->buffer)) return PTR_ERR(h->buffer);
 inherited_cfg = readl(h->regs);
 inherited_ecc = readl(h->regs + 0xc4);
 dev_info(&pdev->dev,"Inherited NAND CFG=%08x ECCc4=%08x CRG=%08x before exact guard; no normalization\n",inherited_cfg,inherited_ecc,gates);
 if (inherited_cfg != 0x483 || inherited_ecc != 0x222)
  return b535_err_probe(&pdev->dev, -EINVAL, "Unverified NAND geometry/ECC configuration: CFG=%08x ECCc4=%08x CRG=%08x (expected CFG00000483 ECC00000222)\n",inherited_cfg,inherited_ecc,gates);
 mutex_init(&h->lock);
 h->mtd.dev.parent = &pdev->dev;
 mtd_set_of_node(&h->mtd, pdev->dev.of_node);
 ret = hi6932_nand_ro_identify(h);
 if (ret) return b535_err_probe(&pdev->dev, ret, "NAND identity failed\n");
 h->mtd.name = "b535-nand-rw";
 h->mtd.owner = THIS_MODULE;
 h->mtd.type = MTD_NANDFLASH;
 h->mtd.flags = MTD_CAP_NANDFLASH & ~MTD_WRITEABLE;
 h->mtd.size = 0x10000000;
 h->mtd.erasesize = 0x20000;
 h->mtd.writesize = 2048;
 h->mtd.writebufsize = 2048;
 h->mtd.oobsize = 64;
 h->mtd.ecc_strength = 4; /* Prototype metadata; resolve actual correction strength before production/UBI */
 h->mtd.ecc_step_size = 1024; /* Two 4SMB codewords in one2KiB page */
 h->mtd.oobavail = 19;
 mtd_set_ooblayout(&h->mtd,&hi6932_nand_ro_ooblayout);
 h->mtd._read = b535_mtd_read_414;
 h->mtd._read_oob = hi6932_nand_ro_read_oob;
 h->mtd._erase = hi6932_nand_erase;
 h->mtd._write_oob = hi6932_nand_write_oob;
 write_ranges = "";
 ret=hi6932_write_policy_init(h);
 if(ret)return b535_err_probe(&pdev->dev,ret,"Invalid read-only partition map\n");
 h->mtd._block_isbad = hi6932_nand_ro_block_isbad;
 h->software_bch=b535_private_bch_init(14,8,0x4443,true);
 if(!h->software_bch)return -ENOMEM;
 ret=devm_add_action_or_reset(&pdev->dev,b535_bch_free,h->software_bch);if(ret)return ret;
 h->bbt_logical=devm_kmalloc(&pdev->dev,2048,GFP_KERNEL);
 if(!h->bbt_logical)return -ENOMEM;
 h->bbt=kvzalloc(sizeof(*h->bbt),GFP_KERNEL);
 if(!h->bbt)return -ENOMEM;
 ret=devm_add_action_or_reset(&pdev->dev,b535_bbt_free,h->bbt);if(ret)return ret;
 h->bbt->ops=(struct b535_j_ops){b535_bbt_corrected,b535_bbt_raw,b535_bbt_program_RO};
 h->bbt->opaque=h;h->bbt->armed=0;h->bbt->allow_init=0;h->bbt->controller_ready=1;
 memcpy(h->bbt->map,b535_bbt_map_sha,32);
 mutex_lock(&h->lock);h->bbt_result=b535_j_load(h->bbt);mutex_unlock(&h->lock);
 dev_info(&pdev->dev,"BBT journal RO result=%d state=%d generation=%llu bad=%08x armed=0 allow_init=0 data_ok=%d; no program/erase transport\n",h->bbt_result,h->bbt->state,(unsigned long long)h->bbt->auth.generation,h->bbt->auth.bad,h->bbt->data_ok);
 ret=b535_intent_DT_roles_RO(h);if(ret)return b535_err_probe(&pdev->dev,ret,"Intent role DT mismatch\n");
 h->intent=kvzalloc(sizeof(*h->intent),GFP_KERNEL);if(!h->intent)return -ENOMEM;
 ret=devm_add_action_or_reset(&pdev->dev,b535_bbt_free,h->intent);if(ret)return ret;
 h->intent->ops=(struct b535_intent_ops){b535_intent_read_RO,b535_writer_metadata_program,b535_writer_metadata_erase,b535_writer_data_program,b535_writer_data_erase,b535_data_verify_RO,b535_data_pristine_RO};
 h->intent->opaque=h;memcpy(h->intent->map,b535_bbt_map_sha,32);
 h->writer_roles_valid=!b535_writer_DT_binding(h);
 /* No binding, migration, recovery or writer request is implicit at boot. */
 mutex_lock(&h->lock);h->intent_result=b535_intent_load(h->intent);mutex_unlock(&h->lock);
 dev_info(&pdev->dev,"INTENT scan RO result=%d generation=%llu migrated=%d writable=%d HWarm=0; no bind/mutation entrypoint\n",h->intent_result,(unsigned long long)h->intent->bbt_view.authoritative.generation,h->intent->migrated,h->intent->pool_writable);
 platform_set_drvdata(pdev, h);
 ret = mtd_device_parse_register(&h->mtd, NULL, NULL, NULL, 0);
 if (ret) return b535_err_probe(&pdev->dev, ret, "mtd_device_parse_register failed\n");
 ret=b535_online_alias_register(h);
 if(ret){mtd_device_unregister(&h->mtd);return ret;}
 h->debug_dir=debugfs_create_dir("b535-nand-ro",NULL);
 if (!IS_ERR_OR_NULL(h->debug_dir)) {
  debugfs_create_u32("page",0600,h->debug_dir,&h->debug_page);
  debugfs_create_file("raw-page",0400,h->debug_dir,h,&hi6932_nand_ro_raw_debug_ops);
  debugfs_create_file("corrected-page",0400,h->debug_dir,h,&hi6932_nand_ro_corrected_debug_ops);
  ret=devm_add_action_or_reset(&pdev->dev,hi6932_nand_ro_debug_cleanup,h);
  if (ret) {b535_online_alias_unregister(h);mtd_device_unregister(&h->mtd);return ret;}
 }
 ret=devm_device_add_group(&pdev->dev,&b535_attributes);
 if(ret){b535_online_alias_unregister(h);mtd_device_unregister(&h->mtd);return ret;}
 dev_info(&pdev->dev, "256MiB NAND; MTD writes forbidden; read-only intent+BBT scan; no program/erase transport; BCH checked\n");
 return 0;
}
static int hi6932_nand_ro_remove(struct platform_device *pdev)
{
 struct hi6932_nand_ro *h=platform_get_drvdata(pdev);
 b535_online_alias_unregister(h);
 return mtd_device_unregister(&h->mtd);
}
static const struct of_device_id hi6932_nand_ro_match[] = {
 { .compatible = "hisilicon,hi6932-nand-readonly" }, {}
};
MODULE_DEVICE_TABLE(of, hi6932_nand_ro_match);
static struct platform_driver hi6932_nand_ro_driver = {
 .probe = hi6932_nand_ro_probe, .remove = hi6932_nand_ro_remove,
 .driver = {.name = "hi6932-nand-rw", .of_match_table = hi6932_nand_ro_match, .suppress_bind_attrs = true},
};
module_platform_driver(hi6932_nand_ro_driver);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Read-only Hi6932 NANDC_V6 BBT and INT3 scan");

#include "b535-append/native-record.c"
#include "b535-append/native-record-buf.c"
#include "b535-append/bch-core.c"
